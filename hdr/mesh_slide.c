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
#include "vertex.h"
#include "triangle.h"
#include "mesh.h"
#include "mesh_slide.h"

#define LEVEL_SHARE 0.6		/* a level ends when this share of its triangles is left */
#define FEWEST_TRIANGLES 8
/* What a corner costs whose paint cannot follow it, as a share of how far it moves: a texture
 * island that does not reach the vertex it collapses onto is stretched there instead. */
#define STRETCH_COST 0.25
/* How deep to look for another surface behind or before each point, as a share of the mesh's size,
 * and how much of the way to it a point may stray before one shows through the other. */
#define GAP_REACH 0.01
#define GAP_SHARE 0.06
#define GAP_GRID 96		/* cells along the mesh's longest side */

/* The squared distance to a set of planes, weighted by area (Garland and Heckbert 1997). */
struct quadric {
	double a2, ab, ac, ad, b2, bc, bd, c2, cd, d2, w;
};

/* What a triangle's corner looks like. */
struct look {
	float uv[2];
	float normal[3];
	float tangent[4];
};

/* What struct slider's dead says of a triangle that has collapsed. */
#define DEAD 1
#define JUST_DEAD 2

struct entry {
	double cost;
	int point, version;
};

struct slider {
	int ncorners, npoints, live;
	int *point;		/* of each corner */
	int *next;		/* the next corner at the same point, or -1 */
	int *first, *last;	/* each point's corners, those of dead triangles too */
	double (*pos)[3];	/* of each point */
	struct look *look;	/* of each corner */
	unsigned char *dead;	/* each triangle: collapsed, though still sliding this level */
	struct quadric *q;
	double *gap;		/* from each point to another solid's surface, or HUGE_VAL */
	int *version, *onto;	/* of each point: its last change, and where it would best go */
	int *mark, marker;	/* points already seen, for walking round one */
	struct entry *heap;
	int nheap, heap_size;
	double worst;		/* the greatest squared error so far */
};

static void quadric_add(struct quadric *q, const struct quadric *r)
{
	q->a2 += r->a2;
	q->ab += r->ab;
	q->ac += r->ac;
	q->ad += r->ad;
	q->b2 += r->b2;
	q->bc += r->bc;
	q->bd += r->bd;
	q->c2 += r->c2;
	q->cd += r->cd;
	q->d2 += r->d2;
	q->w += r->w;
}

static void quadric_plane(struct quadric *q, const double *n, const double *p, double w)
{
	double d = -(n[0] * p[0] + n[1] * p[1] + n[2] * p[2]);

	q->a2 = w * n[0] * n[0];
	q->ab = w * n[0] * n[1];
	q->ac = w * n[0] * n[2];
	q->ad = w * n[0] * d;
	q->b2 = w * n[1] * n[1];
	q->bc = w * n[1] * n[2];
	q->bd = w * n[1] * d;
	q->c2 = w * n[2] * n[2];
	q->cd = w * n[2] * d;
	q->d2 = w * d * d;
	q->w = w;
}

static double quadric_at(const struct quadric *q, const double *p)
{
	double e = q->a2 * p[0] * p[0] + q->b2 * p[1] * p[1] + q->c2 * p[2] * p[2] + q->d2 +
		2.0 * (q->ab * p[0] * p[1] + q->ac * p[0] * p[2] + q->bc * p[1] * p[2] +
			q->ad * p[0] + q->bd * p[1] + q->cd * p[2]);

	return e > 0.0 && q->w > 0.0 ? e / q->w : 0.0;
}

/* The unit normal of a triangle and its area; 0 if it has none. */
static double triangle_normal(const double *a, const double *b, const double *c, double *n)
{
	double u[3], v[3], len;
	int i;

	for (i = 0; i < 3; i++) {
		u[i] = b[i] - a[i];
		v[i] = c[i] - a[i];
	}
	n[0] = u[1] * v[2] - u[2] * v[1];
	n[1] = u[2] * v[0] - u[0] * v[2];
	n[2] = u[0] * v[1] - u[1] * v[0];
	len = sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
	if (len < 1e-14)
		return 0.0;
	for (i = 0; i < 3; i++)
		n[i] /= len;
	return 0.5 * len;
}

/* The corner of corner C's triangle that is at point B, or -1. */
static int corner_at(const struct slider *s, int c, int b)
{
	int t = c - c % 3, i;

	for (i = t; i < t + 3; i++)
		if (s->point[i] == b)
			return i;
	return -1;
}

static int same_uv(const struct look *a, const struct look *b)
{
	return a->uv[0] == b->uv[0] && a->uv[1] == b->uv[1];
}

static int same_normal(const struct look *a, const struct look *b)
{
	return a->normal[0] * b->normal[0] + a->normal[1] * b->normal[1] +
		a->normal[2] * b->normal[2] > 0.999f;
}

/* Collapsing A onto B, the corner whose looks C, at A, takes on there: that at B of a triangle
 * holding the edge, on the same texture island as C, preferably shaded as one with it.  -1 if the
 * island has no such edge. */
static int followed(const struct slider *s, int c, int a, int b)
{
	int k, at_b, found = -1;

	for (k = s->first[a]; k >= 0; k = s->next[k]) {
		at_b = corner_at(s, k, b);
		if (at_b < 0 || !same_uv(&s->look[k], &s->look[c]))
			continue;
		if (same_normal(&s->look[k], &s->look[c]))
			return at_b;
		found = at_b;
	}
	return found;
}

/* The squared error of collapsing point A onto B. */
static double collapse_cost(const struct slider *s, int a, int b)
{
	const double *pa = s->pos[a], *pb = s->pos[b];
	double move = (pa[0] - pb[0]) * (pa[0] - pb[0]) + (pa[1] - pb[1]) * (pa[1] - pb[1]) +
			(pa[2] - pb[2]) * (pa[2] - pb[2]);
	double error;
	int c, turned = 0, stretched = 0;

	for (c = s->first[a]; c >= 0 && !(turned && stretched); c = s->next[c]) {
		int t = c - c % 3;
		const double *p1, *p2;
		double was[3], is[3];

		if (s->dead[t / 3] || corner_at(s, c, b) >= 0)
			continue;
		p1 = s->pos[s->point[t + (c - t + 1) % 3]];
		p2 = s->pos[s->point[t + (c - t + 2) % 3]];
		if (!turned && triangle_normal(pa, p1, p2, was) > 0.0)
			turned = triangle_normal(pb, p1, p2, is) <= 0.0 ||
				was[0] * is[0] + was[1] * is[1] + was[2] * is[2] < 0.2;
		if (!stretched)
			stretched = followed(s, c, a, b) < 0;
	}
	/* A face turned over is not forbidden, or slivers could never go: it costs the move.  So does
	 * one that another surface close to it may come through: however small the error, the patch
	 * that shows is as broad as the move. */
	error = quadric_at(&s->q[a], pb);
	if (error > GAP_SHARE * GAP_SHARE * s->gap[a] * s->gap[a])
		turned = 1;
	return error + (turned ? move : 0.0) +
		(stretched ? STRETCH_COST * STRETCH_COST * move : 0.0);
}

static int push(struct slider *s, double cost, int point)
{
	int i, up;

	if (s->nheap == s->heap_size) {
		int size = s->heap_size ? 2 * s->heap_size : 4096;
		struct entry *h = realloc(s->heap, size * sizeof(*h));

		if (!h)
			return -1;
		s->heap = h;
		s->heap_size = size;
	}
	for (i = s->nheap++; i > 0; i = up) {
		up = (i - 1) / 2;
		if (s->heap[up].cost <= cost)
			break;
		s->heap[i] = s->heap[up];
	}
	s->heap[i].cost = cost;
	s->heap[i].point = point;
	s->heap[i].version = s->version[point];
	return 0;
}

static struct entry pop(struct slider *s)
{
	struct entry top = s->heap[0], e = s->heap[--s->nheap];
	int i = 0, down;

	while ((down = 2 * i + 1) < s->nheap) {
		if (down + 1 < s->nheap && s->heap[down + 1].cost < s->heap[down].cost)
			down++;
		if (e.cost <= s->heap[down].cost)
			break;
		s->heap[i] = s->heap[down];
		i = down;
	}
	s->heap[i] = e;
	return top;
}

/* Find where point A would best go, and queue it. */
static int consider(struct slider *s, int a)
{
	double best = -1.0;
	int c, i;

	s->version[a]++;
	s->onto[a] = -1;
	s->marker++;
	for (c = s->first[a]; c >= 0; c = s->next[c]) {
		if (s->dead[c / 3])
			continue;
		for (i = 1; i < 3; i++) {
			int b = s->point[c - c % 3 + (c % 3 + i) % 3];
			double cost;

			if (b == a || s->mark[b] == s->marker)
				continue;
			s->mark[b] = s->marker;
			cost = collapse_cost(s, a, b);
			if (best < 0.0 || cost < best) {
				best = cost;
				s->onto[a] = b;
			}
		}
	}
	return s->onto[a] < 0 ? 0 : push(s, best, a);
}

/* How corner C, at point A, looks once A is at B. */
static struct look look_after(const struct slider *s, int c, int a, int b)
{
	struct look l = s->look[c];
	int near = corner_at(s, c, b);

	if (near < 0)
		near = followed(s, c, a, b);
	if (near < 0)
		return l;	/* stretched */
	/* Shaded as one with the surface it follows, or a facet that keeps its own shading. */
	if (same_normal(&s->look[corner_at(s, near, a)], &l))
		return s->look[near];
	l.uv[0] = s->look[near].uv[0];
	l.uv[1] = s->look[near].uv[1];
	return l;
}

/* Move all of A's corners to B, their looks following where they can. */
static int collapse(struct slider *s, int a, int b)
{
	struct look *look;
	int c, i, n = 0, *near;

	/* All worked out before any is changed, as each is found by what the others are. */
	for (c = s->first[a]; c >= 0; c = s->next[c])
		n++;
	look = malloc(n * sizeof(*look));
	if (!look)
		return -1;
	for (c = s->first[a], i = 0; c >= 0; c = s->next[c])
		look[i++] = look_after(s, c, a, b);
	for (c = s->first[a], i = 0; c >= 0; c = s->next[c])
		s->look[c] = look[i++];
	free(look);
	for (c = s->first[a]; c >= 0; c = s->next[c]) {
		if (!s->dead[c / 3] && corner_at(s, c, b) >= 0) {
			s->dead[c / 3] = JUST_DEAD;
			s->live--;
		}
		s->point[c] = b;
	}
	s->next[s->last[b]] = s->first[a];
	s->last[b] = s->last[a];
	s->first[a] = s->last[a] = -1;
	s->version[a]++;
	quadric_add(&s->q[b], &s->q[a]);
	s->gap[b] = fmin(s->gap[a], s->gap[b]);

	/* Everything round B has new neighbours or new angles; so has the far corner of a triangle
	 * this collapsed, which may not touch B any more, yet have been bound for A. */
	for (c = s->first[b], n = 0; c >= 0; c = s->next[c])
		n += s->dead[c / 3] == DEAD ? 0 : 2;
	near = malloc((n + 1) * sizeof(*near));
	if (!near)
		return -1;
	s->marker++;
	s->mark[b] = s->marker;
	for (c = s->first[b], n = 0; c >= 0; c = s->next[c]) {
		for (i = 1; i < 3 && s->dead[c / 3] != DEAD; i++) {
			int p = s->point[c - c % 3 + (c % 3 + i) % 3];

			if (s->mark[p] != s->marker) {
				s->mark[p] = s->marker;
				near[n++] = p;
			}
		}
	}
	near[n++] = b;
	for (c = s->first[b]; c >= 0; c = s->next[c])
		if (s->dead[c / 3])
			s->dead[c / 3] = DEAD;
	for (i = 0; i < n; i++)
		if (consider(s, near[i])) {
			free(near);
			return -1;
		}
	free(near);
	return 0;
}

static unsigned int hash_of(const void *data, size_t size)
{
	const unsigned char *b = data;
	unsigned int h = 2166136261u;
	size_t i;

	for (i = 0; i < size; i++)
		h = (h ^ b[i]) * 16777619u;
	return h ^ h >> 15;
}

/* Number each of N records of SIZE bytes by the distinct ones, in the order they come; into
 * FIRST where each distinct one first is.  How many there are, or -1. */
static int number_distinct(const void *data, int n, size_t size, int *number, int *first)
{
	const char *d = data;
	int size_2 = 16, i, count = 0, *table;
	unsigned int h;

	while (size_2 < 2 * n)
		size_2 *= 2;
	table = malloc(size_2 * sizeof(*table));
	if (!table)
		return -1;
	memset(table, -1, size_2 * sizeof(*table));
	for (i = 0; i < n; i++) {
		h = hash_of(d + i * size, size) & (size_2 - 1);
		while (table[h] >= 0 && memcmp(d + first[table[h]] * size, d + i * size, size) != 0)
			h = (h + 1) & (size_2 - 1);
		if (table[h] < 0) {
			first[count] = i;
			table[h] = count++;
		}
		number[i] = table[h];
	}
	free(table);
	return count;
}

static short pack(float f)
{
	return (short) lrintf(32767.0f * fmaxf(-1.0f, fminf(1.0f, f)));
}

static void put_look(const struct look *l, float *uv, short *normal, short *tangent)
{
	int i;

	uv[0] = l->uv[0];
	uv[1] = l->uv[1];
	for (i = 0; i < 3; i++)
		normal[i] = pack(l->normal[i]);
	normal[3] = 0;
	for (i = 0; i < 4; i++)
		tangent[i] = pack(l->tangent[i]);
}

/* Fill in a level's vertices from its N triangles T: how they were, in V already, and are now. */
static int finish_level(struct slider *s, struct mesh_slide_level *l, struct mesh_slide_vertex *v,
			const int *t, int n)
{
	int i, j, *number = malloc(3 * n * sizeof(*number)), *first = malloc(3 * n * sizeof(*first));

	if (!number || !first)
		goto fail;
	for (i = 0; i < 3 * n; i++) {
		int c = 3 * t[i / 3] + i % 3;

		for (j = 0; j < 3; j++)
			v[i].pos2[j] = (float) s->pos[s->point[c]][j];
		put_look(&s->look[c], v[i].uv2, v[i].normal2, v[i].tangent2);
	}
	l->nindices = 3 * n;
	l->nvertices = number_distinct(v, 3 * n, sizeof(*v), number, first);
	if (l->nvertices < 0)
		goto fail;
	l->v = malloc(l->nvertices * sizeof(*l->v));
	l->index = malloc(l->nindices * sizeof(*l->index));
	if (!l->v || !l->index)
		goto fail;
	for (i = 0; i < l->nvertices; i++)
		l->v[i] = v[first[i]];
	for (i = 0; i < l->nindices; i++)
		l->index[i] = number[i];
	free(number);
	free(first);
	return 0;
fail:
	free(number);
	free(first);
	return -1;
}

/* Take the triangles that have collapsed out of their points' lists. */
static void bury_dead(struct slider *s)
{
	int p, c, next, last;

	for (p = 0; p < s->npoints; p++) {
		last = -1;
		for (c = s->first[p]; c >= 0; c = next) {
			next = s->next[c];
			if (s->dead[c / 3])
				continue;
			if (last < 0)
				s->first[p] = c;
			else
				s->next[last] = c;
			last = c;
		}
		if (last < 0)
			s->first[p] = -1;
		else
			s->next[last] = -1;
		s->last[p] = last;
	}
}

static int build_level(struct slider *s, struct mesh_slide_level *l)
{
	int i, j, n = 0, target, ntriangles = s->ncorners / 3, result = -1;
	int *t = malloc(s->live * sizeof(*t));
	struct mesh_slide_vertex *v = calloc(3 * s->live, sizeof(*v));

	if (!t || !v)
		goto out;
	for (i = 0; i < ntriangles; i++)
		if (!s->dead[i])
			t[n++] = i;
	for (i = 0; i < 3 * n; i++) {
		int c = 3 * t[i / 3] + i % 3;

		for (j = 0; j < 3; j++)
			v[i].pos[j] = (float) s->pos[s->point[c]][j];
		put_look(&s->look[c], v[i].uv, v[i].normal, v[i].tangent);
	}
	l->error = (float) sqrt(s->worst);
	target = (int) (LEVEL_SHARE * n);
	while (s->live > target && s->nheap > 0) {
		struct entry e = pop(s);

		if (e.version != s->version[e.point])
			continue;
		if (e.cost > s->worst)
			s->worst = e.cost;
		if (collapse(s, e.point, s->onto[e.point]))
			goto out;
	}
	l->end_error = (float) sqrt(s->worst);
	result = finish_level(s, l, v, t, n);
	bury_dead(s);
out:
	free(t);
	free(v);
	return result;
}

/* Corners' places and looks from the mesh, and the points they share. */
static int read_corners(struct slider *s, const struct mesh *m)
{
	float (*p)[3] = calloc(s->ncorners, sizeof(*p));
	int *first = malloc(s->ncorners * sizeof(*first));
	int i, j;

	if (!p || !first)
		goto fail;
	for (i = 0; i < s->ncorners; i++) {
		const struct triangle *t = &m->t[i / 3];
		const struct vertex *v = t->v[i % 3], *n = &t->vnormal[i % 3];
		const struct vertex *tv = &t->vtangent[i % 3], *bv = &t->vbitangent[i % 3];
		struct look *l = &s->look[i];

		/* + 0.0f so that a -0 is the same place as a 0. */
		p[i][0] = v->x + 0.0f;
		p[i][1] = v->y + 0.0f;
		p[i][2] = v->z + 0.0f;
		l->uv[0] = m->tex ? m->tex[i].u : 0.0f;
		l->uv[1] = m->tex ? m->tex[i].v : 0.0f;
		l->normal[0] = n->x;
		l->normal[1] = n->y;
		l->normal[2] = n->z;
		l->tangent[0] = tv->x;
		l->tangent[1] = tv->y;
		l->tangent[2] = tv->z;
		l->tangent[3] = (n->y * tv->z - n->z * tv->y) * bv->x +
				(n->z * tv->x - n->x * tv->z) * bv->y +
				(n->x * tv->y - n->y * tv->x) * bv->z < 0.0f ? -1.0f : 1.0f;
	}
	s->npoints = number_distinct(p, s->ncorners, sizeof(p[0]), s->point, first);
	if (s->npoints < 0)
		goto fail;
	for (i = 0; i < s->npoints; i++)
		for (j = 0; j < 3; j++)
			s->pos[i][j] = p[first[i]][j];
	free(p);
	free(first);
	return 0;
fail:
	free(p);
	free(first);
	return -1;
}

/* Is triangle T, which has the points A and B, the only one that has them both? */
static int is_open_edge(const struct slider *s, int t, int a, int b)
{
	int i;

	for (i = s->first[a]; i >= 0; i = s->next[i]) {
		const int *p = &s->point[i - i % 3];

		if (i / 3 != t && !s->dead[i / 3] && (p[0] == b || p[1] == b || p[2] == b))
			return 0;
	}
	return 1;
}

/* Where a surface ends, as a moving part's does where it was cut from the rest, it is as much a loss
 * for its edge to draw back along the surface as to leave it: so the edge counts as a plane too, square
 * to the triangle with the normal N. */
static void hold_edge(struct slider *s, const double *n, int a, int b)
{
	const double *p = s->pos[a];
	double e[3], out[3], length = 0.0;
	struct quadric q;
	int i;

	for (i = 0; i < 3; i++) {
		e[i] = s->pos[b][i] - p[i];
		length += e[i] * e[i];
	}
	length = sqrt(length);
	if (length <= 0.0)
		return;
	for (i = 0; i < 3; i++)
		out[i] = (e[(i + 1) % 3] * n[(i + 2) % 3] - e[(i + 2) % 3] * n[(i + 1) % 3]) / length;
	quadric_plane(&q, out, p, length * length);
	quadric_add(&s->q[a], &q);
	quadric_add(&s->q[b], &q);
}

/* Each point's list of corners, and the planes of the triangles there. */
static void gather(struct slider *s)
{
	int i;

	for (i = 0; i < s->npoints; i++)
		s->first[i] = s->last[i] = s->onto[i] = -1;
	for (i = 0; i < s->ncorners; i++) {
		int t = i - i % 3, a = s->point[i];
		const int *p = &s->point[t];

		if (p[0] == p[1] || p[1] == p[2] || p[2] == p[0]) {
			s->live -= !s->dead[i / 3];
			s->dead[i / 3] = DEAD;
			continue;
		}
		s->next[i] = -1;
		if (s->first[a] < 0)
			s->first[a] = i;
		else
			s->next[s->last[a]] = i;
		s->last[a] = i;
	}
	for (i = 0; i < s->ncorners; i += 3) {
		const double *p0 = s->pos[s->point[i]];
		struct quadric q;
		double n[3], area;
		int k;

		if (s->dead[i / 3])
			continue;
		area = triangle_normal(p0, s->pos[s->point[i + 1]], s->pos[s->point[i + 2]], n);
		if (area <= 0.0)
			continue;
		quadric_plane(&q, n, p0, area);
		for (k = 0; k < 3; k++)
			quadric_add(&s->q[s->point[i + k]], &q);
		for (k = 0; k < 3; k++)
			if (is_open_edge(s, i / 3, s->point[i + k], s->point[i + (k + 1) % 3]))
				hold_edge(s, n, s->point[i + k], s->point[i + (k + 1) % 3]);
	}
}

/* A grid over the mesh: the triangles whose boxes reach into each cell. */
struct grid {
	double lo[3], cell;
	int size[3];
	int *start;		/* of each cell in list, and one more */
	int *list;
};

static int grid_cell(const struct grid *g, double p, int axis)
{
	int i = (int) floor((p - g->lo[axis]) / g->cell);

	return i < 0 ? 0 : i >= g->size[axis] ? g->size[axis] - 1 : i;
}

/* The cells that a box from LO to HI reaches into. */
static void grid_range(const struct grid *g, const double *lo, const double *hi, int *from, int *to)
{
	int i;

	for (i = 0; i < 3; i++) {
		from[i] = grid_cell(g, lo[i], i);
		to[i] = grid_cell(g, hi[i], i);
	}
}

static void triangle_box(const struct slider *s, int t, double *lo, double *hi)
{
	int i, k;

	for (i = 0; i < 3; i++) {
		lo[i] = hi[i] = s->pos[s->point[3 * t]][i];
		for (k = 1; k < 3; k++) {
			lo[i] = fmin(lo[i], s->pos[s->point[3 * t + k]][i]);
			hi[i] = fmax(hi[i], s->pos[s->point[3 * t + k]][i]);
		}
	}
}

/* Its longest side, or -1. */
static double grid_build(struct grid *g, const struct slider *s)
{
	double hi[3], a[3], b[3], size = 0.0;
	int i, j, t, pass, x[3], from[3], to[3], ncells;

	for (i = 0; i < 3; i++)
		g->lo[i] = hi[i] = s->pos[0][i];
	for (j = 1; j < s->npoints; j++)
		for (i = 0; i < 3; i++) {
			g->lo[i] = fmin(g->lo[i], s->pos[j][i]);
			hi[i] = fmax(hi[i], s->pos[j][i]);
		}
	for (i = 0; i < 3; i++)
		size = fmax(size, hi[i] - g->lo[i]);
	g->cell = size > 0.0 ? size / GAP_GRID : 1.0;
	for (i = 0, ncells = 1; i < 3; i++) {
		g->size[i] = 1 + (int) ((hi[i] - g->lo[i]) / g->cell);
		ncells *= g->size[i];
	}
	g->start = calloc(ncells + 2, sizeof(*g->start));
	if (!g->start)
		return -1.0;
	/* First how many each cell holds, two along; then which, each filling from its start. */
	for (pass = 0; pass < 2; pass++) {
		for (t = 0; t < s->ncorners / 3; t++) {
			if (s->dead[t])
				continue;
			triangle_box(s, t, a, b);
			grid_range(g, a, b, from, to);
			for (x[0] = from[0]; x[0] <= to[0]; x[0]++)
				for (x[1] = from[1]; x[1] <= to[1]; x[1]++)
					for (x[2] = from[2]; x[2] <= to[2]; x[2]++) {
						i = (x[0] * g->size[1] + x[1]) * g->size[2] + x[2];
						if (pass)
							g->list[g->start[i + 1]++] = t;
						else
							g->start[i + 2]++;
					}
		}
		if (pass)
			break;
		for (i = 2; i < ncells + 2; i++)
			g->start[i] += g->start[i - 1];
		g->list = malloc((g->start[ncells + 1] + 1) * sizeof(*g->list));
		if (!g->list)
			return -1.0;
	}
	return size;
}

/* How far from P along the unit vector N, either way, a triangle is; HUGE_VAL if it is not. */
static double line_meets(const double *p, const double *n, const double *a, const double *b, const double *c)
{
	double u[3], v[3], w[3], h[3], k[3], det, x, y;
	int i;

	for (i = 0; i < 3; i++) {
		u[i] = b[i] - a[i];
		v[i] = c[i] - a[i];
		w[i] = p[i] - a[i];
	}
	for (i = 0; i < 3; i++) {
		int j = (i + 1) % 3, l = (i + 2) % 3;

		h[i] = n[j] * v[l] - n[l] * v[j];
		k[i] = w[j] * u[l] - w[l] * u[j];
	}
	det = u[0] * h[0] + u[1] * h[1] + u[2] * h[2];
	if (fabs(det) < 1e-14)
		return HUGE_VAL;
	x = (w[0] * h[0] + w[1] * h[1] + w[2] * h[2]) / det;
	y = (n[0] * k[0] + n[1] * k[1] + n[2] * k[2]) / det;
	if (x < 0.0 || y < 0.0 || x + y > 1.0)
		return HUGE_VAL;
	return fabs((v[0] * k[0] + v[1] * k[1] + v[2] * k[2]) / det);
}

static int solid_of(int *solid, int p)
{
	while (solid[p] != p) {
		solid[p] = solid[solid[p]];
		p = solid[p];
	}
	return p;
}

/* How near each point is to the surface of another solid, straight in or out from it: a hull's
 * plates over its core.  Points are of one solid that triangles join. */
static int find_gaps(struct slider *s)
{
	struct grid g;
	int *solid = malloc(s->npoints * sizeof(*solid));
	double size, reach;
	int c, i, p, result = -1;

	memset(&g, 0, sizeof(g));
	if (!solid)
		return -1;
	size = grid_build(&g, s);
	if (size < 0.0)
		goto out;
	reach = GAP_REACH * size;
	for (p = 0; p < s->npoints; p++) {
		solid[p] = p;
		s->gap[p] = HUGE_VAL;
	}
	for (c = 0; c < s->ncorners; c++)
		if (!s->dead[c / 3])
			solid[solid_of(solid, s->point[c])] = solid_of(solid, s->point[c - c % 3]);
	for (p = 0; p < s->npoints; p++) {
		double n[3] = { 0 }, one[3], lo[3], hi[3], len;
		int x[3], from[3], to[3];

		for (c = s->first[p]; c >= 0; c = s->next[c]) {
			int t = c - c % 3;
			double area = triangle_normal(s->pos[s->point[t]], s->pos[s->point[t + 1]],
							s->pos[s->point[t + 2]], one);

			for (i = 0; i < 3 && area > 0.0; i++)
				n[i] += area * one[i];
		}
		len = sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
		if (len <= 0.0)
			continue;
		for (i = 0; i < 3; i++) {
			n[i] /= len;
			lo[i] = s->pos[p][i] - reach * fabs(n[i]);
			hi[i] = s->pos[p][i] + reach * fabs(n[i]);
		}
		grid_range(&g, lo, hi, from, to);
		for (x[0] = from[0]; x[0] <= to[0]; x[0]++)
			for (x[1] = from[1]; x[1] <= to[1]; x[1]++)
				for (x[2] = from[2]; x[2] <= to[2]; x[2]++) {
					i = (x[0] * g.size[1] + x[1]) * g.size[2] + x[2];
					for (c = g.start[i]; c < g.start[i + 1]; c++) {
						const int *q = &s->point[3 * g.list[c]];
						double d;

						if (solid_of(solid, q[0]) == solid_of(solid, p))
							continue;
						d = line_meets(s->pos[p], n, s->pos[q[0]],
								s->pos[q[1]], s->pos[q[2]]);
						if (d <= reach && d < s->gap[p])
							s->gap[p] = d;
					}
				}
	}
	result = 0;
out:
	free(g.start);
	free(g.list);
	free(solid);
	return result;
}

static void slider_free(struct slider *s)
{
	free(s->gap);
	free(s->point);
	free(s->next);
	free(s->first);
	free(s->last);
	free(s->pos);
	free(s->look);
	free(s->dead);
	free(s->q);
	free(s->version);
	free(s->onto);
	free(s->mark);
	free(s->heap);
}

struct mesh_slide *mesh_slide_build(const struct mesh *m)
{
	struct slider s = { 0 };
	struct mesh_slide *out = NULL;
	int i, n = 3 * m->ntriangles;

	if (m->geometry_mode != MESH_GEOMETRY_TRIANGLES || n <= 0)
		return NULL;
	s.ncorners = n;
	s.live = m->ntriangles;
	/* No more points than corners. */
	s.point = malloc(n * sizeof(*s.point));
	s.next = malloc(n * sizeof(*s.next));
	s.first = malloc(n * sizeof(*s.first));
	s.last = malloc(n * sizeof(*s.last));
	s.pos = malloc(n * sizeof(*s.pos));
	s.look = calloc(n, sizeof(*s.look));
	s.dead = calloc(m->ntriangles, 1);
	s.q = calloc(n, sizeof(*s.q));
	s.gap = malloc(n * sizeof(*s.gap));
	s.version = calloc(n, sizeof(*s.version));
	s.onto = malloc(n * sizeof(*s.onto));
	s.mark = calloc(n, sizeof(*s.mark));
	out = calloc(1, sizeof(*out));
	if (!s.point || !s.next || !s.first || !s.last || !s.pos || !s.look || !s.dead || !s.q || !s.gap ||
			!s.version || !s.onto || !s.mark || !out)
		goto fail;
	if (read_corners(&s, m))
		goto fail;
	gather(&s);
	if (find_gaps(&s))
		goto fail;
	for (i = 0; i < s.npoints; i++)
		if (consider(&s, i))
			goto fail;
	/* However few triangles there are, there is one level of them */
	while (out->nlevels < MESH_SLIDE_MAX_LEVELS && (!out->nlevels || s.live >= FEWEST_TRIANGLES)) {
		int before = s.live;

		if (build_level(&s, &out->level[out->nlevels++]))
			goto fail;
		if (s.live == before)
			break;
	}
	if (!out->nlevels)
		goto fail;
	slider_free(&s);
	return out;
fail:
	slider_free(&s);
	mesh_slide_free(out);
	return NULL;
}

void mesh_slide_free(struct mesh_slide *s)
{
	int i;

	if (!s)
		return;
	for (i = 0; i < s->nlevels; i++) {
		free(s->level[i].v);
		free(s->level[i].index);
	}
	free(s);
}

int mesh_slide_pick(const struct mesh_slide *s, float allowed, float *slide)
{
	const struct mesh_slide_level *l;
	int i;

	for (i = 0; i < s->nlevels - 1; i++)
		if (allowed < s->level[i].end_error)
			break;
	l = &s->level[i];
	if (allowed >= l->end_error)
		*slide = 1.0f;
	else
		*slide = fmaxf(0.0f, (allowed - l->error) / (l->end_error - l->error));
	return i;
}
