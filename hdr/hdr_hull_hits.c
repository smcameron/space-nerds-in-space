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

#include <glad/gl.h>

#include "quat.h"
#include "matrix.h"
#include "mesh.h"
#include "snis_graph.h"
#include "material.h"
#include "particle_batch.h"
#include "ship_death.h"
#include "ship_death_fireball.h"
#include "graph_dev.h"
#include "graph_dev/mesh_cache.h"
#include "hdr_scene.h"
#include "hdr_shields.h"
#include "hdr_hull_hits.h"

/* In the scene's units, and seconds. */
static const struct kind {
	float fire_radius;	/* of the ball as its fire goes out; 0 for no ball */
	float fire_life;	/* to the last of its smoke */
	int sparks;
	float sparking;		/* how long they go on being thrown */
	float spark_speed;	/* of the fastest */
	float glow_radius;	/* of the place left hot */
	float glow_life;
} kinds[] = {
	[HDR_HIT_BEAM] = { 0.0f, 0.0f, 110, 0.5f, 60.0f, 0.9f, 1.2f },
	[HDR_HIT_BOLT] = { 1.5f, 0.5f, 60, 0.03f, 75.0f, 0.8f, 0.9f },
	[HDR_HIT_TORPEDO] = { 6.0f, 1.0f, 220, 0.08f, 95.0f, 2.2f, 1.6f },
};

#define SPARK_LIFE 0.9f
#define SPARK_SHUTTER 0.025f	/* seconds of its flight a spark is drawn along */
#define SPARK_RADIUS 0.09f
#define SPARK_BRIGHTNESS 6.0f
#define SPARK_KELVIN 2600.0f
#define GLOW_BRIGHTNESS 3.0f
#define GLOW_KELVIN 2100.0f
#define MAX_PARTICLES 2048
#define FIRE_LIGHT_GAIN 0.2f	/* the game's light from a fire, to a beam's */
#define SMOKE_THINS 4.0f	/* a hit has little to burn: how soon its smoke is too thin to see */

/* The most drawn at once. */
#define MAX_HITS 12

static struct ship_death_fireball fireball[MAX_HITS];
static struct ship_death_frame frame;
static struct particle_batch *particles;
static struct material particles_material;

/* 0 to 1, always the same for spark i of a hit. */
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

/* A direction off the plate: any way out from it, most of them near square on. */
static void spark_direction(const union vec3 *normal, uint32_t seed, int i, union vec3 *dir)
{
	float z = 2.0f * chance(seed, i, 1) - 1.0f, a = 2.0f * (float) M_PI * chance(seed, i, 2);
	float r = sqrtf(fmaxf(1.0f - z * z, 0.0f));

	/* A point on the unit ball that sits on the plate is spread as the cosine is. */
	vec3_init(dir, r * cosf(a), r * sinf(a), z);
	vec3_mul_self(dir, 0.97f);
	vec3_add_self(dir, normal);
	vec3_normalize_self(dir);
}

static void add_sparks(struct particle_batch *b, const struct kind *k, const union vec3 *at,
			const union vec3 *normal, float age, uint32_t seed)
{
	int i;

	for (i = 0; i < k->sparks; i++) {
		float life = SPARK_LIFE * (0.35f + 0.65f * chance(seed, i, 3));
		float t = age - k->sparking * chance(seed, i, 4);
		float heat, speed;
		struct particle *p;
		union vec3 way;

		if (t < 0.0f || t >= life)
			continue;
		p = particle_batch_add(b);
		if (!p)
			return;
		spark_direction(normal, seed, i, &way);
		/* Most are slow and a few are fast; nothing out here slows any of them. */
		speed = chance(seed, i, 5);
		speed = k->spark_speed * (0.12f + 0.88f * speed * speed);
		heat = expf(-2.5f * t / life);
		p->kind = PARTICLE_SPARK;
		vec3_mul(&p->streak, &way, speed * SPARK_SHUTTER);
		vec3_mul(&p->pos, &way, speed * t);
		vec3_add_self(&p->pos, at);
		p->radius = SPARK_RADIUS * (0.6f + 0.8f * chance(seed, i, 6));
		p->emission = SPARK_BRIGHTNESS * heat * fminf(4.0f * (1.0f - t / life), 1.0f);
		p->temperature = SPARK_KELVIN * (0.85f + 0.3f * chance(seed, i, 7)) *
					(0.45f + 0.55f * heat);
		p->seed = chance(seed, i, 8);
	}
}

/* The place itself, white hot and then red and out. */
static void add_glow(struct particle_batch *b, const struct kind *k, const union vec3 *at,
			const union vec3 *normal, float age, uint32_t seed)
{
	float t = (age - k->sparking) / k->glow_life, heat;
	struct particle *p;

	if (t >= 1.0f)
		return;
	p = particle_batch_add(b);
	if (!p)
		return;
	heat = expf(-3.0f * fmaxf(t, 0.0f));
	p->kind = PARTICLE_FLAME;
	vec3_mul(&p->pos, normal, 0.15f * k->glow_radius);
	vec3_add_self(&p->pos, at);
	p->radius = k->glow_radius;
	p->emission = GLOW_BRIGHTNESS * heat * fminf(4.0f * (1.0f - t), 1.0f);
	p->temperature = GLOW_KELVIN * (0.45f + 0.55f * heat);
	p->seed = chance(seed, 0, 9);
}

/* The fire's light on the first so many things in the scene that no stronger second light is on. */
static void light_from_fire(struct hdr_scene *scene, int nthings, const struct ship_death_fireball *fire)
{
	int i, c;

	for (i = 0; i < nthings; i++) {
		struct hdr_drawable *d = &scene->drawable[i];
		const float *had = d->aux_light_color;
		float color[3], wrap;
		union vec3 pos;

		if (!ship_death_fireball_light(fire, &d->pos, &pos, color, &wrap))
			return;
		for (c = 0; c < 3; c++)
			color[c] *= FIRE_LIGHT_GAIN;
		if (color[0] + color[1] + color[2] <= had[0] + had[1] + had[2])
			continue;
		d->aux_light_pos = pos;
		memcpy(d->aux_light_color, color, sizeof(d->aux_light_color));
		d->aux_light_wrap = wrap;
	}
}

static void add_drawable(struct hdr_scene *scene, struct mesh *m, struct material *material,
			const union vec3 *pos, float scale)
{
	struct hdr_drawable *d = &scene->drawable[scene->ndrawables++];

	memset(d, 0, sizeof(*d));
	d->m = m;
	d->material = material;
	d->pos = *pos;
	d->orientation = identity_quat;
	d->scale = scale;
	d->alpha = 1.0f;
	d->no_cast_shadow = 1;
}

/* The ball of fire of one hit. */
static void add_fire(struct hdr_scene *scene, int nthings, struct ship_death_fireball *fire,
			const struct hdr_bare_hit *hit)
{
	const struct kind *k = &kinds[hit->kind];
	union vec3 center;
	int i;

	/* Nothing has set it up if the client draws no ships' deaths. */
	if (k->fire_radius <= 0.0f || hit->age >= k->fire_life || ship_death_fireball_tuning.size <= 0.0f)
		return;
	vec3_mul(&center, &hit->normal, 0.25f * k->fire_radius);
	vec3_add_self(&center, &hit->at);
	ship_death_fireball_init(fire, &center, k->fire_radius / ship_death_fireball_tuning.size,
				(float) (hit->seed % 1000));
	ship_death_fireball_set_age(fire, hit->age / k->fire_life);
	fire->material.explosion.density *= powf(1.0f - fire->age, SMOKE_THINS);
	ship_death_frame_clear(&frame);
	ship_death_fireball_draw(fire, &frame);
	for (i = 0; i < frame.n; i++)	/* but not its flash, a sun's glare, which bloom is enough for */
		if (frame.d[i].material == &fire->material)
			add_drawable(scene, frame.d[i].m, frame.d[i].material, &frame.d[i].pos,
					frame.d[i].scale);
	light_from_fire(scene, nthings, fire);
}

void hdr_hull_hits_add(struct hdr_scene *scene)
{
	const union vec3 origin = { { 0.0f, 0.0f, 0.0f } };
	struct hdr_bare_hit hit[MAX_HITS];
	int i, n = hdr_shields_bare_hits(hit, MAX_HITS), nthings = scene->ndrawables;

	if (n == 0)
		return;
	if (!particles) {
		particles = particle_batch_new(MAX_PARTICLES);
		if (!particles)
			return;
		mesh_graph_dev_init(particles->m);
		material_init_particles(&particles_material);
	}
	particle_batch_clear(particles);
	for (i = 0; i < n; i++) {
		const struct kind *k = &kinds[hit[i].kind];

		add_fire(scene, nthings, &fireball[i], &hit[i]);
		add_sparks(particles, k, &hit[i].at, &hit[i].normal, hit[i].age, hit[i].seed);
		add_glow(particles, k, &hit[i].at, &hit[i].normal, hit[i].age, hit[i].seed);
	}
	if (particles->n == 0)
		return;
	particle_batch_build(particles, &scene->camera_pos, &scene->camera_forward, &scene->camera_up);
	((struct mesh_gl_info *) particles->m->graph_ptr)->generation++;
	particles_material.particles.time = (float) fmod(scene->time, 1000.0);
	add_drawable(scene, particles->m, &particles_material, &origin, 1.0f);
}
