#ifndef NET_UTILS_H__
#define NET_UTILS_H__

#include <stdint.h>
#include <sys/socket.h>

/* Returns true if the address (in network byte order) is a private network */
int is_private_ip4_address(uint32_t address);

/* Returns 1 if remote_sa is loopback or on the same subnet as any local interface. */
int is_local_network(const struct sockaddr *remote_sa, int local_socket);

#endif
