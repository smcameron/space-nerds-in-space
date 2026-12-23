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
#ifndef __SSGL_H__
#define __SSGL_H__

#include <pthread.h>
#include <stdint.h>

#include "ssgl_addrs.h"

#ifdef __APPLE__
#define pthread_setname_np(a, b)
#endif

#define GAMELOBBY_SERVICE_NUMBER 2914
#define GAMELOBBY_SERVICE_NAME "gamelobby"
#define GAMELOBBY_SERVICE_NUMBER_AS_STRING "2914"

#pragma pack(1)
#define SSGL_LOCATIONSIZE (20)
#define SSGL_MAX_IPADDRS (16)
#define SSGL_IPV6_MULTICAST_GROUP "ff02::534e:4953"

#define SSGL_GS_FLAG_SAME_HOST_AS_LOBBY (1u << 0)

struct ssgl_game_server {
	/* ipaddr, real_ipaddr, and ipaddrs[] are wire-portable IPv4/IPv6 addresses;
	 * port is stored in network byte order.
	 * ipaddrs[0..nipaddrs-1] lists the addresses advertised by the game server;
	 * when received from ssgl_server, ipaddrs[] is ranked for the querying client
	 * and ipaddr mirrors ipaddrs[0]. real_ipaddr is the source address observed
	 * by ssgl_server (useful when the game server is behind NAT). server_id is
	 * an opaque non-zero per-process ID used to deduplicate heartbeats. flags is
	 * in network byte order on the wire and converted to host order by
	 * ssgl_sanitize_game_server_entry().
	 */
	struct ssgl_ipaddr ipaddr;
	struct ssgl_ipaddr real_ipaddr;
	uint16_t port;
	char game_type[15];		/* What kind of game is this? */
	char game_instance[20];		/* which instance on the server of the game */
	char server_nickname[15];	/* server nickname where game is hosted */
	char protocol_version[9];
	char location[SSGL_LOCATIONSIZE];
	uint32_t nconnections;
	uint64_t server_id;		/* opaque non-zero instance ID for deduplication */
	uint32_t flags;			/* network byte order on wire; host order after sanitize */
	uint8_t nipaddrs;		/* number of valid entries in ipaddrs[] */
	struct ssgl_ipaddr ipaddrs[SSGL_MAX_IPADDRS];
};

struct ssgl_client_filter {
	char game_type[15];
};

struct ssgl_lobby_descriptor {
	struct ssgl_ipaddr ipaddr;
	uint16_t port;
	char hostname[32];
};
#pragma pack()

#define SSGL_GAME_SERVER_TIMEOUT_SECS (20)

#ifdef __SSGL_DEFINE_GLOBALS__
#define GLOBAL
#else
#define GLOBAL extern
#endif

GLOBAL int ssgl_gameclient_connect_to_lobby(char *hostname); /* uses $SSGL_PORT or gamelobby port */
/* If 0 < port <= 65535, port will be used, else $SSGL_PORT, else default gamelobby port */
GLOBAL int ssgl_gameclient_connect_to_lobby_port(char *hostname, int port);
GLOBAL int ssgl_register_gameserver(char *lobbyhost, struct ssgl_game_server *gameserver,
	pthread_t *lobby_thread, int *nconnections);
GLOBAL int ssgl_recv_game_servers(int sock,
	struct ssgl_game_server **server_list, int *server_count,
	struct ssgl_client_filter *filter);

GLOBAL void ssgl_sleep(int seconds); /* just a thread safe sleep implemented by nanosleep w/ retries */
GLOBAL void ssgl_msleep(int milliseconds); /* just a thread safe sleep implemented by nanosleep w/ retries */
GLOBAL int ssgl_get_lobby_list(struct ssgl_lobby_descriptor[], int *maxlobbies);

#define SSGL_INFO 1
#define SSGL_WARN 2
#define SSGL_ERROR 3

extern int ssgl_open_logfile(char *logfilename);
extern void ssgl_log(int level, const char* format, ...);
extern void ssgl_close_logfile(void);
extern void ssgl_set_log_level(int level);
extern int ssgl_register_for_bcast_packets(void (*notify_fn)(struct ssgl_lobby_descriptor *, int));
extern unsigned short ssgl_get_gamelobby_port(char *proto);

#undef GLOBAL
#endif

