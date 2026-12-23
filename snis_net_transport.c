/*
	Copyright (C) 2010 Stephen M. Cameron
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

/* TCP implementation of snis_net_transport.h */

#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <time.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/ip.h>
#include <netinet/tcp.h>

#define DEFINE_SNIS_NET_TRANSPORT_GLOBALS
#include "snis_net_transport.h"

#define MAX_CONCURRENT_CONNECTS 32
#define CONNECT_STAGGER_MS 250
#define CONNECT_TIMEOUT_MS 5000

static void apply_socket_options(int fd, int family, char *errmsg, int errmsglen)
{
	int flag = 1;
	int rc;

	rc = setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, (char *) &flag, sizeof(int));
	if (rc) {
		fprintf(stderr, "setsockopt(TCP_NODELAY) failed.\n");
		if (errmsg && errmsglen > 0)
			snprintf(errmsg, errmsglen, "setsockopt(TCP_NODELAY) failed.");
	}
	if (family == AF_INET) {
		uint8_t iptos_lowdelay = IPTOS_LOWDELAY;

		rc = setsockopt(fd, IPPROTO_IP, IP_TOS, &iptos_lowdelay, sizeof(uint8_t));
		if (rc) {
			fprintf(stderr, "setsockopt(IPTOS_LOWDELAY) failed.\n");
			if (errmsg && errmsglen > 0)
				snprintf(errmsg, errmsglen, "setsockopt(IPTOS_LOWDELAY) failed.");
		}
#ifdef IPV6_TCLASS
	} else if (family == AF_INET6) {
		int tclass = IPTOS_LOWDELAY;

		rc = setsockopt(fd, IPPROTO_IPV6, IPV6_TCLASS, &tclass, sizeof(tclass));
		if (rc && errno != ENOPROTOOPT) {
			fprintf(stderr, "setsockopt(IPV6_TCLASS) failed.\n");
			if (errmsg && errmsglen > 0)
				snprintf(errmsg, errmsglen, "setsockopt(IPV6_TCLASS) failed.");
		}
#endif
	}
}

static const char *strip_brackets(const char *host, char *buf, size_t buflen)
{
	size_t len;

	if (!host || host[0] != '[')
		return host;
	len = strlen(host);
	if (len < 3 || host[len - 1] != ']' || len - 2 >= buflen)
		return host;
	memcpy(buf, host + 1, len - 2);
	buf[len - 2] = '\0';
	return buf;
}

static int64_t monotonic_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t) ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int snis_net_connect(const char *host, const char *port, char *errmsg, int errmsglen)
{
	int rc, fd = -1, connected_family = AF_UNSPEC, saved_errno = 0;
	struct addrinfo *info, *i;
	struct addrinfo hints;
	char hostbuf[INET6_ADDRSTRLEN + 64];
	const char *clean_host;
	struct in_addr a4;
	struct in6_addr a6;
	int host_is_numeric = 0;
	int port_is_numeric, p;

	clean_host = strip_brackets(host, hostbuf, sizeof(hostbuf));

	/* Check if host is a numeric IPv4 or IPv6 literal (without %zone). */
	if (clean_host && !strchr(clean_host, '%')) {
		if (inet_pton(AF_INET, clean_host, &a4) == 1 ||
			inet_pton(AF_INET6, clean_host, &a6) == 1)
			host_is_numeric = 1;
	}
	/* Check if the port is numeric */
	rc = sscanf(port, "%d", &p);
	port_is_numeric = (rc == 1);

	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;
	hints.ai_flags = (AI_NUMERICSERV * port_is_numeric) |
			(AI_NUMERICHOST * host_is_numeric);
	rc = getaddrinfo(clean_host, port, &hints, &info);
	if (rc) {
		fprintf(stderr, "snis_client: Failed looking up %s:%s: %s\n",
			host, port, gai_strerror(rc));
		if (errmsg && errmsglen > 0)
			snprintf(errmsg, errmsglen, "snis_client: Failed looking up %s:%s: %s\n",
				host, port, gai_strerror(rc));
		return SNIS_NET_LOOKUP_FAILED;
	}

	for (i = info; i != NULL; i = i->ai_next) {
		if (i->ai_family != AF_INET && i->ai_family != AF_INET6)
			continue;
		fd = socket(i->ai_family, i->ai_socktype, i->ai_protocol);
		if (fd < 0) {
			saved_errno = errno;
			continue;
		}
		if (connect(fd, i->ai_addr, i->ai_addrlen) == 0) {
			connected_family = i->ai_family;
			break;
		}
		saved_errno = errno;
		close(fd);
		fd = -1;
	}
	freeaddrinfo(info);
	if (fd < 0) {
		if (saved_errno)
			errno = saved_errno;
		fprintf(stderr, "Connect failed: %s\n", strerror(errno));
		if (errmsg && errmsglen > 0)
			snprintf(errmsg, errmsglen, "Connect failed: %s", strerror(errno));
		return SNIS_NET_CONNECT_FAILED;
	}

	apply_socket_options(fd, connected_family, errmsg, errmsglen);
	return fd;
}

int snis_net_connect_addrs(const struct ssgl_ipaddr *addrs, int naddrs,
			uint16_t port, struct ssgl_ipaddr *connected_addr,
			char *errmsg, int errmsglen)
{
	int fds[MAX_CONCURRENT_CONNECTS];
	int families[MAX_CONCURRENT_CONNECTS];
	int64_t start_ms[MAX_CONCURRENT_CONNECTS];
	int i, n, active = 0, next_idx = 0, winner = -1;
	int64_t next_start_ms;

	if (!addrs || naddrs <= 0 || port == 0) {
		if (errmsg && errmsglen > 0)
			snprintf(errmsg, errmsglen, "No candidate server addresses");
		return SNIS_NET_CONNECT_FAILED;
	}

	n = naddrs < MAX_CONCURRENT_CONNECTS ? naddrs : MAX_CONCURRENT_CONNECTS;
	for (i = 0; i < MAX_CONCURRENT_CONNECTS; i++) {
		fds[i] = -1;
		families[i] = AF_UNSPEC;
		start_ms[i] = 0;
	}

	next_start_ms = monotonic_ms();
	while (winner < 0) {
		struct pollfd pfds[MAX_CONCURRENT_CONNECTS];
		int pfd_idx[MAX_CONCURRENT_CONNECTS];
		int nfds = 0;
		int64_t now = monotonic_ms();
		int64_t timeout_ms;
		int rc;

		while (next_idx < n && (active == 0 || now >= next_start_ms)) {
			struct sockaddr_storage ss;
			socklen_t sslen = 0;
			int fd, fl;

			if (ssgl_ipaddr_to_sockaddr(&addrs[next_idx], port, 0,
						&ss, &sslen) != 0) {
				next_idx++;
				continue;
			}
			fd = socket(ss.ss_family, SOCK_STREAM, IPPROTO_TCP);
			if (fd < 0) {
				next_idx++;
				continue;
			}
			fl = fcntl(fd, F_GETFL, 0);
			if (fl >= 0)
				(void) fcntl(fd, F_SETFL, fl | O_NONBLOCK);

			rc = connect(fd, (struct sockaddr *) &ss, sslen);
			if (rc == 0) {
				fds[next_idx] = fd;
				families[next_idx] = ss.ss_family;
				winner = next_idx;
				break;
			}
			if (errno == EINPROGRESS) {
				fds[next_idx] = fd;
				families[next_idx] = ss.ss_family;
				start_ms[next_idx] = now;
				active++;
				next_start_ms = now + CONNECT_STAGGER_MS;
				next_idx++;
				break;
			}
			close(fd);
			next_idx++;
		}

		if (winner >= 0)
			break;

		now = monotonic_ms();
		for (i = 0; i < n; i++) {
			if (fds[i] >= 0 && now - start_ms[i] >= CONNECT_TIMEOUT_MS) {
				close(fds[i]);
				fds[i] = -1;
				active--;
			}
		}

		timeout_ms = -1;
		if (next_idx < n) {
			int64_t wait = next_start_ms - now;

			timeout_ms = wait > 0 ? wait : 0;
		}
		for (i = 0; i < n; i++) {
			int64_t rem;

			if (fds[i] < 0)
				continue;
			pfds[nfds].fd = fds[i];
			pfds[nfds].events = POLLOUT;
			pfds[nfds].revents = 0;
			pfd_idx[nfds] = i;
			nfds++;

			rem = start_ms[i] + CONNECT_TIMEOUT_MS - now;
			if (rem < 0)
				rem = 0;
			if (timeout_ms < 0 || rem < timeout_ms)
				timeout_ms = rem;
		}

		if (nfds == 0) {
			if (next_idx >= n)
				break;
			continue;
		}

		rc = poll(pfds, (nfds_t) nfds, (int) timeout_ms);
		if (rc < 0) {
			if (errno == EINTR)
				continue;
			break;
		}

		for (i = 0; i < nfds; i++) {
			int idx = pfd_idx[i];
			int so_error = 0;
			socklen_t optlen = sizeof(so_error);

			if (!pfds[i].revents)
				continue;
			if (getsockopt(pfds[i].fd, SOL_SOCKET, SO_ERROR,
					&so_error, &optlen) == 0 &&
				so_error == 0 &&
				!(pfds[i].revents & (POLLERR | POLLHUP | POLLNVAL))) {
				winner = idx;
				break;
			}
			close(fds[idx]);
			fds[idx] = -1;
			active--;
		}
	}

	for (i = 0; i < n; i++) {
		if (i != winner && fds[i] >= 0)
			close(fds[i]);
	}

	if (winner < 0) {
		if (errmsg && errmsglen > 0)
			snprintf(errmsg, errmsglen,
				"Connect failed to all candidate addresses");
		return SNIS_NET_CONNECT_FAILED;
	}

	{
		int fl = fcntl(fds[winner], F_GETFL, 0);

		if (fl >= 0)
			(void) fcntl(fds[winner], F_SETFL, fl & ~O_NONBLOCK);
	}
	apply_socket_options(fds[winner], families[winner], errmsg, errmsglen);
	if (connected_addr)
		*connected_addr = addrs[winner];
	return fds[winner];
}

int snis_net_connect_ipv4_addrs(const uint32_t *addrs, int naddrs,
				uint16_t port, uint32_t *connected_addr,
				char *errmsg, int errmsglen)
{
	struct ssgl_ipaddr dual[MAX_CONCURRENT_CONNECTS];
	struct ssgl_ipaddr winner;
	int i, n, fd;

	if (!addrs || naddrs <= 0 || port == 0) {
		if (errmsg && errmsglen > 0)
			snprintf(errmsg, errmsglen, "No candidate server addresses");
		return SNIS_NET_CONNECT_FAILED;
	}
	n = naddrs < MAX_CONCURRENT_CONNECTS ? naddrs : MAX_CONCURRENT_CONNECTS;
	for (i = 0; i < n; i++)
		ssgl_ipaddr_from_ipv4(&dual[i], addrs[i]);
	memset(&winner, 0, sizeof(winner));
	fd = snis_net_connect_addrs(dual, n, port, &winner, errmsg, errmsglen);
	if (fd >= 0 && connected_addr)
		(void) ssgl_ipaddr_to_ipv4(&winner, connected_addr);
	return fd;
}

int snis_net_recv(int fd, void *buffer, int len)
{
	return recv(fd, buffer, len, 0);
}

int snis_net_send(int fd, void *buffer, int len)
{
	return send(fd, buffer, len, 0);
}

void snis_net_close(int fd)
{
	shutdown(fd, SHUT_RDWR);
	close(fd);
}
