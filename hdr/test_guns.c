/*
	Copyright (C) 2026 ChalkWalk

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
/* Whether guns take turns, and none shoots through its own ship; and what is made of a bad file. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "hdr_guns.h"

int main(void)
{
	const float ahead[3] = { 1000, 0, 0 }, astern[3] = { -1000, 0, 0 }, abeam[3] = { 0, 0, 1000 };
	char path[] = "/tmp/test_guns_XXXXXX";
	struct hdr_guns g;
	double t;
	FILE *f;
	int fd;

	fd = mkstemp(path);
	assert(fd >= 0);
	f = fdopen(fd, "w");
	assert(f);
	fprintf(f, "# two and one\n\nbeam 10 0 5\nmissile 1 2 3\nbeam 10 0 -5\nbeam 3 4\nbeam nan 0 0\ncannon 1 1 1\n");
	fclose(f);
	assert(hdr_guns_read(&g, path) == 3);
	unlink(path);
	assert(g.n == 3);
	assert(g.gun[1].kind == HDR_GUN_MISSILE && g.gun[1].pos[2] == 3.0f);
	assert(hdr_guns_pick(&g, HDR_GUN_BEAM, 0, ahead) == 0);
	assert(hdr_guns_pick(&g, HDR_GUN_BEAM, 1, ahead) == 2);
	assert(hdr_guns_pick(&g, HDR_GUN_BEAM, 4000000000u, ahead) == 0);
	assert(hdr_guns_pick(&g, HDR_GUN_BEAM, 0, astern) == -1);
	assert(hdr_guns_pick(&g, HDR_GUN_BEAM, 0, abeam) == -1);
	assert(hdr_guns_pick(&g, HDR_GUN_MISSILE, 7, NULL) == 1);
	assert(hdr_guns_pick(&g, HDR_GUN_TORPEDO, 7, ahead) == -1);

	assert(hdr_guns_read(&g, "/nonexistent/guns.txt") == 0 && g.n == 0);

	assert(hdr_guns_ease(0.0) == 1.0f && hdr_guns_ease(5.0) == 0.0f && hdr_guns_ease(-1.0) == 1.0f);
	for (t = 0.0; t < 2.0; t += 0.01)
		assert(hdr_guns_ease(t + 0.01) <= hdr_guns_ease(t));
	printf("%s: ok\n", __FILE__);
	return 0;
}
