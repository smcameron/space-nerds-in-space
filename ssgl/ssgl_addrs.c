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
