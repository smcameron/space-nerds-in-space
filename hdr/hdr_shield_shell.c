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
#include <stdlib.h>
#include <string.h>

#include "quat.h"
#include "hdr_shield_shell.h"

#define GOLDEN 1.6180339887f

/* The regular icosahedron, two of its edges square to each axis, so that a ship with a port and a
 * starboard gets a shell with them. */
static const float corner[12][3] = {
	{ 0, 1, GOLDEN }, { 0, 1, -GOLDEN }, { 0, -1, GOLDEN }, { 0, -1, -GOLDEN },
	{ 1, GOLDEN, 0 }, { 1, -GOLDEN, 0 }, { -1, GOLDEN, 0 }, { -1, -GOLDEN, 0 },
	{ GOLDEN, 0, 1 }, { -GOLDEN, 0, 1 }, { GOLDEN, 0, -1 }, { -GOLDEN, 0, -1 },
};

static void panel_normal(const union vec3 *a, const union vec3 *b, const union vec3 *c,
				union vec3 *normal)
{
	union vec3 ab, ac;

	vec3_sub(&ab, b, a);
	vec3_sub(&ac, c, a);
	vec3_cross(normal, &ab, &ac);
}

static void add_panel(struct shield_shell *s, int a, int b, int c)
{
	int *p = s->panel[s->npanels++];

	p[0] = a;
	p[1] = b;
	p[2] = c;
}

/* The panels are the triples of corners an edge apart, all three. */
static void make_icosahedron(struct shield_shell *s)
{
	union vec3 normal;
	int i, j, k;

	memset(s, 0, sizeof(*s));
	s->nvertices = 12;
	for (i = 0; i < 12; i++)
		vec3_init(&s->vertex[i], corner[i][0], corner[i][1], corner[i][2]);
	for (i = 0; i < 12; i++)
		for (j = i + 1; j < 12; j++)
			for (k = j + 1; k < 12; k++) {
				if (vec3_dist(&s->vertex[i], &s->vertex[j]) > 2.1f ||
				    vec3_dist(&s->vertex[j], &s->vertex[k]) > 2.1f ||
				    vec3_dist(&s->vertex[k], &s->vertex[i]) > 2.1f)
					continue;
				panel_normal(&s->vertex[i], &s->vertex[j], &s->vertex[k], &normal);
				if (vec3_dot(&normal, &s->vertex[i]) > 0.0f)
					add_panel(s, i, j, k);
				else
					add_panel(s, i, k, j);
			}
}

/* The vertex halfway between a and b, made the first time it is asked for. */
static int halfway(struct shield_shell *s, int made[12][12], int a, int b)
{
	int lo = a < b ? a : b, hi = a < b ? b : a;

	if (!made[lo][hi]) {
		vec3_add(&s->vertex[s->nvertices], &s->vertex[a], &s->vertex[b]);
		made[lo][hi] = s->nvertices++;
	}
	return made[lo][hi];
}

static void split_panels(struct shield_shell *s)
{
	int made[12][12] = { { 0 } };
	int old[20][3];
	int i, n = s->npanels;

	memcpy(old, s->panel, sizeof(old));
	s->npanels = 0;
	for (i = 0; i < n; i++) {
		int a = old[i][0], b = old[i][1], c = old[i][2];
		int ab = halfway(s, made, a, b), bc = halfway(s, made, b, c);
		int ca = halfway(s, made, c, a);

		add_panel(s, a, ab, ca);
		add_panel(s, ab, b, bc);
		add_panel(s, ca, bc, c);
		add_panel(s, ab, bc, ca);
	}
}

static void find_neighbours(struct shield_shell *s)
{
	int i, j, k, l;

	for (i = 0; i < s->npanels; i++)
		for (j = 0; j < 3; j++)
			for (k = 0; k < s->npanels; k++)
				for (l = 0; l < 3; l++)
					if (s->panel[k][l] == s->panel[i][(j + 1) % 3] &&
					    s->panel[k][(l + 1) % 3] == s->panel[i][j])
						s->neighbour[i][j] = k;
}

/* The panel whose cone from the center holds direction d: the one d is deepest inside, so that a
 * direction along an edge still has one. */
static int panel_towards(const struct shield_shell *s, const union vec3 *d)
{
	int i, j, best = 0;
	float best_depth = -HUGE_VALF;

	for (i = 0; i < s->npanels; i++) {
		float depth = HUGE_VALF;

		for (j = 0; j < 3; j++) {
			union vec3 a, b, side;

			vec3_sub(&a, &s->vertex[s->panel[i][j]], &s->center);
			vec3_sub(&b, &s->vertex[s->panel[i][(j + 1) % 3]], &s->center);
			vec3_cross(&side, &a, &b);
			vec3_normalize_self(&side);
			depth = fminf(depth, vec3_dot(&side, d));
		}
		if (depth > best_depth) {
			best_depth = depth;
			best = i;
		}
	}
	return best;
}

/* How much larger panel i would have to be for all its points to be margin inside it; under 1 if
 * it has room to spare.  p is the points from the center, in order of their panels. */
static float panel_needs(const struct shield_shell *s, int i, const union vec3 *out,
				const float *reach, const union vec3 *p, const int *first, float margin)
{
	union vec3 v[3], normal;
	float distance, most = 0.0f;
	int j;

	for (j = 0; j < 3; j++)
		vec3_mul(&v[j], &out[s->panel[i][j]], reach[s->panel[i][j]]);
	panel_normal(&v[0], &v[1], &v[2], &normal);
	vec3_normalize_self(&normal);
	distance = vec3_dot(&normal, &v[0]);
	if (distance <= 0.0f)
		return HUGE_VALF;
	for (j = first[i]; j < first[i + 1]; j++)
		most = fmaxf(most, vec3_dot(&normal, &p[j]));
	return (most + margin) / distance;
}

/* Whether every panel that vertex v is a corner of clears its points. */
static int vertex_clear(const struct shield_shell *s, int v, const union vec3 *out,
			const float *reach, const union vec3 *p, const int *first, float margin)
{
	int i;

	for (i = 0; i < s->npanels; i++)
		if ((s->panel[i][0] == v || s->panel[i][1] == v || s->panel[i][2] == v) &&
				panel_needs(s, i, out, reach, p, first, margin) > 1.0f)
			return 0;
	return 1;
}

#define PUSHES 200
#define DRAWS 60
#define DRAW_STEP 0.99f

int shield_shell_fit(struct shield_shell *s, const union vec3 *p, int n, int split, float hug,
			float margin)
{
	union vec3 lo, hi, half;
	union vec3 out[SHIELD_MAX_VERTICES], *sorted = NULL;
	float reach[SHIELD_MAX_VERTICES], least[SHIELD_MAX_VERTICES];
	int first[SHIELD_MAX_PANELS + 1] = { 0 }, next[SHIELD_MAX_PANELS];
	int *panel_of = NULL;
	float round = 0.0f, size;
	int i, j, pass, moved;

	if (n <= 0)
		return -1;
	lo = hi = p[0];
	for (i = 1; i < n; i++)
		for (j = 0; j < 3; j++) {
			lo.vec[j] = fminf(lo.vec[j], p[i].vec[j]);
			hi.vec[j] = fmaxf(hi.vec[j], p[i].vec[j]);
		}
	size = vec3_dist(&lo, &hi);
	if (size <= 0.0f)
		return -1;
	sorted = malloc(sizeof(*sorted) * n);
	panel_of = malloc(sizeof(*panel_of) * n);
	if (!sorted || !panel_of) {
		free(sorted);
		free(panel_of);
		return -1;
	}

	make_icosahedron(s);
	if (split)
		split_panels(s);
	find_neighbours(s);
	for (j = 0; j < 3; j++) {
		s->center.vec[j] = 0.5f * (lo.vec[j] + hi.vec[j]);
		/* A flat thing's shell must not be flat too. */
		half.vec[j] = fmaxf(0.5f * (hi.vec[j] - lo.vec[j]), 0.02f * size);
	}

	/* Each vertex keeps its direction from the center, out, and only its reach along it
	 * changes; so the panel each point is under never changes either.  out is in units of the
	 * box's half sizes, stretched to the box: a reach of 1 is on the ellipsoid that fits
	 * inside it. */
	for (i = 0; i < s->nvertices; i++) {
		vec3_normalize_self(&s->vertex[i]);
		for (j = 0; j < 3; j++)
			out[i].vec[j] = s->vertex[i].vec[j] * half.vec[j];
		vec3_add(&s->vertex[i], &out[i], &s->center);
		least[i] = 0.0f;
	}
	for (i = 0; i < n; i++) {
		union vec3 from, unit;

		vec3_sub(&from, &p[i], &s->center);
		for (j = 0; j < 3; j++)
			unit.vec[j] = from.vec[j] / half.vec[j];
		round = fmaxf(round, vec3_magnitude(&unit));
		/* How far the hull reaches in the direction of each vertex. */
		for (j = 0; j < s->nvertices; j++) {
			union vec3 dir;

			vec3_init(&dir, out[j].v.x / half.v.x, out[j].v.y / half.v.y,
					out[j].v.z / half.v.z);
			least[j] = fmaxf(least[j], vec3_dot(&unit, &dir));
		}
		panel_of[i] = panel_towards(s, &from);
		first[panel_of[i] + 1]++;
	}
	for (i = 0; i < s->npanels; i++) {
		first[i + 1] += first[i];
		next[i] = first[i];
	}
	for (i = 0; i < n; i++)
		vec3_sub(&sorted[next[panel_of[i]]++], &p[i], &s->center);
	for (i = 0; i < s->nvertices; i++) {
		least[i] = round + (least[i] - round) * hug;
		reach[i] = least[i];
	}

	/* Out, until every panel clears what is under it. */
	for (pass = 0, moved = 1; pass < PUSHES && moved; pass++) {
		moved = 0;
		for (i = 0; i < s->npanels; i++) {
			float k = panel_needs(s, i, out, reach, sorted, first, margin);

			if (k <= 1.0f)
				continue;
			moved = 1;
			for (j = 0; j < 3; j++)
				reach[s->panel[i][j]] *= isfinite(k) ? k * 1.0001f : 1.05f;
		}
	}
	/* And in again, a little at a time all round, where that went farther than it had to: one
	 * panel's push moves its neighbours' corners as well. */
	for (pass = 0, moved = 1; pass < DRAWS && moved; pass++) {
		moved = 0;
		for (i = 0; i < s->nvertices; i++) {
			float was = reach[i];

			if (was * DRAW_STEP < least[i])
				continue;
			reach[i] = was * DRAW_STEP;
			if (vertex_clear(s, i, out, reach, sorted, first, margin))
				moved = 1;
			else
				reach[i] = was;
		}
	}
	for (i = 0; i < s->nvertices; i++) {
		vec3_mul(&s->vertex[i], &out[i], reach[i]);
		vec3_add_self(&s->vertex[i], &s->center);
	}
	free(sorted);
	free(panel_of);
	return 0;
}

int shield_shell_panel(const struct shield_shell *s, const union vec3 *direction, union vec3 *at)
{
	int i = panel_towards(s, direction);
	const int *c = s->panel[i];
	union vec3 normal, on;
	float along;

	if (!at)
		return i;
	panel_normal(&s->vertex[c[0]], &s->vertex[c[1]], &s->vertex[c[2]], &normal);
	vec3_sub(&on, &s->vertex[c[0]], &s->center);
	along = vec3_dot(&normal, direction);
	vec3_mul(at, direction, along > 0.0f ? vec3_dot(&normal, &on) / along : 0.0f);
	vec3_add_self(at, &s->center);
	return i;
}
