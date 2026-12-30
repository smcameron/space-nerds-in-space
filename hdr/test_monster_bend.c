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
/* Whether the monster's spine is one however it lies: no longer than it is, nowhere kinked, its frames
 * square, and curled up small when it sleeps. */
#include <assert.h>
#include <math.h>
#include <stdio.h>

#include "hdr_bent_mesh.h"
#include "hdr_monster.h"

static float dot(const float *a, const float *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

/* How far the furthest of the spine is from its middle. */
static float check(float awake, float open, float swum)
{
	struct hdr_bend b;
	float reach = 0.0f, length = 0.0f;
	int i, k;

	hdr_monster_bend(&b, awake, open, swum, 1.0f);
	assert(fabsf(b.shape[0] + b.shape[1] + b.shape[2] - 1.0f) < 1e-5f);
	for (i = 0; i < HDR_BENT_SHAPES; i++)
		assert(b.shape[i] >= -1e-6f);
	for (i = 0; i < HDR_BENT_FRAMES; i++) {
		assert(fabsf(dot(b.ahead[i], b.ahead[i]) - 1.0f) < 1e-4f);
		assert(fabsf(dot(b.back[i], b.back[i]) - 1.0f) < 1e-4f);
		assert(fabsf(dot(b.ahead[i], b.back[i])) < 1e-4f);
		reach = fmaxf(reach, sqrtf(dot(b.spine[i], b.spine[i])));
		if (i == 0)
			continue;
		/* The renderer mixes neighbours: they must not be near opposite. */
		assert(dot(b.ahead[i], b.ahead[i - 1]) > 0.6f);
		assert(dot(b.back[i], b.back[i - 1]) > 0.6f);
		for (k = 0; k < 3; k++)
			length += (b.spine[i][k] - b.spine[i - 1][k]) * b.ahead[i][k];
	}
	assert(length > 90.0f && length < 190.0f);
	return reach;
}

int main(void)
{
	int i, j;

	for (i = 0; i <= 20; i++)
		for (j = 0; j < 20; j++)
			assert(check(i / 20.0f, (j % 5) / 4.0f, j / 20.0f) < 140.0f);
	assert(check(0.0f, 0.0f, 0.3f) < 35.0f);
	assert(check(1.0f, 0.0f, 0.3f) > 80.0f);
	printf("%s: ok\n", __FILE__);
	return 0;
}
