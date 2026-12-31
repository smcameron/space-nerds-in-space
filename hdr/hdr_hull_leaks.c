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
#include <stdint.h>
#include <string.h>
#include <time.h>

#include <glad/gl.h>

#include "quat.h"
#include "matrix.h"
#include "mesh.h"
#include "snis_graph.h"
#include "material.h"
#include "entity.h"
#include "entity_private.h"
#include "particle_batch.h"
#include "graph_dev.h"
#include "graph_dev/mesh_cache.h"
#include "hdr_scene.h"
#include "hdr_hull_leaks.h"

/* Lengths are to the ship's radius, or to BIG for a ship larger than that; times are in seconds. */
#define BIG 40.0f
#define LEAK_LASTS 25.0f	/* a torpedo's; a smaller hole's less */
#define JET_RATE 500.0f		/* puffs a second, likewise */
#define JET_LIFE 0.9f
#define JET_SPEED 1.1f
#define JET_SPREAD 0.12f	/* how far aside a puff goes to how far out */
#define PUFF_START 0.004f	/* its radius as it leaves, */
#define PUFF_GROWS 0.085f	/* and what it gains in its life */
#define PUFF_OPACITY 0.42f
#define PUFF_ALBEDO 0.95f	/* ice */
#define SPURTS_HZ 5.0f		/* the jet is not steady */
#define SEEN 0.004f		/* the least that a jet is drawn at, its length to how far off it is */

#define MAX_LEAKS 24
#define MAX_PUFFS 4096

static struct leak {
	const struct entity *e;		/* only to know it by; NULL if this is free */
	const struct mesh *ship;	/* and what it was then, as another may have its place later */
	union vec3 at, normal;		/* in the mesh's space */
	float size;
	double opened;
	uint32_t seed;
	/* Where it is in the frame being made, if it is. */
	int here;
	union vec3 from, out;
	float unit;			/* what lengths are to */
} leaks[MAX_LEAKS];

static struct particle_batch *puffs;
static struct material puffs_material;
static double now;

static double clock_now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double) t.tv_sec + 1e-9 * (double) t.tv_nsec;
}

/* 0 to 1, always the same for puff i of a jet. */
static float chance(uint32_t seed, int i, uint32_t channel)
{
	uint32_t h = seed * 0x9e3779b1u ^ (uint32_t) i * 0x85ebca6bu ^ channel * 0xc2b2ae35u;

	h ^= h >> 15;
	h *= 0x2c1b3c6du;
	h ^= h >> 12;
	h *= 0x297a2d39u;
	h ^= h >> 15;
	return (float) (h >> 8) / 16777216.0f;
}

static float lasts(const struct leak *l)
{
	return LEAK_LASTS * l->size;
}

void hdr_hull_leak_open(const struct entity *e, const union vec3 *at, const union vec3 *normal, float size)
{
	static uint32_t number;
	struct leak *l = &leaks[0];
	int i;

	for (i = 0; i < MAX_LEAKS && l->e; i++)		/* a free one, or else the oldest */
		if (!leaks[i].e || leaks[i].opened < l->opened)
			l = &leaks[i];
	memset(l, 0, sizeof(*l));
	l->e = e;
	l->ship = e->high_poly;
	l->at = *at;
	l->normal = *normal;
	l->size = size;
	l->opened = clock_now();
	l->seed = ++number;
}

void hdr_hull_leaks_begin(void)
{
	int i;

	now = clock_now();
	for (i = 0; i < MAX_LEAKS; i++) {
		leaks[i].here = 0;
		if (leaks[i].e && now - leaks[i].opened > lasts(&leaks[i]))
			leaks[i].e = NULL;
	}
}

void hdr_hull_leaks_ship(const struct hdr_drawable *d, const struct entity *e)
{
	int i;

	for (i = 0; i < MAX_LEAKS; i++) {
		struct leak *l = &leaks[i];

		if (l->e != e || l->ship != e->high_poly)
			continue;
		l->here = 1;
		l->unit = fminf(d->m->radius * d->scale, BIG) * sqrtf(l->size);
		quat_rot_vec(&l->out, &l->normal, &d->orientation);
		quat_rot_vec(&l->from, &l->at, &d->orientation);
		vec3_mul_self(&l->from, d->scale);
		vec3_add_self(&l->from, &d->pos);
	}
}

/* How hard a jet blows at a time, 0 to 1: unsteadily, and less and less as the air behind it goes. */
static float blows(const struct leak *l, double when)
{
	double beat = (when - l->opened) * SPURTS_HZ;
	int i = (int) floor(beat);
	float f = (float) (beat - floor(beat)), a = chance(l->seed, i, 1), b = chance(l->seed, i + 1, 1);

	f = f * f * (3.0f - 2.0f * f);
	return (0.45f + 0.55f * (a + (b - a) * f)) * (1.0f - (float) (when - l->opened) / lasts(l));
}

static void add_jet(const struct leak *l)
{
	float rate = JET_RATE * l->size;
	int i, last = (int) floor((now - l->opened) * rate), first = last - (int) (JET_LIFE * rate);

	for (i = first < 0 ? 0 : first; i <= last; i++) {
		double born = l->opened + i / rate;
		float t = (float) (now - born) / JET_LIFE, blow = blows(l, born), reach;
		union vec3 aside, way;
		struct particle *p;

		if (t < 0.0f || t >= 1.0f || blow <= 0.0f || chance(l->seed, i, 2) > 0.3f + 0.7f * blow)
			continue;
		p = particle_batch_add(puffs);
		if (!p)
			return;
		vec3_init(&aside, chance(l->seed, i, 3) - 0.5f, chance(l->seed, i, 4) - 0.5f,
				chance(l->seed, i, 5) - 0.5f);
		vec3_mul_self(&aside, 2.0f * JET_SPREAD);
		vec3_add(&way, &l->out, &aside);
		reach = JET_SPEED * JET_LIFE * t * (0.6f + 0.4f * chance(l->seed, i, 6)) * (0.4f + 0.6f * blow);
		vec3_mul_self(&way, reach * l->unit);
		vec3_add(&p->pos, &l->from, &way);
		p->kind = PARTICLE_SMOKE;
		p->radius = (PUFF_START + PUFF_GROWS * reach) * l->unit;
		/* The same ice over a wider and wider front. */
		p->opacity = PUFF_OPACITY * blow * (1.0f - t) * (1.0f - t) / (1.0f + 5.0f * t);
		p->seed = chance(l->seed, i, 7);
	}
}

void hdr_hull_leaks_add(struct hdr_scene *scene)
{
	struct hdr_drawable *d;
	int i;

	if (puffs)
		particle_batch_clear(puffs);
	for (i = 0; i < MAX_LEAKS; i++) {
		if (!leaks[i].e || !leaks[i].here || leaks[i].unit < SEEN * vec3_magnitude(&leaks[i].from))
			continue;
		if (!puffs) {
			puffs = particle_batch_new(MAX_PUFFS);
			if (!puffs)
				return;
			mesh_graph_dev_init(puffs->m);
			material_init_particles(&puffs_material);
			puffs_material.particles.albedo = PUFF_ALBEDO;
		}
		add_jet(&leaks[i]);
	}
	if (!puffs || puffs->n == 0)
		return;
	particle_batch_build(puffs, &scene->camera_pos, &scene->camera_forward, &scene->camera_up);
	((struct mesh_gl_info *) puffs->m->graph_ptr)->generation++;
	puffs_material.particles.time = (float) fmod(now, 1000.0);
	d = &scene->drawable[scene->ndrawables++];
	memset(d, 0, sizeof(*d));
	d->m = puffs->m;
	d->material = &puffs_material;
	d->orientation = identity_quat;
	d->scale = 1.0f;
	d->alpha = 1.0f;
	d->no_cast_shadow = 1;
}
