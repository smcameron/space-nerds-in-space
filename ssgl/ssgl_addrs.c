/*

Copyright (c) 2026 Stephen M. Cameron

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
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#ifndef __EMSCRIPTEN__
#include <ifaddrs.h>
#include <net/if.h>
#endif

#include "ssgl_addrs.h"

#define SSGL_MAX_POOL_ADDRS 64

int ssgl_ipv4_is_valid_host_addr(uint32_t ipaddr)
{
	uint32_t h = ntohl(ipaddr);
	uint8_t first = (uint8_t) (h >> 24);

	if (first == 0 || first >= 224)
		return 0;
	return 1;
}

int ssgl_ipv4_is_loopback(uint32_t ipaddr)
{
	return (ntohl(ipaddr) >> 24) == 127;
}

int ssgl_ipv4_is_link_local(uint32_t ipaddr)
{
	return (ntohl(ipaddr) & 0xffff0000u) == 0xa9fe0000u;
}

int ssgl_ipv4_same_subnet(uint32_t a, uint32_t b, uint32_t netmask)
{
	return netmask != 0 && (a & netmask) == (b & netmask);
}

int ssgl_ipv4_is_local_host_addr(uint32_t ipaddr,
				const struct ssgl_ipv4_iface *local_ifaces,
				int nlocal_ifaces)
{
	int i;

	if (ssgl_ipv4_is_loopback(ipaddr))
		return 1;
	if (!local_ifaces)
		return 0;
	for (i = 0; i < nlocal_ifaces; i++) {
		if (local_ifaces[i].ipaddr == ipaddr)
			return 1;
	}
	return 0;
}

static int addr_in_array(uint32_t ip, const uint32_t *arr, int n)
{
	int i;

	if (!arr)
		return 0;
	for (i = 0; i < n; i++) {
		if (arr[i] == ip)
			return 1;
	}
	return 0;
}

static void append_unique_addr(uint32_t *out, int *count, int max_out,
				uint32_t ip, int allow_loopback)
{
	if (*count >= max_out)
		return;
	if (!ssgl_ipv4_is_valid_host_addr(ip))
		return;
	if (!allow_loopback && ssgl_ipv4_is_loopback(ip))
		return;
	if (addr_in_array(ip, out, *count))
		return;
	out[*count] = ip;
	(*count)++;
}

int ssgl_get_local_ipv4_ifaces(struct ssgl_ipv4_iface *ifaces, int max_ifaces)
{
#ifdef __EMSCRIPTEN__
	(void) ifaces;
	(void) max_ifaces;
	return 0;
#else
	struct ifaddrs *ifaddr, *a;
	int count = 0;
	int pass;

	if (!ifaces || max_ifaces <= 0)
		return 0;

	if (getifaddrs(&ifaddr) < 0)
		return -1;

	/* Pass 0 collects regular unicast addresses; pass 1 collects link-local
	 * addresses so LAN/WAN/VPN interfaces win if max_ifaces is reached.
	 */
	for (pass = 0; pass < 2 && count < max_ifaces; pass++) {
		for (a = ifaddr; a && count < max_ifaces; a = a->ifa_next) {
			uint32_t ip, netmask = 0;
			int i, duplicate = 0;

			if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET)
				continue;
			if (!(a->ifa_flags & IFF_UP) || (a->ifa_flags & IFF_LOOPBACK))
				continue;

			ip = ((struct sockaddr_in *) a->ifa_addr)->sin_addr.s_addr;
			if (!ssgl_ipv4_is_valid_host_addr(ip) || ssgl_ipv4_is_loopback(ip))
				continue;
			if (pass == 0 && ssgl_ipv4_is_link_local(ip))
				continue;
			if (pass == 1 && !ssgl_ipv4_is_link_local(ip))
				continue;

			for (i = 0; i < count; i++) {
				if (ifaces[i].ipaddr == ip) {
					duplicate = 1;
					break;
				}
			}
			if (duplicate)
				continue;

			if (a->ifa_netmask && a->ifa_netmask->sa_family == AF_INET)
				netmask = ((struct sockaddr_in *) a->ifa_netmask)->sin_addr.s_addr;

			ifaces[count].ipaddr = ip;
			ifaces[count].netmask = netmask;
			count++;
		}
	}
	freeifaddrs(ifaddr);
	return count;
#endif
}

int ssgl_get_local_ipv4_addrs(uint32_t *addrs, int max_addrs)
{
	struct ssgl_ipv4_iface ifaces[SSGL_MAX_POOL_ADDRS];
	int limit, n, i;

	if (!addrs || max_addrs <= 0)
		return 0;

	limit = max_addrs < SSGL_MAX_POOL_ADDRS ? max_addrs : SSGL_MAX_POOL_ADDRS;
	n = ssgl_get_local_ipv4_ifaces(ifaces, limit);
	if (n <= 0) {
		addrs[0] = htonl(INADDR_LOOPBACK);
		return 1;
	}
	for (i = 0; i < n; i++)
		addrs[i] = ifaces[i].ipaddr;
	return n;
}

int ssgl_resolve_bind_ipv4(const char *spec, uint32_t *out_ipaddr)
{
	struct in_addr addr;

	if (!spec || !spec[0] || !out_ipaddr)
		return -1;

	if (inet_pton(AF_INET, spec, &addr) == 1) {
		if (!ssgl_ipv4_is_valid_host_addr(addr.s_addr))
			return -1;
		*out_ipaddr = addr.s_addr;
		return 0;
	}

#ifndef __EMSCRIPTEN__
	{
		struct ifaddrs *ifaddr, *a;

		if (getifaddrs(&ifaddr) < 0)
			return -1;
		for (a = ifaddr; a; a = a->ifa_next) {
			uint32_t ip;

			if (!a->ifa_name || strcmp(a->ifa_name, spec) != 0)
				continue;
			if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET)
				continue;
			if (!(a->ifa_flags & IFF_UP))
				continue;
			ip = ((struct sockaddr_in *) a->ifa_addr)->sin_addr.s_addr;
			if (!ssgl_ipv4_is_valid_host_addr(ip))
				continue;
			*out_ipaddr = ip;
			freeifaddrs(ifaddr);
			return 0;
		}
		freeifaddrs(ifaddr);
	}
#endif
	return -1;
}

int ssgl_rank_addrs_for_client(uint32_t *out_addrs, int max_out,
				const uint32_t *server_addrs, int nserver_addrs,
				uint32_t server_real_ip, int same_host_as_lobby,
				uint32_t client_peer_ip, uint32_t lobby_local_ip,
				uint32_t lobby_local_netmask)
{
	int count = 0;
	int i, pass;
	int client_is_loopback;

	if (!out_addrs || max_out <= 0)
		return 0;
	if (!server_addrs)
		nserver_addrs = 0;

	client_is_loopback = ssgl_ipv4_is_loopback(client_peer_ip) ||
				ssgl_ipv4_is_loopback(lobby_local_ip);

	/* 1. Same host as lobby: prefer the interface IP the client connected to,
	 * unless the server advertised an explicit subset that excludes it.
	 */
	if (same_host_as_lobby && ssgl_ipv4_is_valid_host_addr(lobby_local_ip) &&
		(nserver_addrs <= 0 ||
		addr_in_array(lobby_local_ip, server_addrs, nserver_addrs) ||
		ssgl_ipv4_is_loopback(lobby_local_ip))) {
		append_unique_addr(out_addrs, &count, max_out,
				lobby_local_ip, client_is_loopback);
	}

	/* 2. Addresses sharing the client's/lobby's subnet (non-link-local first). */
	if (lobby_local_netmask != 0) {
		for (pass = 0; pass < 2; pass++) {
			for (i = 0; i < nserver_addrs; i++) {
				uint32_t ip = server_addrs[i];
				int ll = ssgl_ipv4_is_link_local(ip);

				if (pass == 0 && ll)
					continue;
				if (pass == 1 && !ll)
					continue;
				if (ssgl_ipv4_same_subnet(ip, client_peer_ip, lobby_local_netmask) ||
					ssgl_ipv4_same_subnet(ip, lobby_local_ip, lobby_local_netmask)) {
					append_unique_addr(out_addrs, &count, max_out, ip, 0);
				}
			}
			if (ssgl_ipv4_is_valid_host_addr(server_real_ip)) {
				int ll = ssgl_ipv4_is_link_local(server_real_ip);

				if ((pass == 0 && !ll) || (pass == 1 && ll)) {
					if (ssgl_ipv4_same_subnet(server_real_ip, client_peer_ip,
								lobby_local_netmask) ||
						ssgl_ipv4_same_subnet(server_real_ip, lobby_local_ip,
								lobby_local_netmask)) {
						append_unique_addr(out_addrs, &count, max_out,
								server_real_ip, 0);
					}
				}
			}
		}
	}

	/* 3. Observed source IP (helps when the game server is behind NAT). */
	if (!ssgl_ipv4_is_link_local(server_real_ip))
		append_unique_addr(out_addrs, &count, max_out, server_real_ip, 0);

	/* 4. Remaining non-link-local server addresses. */
	for (i = 0; i < nserver_addrs; i++) {
		if (!ssgl_ipv4_is_link_local(server_addrs[i]))
			append_unique_addr(out_addrs, &count, max_out, server_addrs[i], 0);
	}

	/* 5. Remaining link-local addresses. */
	for (i = 0; i < nserver_addrs; i++) {
		if (ssgl_ipv4_is_link_local(server_addrs[i]))
			append_unique_addr(out_addrs, &count, max_out, server_addrs[i], 0);
	}
	if (ssgl_ipv4_is_link_local(server_real_ip))
		append_unique_addr(out_addrs, &count, max_out, server_real_ip, 0);

	/* 6. Loopback fallback for local clients or offline single-host setups. */
	if (same_host_as_lobby && client_is_loopback)
		append_unique_addr(out_addrs, &count, max_out, htonl(INADDR_LOOPBACK), 1);

	if (count == 0) {
		for (i = 0; i < nserver_addrs; i++)
			append_unique_addr(out_addrs, &count, max_out, server_addrs[i], 1);
		append_unique_addr(out_addrs, &count, max_out, server_real_ip, 1);
	}

	return count;
}

static int is_client_own_ip(uint32_t ip, const struct ssgl_ipv4_iface *client_ifaces,
				int nclient_ifaces)
{
	int i;

	if (!client_ifaces)
		return 0;
	for (i = 0; i < nclient_ifaces; i++) {
		if (client_ifaces[i].ipaddr == ip)
			return 1;
	}
	return 0;
}

static int is_on_client_subnet(uint32_t ip, const struct ssgl_ipv4_iface *client_ifaces,
				int nclient_ifaces)
{
	int i;

	if (!client_ifaces)
		return 0;
	for (i = 0; i < nclient_ifaces; i++) {
		if (ssgl_ipv4_same_subnet(ip, client_ifaces[i].ipaddr, client_ifaces[i].netmask))
			return 1;
	}
	return 0;
}

int ssgl_build_connect_candidates(uint32_t *out_addrs, int max_out,
				const uint32_t *server_addrs, int nserver_addrs,
				uint32_t server_ipaddr, uint32_t server_real_ip,
				int same_host_as_lobby, uint32_t lobby_peer_ip,
				const struct ssgl_ipv4_iface *client_ifaces,
				int nclient_ifaces)
{
	uint32_t pool[SSGL_MAX_POOL_ADDRS];
	int pool_count = 0;
	int count = 0;
	int i, pass;
	int lobby_is_local, server_is_local_to_client;

	if (!out_addrs || max_out <= 0)
		return 0;
	if (!server_addrs)
		nserver_addrs = 0;
	if (!client_ifaces)
		nclient_ifaces = 0;

	/* Gather server-provided addresses in server-ranked order, keeping
	 * loopback entries for the final fallback pass.
	 */
	append_unique_addr(pool, &pool_count, SSGL_MAX_POOL_ADDRS, server_ipaddr, 1);
	for (i = 0; i < nserver_addrs; i++)
		append_unique_addr(pool, &pool_count, SSGL_MAX_POOL_ADDRS, server_addrs[i], 1);
	append_unique_addr(pool, &pool_count, SSGL_MAX_POOL_ADDRS, server_real_ip, 1);

	lobby_is_local = ssgl_ipv4_is_valid_host_addr(lobby_peer_ip) &&
			ssgl_ipv4_is_local_host_addr(lobby_peer_ip, client_ifaces, nclient_ifaces);
	server_is_local_to_client = same_host_as_lobby && lobby_is_local;

	/* 1. Co-located server: try the exact IP used to reach the lobby first. */
	if (same_host_as_lobby && ssgl_ipv4_is_valid_host_addr(lobby_peer_ip)) {
		append_unique_addr(out_addrs, &count, max_out, lobby_peer_ip,
				ssgl_ipv4_is_loopback(lobby_peer_ip));
	}

	/* 2. Directly-connected client subnets, excluding our own exact IPs to
	 * avoid colliding with identical virtual bridges (e.g. docker0/virbr0).
	 */
	for (pass = 0; pass < 2; pass++) {
		for (i = 0; i < pool_count; i++) {
			uint32_t ip = pool[i];
			int ll = ssgl_ipv4_is_link_local(ip);

			if (pass == 0 && ll)
				continue;
			if (pass == 1 && !ll)
				continue;
			if (is_client_own_ip(ip, client_ifaces, nclient_ifaces))
				continue;
			if (is_on_client_subnet(ip, client_ifaces, nclient_ifaces))
				append_unique_addr(out_addrs, &count, max_out, ip, 0);
		}
	}

	/* 3. Remaining non-loopback candidates that are not our own exact IPs. */
	for (pass = 0; pass < 2; pass++) {
		for (i = 0; i < pool_count; i++) {
			uint32_t ip = pool[i];
			int ll = ssgl_ipv4_is_link_local(ip);

			if (pass == 0 && ll)
				continue;
			if (pass == 1 && !ll)
				continue;
			if (is_client_own_ip(ip, client_ifaces, nclient_ifaces))
				continue;
			append_unique_addr(out_addrs, &count, max_out, ip, 0);
		}
	}

	/* 4. Deprioritized non-loopback candidates matching our own exact IPs,
	 * kept so a client and server sharing a host with a remote lobby still connect.
	 */
	for (pass = 0; pass < 2; pass++) {
		for (i = 0; i < pool_count; i++) {
			uint32_t ip = pool[i];
			int ll = ssgl_ipv4_is_link_local(ip);

			if (pass == 0 && ll)
				continue;
			if (pass == 1 && !ll)
				continue;
			if (is_client_own_ip(ip, client_ifaces, nclient_ifaces))
				append_unique_addr(out_addrs, &count, max_out, ip, 0);
		}
	}

	/* 5. Loopback fallback. */
	if (server_is_local_to_client)
		append_unique_addr(out_addrs, &count, max_out, htonl(INADDR_LOOPBACK), 1);

	if (count == 0) {
		for (i = 0; i < pool_count; i++)
			append_unique_addr(out_addrs, &count, max_out, pool[i], 1);
	}

	return count;
}

/* Dual-stack IPv4/IPv6 implementation. */

static int ipv6_is_v4mapped(const uint8_t bytes[16])
{
	int i;

	for (i = 0; i < 10; i++) {
		if (bytes[i] != 0)
			return 0;
	}
	return bytes[10] == 0xff && bytes[11] == 0xff;
}

static int ipv6_is_all_zeroes(const uint8_t bytes[16])
{
	int i;

	for (i = 0; i < 16; i++) {
		if (bytes[i] != 0)
			return 0;
	}
	return 1;
}

static void make_loopback_ipaddr(struct ssgl_ipaddr *out, uint8_t family)
{
	memset(out, 0, sizeof(*out));
	if (family == SSGL_AF_IPV6) {
		out->family = SSGL_AF_IPV6;
		out->addr[15] = 1;
	} else {
		uint32_t lo = htonl(INADDR_LOOPBACK);

		out->family = SSGL_AF_IPV4;
		memcpy(out->addr, &lo, 4);
	}
}

void ssgl_ipaddr_from_ipv4(struct ssgl_ipaddr *out, uint32_t ipv4_net)
{
	if (!out)
		return;
	memset(out, 0, sizeof(*out));
	if (ipv4_net != 0) {
		out->family = SSGL_AF_IPV4;
		memcpy(out->addr, &ipv4_net, 4);
	}
}

int ssgl_ipaddr_to_ipv4(const struct ssgl_ipaddr *a, uint32_t *out_ipv4_net)
{
	if (!a || !out_ipv4_net || a->family != SSGL_AF_IPV4)
		return -1;
	memcpy(out_ipv4_net, a->addr, 4);
	return 0;
}

int ssgl_ipaddr_from_sockaddr(const struct sockaddr *sa,
				struct ssgl_ipaddr *out,
				uint16_t *out_port,
				uint32_t *out_scope_id)
{
	if (!sa || !out)
		return -1;

	memset(out, 0, sizeof(*out));
	if (out_port)
		*out_port = 0;
	if (out_scope_id)
		*out_scope_id = 0;

	if (sa->sa_family == AF_INET) {
		const struct sockaddr_in *sin = (const struct sockaddr_in *) sa;

		out->family = SSGL_AF_IPV4;
		memcpy(out->addr, &sin->sin_addr.s_addr, 4);
		if (out_port)
			*out_port = ntohs(sin->sin_port);
		return 0;
	}
	if (sa->sa_family == AF_INET6) {
		const struct sockaddr_in6 *sin6 = (const struct sockaddr_in6 *) sa;

		if (out_port)
			*out_port = ntohs(sin6->sin6_port);
		if (ipv6_is_v4mapped(sin6->sin6_addr.s6_addr)) {
			out->family = SSGL_AF_IPV4;
			memcpy(out->addr, sin6->sin6_addr.s6_addr + 12, 4);
			return 0;
		}
		out->family = SSGL_AF_IPV6;
		memcpy(out->addr, sin6->sin6_addr.s6_addr, 16);
		if (out_scope_id)
			*out_scope_id = sin6->sin6_scope_id;
		return 0;
	}
	return -1;
}

int ssgl_ipaddr_to_sockaddr(const struct ssgl_ipaddr *a, uint16_t port,
				uint32_t scope_id, struct sockaddr_storage *out,
				socklen_t *out_len)
{
	if (!a || !out || !out_len)
		return -1;

	memset(out, 0, sizeof(*out));
	if (a->family == SSGL_AF_IPV4) {
		struct sockaddr_in *sin = (struct sockaddr_in *) out;

		sin->sin_family = AF_INET;
		memcpy(&sin->sin_addr.s_addr, a->addr, 4);
		sin->sin_port = htons(port);
		*out_len = sizeof(*sin);
		return 0;
	}
	if (a->family == SSGL_AF_IPV6) {
		struct sockaddr_in6 *sin6 = (struct sockaddr_in6 *) out;

		sin6->sin6_family = AF_INET6;
		memcpy(sin6->sin6_addr.s6_addr, a->addr, 16);
		sin6->sin6_port = htons(port);
		sin6->sin6_scope_id = ssgl_ipaddr_is_link_local(a) ? scope_id : 0;
		*out_len = sizeof(*sin6);
		return 0;
	}
	return -1;
}

int ssgl_ipaddr_equal(const struct ssgl_ipaddr *a, const struct ssgl_ipaddr *b)
{
	if (!a || !b)
		return 0;
	if (a->family != b->family)
		return 0;
	if (a->family == SSGL_AF_NONE)
		return 1;
	if (a->family == SSGL_AF_IPV4)
		return memcmp(a->addr, b->addr, 4) == 0;
	if (a->family == SSGL_AF_IPV6)
		return memcmp(a->addr, b->addr, 16) == 0;
	return 0;
}

int ssgl_ipaddr_is_valid_host(const struct ssgl_ipaddr *a)
{
	if (!a)
		return 0;
	if (a->family == SSGL_AF_IPV4) {
		uint32_t ip4;

		memcpy(&ip4, a->addr, 4);
		return ssgl_ipv4_is_valid_host_addr(ip4);
	}
	if (a->family == SSGL_AF_IPV6) {
		if (ipv6_is_all_zeroes(a->addr))
			return 0;
		if (a->addr[0] == 0xff)
			return 0;
		if (ipv6_is_v4mapped(a->addr))
			return 0;
		return 1;
	}
	return 0;
}

int ssgl_ipaddr_is_loopback(const struct ssgl_ipaddr *a)
{
	int i;

	if (!a)
		return 0;
	if (a->family == SSGL_AF_IPV4)
		return a->addr[0] == 127;
	if (a->family == SSGL_AF_IPV6) {
		for (i = 0; i < 15; i++) {
			if (a->addr[i] != 0)
				return 0;
		}
		return a->addr[15] == 1;
	}
	return 0;
}

int ssgl_ipaddr_is_link_local(const struct ssgl_ipaddr *a)
{
	if (!a)
		return 0;
	if (a->family == SSGL_AF_IPV4)
		return a->addr[0] == 169 && a->addr[1] == 254;
	if (a->family == SSGL_AF_IPV6)
		return a->addr[0] == 0xfe && (a->addr[1] & 0xc0) == 0x80;
	return 0;
}

int ssgl_ipaddr_same_subnet(const struct ssgl_ipaddr *a,
				const struct ssgl_ipaddr *b,
				const struct ssgl_ipaddr *netmask)
{
	int len, i, nonzero = 0;

	if (!a || !b || !netmask)
		return 0;
	if (a->family != b->family || a->family != netmask->family)
		return 0;
	if (a->family == SSGL_AF_IPV4)
		len = 4;
	else if (a->family == SSGL_AF_IPV6)
		len = 16;
	else
		return 0;

	for (i = 0; i < len; i++) {
		if (netmask->addr[i] != 0)
			nonzero = 1;
		if ((a->addr[i] & netmask->addr[i]) != (b->addr[i] & netmask->addr[i]))
			return 0;
	}
	return nonzero;
}

int ssgl_ipaddr_is_local_host(const struct ssgl_ipaddr *a,
				const struct ssgl_iface *local_ifaces,
				int nlocal_ifaces)
{
	int i;

	if (!a)
		return 0;
	if (ssgl_ipaddr_is_loopback(a))
		return 1;
	if (!local_ifaces)
		return 0;
	for (i = 0; i < nlocal_ifaces; i++) {
		if (ssgl_ipaddr_equal(a, &local_ifaces[i].addr))
			return 1;
	}
	return 0;
}

int ssgl_ipaddr_to_str(const struct ssgl_ipaddr *a, char *buf, size_t buflen)
{
	if (!a || !buf || buflen == 0)
		return -1;
	if (a->family == SSGL_AF_IPV4) {
		if (!inet_ntop(AF_INET, a->addr, buf, (socklen_t) buflen))
			return -1;
		return 0;
	}
	if (a->family == SSGL_AF_IPV6) {
		if (!inet_ntop(AF_INET6, a->addr, buf, (socklen_t) buflen))
			return -1;
		return 0;
	}
	return -1;
}

int ssgl_ipaddr_to_hostport(const struct ssgl_ipaddr *a, uint16_t port,
				char *buf, size_t buflen)
{
	char ip_str[INET6_ADDRSTRLEN];
	int rc;

	if (!a || !buf || buflen == 0)
		return -1;
	if (ssgl_ipaddr_to_str(a, ip_str, sizeof(ip_str)) != 0)
		return -1;
	if (a->family == SSGL_AF_IPV6)
		rc = snprintf(buf, buflen, "[%s]:%u", ip_str, (unsigned int) port);
	else
		rc = snprintf(buf, buflen, "%s:%u", ip_str, (unsigned int) port);
	if (rc < 0 || (size_t) rc >= buflen)
		return -1;
	return 0;
}

int ssgl_ipaddr_from_str(const char *s, struct ssgl_ipaddr *out)
{
	char buf[INET6_ADDRSTRLEN + 4];
	const char *str = s;
	struct in_addr a4;
	struct in6_addr a6;

	if (!s || !s[0] || !out)
		return -1;

	memset(out, 0, sizeof(*out));
	if (s[0] == '[') {
		const char *end = strchr(s + 1, ']');
		size_t len;

		if (!end || end[1] != '\0')
			return -1;
		len = (size_t) (end - (s + 1));
		if (len == 0 || len >= sizeof(buf))
			return -1;
		memcpy(buf, s + 1, len);
		buf[len] = '\0';
		str = buf;
	}

	if (inet_pton(AF_INET, str, &a4) == 1) {
		ssgl_ipaddr_from_ipv4(out, a4.s_addr);
		return ssgl_ipaddr_is_valid_host(out) ? 0 : -1;
	}
	if (inet_pton(AF_INET6, str, &a6) == 1) {
		if (ipv6_is_v4mapped(a6.s6_addr)) {
			out->family = SSGL_AF_IPV4;
			memcpy(out->addr, a6.s6_addr + 12, 4);
		} else {
			out->family = SSGL_AF_IPV6;
			memcpy(out->addr, a6.s6_addr, 16);
		}
		return ssgl_ipaddr_is_valid_host(out) ? 0 : -1;
	}
	return -1;
}

static void netmask_from_sockaddr(const struct sockaddr *sa, struct ssgl_ipaddr *out)
{
	memset(out, 0, sizeof(*out));
	if (!sa)
		return;
	if (sa->sa_family == AF_INET) {
		const struct sockaddr_in *sin = (const struct sockaddr_in *) sa;

		out->family = SSGL_AF_IPV4;
		memcpy(out->addr, &sin->sin_addr.s_addr, 4);
	} else if (sa->sa_family == AF_INET6) {
		const struct sockaddr_in6 *sin6 = (const struct sockaddr_in6 *) sa;

		out->family = SSGL_AF_IPV6;
		memcpy(out->addr, sin6->sin6_addr.s6_addr, 16);
	}
}

int ssgl_get_local_ifaces(struct ssgl_iface *ifaces, int max_ifaces,
				int include_ipv6_link_local)
{
#ifdef __EMSCRIPTEN__
	(void) ifaces;
	(void) max_ifaces;
	(void) include_ipv6_link_local;
	return 0;
#else
	struct ifaddrs *ifaddr, *a;
	int count = 0;
	int pass;

	if (!ifaces || max_ifaces <= 0)
		return 0;

	if (getifaddrs(&ifaddr) < 0)
		return -1;

	for (pass = 0; pass < 2 && count < max_ifaces; pass++) {
		for (a = ifaddr; a && count < max_ifaces; a = a->ifa_next) {
			struct ssgl_ipaddr addr, mask;
			uint32_t scope_id = 0;
			int i, ll, duplicate = 0;

			if (!a->ifa_addr)
				continue;
			if (a->ifa_addr->sa_family != AF_INET &&
				a->ifa_addr->sa_family != AF_INET6)
				continue;
			if (!(a->ifa_flags & IFF_UP) || (a->ifa_flags & IFF_LOOPBACK))
				continue;

			if (ssgl_ipaddr_from_sockaddr(a->ifa_addr, &addr,
							NULL, &scope_id) != 0)
				continue;
			if (!ssgl_ipaddr_is_valid_host(&addr) ||
				ssgl_ipaddr_is_loopback(&addr))
				continue;

			ll = ssgl_ipaddr_is_link_local(&addr);
			if (pass == 0 && ll)
				continue;
			if (pass == 1 && !ll)
				continue;
			if (ll && addr.family == SSGL_AF_IPV6 && !include_ipv6_link_local)
				continue;

			for (i = 0; i < count; i++) {
				if (ssgl_ipaddr_equal(&ifaces[i].addr, &addr)) {
					duplicate = 1;
					break;
				}
			}
			if (duplicate)
				continue;

			netmask_from_sockaddr(a->ifa_netmask, &mask);
			if (addr.family == SSGL_AF_IPV6 && scope_id == 0 && a->ifa_name)
				scope_id = (uint32_t) if_nametoindex(a->ifa_name);

			ifaces[count].addr = addr;
			ifaces[count].netmask = mask;
			ifaces[count].scope_id = scope_id;
			count++;
		}
	}
	freeifaddrs(ifaddr);
	return count;
#endif
}

int ssgl_get_local_addrs(struct ssgl_ipaddr *addrs, int max_addrs)
{
	struct ssgl_iface ifaces[SSGL_MAX_POOL_ADDRS];
	int limit, n, i;

	if (!addrs || max_addrs <= 0)
		return 0;

	limit = max_addrs < SSGL_MAX_POOL_ADDRS ? max_addrs : SSGL_MAX_POOL_ADDRS;
	n = ssgl_get_local_ifaces(ifaces, limit, 0);
	if (n > 0) {
		for (i = 0; i < n; i++)
			addrs[i] = ifaces[i].addr;
		return n;
	}

	make_loopback_ipaddr(&addrs[0], SSGL_AF_IPV4);
	n = 1;
#ifndef __EMSCRIPTEN__
	if (max_addrs >= 2) {
		struct ifaddrs *ifaddr, *a;

		if (getifaddrs(&ifaddr) == 0) {
			for (a = ifaddr; a; a = a->ifa_next) {
				struct ssgl_ipaddr addr;

				if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET6)
					continue;
				if (!(a->ifa_flags & IFF_UP) || !(a->ifa_flags & IFF_LOOPBACK))
					continue;
				if (ssgl_ipaddr_from_sockaddr(a->ifa_addr, &addr, NULL, NULL) == 0 &&
					ssgl_ipaddr_is_loopback(&addr)) {
					addrs[n++] = addr;
					break;
				}
			}
			freeifaddrs(ifaddr);
		}
	}
#endif
	return n;
}

int ssgl_resolve_bind_addr(const char *spec, struct ssgl_ipaddr *out_addr,
				uint32_t *out_scope_id)
{
	char buf[INET6_ADDRSTRLEN + 64];
	const char *percent, *str = spec;
	size_t len;
	uint32_t scope_id = 0;

	if (!spec || !spec[0] || !out_addr)
		return -1;

	if (out_scope_id)
		*out_scope_id = 0;

	if (spec[0] == '[') {
		const char *end = strchr(spec + 1, ']');

		if (!end || end[1] != '\0')
			return -1;
		len = (size_t) (end - (spec + 1));
		if (len == 0 || len >= sizeof(buf))
			return -1;
		memcpy(buf, spec + 1, len);
		buf[len] = '\0';
		str = buf;
	}

	percent = strchr(str, '%');
	if (percent) {
		char addr_part[INET6_ADDRSTRLEN + 4];
		const char *zone = percent + 1;

		len = (size_t) (percent - str);
		if (len == 0 || len >= sizeof(addr_part) || !zone[0])
			return -1;
		memcpy(addr_part, str, len);
		addr_part[len] = '\0';
#ifndef __EMSCRIPTEN__
		scope_id = (uint32_t) if_nametoindex(zone);
		if (scope_id == 0)
			return -1;
#else
		(void) zone;
		return -1;
#endif
		if (ssgl_ipaddr_from_str(addr_part, out_addr) != 0)
			return -1;
		if (out_addr->family != SSGL_AF_IPV6)
			return -1;
		if (out_scope_id)
			*out_scope_id = scope_id;
		return 0;
	}

	if (ssgl_ipaddr_from_str(str, out_addr) == 0)
		return 0;

#ifndef __EMSCRIPTEN__
	{
		struct ifaddrs *ifaddr, *a;
		int pass;

		if (getifaddrs(&ifaddr) < 0)
			return -1;
		/* Priority: non-ll IPv4, non-ll IPv6, ll IPv4, ll IPv6. */
		for (pass = 0; pass < 4; pass++) {
			for (a = ifaddr; a; a = a->ifa_next) {
				struct ssgl_ipaddr addr;
				uint32_t sc = 0;
				int ll;

				if (!a->ifa_name || strcmp(a->ifa_name, spec) != 0)
					continue;
				if (!a->ifa_addr)
					continue;
				if (!(a->ifa_flags & IFF_UP))
					continue;
				if (ssgl_ipaddr_from_sockaddr(a->ifa_addr, &addr,
								NULL, &sc) != 0)
					continue;
				if (!ssgl_ipaddr_is_valid_host(&addr))
					continue;
				ll = ssgl_ipaddr_is_link_local(&addr);
				if (pass == 0 && (addr.family != SSGL_AF_IPV4 || ll))
					continue;
				if (pass == 1 && (addr.family != SSGL_AF_IPV6 || ll))
					continue;
				if (pass == 2 && (addr.family != SSGL_AF_IPV4 || !ll))
					continue;
				if (pass == 3 && (addr.family != SSGL_AF_IPV6 || !ll))
					continue;
				if (addr.family == SSGL_AF_IPV6 && sc == 0)
					sc = (uint32_t) if_nametoindex(a->ifa_name);
				*out_addr = addr;
				if (out_scope_id)
					*out_scope_id = sc;
				freeifaddrs(ifaddr);
				return 0;
			}
		}
		freeifaddrs(ifaddr);
	}
#endif
	return -1;
}

static int ipaddr_in_array(const struct ssgl_ipaddr *ip,
				const struct ssgl_ipaddr *arr, int n)
{
	int i;

	if (!arr)
		return 0;
	for (i = 0; i < n; i++) {
		if (ssgl_ipaddr_equal(ip, &arr[i]))
			return 1;
	}
	return 0;
}

static void append_unique_ipaddr(struct ssgl_ipaddr *out, int *count, int max_out,
				const struct ssgl_ipaddr *ip, int allow_loopback)
{
	if (!ip || *count >= max_out)
		return;
	if (!ssgl_ipaddr_is_valid_host(ip))
		return;
	if (!allow_loopback && ssgl_ipaddr_is_loopback(ip))
		return;
	if (ipaddr_in_array(ip, out, *count))
		return;
	out[*count] = *ip;
	(*count)++;
}

int ssgl_rank_ipaddrs_for_client(struct ssgl_ipaddr *out_addrs, int max_out,
				const struct ssgl_ipaddr *server_addrs,
				int nserver_addrs,
				const struct ssgl_ipaddr *server_real_addr,
				int same_host_as_lobby,
				const struct ssgl_ipaddr *client_peer_addr,
				const struct ssgl_ipaddr *lobby_local_addr,
				const struct ssgl_ipaddr *lobby_local_netmask)
{
	int count = 0;
	int i, pass, fpass;
	int client_is_loopback;
	uint8_t client_family = SSGL_AF_NONE;

	if (!out_addrs || max_out <= 0)
		return 0;
	if (!server_addrs)
		nserver_addrs = 0;

	if (client_peer_addr && ssgl_ipaddr_is_valid_host(client_peer_addr))
		client_family = client_peer_addr->family;
	else if (lobby_local_addr && ssgl_ipaddr_is_valid_host(lobby_local_addr))
		client_family = lobby_local_addr->family;

	client_is_loopback = ssgl_ipaddr_is_loopback(client_peer_addr) ||
				ssgl_ipaddr_is_loopback(lobby_local_addr);

	/* 1. Same host as lobby: prefer the exact interface IP the client reached. */
	if (same_host_as_lobby && lobby_local_addr &&
		ssgl_ipaddr_is_valid_host(lobby_local_addr) &&
		(nserver_addrs <= 0 ||
		ipaddr_in_array(lobby_local_addr, server_addrs, nserver_addrs) ||
		ssgl_ipaddr_is_loopback(lobby_local_addr))) {
		append_unique_ipaddr(out_addrs, &count, max_out,
				lobby_local_addr, client_is_loopback);
	}

	/* 2. Addresses sharing the client's/lobby's subnet (non-link-local first). */
	if (lobby_local_netmask && lobby_local_netmask->family != SSGL_AF_NONE) {
		for (pass = 0; pass < 2; pass++) {
			for (i = 0; i < nserver_addrs; i++) {
				const struct ssgl_ipaddr *ip = &server_addrs[i];
				int ll = ssgl_ipaddr_is_link_local(ip);

				if (pass == 0 && ll)
					continue;
				if (pass == 1 && !ll)
					continue;
				if (ssgl_ipaddr_same_subnet(ip, client_peer_addr,
							lobby_local_netmask) ||
					ssgl_ipaddr_same_subnet(ip, lobby_local_addr,
							lobby_local_netmask)) {
					append_unique_ipaddr(out_addrs, &count, max_out, ip, 0);
				}
			}
			if (server_real_addr && ssgl_ipaddr_is_valid_host(server_real_addr)) {
				int ll = ssgl_ipaddr_is_link_local(server_real_addr);

				if ((pass == 0 && !ll) || (pass == 1 && ll)) {
					if (ssgl_ipaddr_same_subnet(server_real_addr,
								client_peer_addr,
								lobby_local_netmask) ||
						ssgl_ipaddr_same_subnet(server_real_addr,
								lobby_local_addr,
								lobby_local_netmask)) {
						append_unique_ipaddr(out_addrs, &count, max_out,
								server_real_addr, 0);
					}
				}
			}
		}
	}

	/* 3. Observed source address (helps when the game server is behind NAT). */
	if (server_real_addr && !ssgl_ipaddr_is_link_local(server_real_addr))
		append_unique_ipaddr(out_addrs, &count, max_out, server_real_addr, 0);

	/* 4. Remaining non-link-local server addresses, client family first. */
	for (fpass = 0; fpass < 2; fpass++) {
		if (fpass == 1 && client_family == SSGL_AF_NONE)
			break;
		for (i = 0; i < nserver_addrs; i++) {
			const struct ssgl_ipaddr *ip = &server_addrs[i];

			if (ssgl_ipaddr_is_link_local(ip))
				continue;
			if (client_family != SSGL_AF_NONE) {
				if (fpass == 0 && ip->family != client_family)
					continue;
				if (fpass == 1 && ip->family == client_family)
					continue;
			}
			append_unique_ipaddr(out_addrs, &count, max_out, ip, 0);
		}
	}

	/* 5. Remaining link-local addresses. */
	for (i = 0; i < nserver_addrs; i++) {
		if (ssgl_ipaddr_is_link_local(&server_addrs[i]))
			append_unique_ipaddr(out_addrs, &count, max_out,
					&server_addrs[i], 0);
	}
	if (server_real_addr && ssgl_ipaddr_is_link_local(server_real_addr))
		append_unique_ipaddr(out_addrs, &count, max_out, server_real_addr, 0);

	/* 6. Loopback fallback. */
	if (same_host_as_lobby && client_is_loopback) {
		struct ssgl_ipaddr lo;

		make_loopback_ipaddr(&lo, client_family);
		append_unique_ipaddr(out_addrs, &count, max_out, &lo, 1);
	}
	if (count == 0) {
		for (i = 0; i < nserver_addrs; i++)
			append_unique_ipaddr(out_addrs, &count, max_out,
					&server_addrs[i], 1);
		append_unique_ipaddr(out_addrs, &count, max_out, server_real_addr, 1);
	}

	return count;
}

static int is_client_own_ipaddr(const struct ssgl_ipaddr *ip,
				const struct ssgl_iface *client_ifaces,
				int nclient_ifaces)
{
	int i;

	if (!client_ifaces)
		return 0;
	for (i = 0; i < nclient_ifaces; i++) {
		if (ssgl_ipaddr_equal(ip, &client_ifaces[i].addr))
			return 1;
	}
	return 0;
}

static int is_on_client_ipaddr_subnet(const struct ssgl_ipaddr *ip,
				const struct ssgl_iface *client_ifaces,
				int nclient_ifaces)
{
	int i;

	if (!client_ifaces)
		return 0;
	for (i = 0; i < nclient_ifaces; i++) {
		if (ssgl_ipaddr_same_subnet(ip, &client_ifaces[i].addr,
					&client_ifaces[i].netmask))
			return 1;
	}
	return 0;
}

int ssgl_build_connect_ipaddr_candidates(struct ssgl_ipaddr *out_addrs, int max_out,
				const struct ssgl_ipaddr *server_addrs,
				int nserver_addrs,
				const struct ssgl_ipaddr *server_primary,
				const struct ssgl_ipaddr *server_real,
				int same_host_as_lobby,
				const struct ssgl_ipaddr *lobby_peer,
				const struct ssgl_iface *client_ifaces,
				int nclient_ifaces)
{
	struct ssgl_ipaddr pool[SSGL_MAX_POOL_ADDRS];
	int pool_count = 0;
	int count = 0;
	int i, pass, fpass;
	int lobby_is_local, server_is_local_to_client;
	uint8_t pref_family = SSGL_AF_NONE;

	if (!out_addrs || max_out <= 0)
		return 0;
	if (!server_addrs)
		nserver_addrs = 0;
	if (!client_ifaces)
		nclient_ifaces = 0;

	append_unique_ipaddr(pool, &pool_count, SSGL_MAX_POOL_ADDRS, server_primary, 1);
	for (i = 0; i < nserver_addrs; i++)
		append_unique_ipaddr(pool, &pool_count, SSGL_MAX_POOL_ADDRS,
				&server_addrs[i], 1);
	append_unique_ipaddr(pool, &pool_count, SSGL_MAX_POOL_ADDRS, server_real, 1);

	if (lobby_peer && ssgl_ipaddr_is_valid_host(lobby_peer))
		pref_family = lobby_peer->family;

	lobby_is_local = lobby_peer && ssgl_ipaddr_is_valid_host(lobby_peer) &&
			ssgl_ipaddr_is_local_host(lobby_peer, client_ifaces, nclient_ifaces);
	server_is_local_to_client = same_host_as_lobby && lobby_is_local;

	/* 1. Co-located server: try the exact IP used to reach the lobby first. */
	if (same_host_as_lobby && lobby_peer && ssgl_ipaddr_is_valid_host(lobby_peer)) {
		append_unique_ipaddr(out_addrs, &count, max_out, lobby_peer,
				ssgl_ipaddr_is_loopback(lobby_peer));
	}

	/* 2. Direct client-subnet matches excluding exact client-own IPs. */
	for (pass = 0; pass < 2; pass++) {
		for (fpass = 0; fpass < 2; fpass++) {
			if (fpass == 1 && pref_family == SSGL_AF_NONE)
				break;
			for (i = 0; i < pool_count; i++) {
				const struct ssgl_ipaddr *ip = &pool[i];
				int ll = ssgl_ipaddr_is_link_local(ip);

				if (pass == 0 && ll)
					continue;
				if (pass == 1 && !ll)
					continue;
				if (pref_family != SSGL_AF_NONE) {
					if (fpass == 0 && ip->family != pref_family)
						continue;
					if (fpass == 1 && ip->family == pref_family)
						continue;
				}
				if (is_client_own_ipaddr(ip, client_ifaces, nclient_ifaces))
					continue;
				if (is_on_client_ipaddr_subnet(ip, client_ifaces, nclient_ifaces))
					append_unique_ipaddr(out_addrs, &count, max_out, ip, 0);
			}
		}
	}

	/* 3. Remaining non-loopback, non-self candidates (server-ranked order). */
	for (pass = 0; pass < 2; pass++) {
		for (i = 0; i < pool_count; i++) {
			const struct ssgl_ipaddr *ip = &pool[i];
			int ll = ssgl_ipaddr_is_link_local(ip);

			if (pass == 0 && ll)
				continue;
			if (pass == 1 && !ll)
				continue;
			if (is_client_own_ipaddr(ip, client_ifaces, nclient_ifaces))
				continue;
			append_unique_ipaddr(out_addrs, &count, max_out, ip, 0);
		}
	}

	/* 4. Deprioritized non-loopback client-own IPs. */
	for (pass = 0; pass < 2; pass++) {
		for (i = 0; i < pool_count; i++) {
			const struct ssgl_ipaddr *ip = &pool[i];
			int ll = ssgl_ipaddr_is_link_local(ip);

			if (pass == 0 && ll)
				continue;
			if (pass == 1 && !ll)
				continue;
			if (is_client_own_ipaddr(ip, client_ifaces, nclient_ifaces))
				append_unique_ipaddr(out_addrs, &count, max_out, ip, 0);
		}
	}

	/* 5. Loopback fallback. */
	if (server_is_local_to_client) {
		struct ssgl_ipaddr lo;

		make_loopback_ipaddr(&lo, pref_family);
		append_unique_ipaddr(out_addrs, &count, max_out, &lo, 1);
	}
	if (count == 0) {
		for (i = 0; i < pool_count; i++)
			append_unique_ipaddr(out_addrs, &count, max_out, &pool[i], 1);
	}

	return count;
}
