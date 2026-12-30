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
/* Whether a shell is one: closed, outside everything it is fitted to, and no larger than it need
 * be; and whether the panel in a direction is the right one. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "hdr_shield_shell.h"

#define MARGIN 0.5f
#define NPOINTS 4000

static float between(float lo, float hi)
{
	return lo + (hi - lo) * (float) rand() / (float) RAND_MAX;
}

/* A hull of sorts: a long thin body, broad wings aft and a tower, nothing about it round. */
static void make_hull(union vec3 *p, int n)
{
	int i;

	for (i = 0; i < n; i++) {
		if (i % 3 == 0)
			vec3_init(&p[i], between(-20, 40), between(-2, 2), between(-3, 3));
		else if (i % 3 == 1)
			vec3_init(&p[i], between(-20, -5), between(-1, 1), between(-18, 18));
		else
			vec3_init(&p[i], between(-12, -8), between(0, 9), between(-1, 1));
	}
}

static float panel_clearance(const struct shield_shell *s, int i, const union vec3 *p)
{
	union vec3 ab, ac, normal, from;

	vec3_sub(&ab, &s->vertex[s->panel[i][1]], &s->vertex[s->panel[i][0]]);
	vec3_sub(&ac, &s->vertex[s->panel[i][2]], &s->vertex[s->panel[i][0]]);
	vec3_cross(&normal, &ab, &ac);
	vec3_normalize_self(&normal);
	vec3_sub(&from, &s->vertex[s->panel[i][0]], p);
	return vec3_dot(&normal, &from);
}

static float volume(const struct shield_shell *s)
{
	float v = 0.0f;
	int i;

	for (i = 0; i < s->npanels; i++) {
		union vec3 a, b, c, x;

		vec3_sub(&a, &s->vertex[s->panel[i][0]], &s->center);
		vec3_sub(&b, &s->vertex[s->panel[i][1]], &s->center);
		vec3_sub(&c, &s->vertex[s->panel[i][2]], &s->center);
		vec3_cross(&x, &a, &b);
		assert(vec3_dot(&x, &c) > 0.0f);	/* faces out, and is seen whole from the center */
		v += vec3_dot(&x, &c) / 6.0f;
	}
	return v;
}

static void check_shell(const union vec3 *p, int n, int split)
{
	struct shield_shell loose, s;
	int i, j, k;
	float nearest = HUGE_VALF;

	assert(shield_shell_fit(&loose, p, n, split, 0.0f, MARGIN) == 0);
	assert(shield_shell_fit(&s, p, n, split, 1.0f, MARGIN) == 0);
	assert(s.npanels == (split ? 80 : 20) && s.nvertices == (split ? 42 : 12));

	/* Closed: each panel's neighbours have it for theirs, by the same two corners. */
	for (i = 0; i < s.npanels; i++)
		for (j = 0; j < 3; j++) {
			int back = 0, to = s.neighbour[i][j];

			assert(to != i);
			for (k = 0; k < 3; k++)
				back += s.neighbour[to][k] == i &&
					s.panel[to][k] == s.panel[i][(j + 1) % 3] &&
					s.panel[to][(k + 1) % 3] == s.panel[i][j];
			assert(back == 1);
		}

	/* Clear of every point, by the margin, and somewhere by hardly more. */
	for (i = 0; i < n; i++) {
		union vec3 from;
		float clear;

		vec3_sub(&from, &p[i], &s.center);
		clear = panel_clearance(&s, shield_shell_panel(&s, &from, NULL), &p[i]);
		assert(clear > MARGIN * 0.99f);
		nearest = fminf(nearest, clear);
	}
	assert(nearest < MARGIN * 2.0f);
	printf("  %d panels: ellipsoid %.0f, fitted %.0f\n", s.npanels, volume(&loose), volume(&s));
	assert(volume(&s) < 0.8f * volume(&loose));

	/* A hit is where it says, on the panel it says. */
	for (i = 0; i < 200; i++) {
		union vec3 d, at, back;

		vec3_init(&d, between(-1, 1), between(-1, 1), between(-1, 1));
		vec3_normalize_self(&d);
		j = shield_shell_panel(&s, &d, &at);
		assert(fabsf(panel_clearance(&s, j, &at)) < 0.01f);
		vec3_sub(&back, &at, &s.center);
		vec3_normalize_self(&back);
		assert(vec3_dot(&back, &d) > 0.999f);
	}
}

int main(void)
{
	static union vec3 p[NPOINTS];
	struct shield_shell s;
	int i;

	printf("test_shield_shell:\n");
	srand(1);
	make_hull(p, NPOINTS);
	check_shell(p, NPOINTS, 0);
	check_shell(p, NPOINTS, 1);

	/* A plate, thinner than it is anything else, still gets a shell with an inside. */
	for (i = 0; i < NPOINTS; i++)
		p[i].v.y = 0.0f;
	assert(shield_shell_fit(&s, p, NPOINTS, 0, 1.0f, MARGIN) == 0);
	assert(volume(&s) > 0.0f);

	/* Nothing to fit to. */
	assert(shield_shell_fit(&s, p, 0, 0, 1.0f, MARGIN) == -1);
	assert(shield_shell_fit(&s, p, 1, 0, 1.0f, MARGIN) == -1);
	printf("  ok\n");
	return 0;
}
