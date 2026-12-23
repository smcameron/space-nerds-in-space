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
#ifndef __SSGL_ADDRS_H__
#define __SSGL_ADDRS_H__

#include <stddef.h>
#include <stdint.h>
#include <sys/socket.h>

#define SSGL_AF_NONE 0
#define SSGL_AF_IPV4 4
#define SSGL_AF_IPV6 6

#pragma pack(1)
struct ssgl_ipaddr {
	uint8_t family;		/* SSGL_AF_NONE, SSGL_AF_IPV4, or SSGL_AF_IPV6 */
	uint8_t addr[16];	/* IPv4 in addr[0..3] (zero-padded); IPv6 in addr[0..15] */
};
#pragma pack()

struct ssgl_iface {
	struct ssgl_ipaddr addr;
	struct ssgl_ipaddr netmask;
	uint32_t scope_id;	/* interface index (for IPv6 link-local / multicast) */
};

struct ssgl_ipv4_iface {
	uint32_t ipaddr;	/* network byte order */
	uint32_t netmask;	/* network byte order */
};

int ssgl_ipv4_is_valid_host_addr(uint32_t ipaddr);
int ssgl_ipv4_is_loopback(uint32_t ipaddr);
int ssgl_ipv4_is_link_local(uint32_t ipaddr);
int ssgl_ipv4_same_subnet(uint32_t a, uint32_t b, uint32_t netmask);
int ssgl_ipv4_is_local_host_addr(uint32_t ipaddr,
				const struct ssgl_ipv4_iface *local_ifaces,
				int nlocal_ifaces);

int ssgl_get_local_ipv4_ifaces(struct ssgl_ipv4_iface *ifaces, int max_ifaces);
int ssgl_get_local_ipv4_addrs(uint32_t *addrs, int max_addrs);

/* Resolve an IPv4 address string or local interface name (e.g. "eth1", "lo")
 * to an IPv4 address in network byte order. Returns 0 on success, -1 on error.
 */
int ssgl_resolve_bind_ipv4(const char *spec, uint32_t *out_ipaddr);

int ssgl_rank_addrs_for_client(uint32_t *out_addrs, int max_out,
				const uint32_t *server_addrs, int nserver_addrs,
				uint32_t server_real_ip, int same_host_as_lobby,
				uint32_t client_peer_ip, uint32_t lobby_local_ip,
				uint32_t lobby_local_netmask);

int ssgl_build_connect_candidates(uint32_t *out_addrs, int max_out,
				const uint32_t *server_addrs, int nserver_addrs,
				uint32_t server_ipaddr, uint32_t server_real_ip,
				int same_host_as_lobby, uint32_t lobby_peer_ip,
				const struct ssgl_ipv4_iface *client_ifaces,
				int nclient_ifaces);

/* Dual-stack IPv4/IPv6 helpers. */
void ssgl_ipaddr_from_ipv4(struct ssgl_ipaddr *out, uint32_t ipv4_net);
int ssgl_ipaddr_to_ipv4(const struct ssgl_ipaddr *a, uint32_t *out_ipv4_net);
int ssgl_ipaddr_from_sockaddr(const struct sockaddr *sa,
				struct ssgl_ipaddr *out,
				uint16_t *out_port,
				uint32_t *out_scope_id);
int ssgl_ipaddr_to_sockaddr(const struct ssgl_ipaddr *a, uint16_t port,
				uint32_t scope_id, struct sockaddr_storage *out,
				socklen_t *out_len);
int ssgl_ipaddr_equal(const struct ssgl_ipaddr *a, const struct ssgl_ipaddr *b);
int ssgl_ipaddr_is_valid_host(const struct ssgl_ipaddr *a);
int ssgl_ipaddr_is_loopback(const struct ssgl_ipaddr *a);
int ssgl_ipaddr_is_link_local(const struct ssgl_ipaddr *a);
int ssgl_ipaddr_same_subnet(const struct ssgl_ipaddr *a,
				const struct ssgl_ipaddr *b,
				const struct ssgl_ipaddr *netmask);
int ssgl_ipaddr_is_local_host(const struct ssgl_ipaddr *a,
				const struct ssgl_iface *local_ifaces,
				int nlocal_ifaces);
int ssgl_ipaddr_to_str(const struct ssgl_ipaddr *a, char *buf, size_t buflen);
int ssgl_ipaddr_to_hostport(const struct ssgl_ipaddr *a, uint16_t port,
				char *buf, size_t buflen);
int ssgl_ipaddr_from_str(const char *s, struct ssgl_ipaddr *out);

int ssgl_get_local_ifaces(struct ssgl_iface *ifaces, int max_ifaces,
				int include_ipv6_link_local);
int ssgl_get_local_addrs(struct ssgl_ipaddr *addrs, int max_addrs);
int ssgl_resolve_bind_addr(const char *spec, struct ssgl_ipaddr *out_addr,
				uint32_t *out_scope_id);

int ssgl_rank_ipaddrs_for_client(struct ssgl_ipaddr *out_addrs, int max_out,
				const struct ssgl_ipaddr *server_addrs,
				int nserver_addrs,
				const struct ssgl_ipaddr *server_real_addr,
				int same_host_as_lobby,
				const struct ssgl_ipaddr *client_peer_addr,
				const struct ssgl_ipaddr *lobby_local_addr,
				const struct ssgl_ipaddr *lobby_local_netmask);

int ssgl_build_connect_ipaddr_candidates(struct ssgl_ipaddr *out_addrs, int max_out,
				const struct ssgl_ipaddr *server_addrs,
				int nserver_addrs,
				const struct ssgl_ipaddr *server_primary,
				const struct ssgl_ipaddr *server_real,
				int same_host_as_lobby,
				const struct ssgl_ipaddr *lobby_peer,
				const struct ssgl_iface *client_ifaces,
				int nclient_ifaces);

#endif
