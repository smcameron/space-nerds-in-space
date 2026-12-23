/*

Copyright (c) 2010 Stephen M. Cameron 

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
#include <string.h>
#include <stdint.h>
#include <pthread.h>
#include <arpa/inet.h>

#include "ssgl.h"
#include "ssgl_addrs.h"

#define DEFINE_SSGL_SANITIZE_GLOBALS
#include "ssgl_sanitize.h"

static void fill_trailing_zeroes(char *buf, int bufsize)
{
	int len;

	buf[bufsize - 1] = '\0';
	len = strlen(buf);
	if (bufsize - len > 0)
		memset(&buf[len], 0, bufsize - len);
}

int ssgl_sanitize_game_server_entry(struct ssgl_game_server *gs)
{
	int i;

	if (gs->nipaddrs > SSGL_MAX_IPADDRS)
		return -1;
	if (gs->ipaddr != 0 && !ssgl_ipv4_is_valid_host_addr(gs->ipaddr))
		return -1;
	for (i = 0; i < gs->nipaddrs; i++) {
		if (!ssgl_ipv4_is_valid_host_addr(gs->ipaddrs[i]))
			return -1;
	}
	for (i = gs->nipaddrs; i < SSGL_MAX_IPADDRS; i++)
		gs->ipaddrs[i] = 0;

	/* Make sure all the strings are null terminated and that the
	 * characters following the terminating NULL are also zeroed.
	 */

	fill_trailing_zeroes(gs->game_type, sizeof(gs->game_type));
	fill_trailing_zeroes(gs->game_instance, sizeof(gs->game_instance));
	fill_trailing_zeroes(gs->server_nickname, sizeof(gs->server_nickname));
	fill_trailing_zeroes(gs->protocol_version, sizeof(gs->protocol_version));
	fill_trailing_zeroes(gs->location, sizeof(gs->location));
	gs->nconnections = ntohl(gs->nconnections);
	gs->flags = ntohl(gs->flags);

	return 0;
}

