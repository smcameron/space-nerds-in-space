#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netdb.h>
#include <string.h>

#include "ssgl.h"

static unsigned short sockaddr_port(const struct sockaddr *sa)
{
	if (sa->sa_family == AF_INET)
		return ((const struct sockaddr_in *) sa)->sin_port;
	if (sa->sa_family == AF_INET6)
		return ((const struct sockaddr_in6 *) sa)->sin6_port;
	return htons(2914);
}

unsigned short ssgl_get_gamelobby_port(char *proto)
{
	struct addrinfo hints;
	struct addrinfo *lobbyserverinfo;
	int rc;
	unsigned short port = -1;
	char *override_port;

	/* Allow overriding the port */
	override_port = getenv("SSGL_PORT");
	if (override_port) {
		rc = sscanf(override_port, "%hu", &port);
		if (rc == 1) {
			port = htons(port);
			return port;
		}
	}

	/* Find the gamelobby port */
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_UNSPEC;
	if (strcmp(proto, "udp") == 0) {
		hints.ai_socktype = SOCK_DGRAM;
		hints.ai_protocol = IPPROTO_UDP;
	} else {
		hints.ai_socktype = SOCK_STREAM;
		hints.ai_protocol = IPPROTO_TCP;
	}
	hints.ai_flags = 0;
	rc = getaddrinfo(NULL, GAMELOBBY_SERVICE_NAME, &hints, &lobbyserverinfo);
	if (rc == 0) {
		port = sockaddr_port(lobbyserverinfo->ai_addr);
		freeaddrinfo(lobbyserverinfo);
	} else {
		hints.ai_flags |= AI_NUMERICSERV;
		rc = getaddrinfo(NULL, GAMELOBBY_SERVICE_NUMBER_AS_STRING,
					&hints, &lobbyserverinfo);
		if (rc == 0) {
			port = sockaddr_port(lobbyserverinfo->ai_addr);
			freeaddrinfo(lobbyserverinfo);
		} else {
			port = htons(2914);
		}
	}
	return port;
}

