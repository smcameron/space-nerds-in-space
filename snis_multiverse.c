/*
	Copyright (C) 2015 Stephen M. Cameron
	Author: Stephen M. Cameron

	This file is part of Spacenerds In Space.

	Spacenerds in Space is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 2 of the License, or
	(at your option) any later version.

	Spacenerds in Space is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Spacenerds in Space; if not, write to the Free Software
	Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
*/

/*****************************************************************************

This program is used to persist player ships across instances of snis_server.
Each instance of snis_server connects to snis_multiverse (which it locates by
way of ssgl_server) and periodically sends player ship information which is
persisted in a simple database by snis_multiverse.

*****************************************************************************/
#define _GNU_SOURCE

#include <stdio.h>
#include <sys/time.h>

#include "snis_multiverse.h"

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <stdint.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <netinet/in.h>
#include <netinet/ip.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <errno.h>
#include <pthread.h>
#include <assert.h>
#include <stdarg.h>
#include <limits.h>
#include <dirent.h>
#include <getopt.h>
#include <signal.h>
#include <net/if.h>

#include "build_bug_on.h"
#include "snis_marshal.h"
#include "quat.h"
#include "ssgl/ssgl.h"
#include "ssgl/ssgl_addrs.h"
#include "snis_log.h"
#include "snis_socket_io.h"
#define SNIS_SERVER_DATA 1
#include "snis.h"
#include "mathutils.h"
#include "snis_packet.h"
#include "snis.h"
#include "snis_hash.h"
#include "quat.h"
#include "string-utils.h"
#include "key_value_parser.h"
#include "build_bug_on.h"
#include "snis_bridge_update_packet.h"
#include "pthread_util.h"
#include "rootcheck.h"
#include "starmap_adjacency.h"
#include "string-utils.h"
#include "replacement_assets.h"
#include "snis_asset_dir.h"
#include "snis_bin_dir.h"
#include "snis_licenses.h"
#include "snis_version.h"
#include "build_info.h"
#include "commodities.h"
#include "arraysize.h"


static char *asset_dir;
static char *lobby, *nick, *location;
#define DEFAULT_DATABASE_ROOT "./snisdb"
static char *database_root = DEFAULT_DATABASE_ROOT;
static char snis_db_dir[PATH_MAX] = { 0 };
static const int database_mode = 0744;
static pthread_mutex_t data_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t listener_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t listener_started;
static pthread_mutex_t service_mutex = PTHREAD_MUTEX_INITIALIZER;
static int listener_port = -1;
static int default_snis_multiverse_port = -1; /* -1 means choose a random port */
static int snis_server_port_min = -1;
static int snis_server_port_max = -1;
static int snis_log_level = 2;
static int nconnections = 0;
static int debuglevel = 0;
static int allow_remote_networks = 0;
static struct ssgl_ipaddr bind_addr; /* family == SSGL_AF_NONE -> all interfaces */
static uint32_t bind_scope_id = 0;
static char bind_arg_str[INET6_ADDRSTRLEN + IF_NAMESIZE + 4] = "";

#define MAX_BRIDGES 1024
#define MAX_CONNECTIONS 100
#define MAX_STARSYSTEMS MAXSTARMAPENTRIES

static struct starsystem_info { /* one of these per connected snis_server */
	int socket;			/* socket to snis_server */
	int refcount;			/* reference count of threads accessing this star system */
	pthread_t read_thread;		/* thread to read from snis_server */
	pthread_t write_thread;		/* thread to write to snis_server */
	struct packed_buffer_queue write_queue; /* queue of data to be sent to snis server */
	pthread_mutex_t write_queue_mutex;	/* protects the queue */
	char starsystem_name[SSGL_LOCATIONSIZE]; /* corresponds to "location" parameter of snis_server */
	int bridge_count;		/* How many bridges are in this star system */
	int shutdown_countdown;		/* When this reaches zero (and some other conditions), shut down snis_server */
					/* see maybe_shutdown_snis_server() */
} starsystem[MAX_STARSYSTEMS] = { { 0 } };
static int nstarsystems = 0;

struct bridge_cargo {
	int ncargo_bays;
	struct cargo_contents {
		struct flattened_commodity fc;
		char qty[20];
		char paid[20];
	} cargo[MAX_CARGO_BAYS_PER_SHIP];
};

struct bridge_passengers {
	int32_t passengers_aboard;
	struct flattened_passenger fp[PASSENGER_BERTHS];
};

static struct bridge_info {
	unsigned char pwdhash[PWDHASHLEN];	/* hash of password, shipname, salt */
	int32_t initialized;			/* Have we unpacked data from snis server for this bridge? */
	struct snis_entity entity;		/* used to hold some of the bridge state */
	char starsystem_name[SSGL_LOCATIONSIZE];/* Current location of this bridge */

	/* persistent_bridge_data contains per-bridge data which is not
	 * present in snis_entity, e.g. engineering presets.
	 * See snis_bridge_update_packet.h. */
	struct persistent_bridge_data persistent_bridge_data;
	struct bridge_cargo cargo;
	struct bridge_passengers passengers;
	struct timeval last_update_time;
	struct timeval last_save_time;
} ship[MAX_BRIDGES];
int nbridges = 0;

/* After 2 days, we assume you aren't resuming a session so do not
 * enforce that you join the "correct" snis_server.
 */
#define DEFAULT_SESSION_RESUME_LIMIT (2 * 60 * 60 * 24)
static int32_t session_resume_limit = DEFAULT_SESSION_RESUME_LIMIT;

static char *exempt_server[MAX_STARSYSTEMS] = { 0 };
static int nexempt_servers = 0;

/* star map data -- corresponds to known snis_server instances
 * as discovered by digging through share/snis/solarsystems
 */
static struct starmap_entry starmap[MAXSTARMAPENTRIES];
static int nstarmap_entries = 0;
static int starmap_adjacency[MAXSTARMAPENTRIES][MAX_STARMAP_ADJACENCIES];
static int autowrangle = 0;

static struct replacement_asset replacement_assets;

static char snis_multiverse_lockfile[PATH_MAX] = { 0 };


/* snis-console related stuff */
pthread_t snis_console_reader_thread;
static int snis_console_unix_dgram_socket = -1; /* snis_multiverse transmits from and recvs via this socket */

/* e.g.: "/tmp/snis-mltivrs.multiverse" snis_multiverse sends from this */
static char snis_console_socket_name[110] = { 0 };

/* e.g.: "/tmp/snis-console-rdr.multiverse", snis_multiverse sends to/recvs from */
static char snis_console_reader_socket_name[110] = { 0 };
/* End snis-console related stuff */
static void cleanup_lockfile(void)
{
	/* This may be called from a signal handler, so do not call any non-reentrant functions */
	if (snis_multiverse_lockfile[0] != '\0')
		(void) rmdir(snis_multiverse_lockfile);
}

static void cleanup_console_socket(void);

/* Clean up the lock file on SIGTERM.
 * TODO: figure out how to share this lockfile related code with the very similar but
 * slightly different code in snis_server.c
 */
static void sigterm_handler(__attribute__((unused)) int sig,
			__attribute__((unused)) siginfo_t *siginfo,
			__attribute__((unused)) void *context)
{
	static const char buffer[] = "snis_multiverse: Received SIGTERM, exiting.\n";
	int rc;

	cleanup_lockfile();
	cleanup_console_socket();

	/* Need to check return value of write() here even though we can't do
	 * anything with that info at this point, otherwise the compiler complains
	 * if we just ignore write() return value.
	 */
	rc = write(2, buffer, sizeof(buffer) - 1);  /* We're assuming 2 is still hooked to stderr */
	if (rc < 0)
		_exit(2);
	_exit(1);
}

/* Toggle debuglevel on/off via SIGUSR1 */
static void sigusr1_handler(__attribute__((unused)) int sig,
			__attribute__((unused)) siginfo_t *siginfo,
			__attribute__((unused)) void *context)
{
	static const char buffer1[] = "debuglevel set to 0.\n";
	static const char buffer2[] = "debuglevel set to 1.\n";
	int rc;

	debuglevel = !debuglevel;
	if (debuglevel)
		rc = write(2, buffer2, sizeof(buffer2) - 1); /* Assuming fd 2 is still stderr */
	else
		rc = write(2, buffer1, sizeof(buffer1) - 1); /* Assuming fd 2 is still stderr */
	if (rc < 0) {
		/* Umm, write() to stderr failed?  Oh well, what can we do? */
		_exit(2);
	}
}

static void catch_sigterm(void)
{
	struct sigaction action;

	memset(&action, 0, sizeof(action));
	action.sa_sigaction = &sigterm_handler;
	action.sa_flags = SA_SIGINFO;
	if (sigaction(SIGTERM, &action, NULL) < 0)
		fprintf(stderr, "%s: Failed to register SIGTERM handler.\n", "snis_multiverse");
}

static void catch_sigusr1(void)
{
	struct sigaction action;
	memset(&action, 0, sizeof(action));
	action.sa_sigaction = &sigusr1_handler;
	action.sa_flags = SA_SIGINFO;
	if (sigaction(SIGUSR1, &action, NULL) < 0)
		fprintf(stderr, "%s: Failed to register SIGUSR1 handler.\n", "snis_multiverse");
}

static void ignore_signal(int sig)
{
	struct sigaction action;

	memset(&action, 0, sizeof(action));
	action.sa_handler = SIG_IGN;
	sigemptyset(&action.sa_mask);
	action.sa_flags = 0;

	if (sigaction(sig, &action, NULL) != 0)
		fprintf(stderr, "%s: Failed to ignore signal %d, Ctrl-C will terminate program: %s\n",
			"snis_multiverse", sig, strerror(errno));
}

static void create_lock_or_die(void)
{
	int rc;

	snprintf(snis_multiverse_lockfile, sizeof(snis_multiverse_lockfile) - 1, "/tmp/snis_multiverse_lock");
	rc = mkdir(snis_multiverse_lockfile, 0755);
	if (rc != 0) {
		fprintf(stderr, "%s: Failed to create lockdir %s, exiting.\n",
				"snis_multiverse", snis_multiverse_lockfile);
		exit(1);
	}
	atexit(cleanup_lockfile);
	fprintf(stderr, "%s: Created lockfile %s, proceeding.\n", "snis_multiverse", snis_multiverse_lockfile);
}

#define INCLUDE_BRIDGE_INFO_FIELDS 1
#include "snis_entity_key_value_specification.h"

static void exempt_snis_server(char *name)
{
	if (nexempt_servers >= MAX_STARSYSTEMS) {
		fprintf(stderr,
			"snis_multiverse: Too many exempt starsystems, not exempting '%s'\n",
			name);
		return;
	}
	exempt_server[nexempt_servers] = strdup(name);
	nexempt_servers++;
}

static int snis_server_is_exempt(char *name)
{
	int i;

	for (i = 0; i < nexempt_servers; i++)
		if (strcasecmp(exempt_server[i], name) == 0)
			return 1;
	return 0;
}

static void extract_starmap_entry(char *path, char *starname)
{
	int rc, bytes;
	char *content;
	char *starlocation;
	float x, y, z;

	if (nstarmap_entries >= MAXSTARMAPENTRIES) {
		fprintf(stderr, "%s:%d: Too many starmap entries (max = %d).\n",
			__FILE__, __LINE__, MAXSTARMAPENTRIES);
		return;
	}
	if (nstarmap_entries < 0) {
		fprintf(stderr, "%s:%d: nstarmap_entries unexpectedly < 0, resetting to zero\n",
			__FILE__, __LINE__);
		abort();
	}

	printf("Extracting starmap entry from %s... ", path);
	content = slurp_file(path, &bytes);
	if (!content)
		return;
	starlocation = strstr(content, "\nstar location: ");
	if (!starlocation)
		return;
	rc = sscanf(starlocation + 1, "star location: %f%*[, ]%f%*[, ]%f%*[, ]", &x, &y, &z);
	if (rc != 3)
		return;
	snprintf(starmap[nstarmap_entries].name,
		sizeof(starmap[nstarmap_entries].name) - 1, "%s", starname);
	starmap[nstarmap_entries].x = x;
	starmap[nstarmap_entries].y = y;
	starmap[nstarmap_entries].z = z;
	nstarmap_entries++;
	printf("%s %f, %f, %f\n", starname, x, y, z);
	return;
}

static void construct_starmap(void)
{
	struct dirent **namelist;
	char newpath[PATH_MAX];
	int i, n;
	char path[PATH_MAX];

	snprintf(path, sizeof(path), "%s/%s", asset_dir, "solarsystems");
	n = scandir(replacement_asset_lookup(path, &replacement_assets), &namelist, NULL, alphasort);
	if (n < 0) {
		fprintf(stderr, "snis_multiverse: scandir(%s): %s\n", path, strerror(errno));
		return;
	}
	for (i = 0; i < n; i++) {
		if (strcmp(namelist[i]->d_name, ".") == 0)
			continue;
		if (strcmp(namelist[i]->d_name, "..") == 0)
			continue;
		snprintf(newpath, sizeof(newpath), "%s/%s/assets.txt", path, namelist[i]->d_name);
		extract_starmap_entry(newpath, namelist[i]->d_name);
		free(namelist[i]);
	}
	free(namelist);
	starmap_compute_adjacencies(starmap_adjacency, starmap, nstarmap_entries);
	return;
}

/* assumes service_mutex held. */
static void put_starsystem(struct starsystem_info *ss)
{
	assert(ss->refcount > 0);
	ss->refcount--;
}

/* assumes service_mutex held. */
static void get_starsystem(struct starsystem_info *ss)
{
	ss->refcount++;
}

static void lock_get_starsystem(struct starsystem_info *ss)
{
	pthread_mutex_lock(&service_mutex);
	get_starsystem(ss);
	pthread_mutex_unlock(&service_mutex);
}

static void lock_put_starsystem(struct starsystem_info *ss)
{
	pthread_mutex_lock(&service_mutex);
	put_starsystem(ss);
	pthread_mutex_unlock(&service_mutex);
}

static int make_dir(char *path)
{
	int rc = mkdir(path, database_mode);
	if (rc != 0 && errno != EEXIST)
		return rc;
	return 0;
}

static void sync_file(FILE *f)
{
	int rc, fd;

	fd = fileno(f);
	if (fd < 0) {
		fprintf(stderr, "snis_multiverse: sync_file: can't get file descriptor\n");
		return;
	}
	rc = fsync(fd);
	if (rc < 0)
		fprintf(stderr, "snis_multiverse: fsync: %s\n", strerror(errno));
}

static void sync_dir(char *path)
{
	DIR *d = opendir(path);
	int fd;

	if (!d) {
		fprintf(stderr, "snis_multiverse: open_dir(%s): %s\n", path, strerror(errno));
		return;
	}
	fd = dirfd(d);
	if (fd < 0) {
		fprintf(stderr, "snis_multiverse: dirfd(%s): %s\n", path, strerror(errno));
		return;
	}
	fsync(fd);
	closedir(d);
}

static int write_bridge_info(FILE *f, struct bridge_info *b)
{
	void *base_address[] = { &b->entity, b };

	/* snis_entity_key_value_specification.h assumes there are 6 presets in
	 * an array with elements 0-5. If that is not the case, we detect it here.
	 */
	BUILD_ASSERT(ENG_PRESET_NUMBER == 10);

	fprintf(f, "starsystem:%s\n", b->starsystem_name);
	fprintf(f, "last-update-time:%jd\n", (intmax_t) b->last_update_time.tv_sec);
	return key_value_write_lines(f, snis_entity_kvs, base_address);
}

static void print_hash(char *s, unsigned char *pwdhash)
{
	int i;

	fprintf(stderr, "snis_multiverse: %s", s);
	for (i = 0; i < PWDHASHLEN; i++)
		fprintf(stderr, "%02x", pwdhash[i]);
	fprintf(stderr, "\n");
}

static int save_bridge_info(struct bridge_info *b)
{
	int rc;
	char dirpath[PATH_MAX], path[PATH_MAX], path2[PATH_MAX];
	char dir1[5], dir2[5];
	unsigned char hexpwdhash[PWDHASHLEN * 2 + 1];
	FILE *f;

	if (debuglevel > 0)
		fprintf(stderr, "save_bridge_info 1\n");
	memset(dir1, 0, sizeof(dir1));
	memset(dir2, 0, sizeof(dir2));

	snis_format_hash(b->pwdhash, PWDHASHLEN, hexpwdhash, PWDHASHLEN * 2 + 1);
	memcpy(&dir1[0], &hexpwdhash[PWDSALTLEN], 4);
	memcpy(&dir2[0], &hexpwdhash[PWDSALTLEN + 4], 4);

	snprintf(path, sizeof(path), "%s/%s", database_root, dir1);
	if (make_dir(path)) {
		fprintf(stderr, "snis_multiverse: mkdir failed: %s: %s\n", path, strerror(errno));
		return -1;
	}
	snprintf(dirpath, sizeof(dirpath), "%s/%s/%s", database_root, dir1, dir2);
	if (make_dir(dirpath)) {
		fprintf(stderr, "snis_multiverse: mkdir failed: %s: %s\n", dirpath, strerror(errno));
		return -1;
	}
	snprintf(path, sizeof(path), "%s/%s.update", dirpath, hexpwdhash);
	snprintf(path2, sizeof(path2), "%s/%s.data", dirpath, hexpwdhash);
	f = fopen(path, "w+");
	if (!f) {
		fprintf(stderr, "snis_multiverse: fopen %s failed: %s\n", path, strerror(errno));
		return -1;
	}
	rc = write_bridge_info(f, b);
	if (rc) {
		fprintf(stderr, "snis_multiverse: failed to write to %s\n", path);
		fclose(f);
		return -1;
	}
	sync_file(f);
	fclose(f);
	rc = rename(path, path2);
	sync_dir(dirpath);
	if (rc) {
		fprintf(stderr, "snis_multiverse: failed to rename %s to %s: %s\n",
			path, path2, strerror(errno));
		return -1;
	}
	if (debuglevel > 0)
		fprintf(stderr, "snis_multiverse: wrote bridge info to %s\n", path2);
	return 0;
}

static int restore_bridge_info(const char *filename, struct bridge_info *b, unsigned char *pwdhash)
{
	char *contents;
	int rc;
	void *base_address[] = { &b->entity, b };
	char system[100];
	char *nextline;

	contents = slurp_file(filename, NULL);
	if (!contents)
		return -1;
	memcpy(b->pwdhash, pwdhash, PWDHASHLEN);

	/* Figure out this bridge's current starsystem, then read all the bridge data
	 * We need to be careful not to overwrite the starsystem with old data.
	 */
	memset(b->starsystem_name, 0, sizeof(b->starsystem_name));
	BUILD_ASSERT(sizeof(system) == 100);
	rc = sscanf(contents, "starsystem:%99s", system);
	if (rc == 1) {
		snprintf(b->starsystem_name, sizeof(b->starsystem_name) - 1, "%s", system);
		nextline = strchr(contents, '\n');
		intmax_t last_save_time;
		rc = sscanf(nextline + 1, "last-update-time:%jd", &last_save_time);
		if (rc == 1) {
			fprintf(stderr, "last update time retrieved.");
			char *nxt = strchr(nextline, '\n');
			nextline = nxt;
		} else {
			fprintf(stderr, "last update time NOT retrieved, ZEROED.");
			last_save_time = 0;
		}
		b->last_save_time.tv_sec = last_save_time;
		b->last_save_time.tv_usec = 0;
		rc = key_value_parse_lines(snis_entity_kvs, nextline + 1, base_address);
	} else {
		snprintf(b->starsystem_name, sizeof(b->starsystem_name) - 1, "%s", "UNKNOWN");
		rc = key_value_parse_lines(snis_entity_kvs, contents, base_address);
		b->last_save_time.tv_sec = 0;
		b->last_save_time.tv_usec = 0;
	}
	free(contents);
	return rc;
}

static void usage(void)
{
	fprintf(stderr, "usage: snis_multiverse [--autowrangle] [ -b|--bind ip|iface ]\n");
	fprintf(stderr, "          -l lobbyserver -n servernick -L location\n");
	fprintf(stderr, "          [ --exempt snis-server-location] [ -r resume-limit-minutes ]\n");
	fprintf(stderr, "       snis_multiverse --acknowledgments\n");
	exit(1);
}

static void get_peer_name(int connection, char *buffer, size_t buffersize)
{
	struct sockaddr_storage p;
	struct ssgl_ipaddr addr;
	uint16_t port = 0;
	socklen_t addrlen = sizeof(p);
	int rc;

	memset(&p, 0, sizeof(p));
	rc = getpeername(connection, (struct sockaddr *) &p, &addrlen);
	if (rc != 0) {
		/* this happens quite a lot, so SSGL_INFO... */
		snis_log(SNIS_INFO, "getpeername failed: %s\n", strerror(errno));
		snprintf(buffer, buffersize, "(UNKNOWN)");
		return;
	}
	if (ssgl_ipaddr_from_sockaddr((struct sockaddr *) &p, &addr, &port, NULL) != 0 ||
		ssgl_ipaddr_to_hostport(&addr, port, buffer, buffersize) != 0)
		snprintf(buffer, buffersize, "(UNKNOWN)");
}

static void log_client_info(int level, int connection, char *info)
{
	char client_ip[INET6_ADDRSTRLEN + 16];

	if (level < snis_log_level)
		return;

	memset(client_ip, 0, sizeof(client_ip));
	get_peer_name(connection, client_ip, sizeof(client_ip));
	fprintf(stderr, "snis_multiverse: connection from %s: %s",
			client_ip, info);
}

static int verify_client_protocol(int connection)
{
	int rc;
	char protocol_version[sizeof(SNIS_MULTIVERSE_VERSION) + 1];
	const int len = sizeof(SNIS_MULTIVERSE_VERSION) - 1;

	rc = snis_writesocket(connection, SNIS_MULTIVERSE_VERSION, len);
	if (rc < 0) {
		fprintf(stderr, "snis_multiverse:verify_client_protocol(), failed writing to client, (%d:%s)\n",
				errno, strerror(errno));
		return -1;
	}
	memset(protocol_version, 0, sizeof(protocol_version));
	rc = snis_readsocket(connection, protocol_version, len);
	if (rc < 0) {
		fprintf(stderr, "snis_multiverse:verify_client_protocol() failed to read from client: %d (%d:%s)\n",
			rc, errno, strerror(errno));
		return rc;
	}
	protocol_version[len] = '\0';
	snis_log(SNIS_INFO, "snis_multiverse: protocol read...'%s'\n", protocol_version);
	if (strcmp(protocol_version, SNIS_MULTIVERSE_VERSION) != 0) {
		fprintf(stderr, "snis_multiverse: protocol version mismatch, got '%s', expected '%s'\n",
			protocol_version, SNIS_MULTIVERSE_VERSION);
		return -1;
	}
	snis_log(SNIS_INFO, "snis_multiverse: protocol verified.\n");
	return 0;
}

static int lookup_bridge(void)
{
	return 0;
}

/* TODO: this is very similar to snis_server's version of same function */
static int read_and_unpack_buffer(struct starsystem_info *ss, unsigned char *buffer, char *format, ...)
{
	va_list ap;
	struct packed_buffer pb;
	int rc, size = calculate_buffer_size(format);

	rc = snis_readsocket(ss->socket, buffer, size);
	if (rc != 0)
		return rc;
	packed_buffer_init(&pb, buffer, size);
	va_start(ap, format);
	rc = packed_buffer_extract_va(&pb, format, ap);
	va_end(ap);
	return rc;
}

static int read_and_unpack_fixed_size_buffer(struct starsystem_info *ss,
			unsigned char *buffer, int size, char *format, ...)
{
	va_list ap;
	struct packed_buffer pb;
	int rc;

	rc = snis_readsocket(ss->socket, buffer, size);
	if (rc != 0)
		return rc;
	packed_buffer_init(&pb, buffer, size);
	va_start(ap, format);
	rc = packed_buffer_extract_va(&pb, format, ap);
	va_end(ap);
	return rc;
}

static int lookup_ship_by_hash(unsigned char *hash)
{
	int i;
	unsigned char phash[PWDHASHLEN * 2 + 1];

	snis_format_hash(hash, PWDHASHLEN, phash, PWDHASHLEN * 2 + 1);
	if (debuglevel > 0)
		fprintf(stderr, "snis_multiverse: looking up hash '%s'\n", phash);

	for (i = 0; i < nbridges; i++) {
		snis_format_hash(ship[i].pwdhash, PWDHASHLEN, phash, PWDHASHLEN * 2 + 1);
		if (debuglevel > 0)
			fprintf(stderr, "snis_multiverse: checking against '%s'\n", phash);
		if (memcmp(ship[i].pwdhash, hash, PWDHASHLEN) == 0) {
			if (debuglevel > 0)
				fprintf(stderr, "snis_multiverse: match hash '%s'\n", phash);
			return i;
		}
	}
	if (debuglevel > 0)
		fprintf(stderr, "snis_multiverse: no match found\n");
	return -1;
}

static int update_bridge(struct starsystem_info *ss)
{
	unsigned char pwdhash[PWDHASHLEN];
	int i, rc;
	unsigned char buffer[430];
	struct packed_buffer pb;
	struct snis_entity *o;

#define bytes_to_read (UPDATE_BRIDGE_PACKET_SIZE - PWDHASHLEN - 1)

	if (debuglevel > 0)
		fprintf(stderr, "snis_multiverse: update bridge 1, expecting %d bytes\n", bytes_to_read);
	memset(buffer, 0, sizeof(buffer));
	memset(pwdhash, 0, sizeof(pwdhash));
	rc = read_and_unpack_fixed_size_buffer(ss, buffer, PWDHASHLEN, "r", pwdhash, (uint16_t) PWDHASHLEN);
	if (rc != 0)
		return rc;
	if (debuglevel > 0)
		print_hash("update bridge 2: ", pwdhash);
	BUILD_ASSERT(sizeof(buffer) > bytes_to_read);
	memset(buffer, 0, sizeof(buffer));
	rc = snis_readsocket(ss->socket, buffer, bytes_to_read);
	if (rc != 0)
		return rc;
	if (debuglevel > 0)
		fprintf(stderr, "snis_multiverse: update bridge 3\n");
	pthread_mutex_lock(&data_mutex);
	i = lookup_ship_by_hash(pwdhash);
	if (i < 0) {
		fprintf(stderr, "snis_multiverse: Unknown ship hash\n");
		pthread_mutex_unlock(&data_mutex);
		return rc;
	}
	if (debuglevel > 0)
		fprintf(stderr, "snis_multiverse: update bridge 4\n");

	o = &ship[i].entity;
	if (!o->tsd.ship.damcon) {
		o->tsd.ship.damcon = malloc(sizeof(*o->tsd.ship.damcon));
		memset(o->tsd.ship.damcon, 0, sizeof(*o->tsd.ship.damcon));
	}

	packed_buffer_init(&pb, buffer, bytes_to_read);
	unpack_bridge_update_packet(o, &ship[i].persistent_bridge_data, &pb);
	ship[i].initialized = 1;

	struct timeval tv;
	(void) gettimeofday(&tv, NULL);
	ship[i].last_update_time = tv;

	/* Update the ship's starsystem */
	snprintf(ship[i].starsystem_name, sizeof(ship[i].starsystem_name) - 1, "%s", ss->starsystem_name);

	pthread_mutex_unlock(&data_mutex);
	rc = 0;
	if (debuglevel > 0)
		fprintf(stderr, "snis_multiverse: update bridge 10\n");
	return rc;
}

static int update_bridge_cargo(struct starsystem_info *ss)
{
	unsigned char pwdhash[PWDHASHLEN];
	int i, rc;
	unsigned char buffer[1024];
	unsigned char *buf = NULL;
	struct packed_buffer pb;
	uint32_t nbytes;

	memset(pwdhash, 0, sizeof(pwdhash));
	rc = read_and_unpack_fixed_size_buffer(ss, buffer, PWDHASHLEN, "r", pwdhash, (uint16_t) PWDHASHLEN);
	if (rc != 0)
		return rc;
	pthread_mutex_lock(&data_mutex);
	i = lookup_ship_by_hash(pwdhash);
	if (i < 0) {
		fprintf(stderr, "snis_multiverse: update_bridge_cargo: Unknown ship hash\n");
		pthread_mutex_unlock(&data_mutex);
		return rc;
	}
	rc = snis_readsocket(ss->socket, &nbytes, sizeof(nbytes));
	if (rc != 0) {
		pthread_mutex_unlock(&data_mutex);
		return rc;
	}
	nbytes = ntohl(nbytes);
	if (nbytes > sizeof(buffer)) {
		buf = malloc(nbytes);
		memset(buf, 0, nbytes);
	} else {
		buf = buffer;
	}
	rc = snis_readsocket(ss->socket, buf, nbytes);
	if (rc != 0)
		goto errorout;

	/* This is a wrapped buffer, unwrap it. */
	pb.buffer = buf;
	pb.buffer_size = nbytes;
	pb.buffer_cursor = 0;

	uint32_t ncargo_bays;
	struct flattened_commodity fc;
	char qty[20], paid[20];

	rc = packed_buffer_extract(&pb, "w", &ncargo_bays);
	if (rc < 0)
		goto errorout;
	if (ncargo_bays > MAX_CARGO_BAYS_PER_SHIP)
		goto errorout;

	memset(&ship[i].cargo, 0, sizeof(ship[i].cargo));
	ship[i].cargo.ncargo_bays = ncargo_bays;
	for (int j = 0; j < (int) ncargo_bays; j++) {
		memset(&fc, 0, sizeof(fc));
		memset(qty, 0, sizeof(qty));
		memset(paid, 0, sizeof(paid));
		if (packed_buffer_extract(&pb, "s", fc.name, sizeof(fc.name)) != 0)
			goto errorout;
		if (packed_buffer_extract(&pb, "s", fc.unit, sizeof(fc.unit)) != 0)
			goto errorout;
		if (packed_buffer_extract(&pb, "s", fc.scans_as, sizeof(fc.scans_as)) != 0)
			goto errorout;
		if (packed_buffer_extract(&pb, "s", fc.category, sizeof(fc.category)) != 0)
			goto errorout;
		if (packed_buffer_extract(&pb, "s", fc.base_price, sizeof(fc.base_price)) != 0)
			goto errorout;
		if (packed_buffer_extract(&pb, "s", fc.volatility, sizeof(fc.volatility)) != 0)
			goto errorout;
		if (packed_buffer_extract(&pb, "s", fc.legality, sizeof(fc.legality)) != 0)
			goto errorout;
		if (packed_buffer_extract(&pb, "s", qty, sizeof(qty)) != 0)
			goto errorout;
		if (packed_buffer_extract(&pb, "s", paid, sizeof(paid)) != 0)
			goto errorout;

		ship[i].cargo.cargo[j].fc = fc;
		snprintf(ship[i].cargo.cargo[j].qty, sizeof(ship[i].cargo.cargo[j].qty), "%s", qty);
		snprintf(ship[i].cargo.cargo[j].paid, sizeof(ship[i].cargo.cargo[j].paid), "%s", paid);
	}
	pthread_mutex_unlock(&data_mutex);

	if (buf != NULL && buf != buffer)
		free(buf);

	return 0;
errorout:
	pthread_mutex_unlock(&data_mutex);
	if (buf != NULL && buf != buffer)
		free(buf);
	return -1;
}

static int update_bridge_passengers(struct starsystem_info *ss)
{
	unsigned char pwdhash[PWDHASHLEN];
	int i, rc;
	unsigned char buffer[sizeof(uint32_t) + PASSENGER_BERTHS * (2 + sizeof(struct flattened_passenger))];
	unsigned char *buf = NULL;
	struct packed_buffer pb;
	uint32_t nbytes;

	memset(pwdhash, 0, sizeof(pwdhash));
	rc = read_and_unpack_fixed_size_buffer(ss, buffer, PWDHASHLEN, "r", pwdhash, (uint16_t) PWDHASHLEN);
	if (rc != 0)
		return rc;
	pthread_mutex_lock(&data_mutex);
	i = lookup_ship_by_hash(pwdhash);
	if (i < 0) {
		fprintf(stderr, "snis_multiverse: update_bridge_passengers: Unknown ship hash\n");
		pthread_mutex_unlock(&data_mutex);
		return rc;
	}
	rc = snis_readsocket(ss->socket, &nbytes, sizeof(nbytes));
	if (rc != 0) {
		pthread_mutex_unlock(&data_mutex);
		return rc;
	}
	nbytes = ntohl(nbytes);
	if (nbytes > sizeof(buffer)) {
		buf = malloc(nbytes);
		memset(buf, 0, nbytes);
	} else {
		buf = buffer;
	}
	rc = snis_readsocket(ss->socket, buf, nbytes);
	if (rc != 0)
		goto errorout;

	/* This is a wrapped buffer, unwrap it. */
	pb.buffer = buf;
	pb.buffer_size = nbytes;
	pb.buffer_cursor = 0;

	uint32_t passengers_aboard;
	struct flattened_passenger fp;

	rc = packed_buffer_extract(&pb, "w", &passengers_aboard);
	if (rc < 0)
		goto errorout;
	if (passengers_aboard > PASSENGER_BERTHS)
		goto errorout;
	memset(&ship[i].passengers, 0, sizeof(ship[i].passengers));
	ship[i].passengers.passengers_aboard = passengers_aboard;
	for (int j = 0; j < (int) passengers_aboard; j++) {
		memset(&fp, 0, sizeof(fp));
		if (packed_buffer_extract(&pb, "s", fp.name, sizeof(fp.name)) != 0)
			goto errorout;
		if (packed_buffer_extract(&pb, "s", fp.solarsystem, sizeof(fp.solarsystem)) != 0)
			goto errorout;
		if (packed_buffer_extract(&pb, "s", fp.fare, sizeof(fp.fare)) != 0)
			goto errorout;
		if (packed_buffer_extract(&pb, "s", fp.dest, sizeof(fp.dest)) != 0)
			goto errorout;
		if (packed_buffer_extract(&pb, "s", fp.transporter_tag, sizeof(fp.transporter_tag)) != 0)
			goto errorout;
		ship[i].passengers.fp[j] = fp;
	}
	pthread_mutex_unlock(&data_mutex);
	if (buf != NULL && buf != buffer)
		free(buf);
	return 0;

errorout:
	pthread_mutex_unlock(&data_mutex);
	if (buf != NULL && buf != buffer)
		free(buf);
	return -1;
}

static int create_new_ship(unsigned char pwdhash[PWDHASHLEN])
{
	fprintf(stderr, "snis_multiverse: create_new_ship 1 (nbridges = %d, MAX=%d)\n", nbridges, MAX_BRIDGES);
	if (nbridges >= MAX_BRIDGES)
		return -1;
	memset(&ship[nbridges], 0, sizeof(ship[nbridges]));
	memcpy(ship[nbridges].pwdhash, pwdhash, PWDHASHLEN);
	ship[nbridges].last_save_time.tv_sec = 0;
	ship[nbridges].last_save_time.tv_usec = 0;
	ship[nbridges].last_update_time.tv_sec = 0;
	ship[nbridges].last_update_time.tv_usec = 0;
	nbridges++;
	fprintf(stderr, "snis_multiverse: added new bridge, nbridges = %d\n", nbridges);
	return 0;
}

/* build a cargo packet destined for snis_server */
static struct packed_buffer *build_outgoing_cargo_update_packet(struct bridge_info *b)
{
	struct packed_buffer *pb, *wrapper;

	pb = packed_buffer_allocate(1024);
	if (!pb)
		return pb;
	packed_buffer_append(pb, "w", b->cargo.ncargo_bays);
	for (int i = 0; i < b->cargo.ncargo_bays; i++) {
		packed_buffer_append(pb, "s", b->cargo.cargo[i].fc.name);
		packed_buffer_append(pb, "s", b->cargo.cargo[i].fc.unit);
		packed_buffer_append(pb, "s", b->cargo.cargo[i].fc.scans_as);
		packed_buffer_append(pb, "s", b->cargo.cargo[i].fc.category);
		packed_buffer_append(pb, "s", b->cargo.cargo[i].fc.base_price);
		packed_buffer_append(pb, "s", b->cargo.cargo[i].fc.volatility);
		packed_buffer_append(pb, "s", b->cargo.cargo[i].fc.legality);
		packed_buffer_append(pb, "s", b->cargo.cargo[i].qty);
		packed_buffer_append(pb, "s", b->cargo.cargo[i].paid);
	}

	/* wrap the buffer so it's easier to read/unpack on the other side */
	wrapper = packed_buffer_allocate(1 + PWDHASHLEN + 4 + pb->buffer_cursor);
	if (!wrapper) {
		packed_buffer_free(pb);
		return wrapper;
	}
	packed_buffer_append(wrapper, "br", SNISMV_OPCODE_UPDATE_BRIDGE_CARGO, b->pwdhash, PWDHASHLEN);
	packed_buffer_append(wrapper, "wr", pb->buffer_cursor, pb->buffer, pb->buffer_cursor);
	packed_buffer_free(pb);
	return wrapper;
}

/* build a passenger packet destined for snis_server */
static struct packed_buffer *build_outgoing_passenger_update_packet(struct bridge_info *b)
{
	struct packed_buffer *pb, *wrapper;

	pb = packed_buffer_allocate(1024);
	if (!pb)
		return pb;
	packed_buffer_append(pb, "w", b->passengers.passengers_aboard);
	for (int i = 0; i < b->passengers.passengers_aboard; i++) {
		packed_buffer_append(pb, "s", b->passengers.fp[i].name);
		packed_buffer_append(pb, "s", b->passengers.fp[i].solarsystem);
		packed_buffer_append(pb, "s", b->passengers.fp[i].fare);
		packed_buffer_append(pb, "s", b->passengers.fp[i].dest);
		packed_buffer_append(pb, "s", b->passengers.fp[i].transporter_tag);
	}

	/* wrap the buffer so it's easier to read/unpack on the other side */
	wrapper = packed_buffer_allocate(1 + PWDHASHLEN + 4 + pb->buffer_cursor);
	if (!wrapper) {
		packed_buffer_free(pb);
		return wrapper;
	}
	packed_buffer_append(wrapper, "br", SNISMV_OPCODE_UPDATE_BRIDGE_PASSENGERS, b->pwdhash, PWDHASHLEN);
	packed_buffer_append(wrapper, "wr", pb->buffer_cursor, pb->buffer, pb->buffer_cursor);
	packed_buffer_free(pb);
	return wrapper;
}

static void send_bridge_update_to_snis_server(struct starsystem_info *ss,
				struct persistent_bridge_data *bd, unsigned char *pwdhash)
{
	int i;
	struct packed_buffer *pb;
	struct snis_entity *o;
	struct packed_buffer *cargo_pb;
	struct packed_buffer *passenger_pb;

	pthread_mutex_lock(&data_mutex);
	i = lookup_ship_by_hash(pwdhash);
	if (i < 0) {
		pthread_mutex_unlock(&data_mutex);
		return;
	}
	o = &ship[i].entity;

	/* Update the ship */
	pb = build_bridge_update_packet(o, bd, pwdhash);
	if (packed_buffer_length(pb) != UPDATE_BRIDGE_PACKET_SIZE) {
		fprintf(stderr, "snis_multiverse: bridge packet size is wrong (actual: %d, nominal: %d)\n",
			packed_buffer_length(pb), UPDATE_BRIDGE_PACKET_SIZE);
		abort();
	}
	cargo_pb = build_outgoing_cargo_update_packet(&ship[i]);
	passenger_pb = build_outgoing_passenger_update_packet(&ship[i]);
	pthread_mutex_unlock(&data_mutex);

	if (pb)
		packed_buffer_queue_add(&ss->write_queue, pb, &ss->write_queue_mutex);
	if (cargo_pb)
		packed_buffer_queue_add(&ss->write_queue, cargo_pb, &ss->write_queue_mutex);
	if (passenger_pb)
		packed_buffer_queue_add(&ss->write_queue, passenger_pb, &ss->write_queue_mutex);
}

static int verify_existence(struct starsystem_info *ss, int should_already_exist, int verify_solarsystem)
{
	unsigned char pwdhash[PWDHASHLEN];
	unsigned char buffer[200];
	struct packed_buffer *pb;
	int i, rc;
	unsigned char pass;
	unsigned char printable_hash[PWDHASHLEN * 2 + 1];
	int send_update = 0;
	struct persistent_bridge_data *bd = NULL;

	fprintf(stderr, "snis_multiverse: verify_existence 1: should %salready exist\n",
			should_already_exist ? "" : "not ");
	rc = read_and_unpack_fixed_size_buffer(ss, buffer, PWDHASHLEN, "r", pwdhash, (uint16_t) PWDHASHLEN);
	if (rc != 0)
		return rc;
	snis_format_hash(pwdhash, PWDHASHLEN, printable_hash, PWDHASHLEN * 2 + 1);
	printable_hash[PWDHASHLEN * 2] = '\0';
	pthread_mutex_lock(&data_mutex);
	fprintf(stderr, "snis_multiverse: lookup hash %s\n", printable_hash);
	i = lookup_ship_by_hash(pwdhash);
	fprintf(stderr, "snis_multiverse: verify existence pwdhash lookup returns %d\n", i);
	if (i < 0) {
		if (should_already_exist) { /* It doesn't exist, but it should */
			fprintf(stderr, "snis_multiverse: hash %s does not exist, but should.\n", printable_hash);
			pass = SNISMV_VERIFICATION_RESPONSE_FAIL;
		} else { /* doesn't exist, but we asked to create it, so that is expected */
			fprintf(stderr, "snis_multiverse: hash %s does not exist, as expected.\n", printable_hash);
			pass = SNISMV_VERIFICATION_RESPONSE_PASS;
			rc = create_new_ship(pwdhash);
			if (rc) /* We failed to create it. */
				pass = SNISMV_VERIFICATION_RESPONSE_TOO_MANY_BRIDGES;
		}
	} else {
		if (should_already_exist) {
			/* Check that:
			 * 1. We are in the right solarsystem (snis_server)
			 * 2. or, we don't care about being in the right solarsystem
			 * 3. or if we do care, that it is less than two days since
			 *    we logged in.
			 * In other words, if it's been more than 2 days, let them
			 * log into any snis_server, not just the last one they used.
			 */
			struct timeval now;
			(void) gettimeofday(&now, NULL);
			time_t diff = now.tv_sec - ship[i].last_save_time.tv_sec;
			fprintf(stderr, "snis_multiverse: hash %s exists, as expected.\n", printable_hash);
			if (strcmp(ship[i].starsystem_name, ss->starsystem_name) != 0 &&
				(verify_solarsystem && diff < session_resume_limit)) {
					pass = SNISMV_VERIFICATION_RESPONSE_WRONG_SOLARSYSTEM;
			} else {
				pass = SNISMV_VERIFICATION_RESPONSE_PASS;
				bd = &ship[i].persistent_bridge_data;
				send_update = 1;
			}
		} else {
			fprintf(stderr, "snis_multiverse: hash %s exists, but should not.\n", printable_hash);
			pass = SNISMV_VERIFICATION_RESPONSE_FAIL;
		}
	}
	print_hash("checking hash ", pwdhash);
	fprintf(stderr, "snis_multiverse: verify existence pass=%d\n", pass);
	pthread_mutex_unlock(&data_mutex);
	pb = packed_buffer_allocate(PWDHASHLEN + 2 + 255);
	if (pass == SNISMV_VERIFICATION_RESPONSE_WRONG_SOLARSYSTEM) {
		packed_buffer_append(pb, "bbrhr", SNISMV_OPCODE_VERIFICATION_RESPONSE, pass,
				pwdhash, PWDHASHLEN,
				(uint16_t) strlen(ship[i].starsystem_name),
				ship[i].starsystem_name,
				(uint16_t) strlen(ship[i].starsystem_name));
	} else {
		packed_buffer_append(pb, "bbr", SNISMV_OPCODE_VERIFICATION_RESPONSE, pass, pwdhash, PWDHASHLEN);
	}
	packed_buffer_queue_add(&ss->write_queue, pb, &ss->write_queue_mutex);

	if (send_update)
		send_bridge_update_to_snis_server(ss, bd, pwdhash);

	return 0;
}

static int update_bridge_count(struct starsystem_info *ss)
{
	uint8_t buffer[16];
	uint32_t bridge_count;
	int rc;

	rc = read_and_unpack_buffer(ss, buffer, "w", &bridge_count);
	if (rc)
		return rc;
	ss->bridge_count = bridge_count;
	if (bridge_count > 0)
		ss->shutdown_countdown = -1;
	return 0;
}

static void process_instructions_from_snis_server(struct starsystem_info *ss)
{
	uint8_t opcode;
	int rc;
	unsigned char verify_solarsystem;

	rc = snis_readsocket(ss->socket, &opcode, 1);
	if (rc < 0)
		goto bad_client;
	switch (opcode) {
	case SNISMV_OPCODE_NOOP:
		break;
	case SNISMV_OPCODE_LOOKUP_BRIDGE:
		rc = lookup_bridge();
		if (rc)
			goto bad_client;
		break;
	case SNISMV_OPCODE_UPDATE_BRIDGE:
		rc = update_bridge(ss);
		if (rc)
			goto bad_client;
		break;
	case SNISMV_OPCODE_UPDATE_BRIDGE_CARGO:
		rc = update_bridge_cargo(ss);
		if (rc)
			goto bad_client;
		break;
	case SNISMV_OPCODE_UPDATE_BRIDGE_PASSENGERS:
		rc = update_bridge_passengers(ss);
		if (rc)
			goto bad_client;
		break;
	case SNISMV_OPCODE_VERIFY_CREATE:
		rc = snis_readsocket(ss->socket, &verify_solarsystem, 1);
		if (rc < 0)
			goto bad_client;
		rc = verify_existence(ss, 0, verify_solarsystem == SNISMV_OPERAND_VERIFY_SOLARSYSTEM);
		if (rc)
			goto bad_client;
		break;
	case SNISMV_OPCODE_VERIFY_EXISTS:
		rc = snis_readsocket(ss->socket, &verify_solarsystem, 1);
		if (rc < 0)
			goto bad_client;
		rc = verify_existence(ss, 1, verify_solarsystem == SNISMV_OPERAND_VERIFY_SOLARSYSTEM);
		if (rc)
			goto bad_client;
		break;
	case SNISMV_OPCODE_UPDATE_BRIDGE_COUNT:
		rc = update_bridge_count(ss);
		if (rc)
			goto bad_client;
		break;
	default:
		fprintf(stderr, "snis_multiverse: unknown opcode %hhu from socket %d\n",
			opcode,  ss->socket);
		goto bad_client;
	}
	return;

bad_client:
	fprintf(stderr, "snis_multiverse: bad client, disconnecting socket %d\n", ss->socket);
	shutdown(ss->socket, SHUT_RDWR);
	close(ss->socket);
	ss->socket = -1;
}

static void *starsystem_read_thread(void /* struct starsystem_info */ *system)
{
	struct starsystem_info *ss = (struct starsystem_info *) system;

	lock_get_starsystem(ss);
	while (1) {
		process_instructions_from_snis_server(ss);
		if (ss->socket < 0)
			break;
	}
	lock_put_starsystem(ss);
	return NULL;
}

static void write_queued_updates_to_snis_server(struct starsystem_info *ss)
{
	int rc;
	uint8_t noop = SNISMV_OPCODE_NOOP;

	struct packed_buffer *buffer;

	buffer = packed_buffer_queue_combine(&ss->write_queue, &ss->write_queue_mutex);
	if (buffer) {
		if (debuglevel > 0)
			fprintf(stderr, "snis_multiverse: writing buffer %d bytes.\n", buffer->buffer_size);
		rc = snis_writesocket(ss->socket, buffer->buffer, buffer->buffer_size);
		if (debuglevel > 0)
			fprintf(stderr, "snis_multiverse: wrote buffer %d bytes, rc = %d\n",
				buffer->buffer_size, rc);
		packed_buffer_free(buffer);
		if (rc != 0) {
			snis_log(SNIS_ERROR, "snis_multiverse: writesocket failed, rc= %d, errno = %d(%s)\n",
				rc, errno, strerror(errno));
			goto badclient;
		}
	} else {
		/* Nothing to write, send a no-op just so we know if client is still there */
		if (debuglevel > 0)
			fprintf(stderr, "snis_multiverse: writing noop.\n");
		rc = snis_writesocket(ss->socket, &noop, sizeof(noop));
		if (debuglevel > 0)
			fprintf(stderr, "snis_multiverse: wrote noop, rc = %d.\n", rc);
		if (rc != 0) {
			fprintf(stderr, "snis_multiverse: (noop) writesocket failed, rc= %d, errno = %d(%s)\n",
				rc, errno, strerror(errno));
			goto badclient;
		}
	}
	if (debuglevel > 0)
		fprintf(stderr, "snis_multiverse: done writing for now\n");
	return;

badclient:
	fprintf(stderr, "snis_multiverse: bad client, disconnecting\n");
	shutdown(ss->socket, SHUT_RDWR);
	close(ss->socket);
	ss->socket = -1;
}

static void *starsystem_write_thread(void /* struct starsystem_info */ *system)
{
	struct starsystem_info *ss = (struct starsystem_info *) system;

	lock_get_starsystem(ss);
	while (1) {
		if (ss->socket < 0)
			break;
		write_queued_updates_to_snis_server(ss);
		sleep(5);
	}
	lock_put_starsystem(ss);
	return NULL;
}

/* Creates a thread for each incoming connection... */
static void service_connection(int connection)
{
	int i, rc, flag = 1;
	int thread_count, iterations;
	char starsystem_name[SSGL_LOCATIONSIZE + 1];

	log_client_info(SNIS_INFO, connection, "snis_multiverse: servicing connection\n");
	/* get connection moved off the stack so that when the thread needs it,
	 * it's actually still around.
	 */

	i = setsockopt(connection, IPPROTO_TCP, TCP_NODELAY, (char *) &flag, sizeof(int));
	if (i < 0)
		snis_log(SNIS_ERROR, "snis_multiverse: setsockopt(TCP_NODELAY) failed: %s.\n", strerror(errno));
	uint8_t iptos_lowdelay = IPTOS_LOWDELAY;
	i = setsockopt(connection, IPPROTO_IP, IPTOS_LOWDELAY, &iptos_lowdelay, sizeof(iptos_lowdelay));
	if (i < 0)
		snis_log(SNIS_ERROR, "snis_multiverse: setsockopt(IPTOS_LOWDELAY) failed: %s.\n", strerror(errno));

	if (verify_client_protocol(connection)) {
		log_client_info(SNIS_ERROR, connection, "snis_multiverse: disconnected, protocol violation\n");
		close(connection);
		fprintf(stderr, "snis_multiverse, client verification failed.\n");
		return;
	}

	memset(starsystem_name, 0, sizeof(starsystem_name));
	rc = snis_readsocket(connection, starsystem_name, SSGL_LOCATIONSIZE);
	if (rc < 0) {
		log_client_info(SNIS_ERROR, connection,
			"snis_multiverse: disconnected, failed to read starsystem name\n");
		close(connection);
		fprintf(stderr, "snis_multiverse, client verification failed.\n");
		return;
	}

	pthread_mutex_lock(&service_mutex);

	/* Set i to a free slot in starsystem[], or to nstarsystems if none free */
	for (i = 0; i < nstarsystems; i++)
		if (starsystem[i].refcount == 0)
			break;
	if (i == nstarsystems) {
		if (nstarsystems < MAX_STARSYSTEMS) {
			nstarsystems++;
		} else {
			fprintf(stderr, "snis_multiverse: Too many starsystems.\n");
			pthread_mutex_unlock(&service_mutex);
			shutdown(connection, SHUT_RDWR);
			close(connection);
			return;
		}
	}

	starsystem[i].bridge_count = 1; /* Assume 1 for now. SNISMV_OPCODE_UPDATE_BRIDGE_COUNT will update later */
	starsystem[i].shutdown_countdown = -1;
	starsystem[i].socket = connection;
	snprintf(starsystem[i].starsystem_name, sizeof(starsystem[i].starsystem_name) - 1,
			"%s", starsystem_name);

	log_client_info(SNIS_INFO, connection, "snis_multiverse: snis_server connected\n");

	pthread_mutex_init(&starsystem[i].write_queue_mutex, NULL);
	packed_buffer_queue_init(&starsystem[i].write_queue);

	/* initialize refcount to 1 to keep starsystem[i] from getting reaped. */
	starsystem[i].refcount = 1;

	/* create threads... */
	rc = create_thread(&starsystem[i].read_thread,
		starsystem_read_thread, (void *) &starsystem[i], "snismv-rdr", 1);
	if (rc) {
		snis_log(SNIS_ERROR, "per client read thread, create_thread failed: %d %s %s\n",
			rc, strerror(rc), strerror(errno));
	}
	rc = create_thread(&starsystem[i].write_thread,
		starsystem_write_thread, (void *) &starsystem[i], "snismv-wrtr", 1);
	if (rc) {
		snis_log(SNIS_ERROR, "per client write thread, create_thread failed: %d %s %s\n",
			rc, strerror(rc), strerror(errno));
	}
	pthread_mutex_unlock(&service_mutex);

	/* Wait for at least one of the threads to prevent premature reaping */
	iterations = 0;
	do {
		pthread_mutex_lock(&service_mutex);
		thread_count = starsystem[i].refcount;
		pthread_mutex_unlock(&service_mutex);
		if (thread_count < 2)
			usleep(1000);
		iterations++;
		if (iterations > 1000 && (iterations % 1000) == 0)
			printf("Way too many iterations at %s:%d\n", __FILE__, __LINE__);
	} while (thread_count < 2);

	/* release this thread's reference */
	lock_put_starsystem(&starsystem[i]);

	snis_log(SNIS_INFO, "snis_multiverse: bottom of 'service connection'\n");
}

static pthread_t listener_thread;

/* This thread listens for incoming client connections, and
 * on establishing a connection, starts a thread for that
 * connection.
 */
static int bind_listener_port(uint16_t port)
{
	int fd, on = 1, v6only;

	if (bind_addr.family != SSGL_AF_NONE) {
		struct sockaddr_storage ss;
		socklen_t sslen = 0;

		if (ssgl_ipaddr_to_sockaddr(&bind_addr, port, bind_scope_id,
					&ss, &sslen) != 0)
			return -1;
		fd = socket(ss.ss_family, SOCK_STREAM, IPPROTO_TCP);
		if (fd < 0)
			return -1;
		(void) setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
		if (ss.ss_family == AF_INET6) {
			v6only = 1;
			(void) setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY,
					&v6only, sizeof(v6only));
		}
		if (bind(fd, (struct sockaddr *) &ss, sslen) == 0)
			return fd;
		close(fd);
		return -1;
	}

	/* Default: dual-stack wildcard (:: with IPV6_V6ONLY=0), fallback to IPv4. */
	fd = socket(AF_INET6, SOCK_STREAM, IPPROTO_TCP);
	if (fd >= 0) {
		struct sockaddr_in6 sin6;

		v6only = 0;
		(void) setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
		(void) setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &v6only, sizeof(v6only));
		memset(&sin6, 0, sizeof(sin6));
		sin6.sin6_family = AF_INET6;
		sin6.sin6_addr = in6addr_any;
		sin6.sin6_port = htons(port);
		if (bind(fd, (struct sockaddr *) &sin6, sizeof(sin6)) == 0)
			return fd;
		if (errno == EADDRINUSE) {
			close(fd);
			return -1;
		}
		close(fd);
	}

	fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (fd < 0)
		return -1;
	(void) setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
	{
		struct sockaddr_in sin;

		memset(&sin, 0, sizeof(sin));
		sin.sin_family = AF_INET;
		sin.sin_addr.s_addr = INADDR_ANY;
		sin.sin_port = htons(port);
		if (bind(fd, (struct sockaddr *) &sin, sizeof(sin)) == 0)
			return fd;
		close(fd);
	}
	return -1;
}

static void *listener_thread_fn(__attribute__((unused)) void *unused)
{
	int rendezvous = -1, connection, rc;
	struct sockaddr_storage remote_addr;
	socklen_t remote_addr_len;
	uint16_t port = 0;

	snis_log(SNIS_INFO, "snis_multiverse: snis_multiverse starting\n");
	if (default_snis_multiverse_port != -1)
		printf("snis_multiverse: Using port %d\n", default_snis_multiverse_port);

	/* Bind "rendezvous" socket to a random port to listen for connections.
	 * unless --port option is used, in which case, try to use that.
	 */
	while (1) {
		if (default_snis_multiverse_port == -1)
			port = snis_randn(65335 - 49153) + 49152;
		else
			port = default_snis_multiverse_port;
		snis_log(SNIS_INFO, "snis_multiverse: Trying port %d\n", port);
		rendezvous = bind_listener_port(port);
		if (rendezvous >= 0)
			break;
	}

	/* At this point, "rendezvous" is bound to a random port */
	snis_log(SNIS_INFO, "snis_multiverse listening for connections on port %d\n", port);
	listener_port = port;

	/* Listen for incoming connections... */
	rc = listen(rendezvous, SOMAXCONN);
	if (rc < 0) {
		fprintf(stderr, "snis_multiverse: listen() failed, exiting: %s\n", strerror(errno));
		snis_log(SNIS_ERROR, "snis_multiverse: listen() failed, exiting: %s\n", strerror(errno));
		exit(1);
	}

	/* Notify other threads that the listener thread is ready... */
	(void) pthread_mutex_lock(&listener_mutex);
	pthread_cond_signal(&listener_started);
	(void) pthread_mutex_unlock(&listener_mutex);

	while (1) {
		remote_addr_len = sizeof(remote_addr);
		snis_log(SNIS_INFO, "snis_multiverse: Accepting connection...\n");
		connection = accept(rendezvous, (struct sockaddr *) &remote_addr, &remote_addr_len);
		snis_log(SNIS_INFO, "snis_multiverse: accept returned %d\n", connection);
		if (connection < 0) {
			/* handle failed connection... */
			snis_log(SNIS_WARN, "snis_multiverse: accept() failed: %s\n", strerror(errno));
			ssgl_sleep(1);
			continue;
		}
		service_connection(connection);
	}
}

/* Starts listener thread to listen for incoming client connections.
 * Returns port on which listener thread is listening.
 */
static int start_listener_thread(void)
{
	int rc;

	/* Setup to wait for the listener thread to become ready... */
	pthread_cond_init(&listener_started, NULL);
	(void) pthread_mutex_lock(&listener_mutex);

	/* Create the listener thread... */
	rc = create_thread(&listener_thread, listener_thread_fn, NULL, "snismv-listen", 1);
	if (rc) {
		snis_log(SNIS_ERROR, "snis_multiverse: Failed to create listener thread, create_thread: %d %s %s\n",
				rc, strerror(rc), strerror(errno));
	}

	/* Wait for the listener thread to become ready... */
	pthread_cond_wait(&listener_started, &listener_mutex);
	(void) pthread_mutex_unlock(&listener_mutex);
	snis_log(SNIS_INFO, "snis_multiverse: Listener started.\n");
	return listener_port;
}

static int restore_data_from_file(const char *path)
{
	int i;
	char *hexpwdhash;
	unsigned char pwdhash[PWDHASHLEN];
	char *tmppath = NULL;

	if (nbridges >= MAX_BRIDGES)
		goto error;

	/* We expect path to be of the form 'something/something/something/hexpwdhash.data' */
	i = strlen(path) - 1;
	if (path[i] == '/') /* ends with slash... nope. */
		goto error;

	tmppath = strdup(path);
	for (; i >= 0; i--) {
		if (tmppath[i] == '.')
			tmppath[i] = '\0';  /* Cut off the ".data" at the end. */
		if (tmppath[i] == '/') {
			hexpwdhash = &tmppath[i + 1];
			break;
		}
	}
	if (i < 0) {
		fprintf(stderr, "bridge data filename '%s' doesn't look right.\n", path);
		goto error;
	}
	if (strlen(hexpwdhash) != PWDHASHLEN * 2) {
		fprintf(stderr, "hexpwdhash '%s' is not %d chars long.\n", hexpwdhash, PWDHASHLEN * 2);
		goto error;
	}
	for (i = 0; i < PWDHASHLEN * 2; i++) {
		if (strchr("0123456789abcdef", hexpwdhash[i]) == NULL) {
			fprintf(stderr, "bridge data filename '%s' is not composed of hex chars\n", path);
			goto error;
		}
	}
	/* Filename seems good, convert to pwdhash */
	memset(pwdhash, 0, sizeof(pwdhash));
	snis_scan_hash(hexpwdhash, PWDHASHLEN * 2, pwdhash, PWDHASHLEN);
	if (restore_bridge_info(path, &ship[nbridges], pwdhash)) {
		fprintf(stderr, "Failed to read bridge info from %s\n", path);
		goto error;
	}
	nbridges++;
	free(tmppath);
	return 0;
error:
	if (tmppath)
		free(tmppath);
	return -1;
}

static int restore_data_from_path(const char *path);

static int restore_data_from_directory(const char *path)
{
	struct dirent **namelist;
	char newpath[PATH_MAX];
	int i, n, rc;

	rc = 0;
	n = scandir(path, &namelist, NULL, alphasort);
	if (n < 0) {
		fprintf(stderr, "scandir(%s): %s\n", path, strerror(errno));
		return n;
	}
	for (i = 0; i < n; i++) {
		snprintf(newpath, sizeof(newpath), "%s/%s", path, namelist[i]->d_name);
		rc += restore_data_from_path(newpath);
		free(namelist[i]);
	}
	free(namelist);
	return rc;
}

static int avoid_dots(const char *path)
{
	int len;

	/* exclude ".", "..", and things ending in "/.", "/.." */
	if (strcmp(path, ".") == 0)
		return 1;
	if (strcmp(path, "..") == 0)
		return 1;
	len = strlen(path);
	if (len >= 2 && strcmp(&path[len - 2], "/.") == 0)
		return 1;
	if (len >= 3 && strcmp(&path[len - 3], "/..") == 0)
		return 1;
	return 0;
}

static int restore_data_from_path(const char *path)
{
	struct stat statbuf;
	int rc;

	if (avoid_dots(path))
		return 0;

	rc = stat(path, &statbuf);
	if (rc < 0) {
		fprintf(stderr, "stat(%s): %s\n", path, strerror(errno));
		return rc;
	}
	if (S_ISDIR(statbuf.st_mode))
		return restore_data_from_directory(path);
	return restore_data_from_file(path); /* regular file, or, not a directory anyhow. */
}

static int restore_data(void)
{
	int rc;

	assert(nbridges == 0);
	pthread_mutex_lock(&data_mutex);
	rc = restore_data_from_path(database_root);
	pthread_mutex_unlock(&data_mutex);
	return rc;
}

static void checkpoint_data(void)
{
	int i;

	pthread_mutex_lock(&data_mutex);
	for (i = 0; i < nbridges; i++) {
		/* Only save the bridge data if there is actually new data to save */
		if (ship[i].last_update_time.tv_sec > ship[i].last_save_time.tv_sec) {
			save_bridge_info(&ship[i]);
			ship[i].last_save_time = ship[i].last_update_time;
		}
	}
	pthread_mutex_unlock(&data_mutex);
}

static void create_database_root_or_die(char *db_root)
{
	if (mkdir(db_root, database_mode) != 0) {
		if (errno != EEXIST) {
			fprintf(stderr, "snis_multiverse: Can't mkdir %s: %s\n",
				db_root, strerror(errno));
			exit(1);
		}
	}
}

static void open_log_file(void)
{
	char *loglevelstring;
	int ll, rc;

	rc = snis_open_logfile("SNIS_SERVER_LOGFILE");
	loglevelstring = getenv("SNIS_LOG_LEVEL");
	if (rc == 0 && loglevelstring && sscanf(loglevelstring, "%d", &ll) == 1) {
		snis_log_level = ll;
		snis_set_log_level(snis_log_level);
	}
}

static void acknowledgments(void)
{
	print_snis_credits_text();
	print_snis_licenses();
}

#define OPT_ACKNOWLEDGMENTS 1000
#define OPT_ALLOW_REMOTE_NETWORKS 1001
#define OPT_SNIS_SERVER_PORT_RANGE 1002
static struct option long_options[] = {
	{ "acknowledgments", no_argument, NULL, OPT_ACKNOWLEDGMENTS },
	{ "acknowledgements", no_argument, NULL, OPT_ACKNOWLEDGMENTS },
	{ "autowrangle", no_argument, NULL, 'a' },
	{ "bind", required_argument, NULL, 'b' },
	{ "exempt", required_argument, NULL, 'e'},
	{ "lobby", required_argument, NULL, 'l'},
	{ "servernick", required_argument, NULL, 'n'},
	{ "location", required_argument, NULL, 'L'},
	{ "version", no_argument, NULL, 'v' },
	{ "allow-remote-networks", no_argument, NULL, OPT_ALLOW_REMOTE_NETWORKS },
	{ "port", required_argument, NULL, 'p' },
	{ "snis-server-portrange", required_argument, NULL, OPT_SNIS_SERVER_PORT_RANGE },
	{ "resume-limit", required_argument, NULL, 'r' },
	{ 0, 0, 0, 0 },
};

static void parse_options(int argc, char *argv[], char **lobby_name, char **nick_name, char **location_name)
{
	int c, rc, v, v2;

	*lobby_name = NULL;
	*location_name = NULL;
	*nick_name = NULL;

	if ((argc < 4) &&
		(argc != 2 || (strcmp(argv[1], "--acknowledgments") != 0 &&
				strcmp(argv[1], "--acknowledgements") != 0 &&
				strcmp(argv[1], "--version") != 0 &&
				strcmp(argv[1], "-v") != 0)))
		usage();
	while (1) {
		int option_index;
		c = getopt_long(argc, argv, "ab:e:L:l:n:p:v", long_options, &option_index);
		if (c == -1)
			break;
		switch (c) {
		case OPT_ACKNOWLEDGMENTS:
			acknowledgments();
			exit(0);
			break; /* not reached */
		case 'b':
			if (ssgl_resolve_bind_addr(optarg, &bind_addr, &bind_scope_id) != 0) {
				fprintf(stderr,
					"snis_multiverse: invalid bind address or interface '%s'\n",
					optarg);
				exit(1);
			}
			(void) ssgl_ipaddr_to_str(&bind_addr, bind_arg_str,
						sizeof(bind_arg_str));
			if (bind_scope_id != 0 && ssgl_ipaddr_is_link_local(&bind_addr)) {
				char ifname[IF_NAMESIZE];

				if (if_indextoname(bind_scope_id, ifname)) {
					size_t len = strlen(bind_arg_str);

					snprintf(bind_arg_str + len,
						sizeof(bind_arg_str) - len,
						"%%%s", ifname);
				}
			}
			break;
		case 'e':
			exempt_snis_server(optarg);
			break;
		case 'a':
			autowrangle = 1;
			break;
		case 'h':
			usage(); /* no return */
			break;
		case 'l':
			*lobby_name = optarg;
			break;
		case 'L':
			*location_name = optarg;
			break;
		case 'n':
			*nick_name = optarg;
			break;
		case 'r':
			rc = sscanf(optarg, "%d", &v);
			if (rc == 1) {
				if (v < 0 || v > INT_MAX / 60)
					v = INT_MAX;
				else
					v = v * 60;
				session_resume_limit = v;
				fprintf(stderr, "snis_multiverse: Session resume limit set to %d seconds\n",
							session_resume_limit);
			} else {
				usage();
			}
			break;
		case 'v':
			printf("snis_multiverse ");
			printf("%s\n", BUILD_INFO_STRING1);
			printf("%s\n", BUILD_INFO_STRING2);
			exit(0);
		case OPT_ALLOW_REMOTE_NETWORKS:
			allow_remote_networks = 1;
			break;
		case 'p':
			rc = sscanf(optarg, "%d", &v);
			if (rc != 1) {
				fprintf(stderr, "snis_multiverse: bad port option '%s'\n", optarg);
				usage(); /* no return */
				break;
			}
			if (v < 1024 || v > 65535) {
				fprintf(stderr, "snis_multiverse: port number out of range (1024 - 65535): %d\n", v);
				usage();
			}
			default_snis_multiverse_port = v;
			break;
		case OPT_SNIS_SERVER_PORT_RANGE:
			rc = sscanf(optarg, "%d%*[:,-]%d", &v, &v2);
			if (rc != 2) {
				fprintf(stderr, "snis_multiverse: bad port range: '%s'\n", optarg);
				usage(); /* no return */
				break;
			}
			if (v > v2) {
				fprintf(stderr,
					"snis_multiverse: bad port range, %d - %d, min must be less than max\n",
					v, v2);
				usage(); /* no return */
				break;
			}
			if (v < 1024 || v > 65535 || v2 < 1024 || v2 > 65535) {
				fprintf(stderr,
					"snis_multiverse: bad port range, min and max must be in range 1024 - 65535\n");
				usage(); /* no return */
				break;
			}
			snis_server_port_min = v;
			snis_server_port_max = v2;
			break;
		default:
			usage(); /* no return */
			break;
		}
	}

	char *remote_nets = getenv("SNIS_ALLOW_REMOTE_NETWORKS");
	if (remote_nets && strncmp(remote_nets, "1", 2) == 0)
		allow_remote_networks = 1;

	if (allow_remote_networks)
		fprintf(stderr, "snis_multiverse: WARNING: Allowing remote network clients!\n");

	if (!*lobby_name || !*nick_name || !*location_name)
		usage(); /* no return */
}

static int snis_server_lockfile_exists(char *starsystem_name)
{
	char name[PATH_MAX], snis_server_lockfile[PATH_MAX];
	struct stat statbuf;
	int rc;

	strcpy(name, starsystem_name);
	uppercase(name);
	snprintf(snis_server_lockfile, sizeof(snis_server_lockfile) - 1, "/tmp/snis_server_lock.%s", name);
	rc = stat(snis_server_lockfile, &statbuf);
	if (rc < 0 && errno == ENOENT)
		return 0;
	return 1;
}

static void start_snis_server(char *starsystem_name)
{
	char cmd[PATH_MAX];
	char *bindir;
	char snis_server_location[PATH_MAX];
	char upper_snis_server_location[PATH_MAX];
	char snis_server_port_range[100];
	char snis_server_bind_opt[160] = "";
	int rc;
	char *snis_log_dir = getenv("SNIS_LOG_DIR");
	if (!snis_log_dir)
		snis_log_dir = snis_db_dir;

	snprintf(snis_server_location, sizeof(snis_server_location) - 1, "%s", starsystem_name);
	strcpy(upper_snis_server_location, snis_server_location);
	uppercase(upper_snis_server_location);
	bindir = get_snis_bin_dir();
	snprintf(snis_server_port_range, sizeof(snis_server_port_range), "-r %d:%d",
			snis_server_port_min, snis_server_port_max);
	if (bind_addr.family != SSGL_AF_NONE)
		snprintf(snis_server_bind_opt, sizeof(snis_server_bind_opt), "--bind %s",
			bind_arg_str);
	snprintf(cmd, sizeof(cmd) - 1,
			"%s/snis_server -l %s -L %s -m %s -s %s %s %s %s > %s/snis_server.%s.log 2>&1 &", bindir,
			lobby, upper_snis_server_location, location, snis_server_location,
			allow_remote_networks ? "--allow-remote-networks" : "",
			snis_server_port_min > -1 ? snis_server_port_range : "",
			snis_server_bind_opt,
			snis_log_dir, starsystem_name);

	fprintf(stderr, "snis_multiverse: STARTING SNIS SERVER for %s\n", starsystem_name);
	fprintf(stderr, "snis_multiverse: Executing cmd: %s\n", cmd);
	/* TODO: We should really fork() and exec() this ourself without getting bash involved. */
	errno = 0;
	rc = system(cmd);
	if (rc) {
		fprintf(stderr, "snis_multiverse: Failed to start snis_server:\n");
		fprintf(stderr, "cmd was: %s\n", cmd);
		if (rc == -1)
			fprintf(stderr, "errno was %d: %s\n", errno, strerror(errno));
		else if (rc == 127)
			fprintf(stderr, "system() returned 127 (shell could not be exec'ed)\n");
		else
			fprintf(stderr, "system() returned child status %d\n", rc);
		return;
	}
}

static void maybe_startup_snis_server(int n)
{
	int i;

	pthread_mutex_lock(&service_mutex);
	/* Check if snis_server for starmap[i].name is already running or about to be running ... */
	for (i = 0; i < nstarsystems; i++) {
		if (strcmp(starsystem[i].starsystem_name, starmap[n].name) == 0) {
			if (starsystem[i].socket >= 0) {
				pthread_mutex_unlock(&service_mutex);
				return;
			}
			if (snis_server_lockfile_exists(starsystem[i].starsystem_name)) {
				pthread_mutex_unlock(&service_mutex);
				return;
			}
			break;
		}
	}
	pthread_mutex_unlock(&service_mutex);
	start_snis_server(starmap[n].name);
}

static void maybe_shutdown_snis_server(int n)
{
	int i, rc;
	uint8_t shutdown_opcode = SNISMV_OPCODE_SHUTDOWN_SNIS_SERVER;

	if (debuglevel > 0)
		fprintf(stderr, "Maybe shutting down %s ...\n", starmap[n].name);

	if (snis_server_is_exempt(starmap[n].name)) {
		if (debuglevel > 0)
			fprintf(stderr, "Not shutting down %s (exempt)\n", starmap[n].name);
		return;
	}

	pthread_mutex_lock(&service_mutex);
	/* Check if snis_server for starmap[i].name is already not running ... */
	for (i = 0; i < nstarsystems; i++) {
		if (strcmp(starsystem[i].starsystem_name, starmap[n].name) == 0) {
			if (starsystem[i].socket < 0) {
				if (debuglevel > 0)
					fprintf(stderr, "%s already not running (socket < 0)\n",
						starsystem[i].starsystem_name);
				pthread_mutex_unlock(&service_mutex);
				return; /* It's already not running. */
			}
			if (!snis_server_lockfile_exists(starsystem[i].starsystem_name)) {
				if (debuglevel > 0)
					fprintf(stderr, "%s already not running (no lock file)\n",
						starsystem[i].starsystem_name);
				pthread_mutex_unlock(&service_mutex);
				return; /* It's already not running */
			}
			break;
		}
	}
	if (i >= nstarsystems) {
		if (debuglevel > 0)
			fprintf(stderr, "%s not found in starsystem[], not shutting down\n", starmap[n].name);
		pthread_mutex_unlock(&service_mutex);
		return;
	}
	if (starsystem[i].shutdown_countdown == -1) {
		starsystem[i].shutdown_countdown = 10;
		if (debuglevel > 0)
			fprintf(stderr, "STARTED SHUTDOWN COUNTER FOR snis_server %s, countdown = %d\n",
				starmap[n].name, starsystem[i].shutdown_countdown);
	}
	if (starsystem[i].shutdown_countdown > 0) {
		starsystem[i].shutdown_countdown--;
		if (debuglevel > 0)
			fprintf(stderr, "%s shutdown countdown = %d\n",
				starsystem[i].starsystem_name, starsystem[i].shutdown_countdown);
	}
	if (starsystem[i].shutdown_countdown > 0) {
		pthread_mutex_unlock(&service_mutex);
		return;
	}

	printf("snis_multiverse: SHUTTING DOWN SNIS SERVER for %s\n", starmap[n].name);
	rc = snis_writesocket(starsystem[i].socket, &shutdown_opcode, sizeof(shutdown_opcode));
	pthread_mutex_unlock(&service_mutex);
	if (rc)
		fprintf(stderr, "snis_multiverse: Failed to write shutdown opcode to snis_server.\n");
}

static void wrangle_snis_server_processes(void)
{
	int i, j, k;
	char active_starsystems[MAXSTARMAPENTRIES];
	char adj_starsystem[MAXSTARMAPENTRIES];
	char bridge_location[MAXSTARMAPENTRIES][SSGL_LOCATIONSIZE];
	int nbridge_locations = 0;
	int found;

	if (!autowrangle)
		return;

	/* Make a list of the names of star systems with active bridges in them */
	pthread_mutex_lock(&data_mutex);
	for (i = 0; i < nbridges; i++) {
		if (strcmp(ship[i].starsystem_name, "UNKNOWN") == 0)
			continue;
		time_t diff;
		struct timeval now;
		(void) gettimeofday(&now, NULL);
		diff = now.tv_sec - ship[i].last_save_time.tv_sec;

		/* Don't start server just because a bridge was there several days ago. */
		if (diff > session_resume_limit)
			continue;

		found = 0;
		for (j = 0; j < nbridge_locations; j++) {
			if (strcmp(bridge_location[j], ship[i].starsystem_name) == 0) {
				found = 1;
				break;
			}
		}
		if (!found) {
			memcpy(bridge_location[nbridge_locations], ship[i].starsystem_name, SSGL_LOCATIONSIZE);
			nbridge_locations++;
		}
	}
	if (debuglevel > 0) {
		fprintf(stderr, "STARSYSTEMS CONTAINING ACTIVE BRIDGES:\n");
		for (i = 0; i < nbridge_locations; i++)
			fprintf(stderr, "   %s\n", bridge_location[i]);
	}
	pthread_mutex_unlock(&data_mutex);

	/* Make a map of active starsystems */
	memset(active_starsystems, 0, sizeof(active_starsystems));
	pthread_mutex_lock(&service_mutex);
	for (i = 0; i < nbridge_locations; i++) {
		for (j = 0; j < nstarmap_entries; j++) {
			if (strcmp(starmap[j].name, bridge_location[i]) == 0) {
				active_starsystems[j] = 1;
				break;
			}
			/* But if a starsystem has refcount 0, or bridge_count 0, then it's inactive */
			for (k = 0; k < nstarsystems; k++) {
				if (strcasecmp(starsystem[k].starsystem_name, starmap[j].name) == 0) {
					if (starsystem[k].refcount == 0)
						active_starsystems[j] = 0;
					if (starsystem[k].bridge_count == 0)
						active_starsystems[j] = 0;
				}
			}
		}
	}
	pthread_mutex_unlock(&service_mutex);


	/* Make a map of starsystems which are active, or adjacent to active starsystems */
	memset(adj_starsystem, 0, sizeof(adj_starsystem));
	for (i = 0; i < nstarmap_entries; i++) {
		if (active_starsystems[i]) {
			adj_starsystem[i] = 1;
			for (j = 0; j < nstarmap_entries; j++) {
				if (j == i)
					continue;
				if (starmap_stars_are_adjacent(starmap_adjacency, i, j))
					adj_starsystem[j] = 1;
			}
		}
	}

	if (debuglevel > 0)
		fprintf(stderr, "snis_multiverse: ---------------------------\n");
	for (i = 0; i < nstarmap_entries; i++) {
		if (adj_starsystem[i]) {
			if (debuglevel > 0)
				fprintf(stderr, "snis_multiverse: ACTIVE STAR SYSTEM %d '%s'\n", i, starmap[i].name);
			maybe_startup_snis_server(i);
		} else {
			if (debuglevel > 0)
				fprintf(stderr, "snis_multiverse:        STAR SYSTEM %d '%s' %s\n", i, starmap[i].name,
					snis_server_is_exempt(starmap[i].name) ? "(Exempt)" : "");
			maybe_shutdown_snis_server(i);
		}
	}
}

static void read_replacement_assets(struct replacement_asset *r, char *asset_directory)
{
	int rc;
	char p[PATH_MAX];

	snprintf(p, sizeof(p), "%s/replacement_assets.txt", asset_directory);
	errno = 0;
	rc = replacement_asset_read(p, asset_directory, r);
	if (rc < 0 && errno != EEXIST)
		fprintf(stderr, "%s: Warning:  %s\n", p, strerror(errno));
}


/* Creates a unix domain datagram socket nameed /tmp/snis-console.sysname,
 * where sysname is the solar system name.
 */
static int open_snis_console_unix_dgram_socket(char *sysname)
{
	snprintf(snis_console_socket_name, sizeof(snis_console_socket_name),
			"/tmp/snis-mltivrs.%s", sysname);
	snprintf(snis_console_reader_socket_name, sizeof(snis_console_reader_socket_name),
			"/tmp/snis-console-rdr.%s", sysname);
	return snis_create_unix_dgram_socket(snis_console_socket_name);
}

static void send_string_via_unix_dgram_socket(int fd, const char *buf, int color)
{
	uint8_t packet[DEMON_CONSOLE_MSG_MAX + 5];
	size_t len = strlen(buf);
	uint32_t netcolor = htonl(color);

	if (len > DEMON_CONSOLE_MSG_MAX)
		len = DEMON_CONSOLE_MSG_MAX;

	packet[0] = (uint8_t) len;	/* First byte is the length of the string, */
	memcpy(&packet[2], &netcolor, sizeof(netcolor));
	memcpy(&packet[5], buf, len);	/* followed by the string contents */


	/* Prepare the destination sockaddr_un structure */
	struct sockaddr_un destination;
	memset(&destination, 0, sizeof(destination));
	destination.sun_family = AF_UNIX;
	strlcpy(destination.sun_path, snis_console_reader_socket_name, sizeof(destination.sun_path));

	fprintf(stderr, "Sending '%s' to snis-console\n", buf);
	sendto(fd, packet, len + 5, 0, (struct sockaddr *) &destination, sizeof(destination));
}

static void send_to_snis_console(const char *string)
{
#define WHITE 1
	send_string_via_unix_dgram_socket(snis_console_unix_dgram_socket, string, WHITE);
}

static void console_help(const char *cmd);
static void console_list_bridges(const char *cmd);
static void console_list_servers(const char *cmd);
static void console_debug(const char *cmd);
static void console_resume_limit(const char *cmd);

static struct console_command {
	char *cmd;
	void (*fn)(const char *command);
	char *help;
} console_cmd[] = {
	{ "HELP", console_help,			"    HELP: PRINT THIS HELP MESSAGE" },
	{ "BRIDGES", console_list_bridges,	" BRIDGES: LIST BRIDGES" },
	{ "SERVERS", console_list_servers,	" SERVERS: LIST SERVERS" },
	{ "DEBUG", console_debug,	"   DEBUG: TOGGLE DEBUG FLAG" },
	{ "RESUME-LIMIT", console_resume_limit,	" RESUME-LIMIT: SET TIME IN MINUTES FOR SESSION RESUMING" },
};

static void console_help(__attribute__((unused)) const char *cmd)
{
	send_to_snis_console("MULTIVERSE CONSOLE COMMANDS");
	send_to_snis_console("---------------------------");
	for (int i = 0; i < (int) ARRAYSIZE(console_cmd); i++)
		send_to_snis_console(console_cmd[i].help);
	return;
}

static inline char *plural(int64_t num)
{
	if (num == 1)
		return "";
	return "s";
}

static char *get_relative_time(const struct timeval *then, const struct timeval *now, char *buf, size_t buf_size)
{
	int64_t second = (int64_t) now->tv_sec - then->tv_sec;

	/* Handle special case of the epoch */
	if (then->tv_sec == 0) {
		snprintf(buf, buf_size, "never");
		return buf;
	}

	/* Handle edge case where 'then' is in the future */
	if (second < 0) {
		snprintf(buf, buf_size, "just now");
		return buf;
	}

/* THEN() macro: x is int64_t, #x stringify's x, plural() adds an 's' if x != 1.
 * so if x is minute, and minute == 3, then it formats "3 minutes ago",
 * and if x is year, and year == 20, then it formats "20 years ago", etc.
 */
#define THEN(x) "%" PRId64 " " #x "%s ago", (x), plural((x))
	if (second < 60) {
		snprintf(buf, buf_size, THEN(second));
	} else if (second < 3600) {
		int64_t minute = second / 60;
		snprintf(buf, buf_size, THEN(minute));
	} else if (second < 86400) {
		int64_t hour = second / 3600;
		snprintf(buf, buf_size, THEN(hour));
	} else if (second < 604800) {
		int64_t day = second / 86400;
		snprintf(buf, buf_size, THEN(day));
	} else if (second < 2592000) { /* ~30 days */
		int64_t week = second / 604800;
		snprintf(buf, buf_size, THEN(week));
	} else if (second < 31557600) { /* 365.25 days */
		int64_t month = second / 2592000;
		snprintf(buf, buf_size, THEN(month));
	} else {
		int64_t year = second / 31557600;
		snprintf(buf, buf_size, THEN(year));
	}
#undef THEN
	return buf;
}

static void format_timeval(struct timeval *tv, char *output, size_t buflen)
{
	struct tm *timeinfo;

	timeinfo = localtime(&tv->tv_sec);
	strftime(output, buflen, "%Y-%m-%d %H:%M:%S", timeinfo);
}

static void send_passenger_data_to_snis_console(int bridge_num)
{
	struct bridge_info *b = &ship[bridge_num];
	struct bridge_passengers *p = &b->passengers;
	char buffer[100];

	send_to_snis_console("     PASSENGERS:");
	for (int i = 0; i < (int) p->passengers_aboard; i++) {
		struct flattened_passenger *fp = &p->fp[i];
		snprintf(buffer, sizeof(buffer), "        %d: '%s' '%s' '%s' '%s' '%s'",
			i, fp->name, fp->solarsystem, fp->dest, fp->fare, fp->transporter_tag);
		send_to_snis_console(buffer);
	}
}

static void console_list_bridges(__attribute__((unused)) const char *cmd)
{
	char buffer[100];
	char buffer2[200];
	char buffer3[300];
	char timestamp[50];
	struct timeval now;

	(void) gettimeofday(&now, NULL);

	send_to_snis_console("---------------------------");
	send_to_snis_console("BRIDGES:");
	send_to_snis_console("   #: SHIP-NAME STAR-SYSTEM");
	send_to_snis_console("---------------------------");
	pthread_mutex_lock(&data_mutex);
	for (int i = 0; i < nbridges; i++) {
		if (!ship[i].initialized)
			snprintf(buffer, sizeof(buffer), " %3d: UNINITIALIZED", i);
		else
			snprintf(buffer, sizeof(buffer), " %3d: %s in %s", i,
				ship[i].entity.sdata.name, ship[i].starsystem_name);
		send_to_snis_console(buffer);
		format_timeval(&ship[i].last_update_time, timestamp, sizeof(timestamp));
		snprintf(buffer, sizeof(buffer), "     last update time: %s", timestamp);
		snprintf(buffer3, sizeof(buffer3), "%s (%s)",
			buffer, get_relative_time(&ship[i].last_update_time, &now, buffer2, sizeof(buffer2)));
		send_to_snis_console(buffer3);
		format_timeval(&ship[i].last_save_time, timestamp, sizeof(timestamp));
		snprintf(buffer, sizeof(buffer), "       last save time: %s", timestamp);
		snprintf(buffer3, sizeof(buffer3), "%s (%s)",
			buffer, get_relative_time(&ship[i].last_save_time, &now, buffer2, sizeof(buffer2)));
		send_to_snis_console(buffer3);
		send_passenger_data_to_snis_console(i);
	}
	pthread_mutex_unlock(&data_mutex);
	send_to_snis_console("---------------------------");
}

static void console_list_servers(__attribute__((unused)) const char *cmd)
{
	char buffer[100];

	send_to_snis_console("---------------------------------");
	send_to_snis_console("SERVERS:");
	send_to_snis_console(" #: server (bridge count)");
	send_to_snis_console("---------------------------------");
	pthread_mutex_lock(&service_mutex);
	/* Set i to a free slot in starsystem[], or to nstarsystems if none free */
	for (int i = 0; i < nstarsystems; i++) {
		if (starsystem[i].refcount == 0)
			continue;
		snprintf(buffer, sizeof(buffer), "%3d: %s (%d)",
			i, starsystem[i].starsystem_name, starsystem[i].bridge_count);
		send_to_snis_console(buffer);
	}
	pthread_mutex_unlock(&service_mutex);
	send_to_snis_console("---------------------------------");
}

static void console_debug(__attribute__((unused)) const char *command)
{
	const char *dbgstat[] = { "DEBUG OFF", "DEBUG ON" };
	debuglevel = !debuglevel;
	send_to_snis_console(dbgstat[!!debuglevel]);
}

static void console_resume_limit(const char *cmd)
{
	/* TODO: we should use snis_tweak.[ch] for tweakable variables */
	int rc, v;
	char buffer[100];

	rc = sscanf(cmd, "RESUME-LIMIT %d", &v);
	if (rc != 1) {
		send_to_snis_console("BAD SESSION-RESUME COMMAND, EXPECTED NUMBER OF MINUTES");
		return;
	}
	if (v < 0 || v > INT_MAX / 60)
		v = INT_MAX;
	else
		v = v * 60;
	session_resume_limit = v;
	snprintf(buffer, sizeof(buffer), "SESSION RESUME LIMIT SET TO %d seconds\n",
				session_resume_limit);
	send_to_snis_console(buffer);
}

static void process_console_command_string(const char *buffer)
{
	char word[16];

	memset(word, 0, sizeof(word));
	for (int i = 0; i < 15 && buffer[i] != '\0' && buffer[i] != ' '; i++)
		word[i] = buffer[i];

	for (int i = 0; i < (int) ARRAYSIZE(console_cmd); i++) {
		if (strncmp(word, console_cmd[i].cmd, 15) == 0) {
			console_cmd[i].fn(buffer);
			return;
		}
	}
	send_to_snis_console("UNKNOWN COMMAND (TYPE HELP FOR A LIST OF COMMANDS)");
}

/* This recvs demon commands from a unix datagram socket, cmds sent by snis-console program. */
static void *snis_console_reader(void *x)
{
	(void)x;
	char buffer[256];
	ssize_t bytes_received;

	while (1) {
		/* Reserve 1 byte for null termination */
		bytes_received = recv(snis_console_unix_dgram_socket, buffer, sizeof(buffer) - 1, 0);

		if (bytes_received < 0) {
			fprintf(stderr, "recv failed on snis_console_unix_dgram_socket");
			break;
		}
		buffer[bytes_received] = '\0'; /* null-terminat string */
		fprintf(stderr, "Recv'd '%s' from snis-console\n", buffer);
		uppercase(buffer);
		process_console_command_string(buffer);
	}
	return NULL;
}

static void start_snis_console_reader_thread(void)
{
	snis_console_unix_dgram_socket = open_snis_console_unix_dgram_socket("multiverse");
	if (snis_console_unix_dgram_socket >= 0)
		(void) create_thread(&snis_console_reader_thread, snis_console_reader, NULL, "sniscnslrdr", 1);
	atexit(cleanup_console_socket);
}

/* Close the demon console unix datagram socket and unlink the socket name from the filesystem */
static void close_snis_console_socket(int fd)
{
	if (fd >= 0)
		close(fd);
	if (strncmp(snis_console_socket_name, "", sizeof(snis_console_socket_name)) != 0)
		unlink(snis_console_socket_name);
}

static void cleanup_console_socket(void)
{
	close_snis_console_socket(snis_console_unix_dgram_socket);
}

/* Also sets snis_db_dir... */
static void maybe_override_database_root(void)
{
	char *sdd = getenv("SNIS_DB_DIR");

	if (!sdd) {
		char *xdg_data_home = getenv("XDG_DATA_HOME");
		if (!xdg_data_home || xdg_data_home[0] != '/') {
			char *home = getenv("HOME");
			if (!home) {
				fprintf(stderr, "HOME is not set!\n");
				/* legacy, shouldn't get here as $HOME ought to be set */
				snprintf(snis_db_dir, sizeof(snis_db_dir), ".");
			} else {
				snprintf(snis_db_dir, PATH_MAX, "%s/.local/share/space-nerds-in-space", home);
			}
		} else {
			snprintf(snis_db_dir, PATH_MAX, "%s/space-nerds-in-space", xdg_data_home);
		}
	} else {
		snprintf(snis_db_dir, sizeof(snis_db_dir), "%s", sdd);
	}

	fprintf(stderr, "snis_db_dir = %s\n", snis_db_dir);

	database_root = malloc(PATH_MAX);
	snprintf(database_root, PATH_MAX, "%s/%s", snis_db_dir, DEFAULT_DATABASE_ROOT);
}

static void unignore_sigchld(void)
{
	/* When started from the shell or from snis_launcher, this is not necessary,
	 * (but doesn't hurt), but when started from snis_client, this is necessary,
	 * as snis_client does ignore SIGCHLD. SIGCHLD should not be ignored by
	 * snis_multiverse.
	 */
	struct sigaction sig_action;

	/* Query SIGKILL to get default action, (not caught, not ignored) */
	sigaction(SIGKILL, NULL, &sig_action);
	/* Handle SIGCHLD same as SIGKILL (that is, do not handle it) */
	sigaction(SIGCHLD, &sig_action, NULL);
}

int main(int argc, char *argv[])
{
	struct ssgl_game_server gameserver;
	int i, rc, naddrs;
	pthread_t lobby_thread;
	struct ssgl_ipaddr addrs[SSGL_MAX_IPADDRS];

	print_args(argc, argv);
	unignore_sigchld();
	ignore_signal(SIGINT);
	ignore_signal(SIGHUP);
	maybe_override_database_root();
	asset_dir = override_asset_dir();
	refuse_to_run_as_root("snis_multiverse");
	catch_sigterm();
	catch_sigusr1();
	create_lock_or_die();
	parse_options(argc, argv, &lobby, &nick, &location);
	read_replacement_assets(&replacement_assets, asset_dir);
	construct_starmap();

	open_log_file();
	printf("SNIS multiverse server\n");
	create_database_root_or_die(database_root);
	if (restore_data()) {
		fprintf(stderr, "Failed to restore data from checkpoint database\n");
		return -1;
	}
	snis_protocol_debugging(1);
	ignore_sigpipe();
	start_snis_console_reader_thread();
	rc = start_listener_thread();
	if (rc < 0) {
		fprintf(stderr, "snis_multiverse: start_listener_thread() failed.\n");
		return -1;
	}
	/* Set up the game server structure that we will send to the lobby server.
	 * Leave ipaddr/nipaddrs zero so ssgl_register_gameserver() dynamically
	 * refreshes all local IPv4 addresses on every heartbeat.
	 */
	memset(&gameserver, 0, sizeof(gameserver));
	if (bind_addr.family != SSGL_AF_NONE) {
		char hp[INET6_ADDRSTRLEN + 16];

		gameserver.ipaddr = bind_addr;
		gameserver.ipaddrs[0] = bind_addr;
		gameserver.nipaddrs = 1;
		if (ssgl_ipaddr_to_hostport(&bind_addr, (uint16_t) listener_port,
					hp, sizeof(hp)) != 0)
			strlcpy(hp, "(invalid)", sizeof(hp));
		fprintf(stderr, "snis_multiverse: Starting to run on %s (pinned)\n", hp);
	} else {
		naddrs = ssgl_get_local_addrs(addrs, SSGL_MAX_IPADDRS);
		fprintf(stderr, "snis_multiverse: Starting to run on port %d (local IPs:", listener_port);
		for (i = 0; i < naddrs; i++) {
			char ip_str[INET6_ADDRSTRLEN];

			ssgl_ipaddr_to_str(&addrs[i], ip_str, sizeof(ip_str));
			fprintf(stderr, "%s%s", i == 0 ? " " : ", ", ip_str);
		}
		fprintf(stderr, ")\n");
	}
	gameserver.port = htons(listener_port);

	snprintf(gameserver.server_nickname, sizeof(gameserver.server_nickname) - 1, "%s", nick);
	snprintf(gameserver.location, sizeof(gameserver.location) - 1, "%s", location);
	strcpy(gameserver.protocol_version, SNIS_PROTOCOL_VERSION);
	strcpy(gameserver.game_type, "SNIS-MVERSE");
	strcpy(gameserver.game_instance, "-");

	/* create a thread to contact and update the lobby server... */
	(void) ssgl_register_gameserver(lobby, &gameserver, &lobby_thread, &nconnections);

	i = 0;
	do {
		ssgl_sleep(6);
		wrangle_snis_server_processes(); /* Wrangle snis_server processes at 0.16Hz once every 6 seconds. */
		if ((i % 5) == 0)
			checkpoint_data(); /* Checkpoint data every 30 secs */
		i = (i + 1) % 5;
	} while (1);
	close_snis_console_socket(snis_console_unix_dgram_socket);
	return 0;
}

