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
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "arraysize.h"
#include "hdr_guns.h"

#define LEAST_AHEAD 0.25f	/* the cosine of the most that a gun looks to the side */
#define EASE_SECONDS 1.2

int hdr_guns_read(struct hdr_guns *g, const char *path)
{
	static const char * const name[] = { "beam", "torpedo", "missile" };	/* as enum hdr_gun_kind */
	char line[200], word[20];
	float p[3];
	int i, bad = 0;
	FILE *f;

	memset(g, 0, sizeof(*g));
	f = fopen(path, "r");
	if (!f)
		return 0;
	while (fgets(line, sizeof(line), f)) {
		if (line[0] == '#' || line[strspn(line, " \t\r\n")] == '\0')
			continue;
		if (sscanf(line, "%19s %f %f %f", word, &p[0], &p[1], &p[2]) != 4 ||
			!isfinite(p[0]) || !isfinite(p[1]) || !isfinite(p[2]) || g->n >= HDR_MAX_GUNS) {
			bad++;
			continue;
		}
		for (i = 0; i < (int) ARRAYSIZE(name); i++)
			if (strcmp(word, name[i]) == 0)
				break;
		if (i == (int) ARRAYSIZE(name)) {
			bad++;
			continue;
		}
		g->gun[g->n].kind = (enum hdr_gun_kind) i;
		memcpy(g->gun[g->n].pos, p, sizeof(p));
		g->n++;
	}
	fclose(f);
	return bad;
}

int hdr_guns_pick(const struct hdr_guns *g, enum hdr_gun_kind kind, unsigned int shot, const float toward[3])
{
	int i, n = 0, fit[HDR_MAX_GUNS];

	for (i = 0; i < g->n; i++) {
		const float *p = g->gun[i].pos;

		if (g->gun[i].kind != kind)
			continue;
		if (toward) {
			float x = toward[0] - p[0], y = toward[1] - p[1], z = toward[2] - p[2];

			if (x < LEAST_AHEAD * sqrtf(x * x + y * y + z * z))
				continue;
		}
		fit[n++] = i;
	}
	return n > 0 ? fit[shot % n] : -1;
}

float hdr_guns_ease(double seconds)
{
	float left = 1.0f - (float) fmin(fmax(seconds / EASE_SECONDS, 0.0), 1.0);

	return left * left * (3.0f - 2.0f * left);
}
