#define _GNU_SOURCE
#include <stdio.h>
#include <unistd.h>
#include <stdint.h>
#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <string.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>

#include "ssgl.h"
#include "ssgl_addrs.h"

static pthread_t bcast_recv_thread;
static pthread_t lobby_expiration_thread;

#define MAXLOBBIES 256
static struct ssgl_lobby_descriptor lobbylist[MAXLOBBIES];
static struct ssgl_lobby_descriptor oldlist[MAXLOBBIES];
static int nlobbies = 0;
static int oldnlobbies = 0;
static char stale_lobby[MAXLOBBIES] = { 0 };
static pthread_mutex_t lobbylist_mutex = PTHREAD_MUTEX_INITIALIZER;

static void (*notification_fn)(struct ssgl_lobby_descriptor *, int) = NULL;

#define LOBBY_STALENESS_THRESHOLD 10
static void *expire_lobbies(__attribute__((unused)) void *cookie)
{
	int i;

	do {
		pthread_mutex_lock(&lobbylist_mutex);
		/* Mark everything as older */
		for (i = 0; i < nlobbies; i++)
			stale_lobby[i]++;

		for (i = 0; i < nlobbies;) {

			if (stale_lobby[i] > LOBBY_STALENESS_THRESHOLD) {
				memmove(&lobbylist[i], &lobbylist[i + 1],
						sizeof(lobbylist[0]) * (nlobbies - i - 1));
				memmove(&stale_lobby[i], &stale_lobby[i + 1],
						sizeof(stale_lobby[0]) * (nlobbies - i - 1));
				nlobbies--;
				continue;
			}
			i++;
		}

		/* If anything has changed, notify... */
		if ((nlobbies != oldnlobbies ||
			memcmp(oldlist, lobbylist, sizeof(oldlist[0]) * nlobbies) != 0) &&
			notification_fn)
			notification_fn(lobbylist, nlobbies);

		/* Remember how things are right now to check against later */
		oldnlobbies = nlobbies;
		memcpy(oldlist, lobbylist, sizeof(oldlist[0]) * nlobbies);

		pthread_mutex_unlock(&lobbylist_mutex);
		ssgl_sleep(1);
	} while (1);
	return NULL;
}

static void save_payload(struct ssgl_lobby_descriptor *p)
{
	int i;

	pthread_mutex_lock(&lobbylist_mutex);
	/* Do we already know about this lobby? */
	for (i = 0; i < nlobbies; i++) {
		if (memcmp(p, &lobbylist[i], sizeof(*p)) == 0) {
			stale_lobby[i] = 0;
			pthread_mutex_unlock(&lobbylist_mutex);
			return; /* We already know. */
		}
	}

	/* We found a new lobby... */
	if (nlobbies >= MAXLOBBIES) {
		pthread_mutex_unlock(&lobbylist_mutex);
		return; /* But there's no room for it */
	}

	/* Save this lobby info */
	p->hostname[31] = '\0';
	lobbylist[nlobbies] = *p;
	stale_lobby[nlobbies] = 0;
	nlobbies++;

	pthread_mutex_unlock(&lobbylist_mutex);
}

static int open_ipv4_bcast_recv_socket(unsigned short udp_port)
{
	struct sockaddr_in bcast_addr;
	int fd, on = 1;

	fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if (fd < 0) {
		fprintf(stderr, "broadcast_recv_thread: IPv4 socket() failed: %s\n",
			strerror(errno));
		return -1;
	}
	memset(&bcast_addr, 0, sizeof(bcast_addr));
	bcast_addr.sin_family = AF_INET;
	bcast_addr.sin_addr.s_addr = INADDR_ANY;
	bcast_addr.sin_port = udp_port;
	(void) setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
	if (bind(fd, (struct sockaddr *) &bcast_addr, sizeof(bcast_addr)) < 0) {
		fprintf(stderr, "broadcast_recv_thread: bind() IPv4 failed: %s\n",
			strerror(errno));
		close(fd);
		return -1;
	}
	return fd;
}

static int open_ipv6_mcast_recv_socket(unsigned short udp_port)
{
	struct sockaddr_in6 addr6;
	struct in6_addr group;
	struct ifaddrs *ifaddr, *a;
	int fd, on = 1, joined = 0;

	if (inet_pton(AF_INET6, SSGL_IPV6_MULTICAST_GROUP, &group) != 1)
		return -1;

	fd = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
	if (fd < 0)
		return -1;

	(void) setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
	(void) setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &on, sizeof(on));

	memset(&addr6, 0, sizeof(addr6));
	addr6.sin6_family = AF_INET6;
	addr6.sin6_addr = in6addr_any;
	addr6.sin6_port = udp_port;
	if (bind(fd, (struct sockaddr *) &addr6, sizeof(addr6)) < 0) {
		close(fd);
		return -1;
	}

	if (getifaddrs(&ifaddr) == 0) {
		for (a = ifaddr; a; a = a->ifa_next) {
			struct ipv6_mreq mreq;
			unsigned int ifindex;

			if (!a->ifa_name || !a->ifa_addr || a->ifa_addr->sa_family != AF_INET6)
				continue;
			if (!(a->ifa_flags & IFF_UP) || !(a->ifa_flags & IFF_MULTICAST) ||
				(a->ifa_flags & IFF_LOOPBACK))
				continue;
			ifindex = if_nametoindex(a->ifa_name);
			if (ifindex == 0)
				continue;
			memset(&mreq, 0, sizeof(mreq));
			mreq.ipv6mr_multiaddr = group;
			mreq.ipv6mr_interface = ifindex;
			if (setsockopt(fd, IPPROTO_IPV6, IPV6_JOIN_GROUP,
					&mreq, sizeof(mreq)) == 0)
				joined++;
		}
		freeifaddrs(ifaddr);
	}
	if (joined == 0) {
		close(fd);
		return -1;
	}
	return fd;
}

static void *broadcast_recv_thread(__attribute__((unused)) void *arg)
{
	int rc, bcast4, mcast6, nfds, i;
	struct pollfd pfds[2];
	struct ssgl_lobby_descriptor payload;
	struct sockaddr_storage remote_addr;
	socklen_t remote_addr_len;
	unsigned short udp_port;

	udp_port = ssgl_get_gamelobby_port("udp");
	bcast4 = open_ipv4_bcast_recv_socket(udp_port);
	mcast6 = open_ipv6_mcast_recv_socket(udp_port);

	nfds = 0;
	if (bcast4 >= 0) {
		pfds[nfds].fd = bcast4;
		pfds[nfds].events = POLLIN;
		nfds++;
	}
	if (mcast6 >= 0) {
		pfds[nfds].fd = mcast6;
		pfds[nfds].events = POLLIN;
		nfds++;
	}
	if (nfds == 0)
		return NULL;

	do {
		rc = poll(pfds, (nfds_t) nfds, -1);
		if (rc < 0) {
			if (errno == EINTR)
				continue;
			fprintf(stderr, "broadcast_recv_thread: poll() failed: %s\n",
				strerror(errno));
			break;
		}
		for (i = 0; i < nfds; i++) {
			if (!(pfds[i].revents & POLLIN))
				continue;
			memset(&payload, 0, sizeof(payload));
			remote_addr_len = sizeof(remote_addr);
			rc = recvfrom(pfds[i].fd, &payload, sizeof(payload), 0,
					(struct sockaddr *) &remote_addr, &remote_addr_len);
			if (rc < 0) {
				fprintf(stderr, "recvfrom failed: %s\n", strerror(errno));
			} else if (rc == (int) sizeof(payload) &&
				ssgl_ipaddr_is_valid_host(&payload.ipaddr)) {
				save_payload(&payload);
			}
		}
	} while (1);

	if (bcast4 >= 0)
		close(bcast4);
	if (mcast6 >= 0)
		close(mcast6);
	return NULL;
}

int ssgl_register_for_bcast_packets(void (*lobby_change_notify)(struct ssgl_lobby_descriptor *, int))
{
	pthread_attr_t attr;
	int rc;

	pthread_attr_init(&attr);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	rc = pthread_create(&bcast_recv_thread, &attr, broadcast_recv_thread, NULL);
	pthread_attr_destroy(&attr);
	if (rc < 0) {
		fprintf(stderr, "Unable to create broadcast receiver thread: %s.\n",
			strerror(errno));
		return -1;
	}
#ifndef __APPLE__
	pthread_setname_np(bcast_recv_thread, "ssgl_bcastrx");
#endif
	pthread_attr_init(&attr);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	rc = pthread_create(&lobby_expiration_thread, &attr, expire_lobbies, NULL);
	pthread_attr_destroy(&attr);
	if (rc < 0) {
		fprintf(stderr, "Unable to create lobby expiration thread: %s.\n",
			strerror(errno));
		return -1;
	}
#ifndef __APPLE__
	pthread_setname_np(lobby_expiration_thread, "ssgl_lbbyexp");
#endif
	notification_fn = lobby_change_notify;
	return 0;
}


