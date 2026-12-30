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
#include "hdr_shield_form.h"

/* A ball of triangles: an icosahedron with every face split in four, and again. */
#define BALL_SPLITS 3
#define BUBBLE_SPLITS 4		/* finer, as it is to ripple */
#define BALL_VERTICES 2562
#define BALL_TRIANGLES 5120
#define BUBBLE_ROOM 1.08f	/* for its dents */

struct ball {
	int nvertices, ntriangles;
	union vec3 vertex[BALL_VERTICES];
	int triangle[BALL_TRIANGLES][3];
};

/* The vertex of the ball halfway between a and b, made if there is none. */
static int ball_halfway(struct ball *b, int first, int i, int j)
{
	union vec3 v;
	int k;

	vec3_add(&v, &b->vertex[i], &b->vertex[j]);
	vec3_normalize_self(&v);
	for (k = first; k < b->nvertices; k++)
		if (vec3_dist(&b->vertex[k], &v) < 1.0e-3f)
			return k;
	b->vertex[b->nvertices] = v;
	return b->nvertices++;
}

/* The first 12, 42, 162 and 642 vertices are each splitting's own. */
static struct ball *make_ball(int splits)
{
	static const float t = 1.6180339887f;
	static const int face[20][3] = {
		{ 0, 11, 5 }, { 0, 5, 1 }, { 0, 1, 7 }, { 0, 7, 10 }, { 0, 10, 11 },
		{ 1, 5, 9 }, { 5, 11, 4 }, { 11, 10, 2 }, { 10, 7, 6 }, { 7, 1, 8 },
		{ 3, 9, 4 }, { 3, 4, 2 }, { 3, 2, 6 }, { 3, 6, 8 }, { 3, 8, 9 },
		{ 4, 9, 5 }, { 2, 4, 11 }, { 6, 2, 10 }, { 8, 6, 7 }, { 9, 8, 1 },
	};
	const float corner[12][3] = {
		{ -1, t, 0 }, { 1, t, 0 }, { -1, -t, 0 }, { 1, -t, 0 }, { 0, -1, t }, { 0, 1, t },
		{ 0, -1, -t }, { 0, 1, -t }, { t, 0, -1 }, { t, 0, 1 }, { -t, 0, -1 }, { -t, 0, 1 },
	};
	struct ball *b = calloc(1, sizeof(*b));
	int i, pass;

	if (!b)
		return NULL;
	for (i = 0; i < 12; i++) {
		vec3_init(&b->vertex[i], corner[i][0], corner[i][1], corner[i][2]);
		vec3_normalize_self(&b->vertex[i]);
	}
	b->nvertices = 12;
	b->ntriangles = 20;
	memcpy(b->triangle, face, sizeof(face));
	for (pass = 0; pass < splits; pass++) {
		int n = b->ntriangles, first = b->nvertices;

		for (i = 0; i < n; i++) {
			int p = b->triangle[i][0], q = b->triangle[i][1], r = b->triangle[i][2];
			int pq = ball_halfway(b, first, p, q), qr = ball_halfway(b, first, q, r);
			int rp = ball_halfway(b, first, r, p);
			const int new[4][3] = { { p, pq, rp }, { pq, q, qr }, { rp, qr, r }, { pq, qr, rp } };

			memcpy(b->triangle[i], new[0], sizeof(new[0]));
			memcpy(b->triangle[b->ntriangles], new[1], 3 * sizeof(new[0]));
			b->ntriangles += 3;
		}
	}
	return b;
}

/* The few points of a hull that matter to a shape with no hollows in it: the farthest one each way. */
struct outline {
	int n;
	union vec3 p[BALL_VERTICES];
	union vec3 lo, hi;
};

static void find_outline(struct outline *o, const struct ball *b, const union vec3 *p, int n)
{
	int i, j;

	o->lo = o->hi = p[0];
	for (i = 1; i < n; i++)
		for (j = 0; j < 3; j++) {
			o->lo.vec[j] = fminf(o->lo.vec[j], p[i].vec[j]);
			o->hi.vec[j] = fmaxf(o->hi.vec[j], p[i].vec[j]);
		}
	o->n = 0;
	for (i = 0; i < b->nvertices; i++) {
		const union vec3 d = b->vertex[i];
		float most = -HUGE_VALF;
		int best = 0;

		for (j = 0; j < n; j++) {
			float far = p[j].v.x * d.v.x + p[j].v.y * d.v.y + p[j].v.z * d.v.z;

			if (far > most) {
				most = far;
				best = j;
			}
		}
		for (j = 0; j < o->n; j++)
			if (memcmp(&o->p[j], &p[best], sizeof(p[best])) == 0)
				break;
		if (j == o->n)
			o->p[o->n++] = p[best];
	}
}

static float farthest(const struct outline *o, const union vec3 *d)
{
	float most = -HUGE_VALF;
	int i;

	for (i = 0; i < o->n; i++)
		most = fmaxf(most, vec3_dot(&o->p[i], d));
	return most;
}

/* A flat face of a panel, its corners in order: a triangle from its middle to each side. */
static int add_face(struct shield_form *f, int panel, enum shield_kind kind, const union vec3 *corner, int n,
			const union vec3 *normal)
{
	struct shield_form_triangle *t;
	union vec3 middle = { { 0.0f, 0.0f, 0.0f } };
	int i, j, k;

	t = realloc(f->triangle, sizeof(*t) * (f->ntriangles + n));
	if (!t)
		return -1;
	f->triangle = t;
	t += f->ntriangles;
	for (i = 0; i < n; i++)
		vec3_add_self(&middle, &corner[i]);
	vec3_mul_self(&middle, 1.0f / n);
	for (i = 0; i < n; i++, t++) {
		t->panel = panel;
		t->kind = kind;
		t->at[0] = middle;
		t->at[1] = corner[i];
		t->at[2] = corner[(i + 1) % n];
		for (j = 0; j < 3; j++) {
			t->normal[j] = *normal;
			t->follows[j] = panel;
		}
		for (k = 0; k < 3; k++) {	/* the side before, this one and the side after */
			const union vec3 *a = &corner[(i + n - 1 + k) % n], *b = &corner[(i + k) % n];
			union vec3 along, in, from;

			vec3_sub(&along, b, a);
			vec3_cross(&in, normal, &along);
			vec3_normalize_self(&in);
			for (j = 0; j < 3; j++) {
				vec3_sub(&from, &t->at[j], a);
				t->edge[j][k] = fmaxf(vec3_dot(&from, &in), 0.0f);
			}
		}
	}
	f->ntriangles += n;
	return 0;
}

/* A flat panel that is all one face. */
static int add_panel(struct shield_form *f, const union vec3 *corner, int n, const union vec3 *normal)
{
	if (f->npanels >= SHIELD_FORM_MAX_PANELS)
		return -1;
	return add_face(f, f->npanels++, SHIELD_KIND_PANE, corner, n, normal);
}

static int fit_glass(struct shield_form *f, const union vec3 *corner, int n, const struct shield_fit *how)
{
	/* The middles of the triangles' sides as well: a long triangle can lie under a panel that
	 * none of its corners do. */
	union vec3 *p = malloc(sizeof(*p) * 6 * n);
	struct shield_shell *s = malloc(sizeof(*s));
	int i, j, failed;

	for (i = 0; p && i < 3 * n; i++) {
		p[2 * i] = corner[i];
		vec3_add(&p[2 * i + 1], &corner[i], &corner[i % 3 == 2 ? i - 2 : i + 1]);
		vec3_mul_self(&p[2 * i + 1], 0.5f);
	}
	failed = !p || !s || shield_shell_fit(s, p, 6 * n, how->split, how->hug, how->margin) != 0;
	for (i = 0; !failed && i < s->npanels; i++) {
		union vec3 c[3], ab, ac, normal;

		for (j = 0; j < 3; j++) {
			c[j] = s->vertex[s->panel[i][j]];
		}
		vec3_sub(&ab, &c[1], &c[0]);
		vec3_sub(&ac, &c[2], &c[0]);
		vec3_cross(&normal, &ab, &ac);
		vec3_normalize_self(&normal);
		failed = add_panel(f, c, 3, &normal);
	}
	free(p);
	free(s);
	return failed ? -1 : 0;
}

/* The rounded skin is where a sum of powers comes to 1, a term for each of these directions that
 * grows from 0 to 1 on the way out to a plane laid against the hull square to it.  The higher the
 * power the nearer it comes to those planes, and the sharper it turns from one to the next.  It has
 * no hollows, whatever the power. */
#define ROUND_DIRECTIONS 42

struct round {
	float power;
	const union vec3 *direction;
	float reach[ROUND_DIRECTIONS];
};

/* That sum's root, for a point: 1 on the skin; and which way is out, there. */
static float round_level(const struct round *r, const union vec3 *p, union vec3 *out)
{
	float sum = 0.0f;
	int i;

	vec3_init(out, 0.0f, 0.0f, 0.0f);
	for (i = 0; i < ROUND_DIRECTIONS; i++) {
		float x = vec3_dot(p, &r->direction[i]) / r->reach[i];
		union vec3 part;

		if (x <= 0.0f)
			continue;
		sum += powf(x, r->power);
		vec3_mul(&part, &r->direction[i], powf(x, r->power - 1.0f) / r->reach[i]);
		vec3_add_self(out, &part);
	}
	return powf(sum, 1.0f / r->power);
}

/* The skin round a hull: that, in units of the hull's half sizes about its middle. */
struct skin {
	struct round round;
	union vec3 center, half;
	float scale, size;
};

/* Its place and which way is out, the way u points in those units, from its center. */
static void skin_at(const struct skin *s, const union vec3 *u, union vec3 *at, union vec3 *normal)
{
	union vec3 out;
	float reach = s->scale / round_level(&s->round, u, &out);
	int j;

	for (j = 0; j < 3; j++) {
		at->vec[j] = u->vec[j] * reach * s->half.vec[j];
		normal->vec[j] = out.vec[j] / s->half.vec[j];
	}
	vec3_normalize_self(normal);
}

/* If even, it is one that even triangles go round well: no edge of it much sharper than another, and
 * the same to port and starboard, whatever the hull has on one side. */
static int fit_skin(struct skin *s, const struct ball *b, const struct outline *o,
			const struct shield_fit *how, int even)
{
	struct outline *u = malloc(sizeof(*u));	/* in those units */
	union vec3 out, d;
	int i, j;

	if (!u)
		return -1;
	s->size = s->scale = 0.0f;
	for (j = 0; j < 3; j++) {
		s->center.vec[j] = 0.5f * (o->lo.vec[j] + o->hi.vec[j]);
		s->half.vec[j] = 0.5f * (o->hi.vec[j] - o->lo.vec[j]);
	}
	if (even) {
		s->center.v.z = 0.0f;
		s->half.v.z = fmaxf(fabsf(o->lo.v.z), fabsf(o->hi.v.z));
	}
	for (j = 0; j < 3; j++)
		s->size = fmaxf(s->size, s->half.vec[j]);
	for (j = 0; j < 3; j++)		/* a flat thing's shield is not flat */
		s->half.vec[j] = fmaxf(s->half.vec[j], (even ? 0.3f : 0.12f) * s->size) + how->margin;
	u->n = o->n;
	for (i = 0; i < o->n; i++)
		for (j = 0; j < 3; j++)
			u->p[i].vec[j] = (o->p[i].vec[j] - s->center.vec[j]) / s->half.vec[j];
	s->round.power = even ? 2.5f + 2.5f * how->hug : 3.0f + 9.0f * how->hug;
	s->round.direction = b->vertex;
	for (i = 0; i < ROUND_DIRECTIONS; i++) {
		s->round.reach[i] = fmaxf(farthest(u, &b->vertex[i]), 0.1f);
		d = b->vertex[i];
		d.v.z *= -1.0f;
		if (even)
			s->round.reach[i] = fmaxf(s->round.reach[i], farthest(u, &d));
	}
	for (i = 0; i < u->n; i++)
		s->scale = fmaxf(s->scale, round_level(&s->round, &u->p[i], &out));
	free(u);
	return 0;
}

static int fit_rounded(struct shield_form *f, const struct ball *b, const struct outline *o,
			const struct shield_fit *how)
{
	union vec3 at[BALL_VERTICES], normal[BALL_VERTICES];
	struct skin s;
	float need;
	int i, j;

	f->triangle = calloc(b->ntriangles, sizeof(*f->triangle));
	if (!f->triangle || fit_skin(&s, b, o, how, 0) != 0)
		return -1;
	for (i = 0; i < b->nvertices; i++)
		skin_at(&s, &b->vertex[i], &at[i], &normal[i]);
	/* Then out until every triangle, which cuts a corner off the skin itself, clears the hull. */
	need = 1.0f;
	for (i = 0; i < b->ntriangles; i++) {
		const int *c = b->triangle[i];
		union vec3 ab, ac, n;

		vec3_sub(&ab, &at[c[1]], &at[c[0]]);
		vec3_sub(&ac, &at[c[2]], &at[c[0]]);
		vec3_cross(&n, &ab, &ac);
		vec3_normalize_self(&n);
		need = fmaxf(need, (farthest(o, &n) - vec3_dot(&s.center, &n) + how->margin) /
					vec3_dot(&at[c[0]], &n));
	}
	for (i = 0; i < b->ntriangles; i++) {
		struct shield_form_triangle *t = &f->triangle[i];

		for (j = 0; j < 3; j++) {
			vec3_mul(&t->at[j], &at[b->triangle[i][j]], need);
			vec3_add_self(&t->at[j], &s.center);
			t->normal[j] = normal[b->triangle[i][j]];
			t->edge[j][0] = t->edge[j][1] = t->edge[j][2] = s.size;	/* it has none */
		}
	}
	f->ntriangles = b->ntriangles;
	f->npanels = 1;
	return 0;
}

/* The cut stone: a net of triangles over the rounded skin, as near as can be all of one size and all
 * with equal sides, and the same to port and starboard.  Points spread over the skin by pushing one
 * another away; then each is joined to those round it. */
#define NET_MAX 260
#define NET_PASSES 400

struct net {
	int nmiddle;			/* the first of them, which are on the ship's own plane */
	int nfree;			/* and then those to one side, and after them their images */
	int n;
	union vec3 at[NET_MAX];		/* from the skin's center */
	int ntriangles;
	int triangle[2 * NET_MAX][3];
};

/* The place on the skin along the way from its center to this one, and which way is out there. */
static void onto_skin(const struct skin *s, union vec3 *p, union vec3 *normal)
{
	union vec3 u;
	int j;

	for (j = 0; j < 3; j++)
		u.vec[j] = p->vec[j] / s->half.vec[j];
	vec3_normalize_self(&u);
	skin_at(s, &u, p, normal);
}

static void net_images(struct net *t)
{
	int i;

	for (i = 0; i < t->nfree; i++) {
		t->at[t->nmiddle + t->nfree + i] = t->at[t->nmiddle + i];
		t->at[t->nmiddle + t->nfree + i].v.z *= -1.0f;
	}
}

/* Where its points are to begin with; returns how long a side of its triangles will be. */
static float net_scatter(struct net *t, const struct skin *s, const struct ball *b, int wanted)
{
	float area = 0.0f, side, along[257], near[BALL_VERTICES];
	union vec3 p[3], ab, ac, x, ring[257], place[BALL_VERTICES];
	int i, j;

	for (i = 0; i < b->ntriangles; i++) {
		for (j = 0; j < 3; j++)
			skin_at(s, &b->vertex[b->triangle[i][j]], &p[j], &x);
		vec3_sub(&ab, &p[1], &p[0]);
		vec3_sub(&ac, &p[2], &p[0]);
		vec3_cross(&x, &ab, &ac);
		area += 0.5f * vec3_magnitude(&x);
	}
	side = sqrtf(area / wanted * 4.0f / sqrtf(3.0f));
	for (i = 0; i <= 256; i++) {	/* once round it, bow, top, stern and keel */
		float a = 2.0f * (float) M_PI * i / 256;

		vec3_init(&x, cosf(a), sinf(a), 0.0f);
		skin_at(s, &x, &ring[i], &ab);
		along[i] = i ? along[i - 1] + vec3_dist(&ring[i], &ring[i - 1]) : 0.0f;
	}
	t->nmiddle = (int) (along[256] / side + 0.5f);
	t->nmiddle = t->nmiddle < 4 ? 4 : t->nmiddle > wanted / 4 ? wanted / 4 : t->nmiddle;
	t->nfree = (wanted / 2 + 2 - t->nmiddle) / 2;
	t->n = t->nmiddle + 2 * t->nfree;
	for (i = j = 0; i < t->nmiddle; i++) {
		while (along[j + 1] < along[256] * i / t->nmiddle)
			j++;
		t->at[i] = ring[j];
	}
	for (i = 0; i < b->nvertices; i++) {
		skin_at(s, &b->vertex[i], &place[i], &x);
		near[i] = place[i].v.z < 0.3f * side ? 0.0f : HUGE_VALF;
		for (j = 0; j < t->nmiddle; j++)
			near[i] = fminf(near[i], vec3_dist(&place[i], &t->at[j]));
	}
	for (i = 0; i < t->nfree; i++) {	/* always the place farthest from all so far */
		int best = 0;

		for (j = 1; j < b->nvertices; j++)
			best = near[j] > near[best] ? j : best;
		t->at[t->nmiddle + i] = place[best];
		for (j = 0; j < b->nvertices; j++) {
			union vec3 image = place[best];

			image.v.z *= -1.0f;
			near[j] = fminf(near[j], fminf(vec3_dist(&place[j], &place[best]),
							vec3_dist(&place[j], &image)));
		}
	}
	net_images(t);
	return side;
}

/* Each pushes the others away, the nearest by far the hardest, until they are all as far apart. */
static void net_spread(struct net *t, const struct skin *s, float side)
{
	union vec3 push[NET_MAX], normal, off;
	int i, j, pass;

	for (pass = 0; pass < NET_PASSES; pass++) {
		float step = side * 0.12f * (1.0f - 0.9f * pass / NET_PASSES);

		for (i = 0; i < t->nmiddle + t->nfree; i++) {
			float far;

			onto_skin(s, &t->at[i], &normal);
			vec3_init(&push[i], 0.0f, 0.0f, 0.0f);
			for (j = 0; j < t->n; j++) {
				union vec3 d;
				float r2;

				if (j == i)
					continue;
				vec3_sub(&d, &t->at[i], &t->at[j]);
				r2 = fmaxf(vec3_dot(&d, &d) / (side * side), 0.01f);
				vec3_mul_self(&d, 1.0f / (side * r2 * r2 * r2));
				vec3_add_self(&push[i], &d);
			}
			/* Along the skin only: what is off it would come back as a slide to one end. */
			vec3_mul(&off, &normal, vec3_dot(&push[i], &normal));
			vec3_sub_self(&push[i], &off);
			far = vec3_magnitude(&push[i]);
			vec3_mul_self(&push[i], step / fmaxf(far, 1.0f));
		}
		for (i = 0; i < t->nmiddle + t->nfree; i++) {
			vec3_add_self(&t->at[i], &push[i]);
			if (i < t->nmiddle)
				t->at[i].v.z = 0.0f;
			onto_skin(s, &t->at[i], &normal);
		}
		net_images(t);
	}
}

/* Its corner that is not one of these two. */
static int net_other(const int *t, int a, int b)
{
	return t[0] != a && t[0] != b ? t[0] : t[1] != a && t[1] != b ? t[1] : t[2];
}

/* The cosine of the angle that the two triangles either side of a to c would be bent at, with b and d
 * their other corners.  A side turned across a sharp edge would cut it off, and the points on it. */
static float net_bend(const struct net *t, int a, int b, int c, int d)
{
	union vec3 ab, ac, ad, n, m;

	vec3_sub(&ab, &t->at[b], &t->at[a]);
	vec3_sub(&ac, &t->at[c], &t->at[a]);
	vec3_sub(&ad, &t->at[d], &t->at[a]);
	vec3_cross(&n, &ab, &ac);
	vec3_cross(&m, &ac, &ad);
	vec3_normalize_self(&n);
	vec3_normalize_self(&m);
	return vec3_dot(&n, &m);
}

static int net_joined(const struct net *t, int a, int b)
{
	int i, j, has;

	for (i = 0; i < t->ntriangles; i++) {
		for (j = has = 0; j < 3; j++)
			has += t->triangle[i][j] == a || t->triangle[i][j] == b;
		if (has == 2)
			return 1;
	}
	return 0;
}

/* The cosine of the angle at c between the ways to a and b. */
static float net_cos(const struct net *t, int c, int a, int b)
{
	union vec3 ca, cb;

	vec3_sub(&ca, &t->at[a], &t->at[c]);
	vec3_sub(&cb, &t->at[b], &t->at[c]);
	vec3_normalize_self(&ca);
	vec3_normalize_self(&cb);
	return vec3_dot(&ca, &cb);
}

/* Joins them up, as paper wrapped tight round them would.  They are on a skin with no hollows, so that
 * it touches them all.  It starts from the side between the first point and this one: returns -1 if
 * there turns out to be none. */
static int net_join(struct net *t, int with)
{
	static unsigned char done[NET_MAX][NET_MAX];
	union vec3 u[NET_MAX];
	int queue[6 * NET_MAX][2];
	int i, head = 0, tail = 0;

	memset(done, 0, sizeof(done));
	/* Off by a hair, no two alike: a point and its image and another such pair are in one plane, and
	 * could be joined either way. */
	for (i = 0; i < t->n; i++)
		vec3_mul(&u[i], &t->at[i], 1.0f + 1.0e-3f * sinf(78.2f * i));
	queue[tail][0] = 0;
	queue[tail++][1] = with;
	t->ntriangles = 0;
	while (head < tail) {
		int a = queue[head][0], b = queue[head][1], c = -1;
		union vec3 ab, ac, normal, ap;

		head++;
		if (done[a][b])
			continue;
		vec3_sub(&ab, &u[b], &u[a]);
		for (i = 0; i < t->n; i++) {
			if (i == a || i == b)
				continue;
			vec3_sub(&ap, &u[i], &u[a]);
			if (c < 0 || vec3_dot(&normal, &ap) > 0.0f) {
				c = i;
				ac = ap;
				vec3_cross(&normal, &ab, &ac);
			}
		}
		if (t->ntriangles >= 2 * t->n || done[b][c] || done[c][a])
			return -1;
		t->triangle[t->ntriangles][0] = a;
		t->triangle[t->ntriangles][1] = b;
		t->triangle[t->ntriangles++][2] = c;
		done[a][b] = done[b][c] = done[c][a] = 1;
		for (i = 0; i < 3; i++) {
			const int *n = t->triangle[t->ntriangles - 1];

			if (!done[n[(i + 1) % 3]][n[i]] && tail < 6 * NET_MAX) {
				queue[tail][0] = n[(i + 1) % 3];
				queue[tail++][1] = n[i];
			}
		}
	}
	return t->ntriangles == 2 * t->n - 4 ? 0 : -1;
}

/* Wherever two triangles would be better proportioned with the side between them the other way
 * across, turns it. */
static int net_turn(struct net *t)
{
	int i, j, k, pass, turned = 1;

	for (pass = 0; pass < 50 && turned; pass++) {
		turned = 0;
		for (i = 0; i < t->ntriangles; i++)
			for (k = 0; k < 3; k++) {
				int *p = t->triangle[i], *q = NULL;
				int a = p[k], b = p[(k + 1) % 3], c = p[(k + 2) % 3], d;

				for (j = 0; j < t->ntriangles; j++) {
					q = t->triangle[j];
					if ((q[0] == b && q[1] == a) || (q[1] == b && q[2] == a) ||
							(q[2] == b && q[0] == a))
						break;
				}
				if (j == t->ntriangles)
					return -1;
				d = net_other(q, a, b);
				/* The two angles across it come to more than half a turn. */
				if (net_joined(t, c, d) || net_bend(t, c, a, d, b) < 0.75f ||
						net_cos(t, c, a, b) + net_cos(t, d, a, b) > -1.0e-3f)
					continue;
				p[0] = c;
				p[1] = a;
				p[2] = d;
				q[0] = d;
				q[1] = b;
				q[2] = c;
				turned = 1;
			}
	}
	return 0;
}

/* The points of a hull, from the skin's center, that are the farthest out each way from it: the few
 * that a net round it has to clear.  p has room for them all, and gets them; returns how many. */
#define WAYS 32

static int net_hull(union vec3 *p, const struct skin *s, const union vec3 *corner, int n)
{
	static union vec3 best[6 * WAYS * WAYS];
	static float far[6 * WAYS * WAYS];
	int i, j, count = 0;

	memset(far, 0, sizeof(far));
	for (i = 0; i < 6 * n; i++) {	/* corners, and halfway along the sides, as for fit_glass() */
		const union vec3 *a = &corner[i / 2], *b = i % 2 ? &corner[i / 2 % 3 == 2 ? i / 2 - 2 : i / 2 + 1] : a;
		union vec3 u, q;
		int axis = 0, way;
		float r2;

		for (j = 0; j < 3; j++) {
			q.vec[j] = 0.5f * (a->vec[j] + b->vec[j]) - s->center.vec[j];
			u.vec[j] = q.vec[j] / s->half.vec[j];
			axis = fabsf(u.vec[j]) > fabsf(u.vec[axis]) ? j : axis;
		}
		if (u.vec[axis] == 0.0f)
			continue;
		way = 2 * axis + (u.vec[axis] > 0.0f);
		for (j = 1; j < 3; j++) {
			int cell = (int) (0.5f * WAYS * (1.0f + u.vec[(axis + j) % 3] / fabsf(u.vec[axis])));

			way = way * WAYS + (cell < WAYS ? cell : WAYS - 1);
		}
		r2 = vec3_dot(&q, &q);
		if (r2 > far[way]) {
			far[way] = r2;
			best[way] = q;
		}
	}
	for (i = 0; i < 6 * WAYS * WAYS; i++)
		if (far[i] > 0.0f)
			p[count++] = best[i];
	return count;
}

/* How much farther out each triangle has to be for all these points to be inside; returns the most. */
static float net_need(const struct net *t, const union vec3 *p, int n, float margin, float *need)
{
	float most = 0.0f;
	int i, j, k;

	for (i = 0; i < t->ntriangles; i++) {
		union vec3 side[3], normal;
		const union vec3 *c[3];
		float all;

		need[i] = 0.0f;
		for (j = 0; j < 3; j++)
			c[j] = &t->at[t->triangle[i][j]];
		for (j = 0; j < 3; j++)		/* inward from each side, through the center */
			vec3_cross(&side[j], c[j], c[(j + 1) % 3]);
		all = vec3_dot(&side[0], c[2]);
		vec3_add(&normal, &side[0], &side[1]);
		vec3_add_self(&normal, &side[2]);
		for (k = 0; k < n; k++) {
			for (j = 0; j < 3; j++)
				if (vec3_dot(&side[j], &p[k]) < 0.0f)
					break;
			if (j == 3)
				need[i] = fmaxf(need[i], vec3_dot(&normal, &p[k]) / all *
						(1.0f + margin / fmaxf(sqrtf(vec3_dot(&p[k], &p[k])), margin)));
		}
		most = fmaxf(most, need[i]);
	}
	return most;
}

/* Lets the net out where the hull would come through it, and no farther than that needs elsewhere;
 * what is round a point that has to come out follows nearly as far, so that it swells and has no
 * peaks or dents. */
#define NET_LETTINGS 60

static void net_let_out(struct net *t, const union vec3 *hull, int nhull, float margin)
{
	float need[2 * NET_MAX], out[NET_MAX], to[NET_MAX];
	int i, j, pass;

	for (i = 0; i < t->n; i++) {
		out[i] = 0.8f;
		vec3_mul_self(&t->at[i], out[i]);
	}
	for (pass = 0; pass < NET_LETTINGS; pass++) {
		net_need(t, hull, nhull, margin, need);
		memcpy(to, out, sizeof(to));
		for (i = 0; i < t->ntriangles; i++)
			for (j = 0; j < 3; j++) {
				int c = t->triangle[i][j], next = t->triangle[i][(j + 1) % 3];

				to[c] = fmaxf(to[c], out[c] * (1.0f + 0.4f * (need[i] - 1.0f)));
				to[c] = fmaxf(to[c], 0.95f * out[next]);
				to[next] = fmaxf(to[next], 0.95f * out[c]);
			}
		for (i = 0; i < t->nmiddle + t->nfree; i++) {
			if (i >= t->nmiddle)
				to[i] = fmaxf(to[i], to[i + t->nfree]);
			vec3_mul_self(&t->at[i], to[i] / out[i]);
			out[i] = to[i];
			if (i >= t->nmiddle)
				out[i + t->nfree] = to[i];
		}
		net_images(t);
	}
}

static int fit_facets(struct shield_form *f, const struct ball *b, const struct outline *o,
			const union vec3 *corner, int n, const struct shield_fit *how)
{
	int wanted = how->count < 24 ? 24 : how->count > 2 * NET_MAX - 8 ? 2 * NET_MAX - 8 : how->count;
	struct net *t = malloc(sizeof(*t));
	union vec3 *p = malloc(sizeof(*p) * 6 * WAYS * WAYS);
	struct skin s;
	float side, need;
	float needs[2 * NET_MAX];
	int i, j, nhull, failed = -1;

	if (!t || !p || fit_skin(&s, b, o, how, 1) != 0)
		goto out;
	side = net_scatter(t, &s, b, wanted);
	net_spread(t, &s, side);
	nhull = net_hull(p, &s, corner, n);
	for (i = 1; i < t->n && net_join(t, i) != 0; i++)
		;
	if (i == t->n || net_turn(t) != 0)
		goto out;
	net_let_out(t, p, nhull, how->margin);
	if (net_turn(t) != 0)
		goto out;
	need = net_need(t, p, nhull, how->margin, needs);
	for (i = 0; i < t->ntriangles; i++) {
		union vec3 c[3], ab, ac, normal;

		for (j = 0; j < 3; j++) {
			vec3_mul(&c[j], &t->at[t->triangle[i][j]], need);
			vec3_add_self(&c[j], &s.center);
		}
		vec3_sub(&ab, &c[1], &c[0]);
		vec3_sub(&ac, &c[2], &c[0]);
		vec3_cross(&normal, &ab, &ac);
		vec3_normalize_self(&normal);
		if (add_panel(f, c, 3, &normal) != 0)
			goto out;
	}
	failed = 0;
out:
	free(t);
	free(p);
	return failed;
}

/* A ball with all of the hull in it. */
static int fit_bubble(struct shield_form *f, const struct outline *o, const struct shield_fit *how)
{
	struct ball *b = make_ball(BUBBLE_SPLITS);
	union vec3 center;
	float radius = 0.0f;
	int i, j, k;

	f->triangle = b ? calloc(b->ntriangles, sizeof(*f->triangle)) : NULL;
	if (!f->triangle) {
		free(b);
		return -1;
	}
	vec3_add(&center, &o->lo, &o->hi);
	vec3_mul_self(&center, 0.5f);
	for (i = 0; i < o->n; i++)
		radius = fmaxf(radius, vec3_dist(&o->p[i], &center));
	radius = (radius + how->margin) * BUBBLE_ROOM;
	for (i = 0; i < b->ntriangles; i++)
		for (j = 0; j < 3; j++) {
			struct shield_form_triangle *t = &f->triangle[i];

			t->normal[j] = b->vertex[b->triangle[i][j]];
			vec3_mul(&t->at[j], &t->normal[j], radius);
			vec3_add_self(&t->at[j], &center);
			for (k = 0; k < 3; k++)
				t->edge[j][k] = radius;		/* it has none */
		}
	f->ntriangles = b->ntriangles;
	f->npanels = 1;
	free(b);
	return 0;
}

/* The grid of cubes, with an empty one all round. */
#define GRID 26

struct grid {
	float size;			/* of a cube */
	union vec3 corner;		/* the grid's lowest */
	int n[3];
	unsigned char in[GRID][GRID][GRID];
};

static void grid_mark(struct grid *g, const union vec3 *p, float margin)
{
	int i, j, lo[3], hi[3], c[3];

	for (j = 0; j < 3; j++) {
		lo[j] = (int) floorf((p->vec[j] - margin - g->corner.vec[j]) / g->size);
		hi[j] = (int) floorf((p->vec[j] + margin - g->corner.vec[j]) / g->size);
	}
	for (i = 0; i < 8; i++) {
		for (j = 0; j < 3; j++) {
			c[j] = i >> j & 1 ? hi[j] : lo[j];
			c[j] = c[j] < 1 ? 1 : c[j] > g->n[j] - 2 ? g->n[j] - 2 : c[j];
		}
		g->in[c[0]][c[1]][c[2]] = 1;
	}
}

/* Every cube between two that are in, along any row, is in too.  Returns whether any was not. */
static int grid_fill(struct grid *g)
{
	int axis, i, j, k, changed = 0;

	for (axis = 0; axis < 3; axis++)
		for (i = 0; i < GRID; i++)
			for (j = 0; j < GRID; j++) {
				unsigned char *row[GRID];
				int first = -1, last = -1;

				for (k = 0; k < GRID; k++) {
					row[k] = axis == 0 ? &g->in[k][i][j] :
						axis == 1 ? &g->in[i][k][j] : &g->in[i][j][k];
					if (*row[k]) {
						first = first < 0 ? k : first;
						last = k;
					}
				}
				for (k = first < 0 ? 0 : first; k <= last; k++) {
					changed |= !*row[k];
					*row[k] = 1;
				}
			}
	return changed;
}

/* One side of a cube: which way it faces along which axis. */
static int add_side(struct shield_form *f, const struct grid *g, const int c[3], int axis, int up)
{
	static const int around[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
	union vec3 corner[4], normal = { { 0.0f, 0.0f, 0.0f } };
	int i, u = (axis + 1) % 3, v = (axis + 2) % 3;

	if (f->npanels >= SHIELD_FORM_MAX_PANELS)
		return -1;
	normal.vec[axis] = up ? 1.0f : -1.0f;
	for (i = 0; i < 4; i++) {
		const int *a = around[up ? i : 3 - i];

		corner[i].vec[axis] = g->corner.vec[axis] + g->size * (c[axis] + up);
		corner[i].vec[u] = g->corner.vec[u] + g->size * (c[u] + a[0]);
		corner[i].vec[v] = g->corner.vec[v] + g->size * (c[v] + a[1]);
	}
	return add_panel(f, corner, 4, &normal);
}

static int make_cubes(struct shield_form *f, struct grid *g, const struct outline *o, const union vec3 *corner,
			int n, float size, float margin)
{
	int i, j, k, c[3];

	memset(g, 0, sizeof(*g));
	g->size = size;
	for (j = 0; j < 3; j++) {
		float length = o->hi.vec[j] - o->lo.vec[j] + 2.0f * margin;

		g->n[j] = (int) ceilf(length / size * 0.9999f) + 2;
		if (g->n[j] > GRID)
			return -1;
		g->corner.vec[j] = 0.5f * (o->lo.vec[j] + o->hi.vec[j]) - 0.5f * size * g->n[j];
	}
	for (i = 0; i < n; i++) {	/* all over each triangle, no farther apart than half a cube */
		const union vec3 *t = &corner[3 * i];
		float longest = fmaxf(vec3_dist(&t[0], &t[1]),
					fmaxf(vec3_dist(&t[1], &t[2]), vec3_dist(&t[2], &t[0])));
		int m = (int) ceilf(longest / (0.5f * size));

		m = m < 1 ? 1 : m;
		for (j = 0; j <= m; j++)
			for (k = 0; j + k <= m; k++) {
				union vec3 p;
				int a;

				for (a = 0; a < 3; a++)
					p.vec[a] = (t[0].vec[a] * j + t[1].vec[a] * k +
							t[2].vec[a] * (m - j - k)) / m;
				grid_mark(g, &p, margin);
			}
	}
	while (grid_fill(g))
		;
	for (c[0] = 1; c[0] < g->n[0] - 1; c[0]++)
		for (c[1] = 1; c[1] < g->n[1] - 1; c[1]++)
			for (c[2] = 1; c[2] < g->n[2] - 1; c[2]++)
				for (i = 0; i < 6 && g->in[c[0]][c[1]][c[2]]; i++) {
					int to[3] = { c[0], c[1], c[2] };

					to[i / 2] += i % 2 ? 1 : -1;
					if (!g->in[to[0]][to[1]][to[2]] && add_side(f, g, c, i / 2, i % 2) != 0)
						return -1;
				}
	return 0;
}

static int fit_cubes(struct shield_form *f, const struct outline *o, const union vec3 *corner, int n,
			const struct shield_fit *how)
{
	struct grid *g = malloc(sizeof(*g));
	float longest = 0.0f, size;
	int j, failed = -1, tries;

	if (!g)
		return -1;
	for (j = 0; j < 3; j++)
		longest = fmaxf(longest, o->hi.vec[j] - o->lo.vec[j] + 2.0f * how->margin);
	size = longest / (how->count < 1 ? 1 : how->count);
	/* Larger cubes, if there would be more sides than there is room for. */
	for (tries = 0; tries < 12 && failed; tries++, size *= 1.15f) {
		f->npanels = f->ntriangles = 0;
		failed = make_cubes(f, g, o, corner, n, size, how->margin);
	}
	free(g);
	return failed;
}

/* The style made of parts.  It is built on the rounded skin, twice: once to find how much larger
 * it has to be for its flat faces to clear the hull, and again that much larger. */

static int add_cover(struct shield_form *f, int panel, const union vec3 *a, const union vec3 *b, const union vec3 *c)
{
	struct shield_form_cover *t = realloc(f->cover, sizeof(*t) * (f->ncovers + 1));

	if (!t)
		return -1;
	f->cover = t;
	t += f->ncovers++;
	t->at[0] = *a;
	t->at[1] = *b;
	t->at[2] = *c;
	t->panel = panel;
	return 0;
}

static int add_cover4(struct shield_form *f, int panel, const union vec3 *c)
{
	return add_cover(f, panel, &c[0], &c[1], &c[2]) || add_cover(f, panel, &c[0], &c[2], &c[3]) ? -1 : 0;
}

static float cover_need(const struct shield_form *f, const struct skin *s, const struct outline *o, float margin)
{
	float need = 1.0f;
	int i;

	for (i = 0; i < f->ncovers; i++) {
		const union vec3 *c = f->cover[i].at;
		union vec3 ab, ac, n, from;
		float away;

		vec3_sub(&ab, &c[1], &c[0]);
		vec3_sub(&ac, &c[2], &c[0]);
		vec3_cross(&n, &ab, &ac);
		vec3_normalize_self(&n);
		vec3_sub(&from, &c[0], &s->center);
		away = vec3_dot(&from, &n);
		if (away > 0.0f)
			need = fmaxf(need, (farthest(o, &n) - vec3_dot(&s->center, &n) + margin) / away);
	}
	return need;
}

/* A face and its thickness, all of one part: the wall round it goes this deep behind it. */
static int add_slab(struct shield_form *f, int part, enum shield_kind kind, const union vec3 *corner, int n,
			const union vec3 *normal, float deep)
{
	int i;

	if (add_face(f, part, kind, corner, n, normal) != 0)
		return -1;
	for (i = 0; i < n; i++) {
		union vec3 side[4], along, out, down;

		vec3_mul(&down, normal, -deep);
		side[0] = corner[(i + 1) % n];
		side[1] = corner[i];
		vec3_add(&side[2], &side[1], &down);
		vec3_add(&side[3], &side[0], &down);
		vec3_sub(&along, &side[0], &side[1]);
		vec3_cross(&out, &along, normal);
		vec3_normalize_self(&out);
		if (add_face(f, part, kind == SHIELD_KIND_PANE ? SHIELD_KIND_WALL : kind, side, 4, &out) != 0)
			return -1;
	}
	return 0;
}

/* A flat plate over these four places on the skin, square with its corners cut off, and smaller than
 * them by the gap between plates. */
static int add_plate(struct shield_form *f, const union vec3 *c, float gap, float cut, float deep)
{
	union vec3 middle = { { 0.0f, 0.0f, 0.0f } }, normal, a, b, corner[8], flat[4];
	int i, part = f->nparts;

	if (part >= SHIELD_FORM_MAX_PARTS)
		return -1;
	for (i = 0; i < 4; i++)
		vec3_add_self(&middle, &c[i]);
	vec3_mul_self(&middle, 0.25f);
	vec3_sub(&a, &c[2], &c[0]);
	vec3_sub(&b, &c[3], &c[1]);
	vec3_cross(&normal, &a, &b);
	vec3_normalize_self(&normal);
	for (i = 0; i < 4; i++) {
		vec3_sub(&a, &c[i], &middle);
		vec3_mul(&b, &normal, vec3_dot(&a, &normal));
		vec3_sub_self(&a, &b);
		vec3_mul_self(&a, 1.0f - gap);
		vec3_add(&flat[i], &middle, &a);
	}
	for (i = 0; i < 8; i++) {
		const union vec3 *here = &flat[i / 2], *there = &flat[(i / 2 + (i % 2 ? 1 : 3)) % 4];

		vec3_sub(&a, there, here);
		vec3_mul_self(&a, cut);
		vec3_add(&corner[i], here, &a);
	}
	f->middle[part] = middle;
	f->outward[part] = normal;
	f->nparts++;
	if (add_cover4(f, part, c) != 0)
		return -1;
	return add_slab(f, part, SHIELD_KIND_PANE, corner, 8, &normal, deep);
}

/* The place on the skin at x and y, -1 to 1, on one side of the box that rules it. */
static void ruled(const struct skin *s, int face, float x, float y, union vec3 *at)
{
	int a = face / 2;
	float up = face % 2 ? 1.0f : -1.0f;
	union vec3 u, normal;

	u.vec[a] = up;
	u.vec[(a + 1) % 3] = up * tanf(x * (float) M_PI / 4.0f);
	u.vec[(a + 2) % 3] = tanf(y * (float) M_PI / 4.0f);
	skin_at(s, &u, at, &normal);
	vec3_add_self(at, &s->center);
}

/* How far it is over the skin across the middle of that side, one way or the other. */
static float ruled_across(const struct skin *s, int face, int other)
{
	union vec3 at, last = { { 0.0f, 0.0f, 0.0f } };
	float all = 0.0f;
	int i;

	for (i = 0; i <= 16; i++) {
		float x = i / 8.0f - 1.0f;

		ruled(s, face, other ? 0.0f : x, other ? x : 0.0f, &at);
		all += i ? vec3_dist(&at, &last) : 0.0f;
		last = at;
	}
	return all;
}

/* Squares all over the skin, as a box's six sides are ruled, so many to its length. */
static int add_plates(struct shield_form *f, const struct skin *s, int count, float gap, float cut, float deep)
{
	float side = 2.0f * s->size / count;
	float across[3] = { 0.0f, 0.0f, 0.0f };
	int face, i, j, k, n[3];

	/* As many each way on every side of the box, so that they meet along its edges. */
	for (face = 0; face < 6; face++) {
		across[(face / 2 + 1) % 3] += 0.25f * ruled_across(s, face, 0);
		across[(face / 2 + 2) % 3] += 0.25f * ruled_across(s, face, 1);
	}
	for (i = 0; i < 3; i++)
		n[i] = across[i] < 1.5f * side ? 1 : (int) (across[i] / side + 0.5f);
	for (face = 0; face < 6; face++) {
		int nb = n[(face / 2 + 1) % 3], nc = n[(face / 2 + 2) % 3];

		for (i = 0; i < nb; i++)
			for (j = 0; j < nc; j++) {
				union vec3 corner[4];

				for (k = 0; k < 4; k++)
					ruled(s, face, 2.0f * (i + (k == 1 || k == 2)) / nb - 1.0f,
						2.0f * (j + (k > 1)) / nc - 1.0f, &corner[k]);
				if (add_plate(f, corner, gap, cut, deep) != 0)
					return -1;
			}
	}
	return 0;
}

static int make_panels(struct shield_form *f, const struct skin *s, int count)
{
	const float deep = 0.02f * s->size;

	if (add_plates(f, s, count, 0.035f, 0.08f, deep) != 0)
		return -1;
	f->npanels = f->nparts;
	return 0;
}

static int build_parts(struct shield_form *f, const struct ball *b, const struct outline *o,
			const struct shield_fit *how, int count)
{
	struct skin s;
	int pass, failed = fit_skin(&s, b, o, how, 1);

	s.scale *= 1.03f;	/* room for what moves inward */
	for (pass = 0; pass < 2 && !failed; pass++) {
		f->ntriangles = f->ncovers = f->npanels = f->nparts = 0;
		failed = make_panels(f, &s, count);
		if (!pass && !failed)
			s.scale *= cover_need(f, &s, o, how->margin);
	}
	return failed;
}

/* Larger parts, if there would be more than there is room for. */
static int fit_parts(struct shield_form *f, const struct ball *b, const struct outline *o,
			const struct shield_fit *how)
{
	int count, failed = -1;

	for (count = how->count < 3 ? 3 : how->count; failed && count > 0; count--)
		failed = build_parts(f, b, o, how, count);
	return failed;
}

int shield_form_smooth(enum shield_style style)
{
	return style == SHIELD_ROUNDED || style == SHIELD_BUBBLE || style == SHIELD_CELLS ||
		style == SHIELD_NET;
}

int shield_form_nfaces(const struct shield_form *f)
{
	return f->ncovers ? f->ncovers : f->ntriangles;
}

int shield_form_face(const struct shield_form *f, int i, union vec3 at[3])
{
	memcpy(at, f->ncovers ? f->cover[i].at : f->triangle[i].at, 3 * sizeof(*at));
	return f->ncovers ? f->cover[i].panel : f->triangle[i].panel;
}

void shield_form_free(struct shield_form *f)
{
	free(f->triangle);
	free(f->cover);
	memset(f, 0, sizeof(*f));
}

int shield_form_fit(struct shield_form *f, const union vec3 *corner, int n, const struct shield_fit *how)
{
	struct ball *b = make_ball(BALL_SPLITS);
	struct outline *o = malloc(sizeof(*o));
	int i, j, failed = -1;

	shield_form_free(f);
	f->style = how->style;
	if (b && o && n > 0) {
		find_outline(o, b, corner, 3 * n);
		if (vec3_dist(&o->lo, &o->hi) > 0.0f)
			switch (how->style) {
			case SHIELD_GLASS:
				failed = fit_glass(f, corner, n, how);
				break;
			case SHIELD_ROUNDED:
			case SHIELD_CELLS:
			case SHIELD_NET:
				failed = fit_rounded(f, b, o, how);
				break;
			case SHIELD_FACETS:
				failed = fit_facets(f, b, o, corner, n, how);
				break;
			case SHIELD_CUBES:
				failed = fit_cubes(f, o, corner, n, how);
				break;
			case SHIELD_BUBBLE:
				failed = fit_bubble(f, o, how);
				break;
			case SHIELD_PANELS:
				failed = fit_parts(f, b, o, how);
				break;
			case SHIELD_NSTYLES:
				break;
			}
		vec3_add(&f->center, &o->lo, &o->hi);
		vec3_mul_self(&f->center, 0.5f);
	}
	free(b);
	free(o);
	if (failed) {
		shield_form_free(f);
		return -1;
	}
	for (i = 0; i < f->ntriangles; i++)
		for (j = 0; j < 3; j++)
			f->radius = fmaxf(f->radius, vec3_dist(&f->triangle[i].at[j], &f->center));
	return 0;
}

int shield_form_strike(const struct shield_form *f, const union vec3 *from,
			const union vec3 *direction, union vec3 *at)
{
	float nearest = HUGE_VALF;
	int i, j, found = -1;

	for (i = 0; i < shield_form_nfaces(f); i++) {
		union vec3 c[3], ab, ac, normal, side;
		float facing, t;
		int panel = shield_form_face(f, i, c);

		for (j = 0; j < 3; j++)
			vec3_sub_self(&c[j], from);
		vec3_sub(&ab, &c[1], &c[0]);
		vec3_sub(&ac, &c[2], &c[0]);
		vec3_cross(&normal, &ab, &ac);
		facing = vec3_dot(&normal, direction);
		if (facing >= 0.0f)
			continue;	/* its inside */
		t = vec3_dot(&normal, &c[0]) / facing;
		if (t < 0.0f || t >= nearest)
			continue;
		for (j = 0; j < 3; j++) {	/* does it pass between the corners? */
			vec3_cross(&side, &c[j], &c[(j + 1) % 3]);
			if (vec3_dot(&side, direction) > 0.0f)
				break;
		}
		if (j < 3)
			continue;
		nearest = t;
		found = panel;
	}
	if (found >= 0 && at) {
		vec3_mul(at, direction, nearest);
		vec3_add_self(at, from);
	}
	return found;
}
