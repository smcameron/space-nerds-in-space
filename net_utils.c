#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>

#include "net_utils.h"
#include "ssgl/ssgl_addrs.h"
#include "string-utils.h"

static const struct network_address {
	unsigned char bytes;
	union address {
		unsigned char c[4];
		uint32_t in_addr4;
	} addr;
} private_network_addr[] = {
	{ .bytes = 1, .addr = { .c = {10, 255, 255, 255 }, } },
	{ .bytes = 2, .addr = { .c = {192, 168, 255, 255 }, } },
	{ .bytes = 2, .addr = { .c = {172, 16, 255, 255 }, } },
	{ .bytes = 2, .addr = { .c = {172, 16, 255, 255 }, } },
	{ .bytes = 0, .addr = { .c = {  0, 0, 0, 0 }, } },
};

/* Returns true if the address (in network byte order) is a private network */
int is_private_ip4_address(uint32_t address)
{
	unsigned char *x = (unsigned char *) &address;

	for (int i = 0; private_network_addr[i].bytes != 0; i++)
		if (memcmp(x, &private_network_addr[i].addr.c, private_network_addr[i].bytes) == 0)
			return 1;
	return 0;
}

int is_local_network(const struct sockaddr *remote_sa, int local_socket)
{
	struct sockaddr_storage local_ss;
	struct ssgl_ipaddr remote_addr, local_addr;
	struct ssgl_iface ifaces[64];
	socklen_t namelen;
	uint16_t remote_port = 0, local_port = 0;
	char buf[INET6_ADDRSTRLEN + 16];
	int n, i;

	if (ssgl_ipaddr_from_sockaddr(remote_sa, &remote_addr, &remote_port, NULL) != 0) {
		fprintf(stderr, "remote socket: (unknown address family)\n");
		return 0;
	}
	if (ssgl_ipaddr_to_hostport(&remote_addr, remote_port, buf, sizeof(buf)) != 0)
		strlcpy(buf, "(unknown)", sizeof(buf));
	fprintf(stderr, "remote socket: %s\n", buf);

	namelen = sizeof(local_ss);
	memset(&local_ss, 0, sizeof(local_ss));
	if (getsockname(local_socket, (struct sockaddr *) &local_ss, &namelen) == 0 &&
		ssgl_ipaddr_from_sockaddr((struct sockaddr *) &local_ss,
					&local_addr, &local_port, NULL) == 0 &&
		ssgl_ipaddr_to_hostport(&local_addr, local_port, buf, sizeof(buf)) == 0) {
		fprintf(stderr, "local socket: %s\n", buf);
	}

	if (ssgl_ipaddr_is_loopback(&remote_addr)) {
		fprintf(stderr, "Same network (loopback).\n");
		return 1;
	}

	n = ssgl_get_local_ifaces(ifaces, 64, 1);
	if (n < 0) {
		fprintf(stderr, "Cannot get local hosts interface addresses\n");
		return 0;
	}
	for (i = 0; i < n; i++) {
		if (ssgl_ipaddr_same_subnet(&remote_addr, &ifaces[i].addr,
					&ifaces[i].netmask)) {
			fprintf(stderr, "Same network.\n");
			return 1;
		}
	}
	fprintf(stderr, "Different network.\n");
	return 0;
}

