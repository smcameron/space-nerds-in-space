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
/* Whether each style of shield is one: closed, outside the hull it is fitted to, and struck and lit
 * where it should be. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "hdr_shield_form.h"
#include "hdr_shield_motion.h"

#define MARGIN 0.5f
#define NTRIANGLES 3000

static const char * const name[SHIELD_NSTYLES] = { "glass", "rounded", "facets", "cubes", "bubble", "panels",
							"cells", "net" };

static float between(float lo, float hi)
{
	return lo + (hi - lo) * (float) rand() / (float) RAND_MAX;
}

/* A long thin body, broad wings aft and a tower to one side, in little triangles; and one long one
 * from bow to stern with nothing else near its middle. */
static void make_hull(union vec3 *p, int n)
{
	int i, j;

	for (i = 0; i < n; i++) {
		if (i % 3 == 0)
			vec3_init(&p[3 * i], between(-20, 40), between(-2, 2), between(-3, 3));
		else if (i % 3 == 1)
			vec3_init(&p[3 * i], between(-20, -5), between(-1, 1), between(-18, 18));
		else
			vec3_init(&p[3 * i], between(-12, -8), between(0, 9), between(2, 4));
		for (j = 1; j < 3; j++) {
			vec3_init(&p[3 * i + j], between(-0.2, 0.2), between(-0.2, 0.2), between(-0.2, 0.2));
			vec3_add_self(&p[3 * i + j], &p[3 * i]);
		}
	}
	vec3_init(&p[0], 40, 0, 0);
	vec3_init(&p[1], -20, 0, 18);
	vec3_init(&p[2], -20, 0, -18);
}

static void cross_of(const struct shield_form_triangle *t, union vec3 *n)
{
	union vec3 ab, ac;

	vec3_sub(&ab, &t->at[1], &t->at[0]);
	vec3_sub(&ac, &t->at[2], &t->at[0]);
	vec3_cross(n, &ab, &ac);
}

/* The space inside; and, as every side of it has another facing the other way, whether it is shut. */
static float volume(const struct shield_form *f)
{
	union vec3 total = { { 0, 0, 0 } }, n;
	float v = 0.0f, all = 0.0f;
	int i;

	for (i = 0; i < f->ntriangles; i++) {
		cross_of(&f->triangle[i], &n);
		assert(vec3_dot(&n, &f->triangle[i].normal[0]) > 0.0f);
	}
	for (i = 0; i < shield_form_nfaces(f); i++) {	/* what strikes, if that is another shape */
		struct shield_form_triangle t;

		shield_form_face(f, i, t.at);
		cross_of(&t, &n);
		vec3_add_self(&total, &n);
		all += vec3_magnitude(&n);
		v += vec3_dot(&n, &t.at[0]) / 6.0f;
	}
	assert(vec3_magnitude(&total) < 1.0e-3f * all);
	return v;
}

/* Whether a ray from p crosses its outside once more on the way out than on the way in. */
static int inside(const struct shield_form *f, const union vec3 *p)
{
	union vec3 d = { { 0.3712f, 0.8231f, 0.4297f } }, from = *p, at, back;
	int outward = 0, inward = 0, i;

	vec3_normalize_self(&d);
	for (i = 0; i < 20 && shield_form_strike(f, &from, &d, &at) >= 0; i++) {	/* in */
		inward++;
		vec3_mul(&from, &d, 1.0e-3f);
		vec3_add_self(&from, &at);
	}
	/* Out is in, seen from the far end. */
	vec3_mul(&from, &d, 500.0f);
	vec3_add_self(&from, p);
	vec3_mul(&back, &d, -1.0f);
	for (i = 0; i < 20 && shield_form_strike(f, &from, &back, &at) >= 0; i++) {
		union vec3 on;

		vec3_sub(&on, &at, p);
		if (vec3_dot(&on, &d) < 0.0f)
			break;
		outward++;
		vec3_mul(&from, &back, 1.0e-3f);
		vec3_add_self(&from, &at);
	}
	return outward == inward + 1;
}

static void check_edges(const struct shield_form *f)
{
	int i, j, k;

	for (i = 0; i < f->ntriangles; i++) {
		const struct shield_form_triangle *t = &f->triangle[i];

		if (shield_form_smooth(f->style))
			continue;
		/* The middle is off every side, and the two corners are on the one between them. */
		for (k = 0; k < 3; k++)
			assert(t->edge[0][k] > 0.0f);
		for (j = 1; j < 3; j++)
			assert(t->edge[j][1] < 1.0e-3f);
	}
}

/* Each facet is a triangle, and they are all much of a size and all near to having equal sides. */
static void check_even(const struct shield_form *f)
{
	float least = HUGE_VALF, most = 0.0f, worst = 1.0f, all = 0.0f, shapes = 0.0f;
	int i, j;

	assert(f->ntriangles == 3 * f->npanels);
	for (i = 0; i < f->npanels; i++) {
		const struct shield_form_triangle *t = &f->triangle[3 * i];
		float area = 0.0f, sides = 0.0f, shape;
		union vec3 n;

		for (j = 0; j < 3; j++) {
			float side = vec3_dist(&t[j].at[1], &t[j].at[2]);

			cross_of(&t[j], &n);
			area += 0.5f * vec3_magnitude(&n);
			sides += side * side;
		}
		shape = 4.0f * sqrtf(3.0f) * area / sides;	/* 1 with equal sides, 0 for a sliver */
		least = fminf(least, area);
		most = fmaxf(most, area);
		worst = fminf(worst, shape);
		all += area;
		shapes += shape;
	}
	all /= f->npanels;
	printf("          areas %.2f to %.2f of the mean; shape %.2f, the worst %.2f\n",
		least / all, most / all, shapes / f->npanels, worst);
	assert(least > 0.5f * all && most < 1.6f * all);
	assert(worst > 0.5f && shapes / f->npanels > 0.9f);
}

/* How far a motion has any of a part's drawing from where it was made. */
static float moved(const struct shield_form *f, const struct shield_part_motion *m, int nparts)
{
	float most = 0.0f;
	int i, j, k;

	for (i = 0; i < f->ntriangles; i++)
		for (j = 0; j < 3; j++) {
			const struct shield_form_triangle *t = &f->triangle[i];
			const float (*r)[4] = m[t->follows[j]].row;
			union vec3 now;

			if (t->follows[j] >= nparts)
				continue;
			for (k = 0; k < 3; k++)
				now.vec[k] = r[k][0] * t->at[j].v.x + r[k][1] * t->at[j].v.y +
						r[k][2] * t->at[j].v.z + r[k][3];
			assert(isfinite(now.v.x) && isfinite(now.v.y) && isfinite(now.v.z));
			most = fmaxf(most, vec3_dist(&now, &t->at[j]));
		}
	return most / f->radius;
}

static float least_shown(const struct shield_form *f, const struct shield_part_motion *m)
{
	float least = 1.0f;
	int i;

	for (i = 0; i < f->nparts; i++)
		least = fminf(least, m[i].shown);
	return least;
}

/* A strong shield's parts are all there and hardly move; a hit moves them and they settle; and a weak
 * one's fade, but none of them goes out. */
static void check_motion(const struct shield_form *f)
{
	static struct shield_part_motion m[SHIELD_FORM_MAX_PANELS];
	struct shield_hit hit = { f->middle[f->nparts / 3], f->nparts / 3, 1.0f, 0.15f };
	float rest, struck, after, weak;

	assert(f->nparts > 2 && f->nparts <= SHIELD_FORM_MAX_PARTS && f->npanels <= SHIELD_FORM_MAX_PANELS);
	shield_motion(f, NULL, 0, 1.0f, 5.0f, m);
	rest = moved(f, m, f->nparts);
	assert(least_shown(f, m) > 0.99f);
	shield_motion(f, &hit, 1, 1.0f, 5.0f, m);
	struck = moved(f, m, f->nparts);
	hit.age = SHIELD_MOTION_LIFE;
	shield_motion(f, &hit, 1, 1.0f, 5.0f, m);
	after = moved(f, m, f->nparts);
	assert(least_shown(f, m) > 0.99f);
	shield_motion(f, NULL, 0, 0.02f, 5.0f, m);
	weak = least_shown(f, m);
	printf("          %d parts, shown %.2f when weak; moved %.3f at rest, %.3f struck, %.3f after\n",
		f->nparts, weak, rest, struck, after);
	assert(rest < 0.02f && struck > 0.04f && fabsf(after - rest) < 1.0e-3f);
	assert(weak > 0.2f && weak < 0.5f);
}

static void check_form(const union vec3 *p, int n, enum shield_style style, int count, float hug)
{
	const struct shield_fit how = { style, 0, hug, MARGIN, count };
	static struct shield_form f;
	int i, j;
	float v;

	assert(shield_form_fit(&f, p, n, &how) == 0);
	assert(f.npanels > 0 && f.npanels <= SHIELD_FORM_MAX_PANELS);
	v = volume(&f);
	printf("  %-7s %3d panels, %4d triangles, %.0f inside\n", name[style], f.npanels, f.ntriangles, v);
	assert(v > 0.0f && (style >= SHIELD_BUBBLE || v < 60.0f * 36.0f * 11.0f * 2.0f));
	if (style == SHIELD_FACETS)
		check_even(&f);
	if (f.nparts)
		check_motion(&f);
	for (i = 0; i < 3 * n; i += 7)
		assert(inside(&f, &p[i]));
	check_edges(&f);

	/* What flies in from outside strikes it, on the outside of a panel; what flies out does not. */
	for (i = 0; i < 200; i++) {
		union vec3 d, from, at, away;

		vec3_init(&d, between(-1, 1), between(-1, 1), between(-1, 1));
		vec3_normalize_self(&d);
		vec3_mul(&from, &d, 200.0f);
		vec3_add_self(&from, &p[(i * 37) % (3 * n)]);	/* at some of the hull */
		vec3_mul(&away, &d, -1.0f);
		j = shield_form_strike(&f, &from, &away, &at);
		assert(j >= 0 && j < f.npanels);
		assert(vec3_dist(&at, &f.center) <= f.radius * 1.001f);
		assert(shield_form_strike(&f, &from, &d, NULL) == -1);
	}

	assert((f.npanels == 1) == shield_form_smooth(style));

	/* Facets are the same to port and to starboard, whatever the ship has on one side. */
	for (i = 0; style == SHIELD_FACETS && i < f.ntriangles; i++) {
		const union vec3 *m = &f.triangle[i].normal[0];

		for (j = 0; j < f.ntriangles; j++) {
			const union vec3 *o = &f.triangle[j].normal[0];

			if (fabsf(m->v.x - o->v.x) + fabsf(m->v.y - o->v.y) + fabsf(m->v.z + o->v.z) < 1e-3f)
				break;
		}
		assert(j < f.ntriangles);
	}
	shield_form_free(&f);
	assert(!f.triangle);
}

int main(void)
{
	static union vec3 p[3 * NTRIANGLES];
	static struct shield_form f;
	struct shield_fit how = { SHIELD_CUBES, 0, 1.0f, MARGIN, 9 };
	int i;

	printf("test_shield_form:\n");
	srand(1);
	make_hull(p, NTRIANGLES);
	check_form(p, NTRIANGLES, SHIELD_GLASS, 0, 1.0f);
	check_form(p, NTRIANGLES, SHIELD_ROUNDED, 0, 0.0f);
	check_form(p, NTRIANGLES, SHIELD_ROUNDED, 0, 1.0f);
	check_form(p, NTRIANGLES, SHIELD_FACETS, 64, 1.0f);
	check_form(p, NTRIANGLES, SHIELD_FACETS, 128, 0.0f);
	check_form(p, NTRIANGLES, SHIELD_FACETS, 128, 1.0f);
	check_form(p, NTRIANGLES, SHIELD_FACETS, 320, 1.0f);
	check_form(p, NTRIANGLES, SHIELD_BUBBLE, 0, 1.0f);
	check_form(p, NTRIANGLES, SHIELD_CELLS, 0, 1.0f);
	check_form(p, NTRIANGLES, SHIELD_NET, 0, 1.0f);
	check_form(p, NTRIANGLES, SHIELD_PANELS, 5, 1.0f);
	check_form(p, NTRIANGLES, SHIELD_PANELS, 3, 0.0f);
	check_form(p, NTRIANGLES, SHIELD_CUBES, 7, 1.0f);
	check_form(p, NTRIANGLES, SHIELD_CUBES, 20, 1.0f);	/* more than there is room for */

	/* Nothing to fit to, or all of it at one place. */
	assert(shield_form_fit(&f, p, 0, &how) == -1);
	for (i = 0; i < 3; i++)
		p[i] = p[0];
	assert(shield_form_fit(&f, p, 1, &how) == -1);
	assert(f.npanels == 0 && !f.triangle);
	printf("  ok\n");
	return 0;
}
