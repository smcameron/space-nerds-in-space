/*

Copyright (c) 2010 Stephen M. Cameron 

Permission is hereby granted, free of charge, to any person
obtaining a copy of this software and associated documentation
files (the "Software"), to deal in the Software without
restriction, including without limitation the rights to use,
copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the
Software is furnished to do so, subject to the following
conditions:

The above copyright notice and this permission notice shall be
included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES
OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
OTHER DEALINGS IN THE SOFTWARE.

 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netdb.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <pthread.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <signal.h>
#include <getopt.h>

#include "ssgl.h"
#include "ssgl_addrs.h"
#include "ssgl_sanitize.h"
#include "ssgl_socket_io.h"
#include "ssgl_protocol_id.h"
#include "ssgl_log.h"
#include "ssgl_get_gamelobby_port.h"

/* This is our directory of game servers, this is the data that we serve... */
#define MAX_GAME_SERVERS 5000
static int ngame_servers;
static struct ssgl_game_server game_server[MAX_GAME_SERVERS];
static time_t expiration[MAX_GAME_SERVERS]; 

/* lock to protect ngame_servers, ssgl_game_server[] and expiration[] */ 
static pthread_mutex_t ssgl_mutex = PTHREAD_MUTEX_INITIALIZER;
static struct ssgl_ipaddr bind_addr; /* family == SSGL_AF_NONE -> all interfaces */
static uint32_t bind_scope_id = 0;

static void ssgl_exit(char *reason, int code)
{
	ssgl_log(SSGL_WARN, "ssgl_server exiting, reason: %s, exit code = %d\n",
			reason, code);
	exit(code);
}

static void get_peer_name(int connection, char *buffer, size_t buffersize)
{
	struct sockaddr_storage peer;
	struct ssgl_ipaddr addr;
	uint16_t port = 0;
	socklen_t addrlen = sizeof(peer);
	int rc;

	memset(&peer, 0, sizeof(peer));
	/* Get the peer address directly from the socket. */
	rc = getpeername(connection, (struct sockaddr *) &peer, &addrlen);
	if (rc != 0) {
		/* this happens quite a lot, so SSGL_INFO... */
		ssgl_log(SSGL_INFO, "getpeername failed: %s\n", strerror(errno));
		snprintf(buffer, buffersize, "(UNKNOWN)");
		return;
	}
	if (ssgl_ipaddr_from_sockaddr((struct sockaddr *) &peer, &addr, &port, NULL) != 0 ||
		ssgl_ipaddr_to_hostport(&addr, port, buffer, buffersize) != 0)
		snprintf(buffer, buffersize, "(UNKNOWN)");
}

static void log_disconnect(int level, int connection, char *reason)
{
	char client_ip[INET6_ADDRSTRLEN + 16];

	get_peer_name(connection, client_ip, sizeof(client_ip));
	ssgl_log(level, "ssgl_server: Disconnecting from %s, reason: %s\n",
			client_ip, reason);
}

static inline void ssgl_lock(void)
{
	(void) pthread_mutex_lock(&ssgl_mutex);
}

static inline void ssgl_unlock(void)
{
	(void) pthread_mutex_unlock(&ssgl_mutex);
}

static int get_protocol_version(int connection, struct ssgl_protocol_id *proto_id)
{
	int protocol_version;
	int rc;

	/* get protocol version */	
	rc = ssgl_readsocket(connection, proto_id, sizeof(*proto_id));
	if (rc != 0)
		return rc;
	if (memcmp(proto_id->signature, SSGL_SIGNATURE_STRING, sizeof(proto_id->signature)) != 0)
		goto bad_protocol;
	protocol_version = ntohl(proto_id->protocol_version);
	if (protocol_version != SSGL_PROTOCOL_VERSION)
		goto bad_protocol;
	return 0;

bad_protocol:
	log_disconnect(SSGL_WARN, connection, "bad protocol identifier");
	shutdown(connection, SHUT_RDWR);
	close(connection);
	return -1;
}

static void fill_trailing_zeroes(char *buf, int bufsize)
{
	int len;

	buf[bufsize - 1] = '\0';
	len = strlen(buf);
	if (bufsize - len > 0)
		memset(&buf[len], 0, bufsize - len);
}

static int sanitize_ipaddr(struct ssgl_ipaddr *a, int allow_none)
{
	if (a->family == SSGL_AF_NONE) {
		memset(a->addr, 0, sizeof(a->addr));
		return allow_none ? 0 : -1;
	}
	if (!ssgl_ipaddr_is_valid_host(a))
		return -1;
	if (a->family == SSGL_AF_IPV4)
		memset(a->addr + 4, 0, sizeof(a->addr) - 4);
	return 0;
}

static int sanitize_game_server_entry(struct ssgl_game_server *gs)
{
	int i;

	if (gs->nipaddrs > SSGL_MAX_IPADDRS)
		return -1;
	if (sanitize_ipaddr(&gs->ipaddr, 1) != 0)
		return -1;
	if (sanitize_ipaddr(&gs->real_ipaddr, 1) != 0)
		return -1;
	for (i = 0; i < gs->nipaddrs; i++) {
		if (sanitize_ipaddr(&gs->ipaddrs[i], 0) != 0)
			return -1;
	}
	for (i = gs->nipaddrs; i < SSGL_MAX_IPADDRS; i++)
		memset(&gs->ipaddrs[i], 0, sizeof(gs->ipaddrs[i]));

	if (gs->nipaddrs == 0 && gs->ipaddr.family != SSGL_AF_NONE) {
		gs->ipaddrs[0] = gs->ipaddr;
		gs->nipaddrs = 1;
	}
	if (gs->nipaddrs > 0 && gs->ipaddr.family == SSGL_AF_NONE)
		gs->ipaddr = gs->ipaddrs[0];

	/* Make sure all the strings are null terminated and that the
	 * characters following the terminating NULL are also zeroed.
	 */

	fill_trailing_zeroes(gs->game_type, sizeof(gs->game_type));
	fill_trailing_zeroes(gs->game_instance, sizeof(gs->game_instance));
	fill_trailing_zeroes(gs->server_nickname, sizeof(gs->server_nickname));
	fill_trailing_zeroes(gs->protocol_version, sizeof(gs->protocol_version));
	fill_trailing_zeroes(gs->location, sizeof(gs->location));

	return 0;
}

static void update_expiration(int entry)
{
	int rc;
	struct timeval tv;

	rc = gettimeofday(&tv, NULL);
	if (rc) /* gettimeofday will not fail except for a bug in my program */
		abort();
	expiration[entry] = tv.tv_sec + SSGL_GAME_SERVER_TIMEOUT_SECS;
}

struct service_thread_info {
	int connection;
	pthread_t thread;
	struct sockaddr_storage remote_addr;
	socklen_t remote_addr_len;
};

static void service_game_server(int connection, struct service_thread_info *threadinfo)
{
	int rc;
	int i;
	struct ssgl_game_server gs;
	struct ssgl_iface local_ifaces[64];
	int nlocal, same_host;
	uint32_t flags;

	/* Get game server information */
	rc = ssgl_readsocket(connection, &gs, sizeof(gs));
	if (rc < 0) {
		ssgl_log(SSGL_WARN, "Failed initial socket read from game server\n");
		return;
	}

	if (sanitize_game_server_entry(&gs)) {
		ssgl_log(SSGL_WARN, "Failed to sanitize game server information\n");
		return;
	}

	if (ssgl_ipaddr_from_sockaddr((struct sockaddr *) &threadinfo->remote_addr,
					&gs.real_ipaddr, NULL, NULL) != 0)
		memset(&gs.real_ipaddr, 0, sizeof(gs.real_ipaddr));
	if (gs.nipaddrs == 0 && ssgl_ipaddr_is_valid_host(&gs.real_ipaddr)) {
		gs.ipaddrs[0] = gs.real_ipaddr;
		gs.nipaddrs = 1;
		gs.ipaddr = gs.real_ipaddr;
	}

	nlocal = ssgl_get_local_ifaces(local_ifaces, 64, 1);
	if (nlocal < 0)
		nlocal = 0;
	same_host = ssgl_ipaddr_is_local_host(&gs.real_ipaddr, local_ifaces, nlocal);
	flags = ntohl(gs.flags) & ~SSGL_GS_FLAG_SAME_HOST_AS_LOBBY;
	if (same_host)
		flags |= SSGL_GS_FLAG_SAME_HOST_AS_LOBBY;
	gs.flags = htonl(flags);

	/* Update directory with new info. */

	ssgl_lock();

	/* replace with faster algorithm if need be. */
	for (i = 0; i < ngame_servers; i++) {
		struct ssgl_game_server *ogs = &game_server[i];
		int matched = 0;

		/* already present? */
		if (gs.server_id != 0) {
			if (ogs->server_id == gs.server_id)
				matched = 1;
		} else if (ogs->server_id == 0 &&
			ogs->port == gs.port &&
			ssgl_ipaddr_equal(&ogs->ipaddr, &gs.ipaddr) &&
			memcmp(ogs->game_type, gs.game_type, sizeof(gs.game_type)) == 0 &&
			memcmp(ogs->game_instance, gs.game_instance, sizeof(gs.game_instance)) == 0 &&
			memcmp(ogs->server_nickname, gs.server_nickname, sizeof(gs.server_nickname)) == 0 &&
			memcmp(ogs->protocol_version, gs.protocol_version, sizeof(gs.protocol_version)) == 0 &&
			memcmp(ogs->location, gs.location, sizeof(gs.location)) == 0) {
			matched = 1;
		}
		if (matched) {
			*ogs = gs;
			update_expiration(i);
			goto out;
		}
	}

	if (ngame_servers >= MAX_GAME_SERVERS) {
		ssgl_log(SSGL_WARN, "Too many game servers connected, rejecting game server.\n");
		goto out; /* no room at the inn. */
	}

	/* add the new game server info into the directory... */
	game_server[ngame_servers] = gs;
	update_expiration(ngame_servers);
	ngame_servers++;
out:
	ssgl_unlock();
	return;
}

static pthread_t expiry_thread;

static void *expire_game_servers(__attribute__((unused)) void *arg)
{
	int i, j;
	struct timeval tv;
#ifndef __APPLE__
	pthread_setname_np(expiry_thread, "ssgl-expiry");
#endif
	ssgl_log(SSGL_INFO, "ssgl_server: game server expiration thread started.\n");
	while (1) { /* TODO, replace this with some condition... */
		(void) gettimeofday(&tv, NULL);
		ssgl_lock();
		i = 0;
		while (i < ngame_servers) {
			if (expiration[i] < tv.tv_sec) {
				/* game server has expired... remove it from the list. */
				for (j = i + 1; j < ngame_servers; j++) {
					game_server[j - 1] = game_server[j];
					expiration[j - 1] = expiration[j];
				}
				ngame_servers--;
			} else
				i++;
		}
		ssgl_unlock();
		ssgl_sleep(60); /* run once a minute. */
	}
	return 0; /* implicit pthread_exit() here. */
}

static void service_game_client(int connection)
{
	/* Send the game server directory to the client. */
	struct ssgl_game_server *directory = NULL;
	struct ssgl_client_filter filter;
	struct ssgl_iface local_ifaces[64];
	struct sockaddr_storage peer, local;
	socklen_t peerlen = sizeof(peer), locallen = sizeof(local);
	struct ssgl_ipaddr client_peer_addr, lobby_local_addr, lobby_local_netmask;
	int nentries, i, rc, be_nentries, nlocal;
	char client_ip[100];

	memset(&client_peer_addr, 0, sizeof(client_peer_addr));
	memset(&lobby_local_addr, 0, sizeof(lobby_local_addr));
	memset(&lobby_local_netmask, 0, sizeof(lobby_local_netmask));

	memset(&peer, 0, sizeof(peer));
	if (getpeername(connection, (struct sockaddr *) &peer, &peerlen) == 0)
		(void) ssgl_ipaddr_from_sockaddr((struct sockaddr *) &peer,
						&client_peer_addr, NULL, NULL);

	memset(&local, 0, sizeof(local));
	if (getsockname(connection, (struct sockaddr *) &local, &locallen) == 0)
		(void) ssgl_ipaddr_from_sockaddr((struct sockaddr *) &local,
						&lobby_local_addr, NULL, NULL);

	if (ssgl_ipaddr_is_loopback(&lobby_local_addr)) {
		if (lobby_local_addr.family == SSGL_AF_IPV4) {
			ssgl_ipaddr_from_ipv4(&lobby_local_netmask, htonl(0xff000000u));
		} else if (lobby_local_addr.family == SSGL_AF_IPV6) {
			lobby_local_netmask.family = SSGL_AF_IPV6;
			memset(lobby_local_netmask.addr, 0xff, 16);
		}
	} else {
		nlocal = ssgl_get_local_ifaces(local_ifaces, 64, 1);
		for (i = 0; i < nlocal; i++) {
			if (ssgl_ipaddr_equal(&local_ifaces[i].addr, &lobby_local_addr)) {
				lobby_local_netmask = local_ifaces[i].netmask;
				break;
			}
		}
	}

	get_peer_name(connection, client_ip, sizeof(client_ip));
	ssgl_log(SSGL_INFO, "ssgl_server: new game client %s\n", client_ip);

	while (1) {
		/* printf("ssgl_server: reading filter data.\n"); */
		rc = ssgl_readsocket(connection, &filter, sizeof(filter));
		if (rc)
			goto badclient;

		fill_trailing_zeroes(filter.game_type, sizeof(filter.game_type));
		ssgl_log(SSGL_INFO, "ssgl_server: client %s requested filter '%s'\n",
				client_ip, filter.game_type);

		nentries = 0;
		ssgl_lock();
		if (ngame_servers == 0)
			goto send_the_data;

		if (strncmp(filter.game_type, "*", 1) == 0) {
			/* they want the firehose... */
			directory = malloc(sizeof(*directory) * ngame_servers);
			memcpy(directory, game_server, sizeof(*directory) * ngame_servers);
			nentries = ngame_servers;
		} else {
			/* they want only entries of matching game type... */
			directory = malloc(sizeof(*directory) * ngame_servers);
			memset(directory, 0, sizeof(*directory) * ngame_servers);
			for (i = 0; i < ngame_servers; i++) {
				/* printf("%d '%s' vs. '%s'\n", i, game_server[i].game_type, filter.game_type); */
				if (strcmp(game_server[i].game_type, filter.game_type) == 0) {
					directory[nentries] = game_server[i];
					nentries++;
				}
			}
		}
send_the_data:
		ssgl_unlock();

		for (i = 0; i < nentries; i++) {
			struct ssgl_ipaddr ranked[SSGL_MAX_IPADDRS];
			int nranked, same_host;

			same_host = (ntohl(directory[i].flags) &
					SSGL_GS_FLAG_SAME_HOST_AS_LOBBY) != 0;
			nranked = ssgl_rank_ipaddrs_for_client(ranked, SSGL_MAX_IPADDRS,
						directory[i].ipaddrs, directory[i].nipaddrs,
						&directory[i].real_ipaddr, same_host,
						&client_peer_addr, &lobby_local_addr,
						&lobby_local_netmask);
			memset(directory[i].ipaddrs, 0, sizeof(directory[i].ipaddrs));
			if (nranked > 0) {
				memcpy(directory[i].ipaddrs, ranked,
					sizeof(ranked[0]) * nranked);
				directory[i].nipaddrs = (uint8_t) nranked;
				directory[i].ipaddr = ranked[0];
			} else {
				directory[i].nipaddrs = 0;
				memset(&directory[i].ipaddr, 0, sizeof(directory[i].ipaddr));
			}
		}

		/* printf("ssgl_server: sending client count: %d/%d\n", nentries, ngame_servers); */
		be_nentries = htonl(nentries);
		rc = ssgl_writesocket(connection, &be_nentries, sizeof(be_nentries));
		if (rc)
			goto badclient;
		/* printf("ssgl_server: sending client %d entries\n", nentries); */

		if (nentries > 0) { 
			/* TODO insert zlib compression here, if need be. */
			rc = ssgl_writesocket(connection, directory, sizeof(*directory) * nentries);
			if (rc)
				goto badclient;
		}

		/* printf("ssgl_server: sent entries.\n"); */
		/* sleep at least 5 secs before updating client again.
		 * client can increase this by sleeping more before
		 * writing a new filter back to complete the readsocket
		 * at the top of this while loop.
		 */
		if (directory)
			free(directory);
		directory = NULL;
		ssgl_sleep(5);
	}

badclient:
	log_disconnect(SSGL_INFO, connection, "client disconnected");
	if (directory)
		free(directory);
	shutdown(connection, SHUT_RDWR);
	close(connection);
	return;
}

static void *service_thread(void *arg)
{
	int rc;
	struct ssgl_protocol_id proto_id;
	struct service_thread_info *threadinfo = arg;
	int connection = threadinfo->connection;

	char threadname[16];
	snprintf(threadname, sizeof(threadname), "ssglcon-%d", connection);
#ifndef __APPLE__
	pthread_setname_np(threadinfo->thread, threadname);
#endif
	/* Get the SSGL protocol version number from connection
	 * and make sure it's a version we understand.
	 */

	rc = get_protocol_version(connection, &proto_id);
	if (rc < 0)
		goto out;	

	/* Determine if this is a game client or a game server connecting */
	if (proto_id.client_type == SSGL_GAME_SERVER)
		service_game_server(connection, threadinfo);
	else
		service_game_client(connection);
out:
	log_disconnect(SSGL_INFO, connection, "service thread terminated.");
	shutdown(connection, SHUT_RDWR);
	close(connection);
	free(threadinfo); /* allocated prior to thread creation in service(), below. */
	return 0; /* implicit pthread_exit(); here */
}

static void service(int connection, struct sockaddr_storage remote_addr, socklen_t remote_addr_len)
{
	pthread_attr_t attr;
	int rc;
	char client_ip[INET6_ADDRSTRLEN + 16];
	struct service_thread_info *threadinfo;

	/* printf("ssgl_server: servicing connection %d\n", connection); */
	/* get connection moved off the stack so that when the thread needs it,
	 * it's actually still around. 
	 */
	threadinfo = malloc(sizeof(*threadinfo)); /* will be freed in service_thread(). */
	threadinfo->connection = connection; /* linux overcommits, no sense in checking malloc return. */
	threadinfo->remote_addr = remote_addr;
	threadinfo->remote_addr_len = remote_addr_len;

	get_peer_name(connection, client_ip, sizeof(client_ip));
	ssgl_log(SSGL_INFO, "ssgl_server: New connection from %s\n", client_ip);

	pthread_attr_init(&attr);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	rc = pthread_create(&threadinfo->thread, &attr, service_thread, threadinfo);
	pthread_attr_destroy(&attr);
	if (rc) {
		ssgl_log(SSGL_ERROR, "ssgl_server: pthread_create failed for %s, rc = %d, errno = %d\n",
			client_ip, rc, errno); 
		shutdown(threadinfo->connection, SHUT_RDWR);
		close(threadinfo->connection);
		free(threadinfo);
	}
}

static void start_game_server_expiration_thread(void)
{
	pthread_attr_t attr;
	int rc;


	pthread_attr_init(&attr);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	rc = pthread_create(&expiry_thread, &attr, expire_game_servers, NULL);
	pthread_attr_destroy(&attr);
	if (rc < 0) {
		ssgl_log(SSGL_ERROR, "Unable to create game server expiration thread: %s.\n",
			strerror(errno));
	}
}

static pthread_t broadcast_thread;

struct broadcast_lobby_thread_info {
	unsigned short udp_port;
	unsigned short tcp_port;
};

#define MAX_BCAST_INTERFACES 64

struct bcast_interface {
	struct ssgl_ipaddr addr;
	struct ssgl_ipaddr dest;
	uint32_t ifindex;
};

static int broadcast_on_interface(uint32_t ipaddr, uint32_t broadcast,
				unsigned short udp_port,
				const struct ssgl_lobby_descriptor *template_payload)
{
	struct sockaddr_in bind_sa, bcast_sa;
	struct ssgl_lobby_descriptor payload;
	int bcast, on, rc;

	bcast = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if (bcast < 0) {
		ssgl_log(SSGL_ERROR, "broadcast_lobby_info: socket() failed: %s\n", strerror(errno));
		return -1;
	}

	on = 1;
	rc = setsockopt(bcast, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on));
	if (rc < 0) {
		ssgl_log(SSGL_ERROR, "broadcast_lobby_info: setsockopt(SO_BROADCAST) failed: %s\n",
			strerror(errno));
		close(bcast);
		return -1;
	}

	memset(&bind_sa, 0, sizeof(bind_sa));
	bind_sa.sin_family = AF_INET;
	bind_sa.sin_addr.s_addr = ipaddr;
	bind_sa.sin_port = 0;
	rc = bind(bcast, (struct sockaddr *) &bind_sa, sizeof(bind_sa));
	if (rc < 0) {
		ssgl_log(SSGL_WARN, "broadcast_lobby_info: bind() failed: %s\n", strerror(errno));
		close(bcast);
		return -1;
	}

	memset(&bcast_sa, 0, sizeof(bcast_sa));
	bcast_sa.sin_family = AF_INET;
	bcast_sa.sin_addr.s_addr = broadcast;
	bcast_sa.sin_port = udp_port;

	payload = *template_payload;
	ssgl_ipaddr_from_ipv4(&payload.ipaddr, ipaddr);
	rc = sendto(bcast, &payload, sizeof(payload), 0,
			(struct sockaddr *) &bcast_sa, sizeof(bcast_sa));
	if (rc < 0) {
		char ip_str[INET_ADDRSTRLEN];
		char bcast_str[INET_ADDRSTRLEN];

		inet_ntop(AF_INET, &ipaddr, ip_str, sizeof(ip_str));
		inet_ntop(AF_INET, &broadcast, bcast_str, sizeof(bcast_str));
		ssgl_log(SSGL_ERROR, "broadcast_lobby_info: sendto %s via %s failed: %s\n",
			bcast_str, ip_str, strerror(errno));
		close(bcast);
		return -1;
	}

	close(bcast);
	return 0;
}

static int multicast_on_interface_v6(const struct ssgl_ipaddr *addr,
				unsigned int ifindex,
				const struct in6_addr *mcast_group,
				unsigned short udp_port,
				const struct ssgl_lobby_descriptor *template_payload)
{
	struct sockaddr_in6 dest_sa;
	struct ssgl_lobby_descriptor payload;
	int sock, hops = 1, rc;

	sock = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
	if (sock < 0) {
		ssgl_log(SSGL_ERROR, "broadcast_lobby_info: IPv6 socket() failed: %s\n",
			strerror(errno));
		return -1;
	}

	rc = setsockopt(sock, IPPROTO_IPV6, IPV6_MULTICAST_IF, &ifindex, sizeof(ifindex));
	if (rc < 0) {
		ssgl_log(SSGL_WARN, "broadcast_lobby_info: IPV6_MULTICAST_IF failed: %s\n",
			strerror(errno));
		close(sock);
		return -1;
	}
	(void) setsockopt(sock, IPPROTO_IPV6, IPV6_MULTICAST_HOPS, &hops, sizeof(hops));

	memset(&dest_sa, 0, sizeof(dest_sa));
	dest_sa.sin6_family = AF_INET6;
	dest_sa.sin6_addr = *mcast_group;
	dest_sa.sin6_port = udp_port;
	dest_sa.sin6_scope_id = ifindex;

	payload = *template_payload;
	payload.ipaddr = *addr;
	rc = sendto(sock, &payload, sizeof(payload), 0,
			(struct sockaddr *) &dest_sa, sizeof(dest_sa));
	if (rc < 0) {
		char ip_str[INET6_ADDRSTRLEN];

		ssgl_ipaddr_to_str(addr, ip_str, sizeof(ip_str));
		ssgl_log(SSGL_ERROR, "broadcast_lobby_info: IPv6 multicast via %s failed: %s\n",
			ip_str, strerror(errno));
		close(sock);
		return -1;
	}

	close(sock);
	return 0;
}

static void broadcast_lobby_once(unsigned short udp_port,
				const struct ssgl_lobby_descriptor *template_payload)
{
	static struct bcast_interface prev_ifaces[MAX_BCAST_INTERFACES];
	static int prev_count = -1;
	struct bcast_interface cur_ifaces[MAX_BCAST_INTERFACES];
	struct in6_addr mcast_group;
	struct ssgl_ipaddr mcast_ipaddr;
	int have_mcast_group = 0;
	int cur_count = 0;
	struct ifaddrs *ifaddr, *a;
	int i, rc;

	memset(&mcast_ipaddr, 0, sizeof(mcast_ipaddr));
	if (inet_pton(AF_INET6, SSGL_IPV6_MULTICAST_GROUP, &mcast_group) == 1) {
		mcast_ipaddr.family = SSGL_AF_IPV6;
		memcpy(mcast_ipaddr.addr, mcast_group.s6_addr, 16);
		have_mcast_group = 1;
	}

	rc = getifaddrs(&ifaddr);
	if (rc < 0) {
		ssgl_log(SSGL_ERROR, "broadcast_lobby_info: getifaddrs() failed: %s\n",
			strerror(errno));
		return;
	}

	for (a = ifaddr; a; a = a->ifa_next) {
		int duplicate = 0;

		if (a->ifa_addr == NULL)
			continue;
		if (!(a->ifa_flags & IFF_UP) || (a->ifa_flags & IFF_LOOPBACK))
			continue;

		if (a->ifa_addr->sa_family == AF_INET && (a->ifa_flags & IFF_BROADCAST)) {
			uint32_t ip4, bcast4;
			struct ssgl_ipaddr addr, dest;

			ip4 = ((struct sockaddr_in *) a->ifa_addr)->sin_addr.s_addr;
			if (ip4 == 0)
				continue;
			ssgl_ipaddr_from_ipv4(&addr, ip4);
			if (bind_addr.family != SSGL_AF_NONE && !ssgl_ipaddr_equal(&addr, &bind_addr))
				continue;

			if (a->ifa_broadaddr != NULL && a->ifa_broadaddr->sa_family == AF_INET) {
				bcast4 = ((struct sockaddr_in *) a->ifa_broadaddr)->sin_addr.s_addr;
			} else if (a->ifa_netmask != NULL && a->ifa_netmask->sa_family == AF_INET) {
				uint32_t netmask = ((struct sockaddr_in *) a->ifa_netmask)->sin_addr.s_addr;

				bcast4 = ~netmask | ip4;
			} else {
				continue;
			}
			if (bcast4 == 0)
				continue;
			ssgl_ipaddr_from_ipv4(&dest, bcast4);

			for (i = 0; i < cur_count; i++) {
				if (ssgl_ipaddr_equal(&cur_ifaces[i].addr, &addr) &&
					ssgl_ipaddr_equal(&cur_ifaces[i].dest, &dest)) {
					duplicate = 1;
					break;
				}
			}
			if (duplicate)
				continue;
			if (cur_count >= MAX_BCAST_INTERFACES)
				break;

			cur_ifaces[cur_count].addr = addr;
			cur_ifaces[cur_count].dest = dest;
			cur_ifaces[cur_count].ifindex = 0;
			cur_count++;
			broadcast_on_interface(ip4, bcast4, udp_port, template_payload);
		} else if (have_mcast_group && a->ifa_addr->sa_family == AF_INET6 &&
				(a->ifa_flags & IFF_MULTICAST) && a->ifa_name != NULL) {
			struct ssgl_ipaddr addr;
			unsigned int ifindex;

			if (ssgl_ipaddr_from_sockaddr(a->ifa_addr, &addr, NULL, NULL) != 0)
				continue;
			if (!ssgl_ipaddr_is_valid_host(&addr) ||
				ssgl_ipaddr_is_loopback(&addr) ||
				ssgl_ipaddr_is_link_local(&addr))
				continue;
			if (bind_addr.family != SSGL_AF_NONE && !ssgl_ipaddr_equal(&addr, &bind_addr))
				continue;

			ifindex = if_nametoindex(a->ifa_name);
			if (ifindex == 0)
				continue;

			for (i = 0; i < cur_count; i++) {
				if (cur_ifaces[i].ifindex == ifindex &&
					ssgl_ipaddr_equal(&cur_ifaces[i].addr, &addr)) {
					duplicate = 1;
					break;
				}
			}
			if (duplicate)
				continue;
			if (cur_count >= MAX_BCAST_INTERFACES)
				break;

			cur_ifaces[cur_count].addr = addr;
			cur_ifaces[cur_count].dest = mcast_ipaddr;
			cur_ifaces[cur_count].ifindex = (uint32_t) ifindex;
			cur_count++;
			multicast_on_interface_v6(&addr, ifindex, &mcast_group,
						udp_port, template_payload);
		}
	}
	freeifaddrs(ifaddr);

	if (cur_count != prev_count ||
		memcmp(cur_ifaces, prev_ifaces, sizeof(cur_ifaces[0]) * cur_count) != 0) {
		if (cur_count == 0) {
			ssgl_log(SSGL_WARN,
				"broadcast_lobby_info: no broadcast/multicast-capable interfaces are up\n");
		} else {
			for (i = 0; i < cur_count; i++) {
				char ip_str[INET6_ADDRSTRLEN];
				char dest_str[INET6_ADDRSTRLEN];

				ssgl_ipaddr_to_str(&cur_ifaces[i].addr, ip_str, sizeof(ip_str));
				ssgl_ipaddr_to_str(&cur_ifaces[i].dest, dest_str, sizeof(dest_str));
				ssgl_log(SSGL_INFO, "announcing lobby IP addr %s to %s\n",
					ip_str, dest_str);
			}
		}
		memcpy(prev_ifaces, cur_ifaces, sizeof(cur_ifaces[0]) * cur_count);
		prev_count = cur_count;
	}
}

static void *broadcast_lobby_info(void *arg)
{
	struct broadcast_lobby_thread_info *ports = arg;
	struct ssgl_lobby_descriptor template_payload;
	static char hostname[32] = { 0 };
	int rc;

	if (hostname[0] == 0) {
		rc = gethostname(hostname, sizeof(hostname) - 1);
		if (rc)
			memset(hostname, 0, sizeof(hostname));
		hostname[sizeof(hostname) - 1] = '\0';
	}

	memset(&template_payload, 0, sizeof(template_payload));
	template_payload.port = ports->tcp_port;
	memcpy(template_payload.hostname, hostname, sizeof(template_payload.hostname));

	do {
		broadcast_lobby_once(ports->udp_port, &template_payload);
		ssgl_sleep(2);
	} while (1);
	return NULL;
}

static void start_broadcast_lobby_info_thread(struct broadcast_lobby_thread_info *ports)
{
	pthread_attr_t attr;
	int rc;

	pthread_attr_init(&attr);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	rc = pthread_create(&broadcast_thread, &attr, broadcast_lobby_info, ports);
	pthread_attr_destroy(&attr);
	if (rc < 0) {
		ssgl_log(SSGL_ERROR, "Unable to create broadcast_lobby_info thread: %s.\n",
			strerror(errno));
	}
}

static void usage(void)
{
	fprintf(stderr, "usage: ssgl_server [-b|--bind ip|iface] [--find-ip-address]\n");
}

static int find_ip_address(void)
{
	struct ssgl_ipaddr addr;
	char ip_str[INET6_ADDRSTRLEN];

	if (ssgl_get_local_addrs(&addr, 1) > 0 &&
		ssgl_ipaddr_to_str(&addr, ip_str, sizeof(ip_str)) == 0) {
		fprintf(stdout, "%s\n", ip_str);
		return 0;
	}
	fprintf(stderr, "Unable to find IP address\n");
	return -1;
}

static int create_listener_socket(unsigned short tcp_port)
{
	struct sockaddr_storage ss;
	socklen_t sslen = 0;
	int fd, on = 1, v6only;

	if (bind_addr.family != SSGL_AF_NONE) {
		if (ssgl_ipaddr_to_sockaddr(&bind_addr, ntohs(tcp_port),
					bind_scope_id, &ss, &sslen) != 0)
			return -1;
		fd = socket(ss.ss_family, SOCK_STREAM, IPPROTO_TCP);
		if (fd < 0)
			return -1;
		if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on)) < 0) {
			close(fd);
			return -1;
		}
		if (ss.ss_family == AF_INET6) {
			v6only = 1;
			(void) setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY,
					&v6only, sizeof(v6only));
		}
		if (bind(fd, (struct sockaddr *) &ss, sslen) < 0) {
			int saved_errno = errno;

			close(fd);
			errno = saved_errno;
			return -1;
		}
		return fd;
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
		sin6.sin6_port = tcp_port;
		if (bind(fd, (struct sockaddr *) &sin6, sizeof(sin6)) == 0)
			return fd;
		if (errno == EADDRINUSE) {
			int saved_errno = errno;

			close(fd);
			errno = saved_errno;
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
		sin.sin_port = tcp_port;
		if (bind(fd, (struct sockaddr *) &sin, sizeof(sin)) < 0) {
			int saved_errno = errno;

			close(fd);
			errno = saved_errno;
			return -1;
		}
	}
	return fd;
}

int main(int argc, char *argv[])
{
	int rendezvous, connection, rc, opt;
	struct sockaddr_storage remote_addr;
	socklen_t remote_addr_len;
	const char daemon_failed[] = "daemon(3) failed, exiting.\n";
	struct broadcast_lobby_thread_info ports;
	static const struct option long_options[] = {
		{ "bind", required_argument, NULL, 'b' },
		{ "find-ip-address", no_argument, NULL, 1000 },
		{ "help", no_argument, NULL, 'h' },
		{ 0, 0, 0, 0 },
	};

	while ((opt = getopt_long(argc, argv, "b:h", long_options, NULL)) != -1) {
		switch (opt) {
		case 'b':
			if (ssgl_resolve_bind_addr(optarg, &bind_addr, &bind_scope_id) != 0) {
				fprintf(stderr, "ssgl_server: invalid bind address or interface '%s'\n",
					optarg);
				exit(1);
			}
			break;
		case 1000:
			exit(find_ip_address());
		case 'h':
			usage();
			exit(0);
		default:
			usage();
			exit(1);
		}
	}

	if (daemon(1, 0) != 0) {
		if (write(2, daemon_failed, sizeof(daemon_failed)) != sizeof(daemon_failed))
			_exit(-2);
		else
			_exit(-1);
	}

	signal(SIGPIPE, SIG_IGN);

	if (ssgl_open_logfile("SSGL_LOGFILE"))
		return 0;

	memset(game_server, 0, sizeof(game_server));
	memset(expiration, 0, sizeof(expiration));
	ngame_servers = 0;

	ssgl_log(SSGL_INFO, "ssgl_server starting\n");

	ports.tcp_port = ssgl_get_gamelobby_port("tcp");
	ports.udp_port = ssgl_get_gamelobby_port("udp");

	rendezvous = create_listener_socket(ports.tcp_port);
	if (rendezvous < 0) {
		ssgl_log(SSGL_ERROR, "bind() failed: %s\n", strerror(errno));
		ssgl_exit("ssgl_server already running?", 1);
	}

	ssgl_log(SSGL_INFO, "ssgl_server: listening for connections...\n");
	/* Listen for incoming connections... */
	rc = listen(rendezvous, SOMAXCONN);
	if (rc < 0) {
		ssgl_log(SSGL_ERROR, "listen() failed: %s\n", strerror(errno));
		ssgl_exit("listen failed.", 1);
	}

	start_game_server_expiration_thread();
	start_broadcast_lobby_info_thread(&ports);

	while (1) {
		remote_addr_len = sizeof(remote_addr);
		connection = accept(rendezvous, (struct sockaddr *) &remote_addr, &remote_addr_len);
		if (connection < 0) {
			/* handle failed connection... */
			ssgl_log(SSGL_WARN, "accept() failed: %s\n", strerror(errno));
			ssgl_sleep(1);
			continue;
		}
		service(connection, remote_addr, remote_addr_len);
	}
	return 0;
}

