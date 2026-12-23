/*
	Copyright (C) 2026 Stephen M. Cameron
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
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#include "ssgl/ssgl_addrs.h"
#include "snis_net_transport.h"

static int total_tests = 0;
static int tests_failed = 0;

static uint32_t ip4(const char *s)
{
	struct in_addr a;

	if (inet_pton(AF_INET, s, &a) != 1) {
		fprintf(stderr, "invalid test IP '%s'\n", s);
		exit(1);
	}
	return a.s_addr;
}

static void check_int(const char *name, int got, int expected)
{
	total_tests++;
	if (got != expected) {
		fprintf(stderr, "FAIL %s: got %d, expected %d\n", name, got, expected);
		tests_failed++;
	}
}

static void check_addr_at(const char *name, const uint32_t *list, int n,
			int idx, const char *expected_str)
{
	char got_str[INET_ADDRSTRLEN];
	uint32_t expected = ip4(expected_str);

	total_tests++;
	if (idx >= n) {
		fprintf(stderr, "FAIL %s[%d]: index out of range (n=%d), expected %s\n",
			name, idx, n, expected_str);
		tests_failed++;
		return;
	}
	if (list[idx] != expected) {
		inet_ntop(AF_INET, &list[idx], got_str, sizeof(got_str));
		fprintf(stderr, "FAIL %s[%d]: got %s, expected %s\n",
			name, idx, got_str, expected_str);
		tests_failed++;
	}
}

static int list_contains(const uint32_t *list, int n, const char *ip_str)
{
	uint32_t target = ip4(ip_str);
	int i;

	for (i = 0; i < n; i++) {
		if (list[i] == target)
			return 1;
	}
	return 0;
}

static void test_helpers(void)
{
	struct ssgl_ipv4_iface locals[2];

	locals[0].ipaddr = ip4("192.168.50.10");
	locals[0].netmask = ip4("255.255.255.0");
	locals[1].ipaddr = ip4("10.0.0.5");
	locals[1].netmask = ip4("255.255.255.0");

	check_int("valid 0.0.0.0", ssgl_ipv4_is_valid_host_addr(ip4("0.0.0.0")), 0);
	check_int("valid 0.1.2.3", ssgl_ipv4_is_valid_host_addr(ip4("0.1.2.3")), 0);
	check_int("valid 127.0.0.1", ssgl_ipv4_is_valid_host_addr(ip4("127.0.0.1")), 1);
	check_int("valid 192.168.1.1", ssgl_ipv4_is_valid_host_addr(ip4("192.168.1.1")), 1);
	check_int("valid 224.0.0.1", ssgl_ipv4_is_valid_host_addr(ip4("224.0.0.1")), 0);
	check_int("valid 240.0.0.1", ssgl_ipv4_is_valid_host_addr(ip4("240.0.0.1")), 0);
	check_int("valid 255.255.255.255",
		ssgl_ipv4_is_valid_host_addr(ip4("255.255.255.255")), 0);

	check_int("loopback 127.0.0.1", ssgl_ipv4_is_loopback(ip4("127.0.0.1")), 1);
	check_int("loopback 127.1.2.3", ssgl_ipv4_is_loopback(ip4("127.1.2.3")), 1);
	check_int("loopback 10.0.0.1", ssgl_ipv4_is_loopback(ip4("10.0.0.1")), 0);

	check_int("link-local 169.254.1.2", ssgl_ipv4_is_link_local(ip4("169.254.1.2")), 1);
	check_int("link-local 169.255.1.2", ssgl_ipv4_is_link_local(ip4("169.255.1.2")), 0);

	check_int("same_subnet match",
		ssgl_ipv4_same_subnet(ip4("192.168.50.1"), ip4("192.168.50.99"),
				ip4("255.255.255.0")), 1);
	check_int("same_subnet mismatch",
		ssgl_ipv4_same_subnet(ip4("192.168.50.1"), ip4("192.168.60.1"),
				ip4("255.255.255.0")), 0);
	check_int("same_subnet zero mask",
		ssgl_ipv4_same_subnet(ip4("192.168.50.1"), ip4("192.168.50.1"), 0), 0);

	check_int("local_host loopback",
		ssgl_ipv4_is_local_host_addr(ip4("127.0.0.1"), locals, 2), 1);
	check_int("local_host listed",
		ssgl_ipv4_is_local_host_addr(ip4("192.168.50.10"), locals, 2), 1);
	check_int("local_host remote",
		ssgl_ipv4_is_local_host_addr(ip4("192.168.50.11"), locals, 2), 0);
	check_int("local_host NULL list",
		ssgl_ipv4_is_local_host_addr(ip4("192.168.50.10"), NULL, 0), 0);
}

static void test_local_addrs(void)
{
	uint32_t addrs[16];
	int n, i;

	n = ssgl_get_local_ipv4_addrs(addrs, 16);
	total_tests++;
	if (n < 1) {
		fprintf(stderr, "FAIL ssgl_get_local_ipv4_addrs returned %d\n", n);
		tests_failed++;
		return;
	}
	for (i = 0; i < n; i++)
		check_int("local addr valid", ssgl_ipv4_is_valid_host_addr(addrs[i]), 1);
}

static void test_rank_for_client(void)
{
	uint32_t srv[6], out[8];
	int n;

	/* 1. Co-located multi-homed host. */
	srv[0] = ip4("10.0.0.5");
	srv[1] = ip4("192.168.50.1");
	srv[2] = ip4("192.168.60.1");

	n = ssgl_rank_addrs_for_client(out, 8, srv, 3, ip4("127.0.0.1"), 1,
				ip4("192.168.50.25"), ip4("192.168.50.1"),
				ip4("255.255.255.0"));
	check_int("rank1 LAN count", n, 3);
	check_addr_at("rank1 LAN", out, n, 0, "192.168.50.1");
	check_int("rank1 LAN no loopback", list_contains(out, n, "127.0.0.1"), 0);

	n = ssgl_rank_addrs_for_client(out, 8, srv, 3, ip4("127.0.0.1"), 1,
				ip4("192.168.60.42"), ip4("192.168.60.1"),
				ip4("255.255.255.0"));
	check_int("rank1 Wi-Fi count", n, 3);
	check_addr_at("rank1 Wi-Fi", out, n, 0, "192.168.60.1");

	n = ssgl_rank_addrs_for_client(out, 8, srv, 3, ip4("127.0.0.1"), 1,
				ip4("127.0.0.1"), ip4("127.0.0.1"),
				ip4("255.0.0.0"));
	check_addr_at("rank1 local", out, n, 0, "127.0.0.1");

	/* 2. Co-located server bound to a single IP excluded from lobby_local_ip. */
	srv[0] = ip4("192.168.50.1");
	n = ssgl_rank_addrs_for_client(out, 8, srv, 1, ip4("127.0.0.1"), 1,
				ip4("10.0.0.99"), ip4("10.0.0.5"),
				ip4("255.255.255.0"));
	check_int("rank2 bound count", n, 1);
	check_addr_at("rank2 bound", out, n, 0, "192.168.50.1");
	check_int("rank2 no injected 10.0.0.5", list_contains(out, n, "10.0.0.5"), 0);

	/* 3. Separate multi-homed server sharing LAN subnet with client. */
	srv[0] = ip4("10.0.0.20");
	srv[1] = ip4("192.168.50.20");
	n = ssgl_rank_addrs_for_client(out, 8, srv, 2, ip4("10.0.0.20"), 0,
				ip4("192.168.50.99"), ip4("192.168.50.1"),
				ip4("255.255.255.0"));
	check_int("rank3 sep count", n, 2);
	check_addr_at("rank3 sep", out, n, 0, "192.168.50.20");
	check_addr_at("rank3 sep", out, n, 1, "10.0.0.20");

	/* 4. Server behind NAT: observed real_ip ranked ahead of private addr. */
	srv[0] = ip4("10.0.0.20");
	n = ssgl_rank_addrs_for_client(out, 8, srv, 1, ip4("203.0.113.42"), 0,
				ip4("198.51.100.7"), ip4("203.0.113.1"),
				ip4("255.255.255.0"));
	check_int("rank4 NAT count", n, 2);
	check_addr_at("rank4 NAT", out, n, 0, "203.0.113.42");
	check_addr_at("rank4 NAT", out, n, 1, "10.0.0.20");
	check_int("rank4 NAT no loopback", list_contains(out, n, "127.0.0.1"), 0);

	/* 5. Link-local last, invalid filtered, duplicates removed, max_out respected. */
	srv[0] = ip4("169.254.1.5");
	srv[1] = ip4("0.0.0.0");
	srv[2] = ip4("224.0.0.1");
	srv[3] = ip4("255.255.255.255");
	srv[4] = ip4("10.0.0.20");
	srv[5] = ip4("10.0.0.20");
	n = ssgl_rank_addrs_for_client(out, 8, srv, 6, ip4("192.168.50.20"), 0,
				ip4("198.51.100.7"), ip4("198.51.100.1"),
				ip4("255.255.255.0"));
	check_int("rank5 filter count", n, 3);
	check_addr_at("rank5 filter", out, n, 0, "192.168.50.20");
	check_addr_at("rank5 filter", out, n, 1, "10.0.0.20");
	check_addr_at("rank5 filter", out, n, 2, "169.254.1.5");

	n = ssgl_rank_addrs_for_client(out, 2, srv, 6, ip4("192.168.50.20"), 0,
				ip4("198.51.100.7"), ip4("198.51.100.1"),
				ip4("255.255.255.0"));
	check_int("rank5 max_out", n, 2);

	/* 6. Offline single-machine loopback-only fallback. */
	srv[0] = ip4("127.0.0.1");
	n = ssgl_rank_addrs_for_client(out, 8, srv, 1, ip4("127.0.0.1"), 1,
				ip4("127.0.0.1"), ip4("127.0.0.1"),
				ip4("255.0.0.0"));
	check_int("rank6 loopback count", n, 1);
	check_addr_at("rank6 loopback", out, n, 0, "127.0.0.1");
}

static void test_build_connect_candidates(void)
{
	struct ssgl_ipv4_iface client_ifaces[2];
	uint32_t srv[4], out[8];
	int n;

	client_ifaces[0].ipaddr = ip4("192.168.50.99");
	client_ifaces[0].netmask = ip4("255.255.255.0");
	client_ifaces[1].ipaddr = ip4("172.17.0.1");
	client_ifaces[1].netmask = ip4("255.255.0.0");

	/* 1. Co-located multi-homed LAN. */
	srv[0] = ip4("10.0.0.5");
	srv[1] = ip4("192.168.50.1");
	n = ssgl_build_connect_candidates(out, 8, srv, 2, ip4("10.0.0.5"), ip4("127.0.0.1"),
					1, ip4("192.168.50.1"), client_ifaces, 2);
	check_addr_at("cand1 LAN", out, n, 0, "192.168.50.1");

	/* 2. Co-located behind NAT: lobby peer IP comes first. */
	srv[0] = ip4("10.0.0.5");
	n = ssgl_build_connect_candidates(out, 8, srv, 1, ip4("10.0.0.5"), ip4("127.0.0.1"),
					1, ip4("203.0.113.7"), client_ifaces, 2);
	check_addr_at("cand2 NAT", out, n, 0, "203.0.113.7");
	check_addr_at("cand2 NAT", out, n, 1, "10.0.0.5");

	/* 3. Distributed server + routed lobby: client promotes direct subnet. */
	srv[0] = ip4("10.0.0.20");
	srv[1] = ip4("192.168.50.20");
	n = ssgl_build_connect_candidates(out, 8, srv, 2, ip4("10.0.0.20"), ip4("10.0.0.20"),
					0, ip4("198.51.100.1"), client_ifaces, 2);
	check_int("cand3 routed count", n, 2);
	check_addr_at("cand3 routed", out, n, 0, "192.168.50.20");
	check_addr_at("cand3 routed", out, n, 1, "10.0.0.20");

	/* 4. Docker self-collision trap: deprioritize exact client own IP. */
	srv[0] = ip4("172.17.0.1");
	srv[1] = ip4("192.168.50.20");
	n = ssgl_build_connect_candidates(out, 8, srv, 2, ip4("172.17.0.1"), ip4("172.17.0.1"),
					0, ip4("198.51.100.1"), client_ifaces, 2);
	check_int("cand4 docker count", n, 2);
	check_addr_at("cand4 docker", out, n, 0, "192.168.50.20");
	check_addr_at("cand4 docker", out, n, 1, "172.17.0.1");

	/* 5. Client and server co-located on Host 2 with remote lobby on Host 1. */
	client_ifaces[0].ipaddr = ip4("192.168.50.20");
	client_ifaces[0].netmask = ip4("255.255.255.0");
	srv[0] = ip4("192.168.50.20");
	n = ssgl_build_connect_candidates(out, 8, srv, 1, ip4("192.168.50.20"), ip4("192.168.50.20"),
					0, ip4("192.168.50.1"), client_ifaces, 1);
	check_int("cand5 self-kept count", n, 1);
	check_addr_at("cand5 self-kept", out, n, 0, "192.168.50.20");

	/* 6. Localhost single-machine. */
	srv[0] = ip4("10.0.0.5");
	n = ssgl_build_connect_candidates(out, 8, srv, 1, ip4("10.0.0.5"), ip4("127.0.0.1"),
					1, ip4("127.0.0.1"), client_ifaces, 1);
	check_addr_at("cand6 loopback", out, n, 0, "127.0.0.1");
}

static void test_staggered_connect(void)
{
	struct sockaddr_in sa;
	socklen_t salen = sizeof(sa);
	uint32_t addrs[2], connected = 0;
	char errmsg[128];
	char b = 'Z', got = 0;
	uint16_t port;
	int listen_fd, cli_fd, srv_fd, fl;

	check_int("stagger empty addrs",
		snis_net_connect_ipv4_addrs(addrs, 0, 1234, &connected,
					errmsg, sizeof(errmsg)),
		SNIS_NET_CONNECT_FAILED);
	check_int("stagger zero port",
		snis_net_connect_ipv4_addrs(addrs, 1, 0, &connected,
					errmsg, sizeof(errmsg)),
		SNIS_NET_CONNECT_FAILED);

	listen_fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	total_tests++;
	if (listen_fd < 0) {
		fprintf(stderr, "FAIL stagger socket() failed\n");
		tests_failed++;
		return;
	}
	memset(&sa, 0, sizeof(sa));
	sa.sin_family = AF_INET;
	sa.sin_addr.s_addr = ip4("127.0.0.1");
	sa.sin_port = 0;
	if (bind(listen_fd, (struct sockaddr *) &sa, sizeof(sa)) < 0 ||
		listen(listen_fd, 4) < 0 ||
		getsockname(listen_fd, (struct sockaddr *) &sa, &salen) < 0) {
		fprintf(stderr, "FAIL stagger listener setup failed\n");
		tests_failed++;
		close(listen_fd);
		return;
	}
	port = ntohs(sa.sin_port);

	/* 127.0.0.2 refuses immediately; 127.0.0.1 accepts. */
	addrs[0] = ip4("127.0.0.2");
	addrs[1] = ip4("127.0.0.1");
	cli_fd = snis_net_connect_ipv4_addrs(addrs, 2, port, &connected,
					errmsg, sizeof(errmsg));
	total_tests++;
	if (cli_fd < 0) {
		fprintf(stderr, "FAIL stagger failover connect failed: %s\n", errmsg);
		tests_failed++;
		close(listen_fd);
		return;
	}
	check_addr_at("stagger winner", &connected, 1, 0, "127.0.0.1");

	fl = fcntl(cli_fd, F_GETFL, 0);
	check_int("stagger blocking restored", (fl >= 0 && !(fl & O_NONBLOCK)), 1);

	srv_fd = accept(listen_fd, NULL, NULL);
	total_tests++;
	if (srv_fd < 0) {
		fprintf(stderr, "FAIL stagger accept() failed\n");
		tests_failed++;
	} else {
		check_int("stagger send byte", (int) write(cli_fd, &b, 1), 1);
		check_int("stagger recv byte", (int) read(srv_fd, &got, 1), 1);
		check_int("stagger byte match", (int) got, (int) b);
		close(srv_fd);
	}
	snis_net_close(cli_fd);

	/* Single unreachable candidate fails promptly. */
	cli_fd = snis_net_connect_ipv4_addrs(addrs, 1, port, &connected,
					errmsg, sizeof(errmsg));
	check_int("stagger refused fails", cli_fd, SNIS_NET_CONNECT_FAILED);

	close(listen_fd);
}

static void test_resolve_bind_ipv4(void)
{
	uint32_t addr = 0;

	check_int("bind valid 127.0.0.1",
		ssgl_resolve_bind_ipv4("127.0.0.1", &addr), 0);
	check_addr_at("bind valid 127.0.0.1", &addr, 1, 0, "127.0.0.1");

	check_int("bind valid 192.168.50.1",
		ssgl_resolve_bind_ipv4("192.168.50.1", &addr), 0);
	check_addr_at("bind valid 192.168.50.1", &addr, 1, 0, "192.168.50.1");

	check_int("bind empty", ssgl_resolve_bind_ipv4("", &addr), -1);
	check_int("bind 0.0.0.0", ssgl_resolve_bind_ipv4("0.0.0.0", &addr), -1);
	check_int("bind 255.255.255.255",
		ssgl_resolve_bind_ipv4("255.255.255.255", &addr), -1);
	check_int("bind 224.0.0.1", ssgl_resolve_bind_ipv4("224.0.0.1", &addr), -1);
	check_int("bind nonexistent iface",
		ssgl_resolve_bind_ipv4("no_such_iface_xyz99", &addr), -1);

	if (ssgl_resolve_bind_ipv4("lo", &addr) == 0)
		check_addr_at("bind lo", &addr, 1, 0, "127.0.0.1");
}

int main(void)
{
	test_helpers();
	test_local_addrs();
	test_rank_for_client();
	test_build_connect_candidates();
	test_staggered_connect();
	test_resolve_bind_ipv4();

	printf("test_ssgl_addrs: %d tests, %d failed\n", total_tests, tests_failed);
	return tests_failed ? 1 : 0;
}
