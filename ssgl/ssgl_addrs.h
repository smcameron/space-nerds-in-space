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

#include <stdint.h>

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

#endif
