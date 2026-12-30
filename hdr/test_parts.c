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
/* Tests hdr_parts.c: reading a model's moving parts, and where they are. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "hdr_parts.h"

static int failures;

static void check(int ok, const char *what)
{
	if (ok)
		return;
	fprintf(stderr, "hdr/test_parts.c: %s\n", what);
	failures++;
}

static int read_text(struct hdr_part *part, const char *text)
{
	char name[] = "/tmp/test-parts-XXXXXX";
	int n, fd = mkstemp(name);

	if (fd < 0 || write(fd, text, strlen(text)) != (ssize_t) strlen(text)) {
		perror(name);
		exit(1);
	}
	close(fd);
	n = hdr_parts_read(part, name);
	unlink(name);
	return n;
}

/* Where a point of the whole model is when part P has moved. */
static union vec3 moved(const struct hdr_part_place *p, float x, float y, float z)
{
	union vec3 v = { { x, y, z } };

	quat_rot_vec_self(&v, &p->turn);
	vec3_add_self(&v, &p->shift);
	return v;
}

static int near(union vec3 v, float x, float y, float z)
{
	return fabsf(v.v.x - x) < 1e-3f && fabsf(v.v.y - y) < 1e-3f && fabsf(v.v.z - z) < 1e-3f;
}

int main(void)
{
	struct hdr_part part[HDR_MAX_PARTS];
	struct hdr_part_place at[HDR_MAX_PARTS];
	struct hdr_drive drive[HDR_NDRIVERS];
	union vec3 pin, tip;
	int i;

	check(hdr_parts_read(part, "/nonexistent/parts.txt") == 0, "parts from no file");
	check(read_text(part, "turn a work - 0 0 0 0 0 1 0 90\nturn b work 1 0 0 0 0 0 1 0 90\n") == 0,
		"a part that rides on itself");
	check(read_text(part, "turn a work - 0 0 0 0 0 0 0 90\n") == 0, "a turn with no axis");
	check(read_text(part, "turn a nothing - 0 0 0 0 0 1 0 90\n") == 0, "an unknown driver");
	check(read_text(part, "ram a work - 0 0 0 0 0 1 0 1\n") == 0, "a ram that pushes nothing");

	check(read_text(part, "# a comment\n\n"
			"turn arm work - 1 0 0 0 0 1 0 90\n"
			"slide hand work 0 0 0 0 1 0 0 0 2 0.5 1\n"
			"ram barrel work 0 0 -2 0 3 2 0 0 0\n"
			"ram rod work 0 0 -2 0 3 2 0 0 1\n"
			"glow lamp work - 0 0 0 1 0 0 0.5 9\n"
			"heat fin heat - 0 0 0 1 0 0 800 1700\n") == 6, "six parts");
	check(part[4].driver == HDR_DRIVE_CHARGE, "a lamp that works is a charge");

	/* Not driven, all is as it was made, whatever the drivers say */
	for (i = 0; i < HDR_NDRIVERS; i++) {
		drive[i].at = 0.7f;
		drive[i].shown = 0.0f;
	}
	hdr_parts_place(part, 6, drive, at);
	for (i = 0; i < 6; i++)
		check(near(moved(&at[i], 3, 4, 5), 3, 4, 5), "a part that moved undriven");
	check(at[4].light == 1.0f && at[5].light == 0.0f, "light undriven");

	for (i = 0; i < HDR_NDRIVERS; i++) {
		drive[i].at = 1.0f;
		drive[i].shown = 1.0f;
	}
	hdr_parts_place(part, 6, drive, at);
	check(near(moved(&at[0], 3, 0, 0), 1, 2, 0), "the arm turns about its hinge");
	check(near(moved(&at[1], 3, 0, 0), 1, 4, 0), "the hand slides along the arm that has turned");
	/* The pin was at 3 0 0 on the arm: the rod's end goes with it, and the barrel only points at it */
	pin = moved(&at[0], 3, 0, 0);
	tip = moved(&at[3], 3, 0, 0);
	check(near(tip, pin.v.x, pin.v.y, pin.v.z), "the rod's end on its pin");
	check(near(moved(&at[2], 0, -2, 0), 0, -2, 0), "the barrel's foot stays");
	check(at[4].light == 9.0f && fabsf(at[5].light - 1700.0f) < 0.01f, "light driven");

	check(hdr_parts_charge(0.1).at == 1.0f && hdr_parts_charge(0.4).at < 0.05f, "a flash, then empty");
	check(hdr_parts_charge(5.0).at > 0.7f && hdr_parts_charge(5.0).shown == 1.0f, "full again");
	check(hdr_parts_charge(20.0).shown == 0.0f && hdr_parts_charge(-1.0).shown == 0.0f, "forgotten");
	if (failures)
		return 1;
	printf("hdr/test_parts.c: ok\n");
	return 0;
}
