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
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <string.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <pthread.h>
#include <errno.h>

#include "ssgl.h"
#include "ssgl_addrs.h"
#include "ssgl_socket_io.h"
#include "ssgl_sanitize.h"
#include "ssgl_connect_to_lobby.h"
#include "ssgl_string.h"

struct lobby_thread_arg {
	struct ssgl_game_server gameserver;
	char lobbyhost[1000];
	volatile int *nconnections;
	pthread_t *thread;
	int dynamic_addrs;
};

static uint64_t generate_server_id(void)
{
	uint64_t id = 0;
	int fd;

	fd = open("/dev/urandom", O_RDONLY);
	if (fd >= 0) {
		ssize_t n = read(fd, &id, sizeof(id));

		close(fd);
		if (n == (ssize_t) sizeof(id) && id != 0)
			return id;
	}

	{
		struct timeval tv;

		memset(&tv, 0, sizeof(tv));
		(void) gettimeofday(&tv, NULL);
		id = ((uint64_t) tv.tv_sec << 20) ^
			((uint64_t) tv.tv_usec << 10) ^
			((uint64_t) getpid() << 32) ^
			(uint64_t) (uintptr_t) pthread_self();
	}
	if (id == 0)
		id = 1;
	return id;
}

static void *update_lobby_thread(void *arg)
{
	int lobbysock, rc, dynamic_addrs;
	struct lobby_thread_arg *a = (struct lobby_thread_arg *) arg;
	struct ssgl_game_server gameserver;
	char lobbyhost[1024];
	volatile int *nconnections = a->nconnections;
	pthread_t *thread;

	/* now move this to stack, and free malloc'ed memory. */
	memset(lobbyhost, 0, sizeof(lobbyhost));
	strlcpy(lobbyhost, a->lobbyhost, sizeof(lobbyhost));
	gameserver = a->gameserver;
	thread = a->thread;
	dynamic_addrs = a->dynamic_addrs;

	free(arg);
#ifndef __APPLE__
	pthread_setname_np(*thread, "ssgl-lobby");
#endif
	while (1) {
		if (dynamic_addrs) {
			int n;

			memset(gameserver.ipaddrs, 0, sizeof(gameserver.ipaddrs));
			n = ssgl_get_local_addrs(gameserver.ipaddrs, SSGL_MAX_IPADDRS);
			gameserver.nipaddrs = (uint8_t) (n > 0 ? n : 0);
			if (n > 0)
				gameserver.ipaddr = gameserver.ipaddrs[0];
			else
				memset(&gameserver.ipaddr, 0, sizeof(gameserver.ipaddr));
		}
		lobbysock = ssgl_gameserver_connect_to_lobby(lobbyhost);
		if (lobbysock < 0) {
			fprintf(stderr, "ssgl_connect_to_lobby failed: %s\n", strerror(errno));
			pthread_exit(NULL);
		}

		/* printf("writing, gs.game_type = '%s'\n", gameserver.game_type); */
		gameserver.nconnections = htonl(*nconnections);
		rc =  ssgl_writesocket(lobbysock, &gameserver, sizeof(gameserver));
		if (rc) {
			fprintf(stderr, "ssgl_register_gameserver failed: %s\n", strerror(errno));
			shutdown(lobbysock, SHUT_RDWR);
			close(lobbysock);
			break;
		}
		shutdown(lobbysock, SHUT_RDWR);
		close(lobbysock);
		ssgl_sleep(SSGL_GAME_SERVER_TIMEOUT_SECS - 10);
	}
	pthread_exit(NULL);
}

int ssgl_register_gameserver(char *lobbyhost, struct ssgl_game_server *gameserver,
			pthread_t *lobby_thread, int *nconnections)
{
	int rc;
	struct lobby_thread_arg *arg;

	/* Can't put this on the stack as the stack will be gone when thread needs it */
	arg = malloc(sizeof(*arg));
	arg->gameserver = *gameserver;
	if (arg->gameserver.server_id == 0)
		arg->gameserver.server_id = generate_server_id();
	arg->dynamic_addrs = (arg->gameserver.nipaddrs == 0 &&
				arg->gameserver.ipaddr.family == SSGL_AF_NONE);
	if (!arg->dynamic_addrs && arg->gameserver.nipaddrs == 0 &&
		arg->gameserver.ipaddr.family != SSGL_AF_NONE) {
		arg->gameserver.ipaddrs[0] = arg->gameserver.ipaddr;
		arg->gameserver.nipaddrs = 1;
	}
	arg->nconnections = (volatile int *) nconnections;
	strlcpy(arg->lobbyhost, lobbyhost, sizeof(arg->lobbyhost));
	arg->thread = lobby_thread;

	rc = pthread_create(lobby_thread, NULL, update_lobby_thread, arg);
	if (rc == 0 && pthread_detach(*lobby_thread))
			fprintf(stderr, "Failed to detach update lobby thread\n");
	return rc;
}

