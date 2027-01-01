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
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>

#include <glad/gl.h>

#include "quat.h"
#include "matrix.h"
#include "vertex.h"
#include "triangle.h"
#include "mesh.h"
#include "material.h"
#include "entity.h"
#include "snis_alloc.h"
#include "entity_private.h"
#include "graph_dev.h"
#include "graph_dev/mesh_cache.h"
#include "energy_beam.h"
#include "particle_batch.h"
#include "hdr_scene.h"
#include "hdr_models.h"
#include "hdr_beam_ribbon.h"
#include "hdr_weapon_look.h"
#include "hdr_shots.h"
#include "hdr_shields.h"

#define MAX_SHOTS 64

/* Of a bolt, in the game's units. */
#define BOLT_STRIP_WIDTH 3.0f		/* to its core's radius: room for its glow */
#define BOLT_SMOOTH 14.0f		/* points to each sample: fewer, and a drawn out end has teeth */
#define BOLT_LIGHT 0.45f
#define BOLT_LIGHT_NEAR 10.0f		/* half as bright by here */
#define BOLT_LIGHT_REACH 90.0f		/* and nothing past here */

/* Of a torpedo, and seconds. */
#define TORPEDO_SPEED 900.0f		/* as the server has it: TORPEDO_VELOCITY each tenth of a second */
#define TORPEDO_TAIL 1			/* which of its parts */
#define TORPEDO_FLICKER_HZ 24.0f
#define TORPEDO_LIGHT 0.6f
#define TORPEDO_LOST 1.0		/* out of sight for as long as this, and it is another */

/* The sparks it drops behind it. */
#define TRAIL_RATE 900.0f		/* a second */
#define TRAIL_LIFE 0.32f
#define TRAIL_CARRY 0.3f		/* how much of the torpedo's speed a spark leaves with */
#define TRAIL_SPREAD 22.0f		/* and how fast it drifts aside */
#define TRAIL_SHUTTER 0.002f		/* seconds of its flight a spark is drawn along */
#define TRAIL_KELVIN 1700.0f
#define TRAIL_BRIGHTNESS 1.5f
#define MAX_SPARKS 1536

/* And of a beam. */
#define BEAM_CORE_RADIUS 0.7f
#define RACE_BEAM_CORE_RADIUS 0.4f	/* their strands have widths of their own beside it */
#define RACE_BOLT_SIZE 0.6f		/* across, of what the table says */
#define TRACTOR_POWER 0.35f
#define TRACTOR_ROOT 1.6f		/* its radius at the ship */
#define TRACTOR_LEAST 9.0f		/* and at what it holds, whose size it goes by */
#define TRACTOR_MOST 60.0f
#define TRACTOR_WRAP 0.6f		/* of the radius of what it holds */
#define TRACTOR_LIGHT 0.1f
#define BEAM_LIGHT_REACH 60.0f
#define BEAM_LIGHT_GAIN 0.3f
#define BEAM_SMOOTH 3.0f
#define BEAM_SAMPLE_PIXELS 6.0f
#define BEAM_FLASH 0.12f	/* small, or it hides the ship that is hit */

#define MIN_PIXELS 2.0f

enum shot_kind { BOLT, BEAM, TRACTOR };

static const struct material *bolt_material, *beam_material, *tractor_material, *torpedo_material,
				*flash_material;

static struct shot {
	enum shot_kind kind;
	int number;			/* apart from the others */
	const struct weapon_look *look;
	union vec3 from, dir;		/* from the camera; and a unit vector */
	float length;			/* how far it has gone, or how long the beam is */
	float width;			/* of what it would be */
} shot[MAX_SHOTS];
static int nshots;
static int flash_drawable[MAX_SHOTS];	/* which drawables are beams' flashes */
static int nflashes;

/* A torpedo is a head and a tail.  The game says only where it is, so its way is told by where it was
 * first seen; and its sparks outlast it. */
static const float torpedo_color[3] = { 1.0f, 0.13f, 0.04f };
static const struct bolt_part torpedo_part[] = {
	{ .length = 6.0f, .radius = 0.9f, .core = 22.0f, .glow = 1.6f, .taper = 0.4f },
	{ .length = 44.0f, .radius = 0.45f, .core = 3.5f, .glow = 0.5f, .taper = 0.4f, .wander = 0.35f,
		.restrike = 0.05f },
};

#define MAX_FLIGHTS 32
static struct flight {
	int number;			/* of its entity, */
	double seen;			/* and when that was last there, or 0 if this is free */
	double first[3], last[3];	/* in the game's coordinates */
} flight[MAX_FLIGHTS];
static double now;
static struct particle_batch *sparks;
static struct material sparks_material;

static struct strip {
	struct mesh *m;
	struct hdr_streak streak;
} strip[HDR_SHOTS_MAX_DRAWABLES];
static int nstrips;

static struct hdr_tractor race_tractor[MAX_SHOTS];
static int ntractors;

static struct energy_beam beam;		/* the one being built */
static struct energy_beam_curves *curves;

void hdr_shots_are(const struct material *bolt, const struct material *beam_strip,
			const struct material *tractor, const struct material *torpedo,
			const struct material *flash)
{
	bolt_material = bolt;
	beam_material = beam_strip;
	tractor_material = tractor;
	torpedo_material = torpedo;
	flash_material = flash;
}

int hdr_shots_is_flash(const struct entity *e)
{
	return e->material_ptr && e->material_ptr == flash_material;
}

float hdr_shots_flash(int drawable)
{
	if (nflashes < MAX_SHOTS)
		flash_drawable[nflashes++] = drawable;
	return BEAM_FLASH;
}

void hdr_shots_begin(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	now = (double) t.tv_sec + 1e-9 * (double) t.tv_nsec;
	nshots = 0;
	nflashes = 0;
}

/* Notes where a torpedo is. */
static void track_torpedo(const struct entity *e, int number)
{
	const double at[3] = { e->x, e->y, e->z };
	struct flight *f = NULL;
	int i;

	for (i = 0; i < MAX_FLIGHTS && !f; i++)
		if (flight[i].seen > 0.0 && flight[i].number == number)
			f = &flight[i];
	if (f) {
		double x = at[0] - f->last[0], y = at[1] - f->last[1], z = at[2] - f->last[2];
		double most = 3.0 * TORPEDO_SPEED * (now - f->seen + 0.1);

		/* Another has the entity of one that is gone. */
		if (now - f->seen > TORPEDO_LOST || x * x + y * y + z * z > most * most)
			memcpy(f->first, at, sizeof(f->first));
	} else {
		for (i = 0; i < MAX_FLIGHTS && !f; i++)
			if (now - flight[i].seen > TORPEDO_LOST)
				f = &flight[i];
		if (!f)
			return;
		f->number = number;
		memcpy(f->first, at, sizeof(f->first));
	}
	memcpy(f->last, at, sizeof(f->last));
	f->seen = now;
}

static const struct weapon_look *look_of(unsigned int race)
{
	const char *name = hdr_model_weapons(race);
	int i;

	for (i = 0; name && i < WEAPON_LOOKS; i++)
		if (strcmp(weapon_looks[i].name, name) == 0)
			return &weapon_looks[i];
	return &weapon_looks[WEAPON_LOOK_ANY];
}

int hdr_shots_take(const struct entity *e, int number, const struct camera_info *c)
{
	const struct material *m = e->material_ptr;
	union vec3 pos, x = { { 1.0f, 0.0f, 0.0f } };
	struct shot *s;

	if (m && m == torpedo_material) {
		track_torpedo(e, number);
		return 1;
	}
	if (!m || (m != bolt_material && m != beam_material && m != tractor_material))
		return 0;
	if (nshots >= MAX_SHOTS)
		return 1;
	s = &shot[nshots];
	s->kind = m == bolt_material ? BOLT : m == beam_material ? BEAM : TRACTOR;
	s->number = number;
	s->look = look_of(e->variant);
	vec3_init(&pos, e->x - c->x, e->y - c->y, e->z - c->z);
	quat_rot_vec(&s->dir, &x, &e->orientation);
	if (s->kind == BOLT) {
		/* The game has it at the bolt's middle, and shrinks it to how far that has gone. */
		s->length = e->scale.v.x * e->m->radius;
		s->width = e->scale.v.y;
		vec3_mul(&s->from, &s->dir, -s->length);
	} else {
		s->length = e->scale.v.x;
		s->width = 1.0f;
		vec3_mul(&s->from, &s->dir, -0.5f * s->length);
	}
	vec3_add_self(&s->from, &pos);
	if (s->length > 0.1f)
		nshots++;
	return 1;
}

/* An arc of the beam last built, as a drawable. */
static void add_strip(struct hdr_scene *scene, int arc, const struct beam_ribbon_view *view,
			float smooth, const float color[3], const struct hdr_streak *profile)
{
	struct strip *s;
	struct hdr_drawable *d;
	int c;

	if (nstrips + ntractors >= HDR_SHOTS_MAX_DRAWABLES - 1)	/* but for the sparks */
		return;
	s = &strip[nstrips];
	if (!s->m) {
		s->m = beam_ribbon_alloc();
		if (!s->m)
			return;
		mesh_graph_dev_init(s->m);
	}
	beam_ribbon_build(s->m, &beam, curves, arc, view, smooth, MIN_PIXELS);
	if (s->m->ntriangles == 0)
		return;
	((struct mesh_gl_info *) s->m->graph_ptr)->generation++;
	s->streak = *profile;
	for (c = 0; c < 3; c++)
		s->streak.color[c] = color[c] * beam.arc[arc].tint[c];
	d = &scene->drawable[scene->ndrawables++];
	memset(d, 0, sizeof(*d));
	d->m = s->m;
	d->scale = 1.0f;
	d->orientation = identity_quat;
	d->alpha = 1.0f;
	d->no_cast_shadow = 1;
	d->streak = &s->streak;
	nstrips++;
}

/* Light on a thing in the scene, unless a stronger second light is on it already. */
static void light(struct hdr_drawable *d, const union vec3 *from, const float color[3],
			float intensity, float wrap)
{
	const float *had = d->aux_light_color;
	int c;

	if (intensity * (color[0] + color[1] + color[2]) <= had[0] + had[1] + had[2])
		return;
	d->aux_light_pos = *from;
	for (c = 0; c < 3; c++)
		d->aux_light_color[c] = color[c] * intensity;
	d->aux_light_wrap = wrap;
}

/* A straight streak, a part of what flies: from tail to head along dir, both distances from from. */
static void add_streak(struct hdr_scene *scene, const struct beam_ribbon_view *view, const struct bolt_part *p,
			const float color[3], const union vec3 *from, const union vec3 *dir, float tail,
			float head, float width, float brightness, int number)
{
	const struct hdr_streak profile = { .core = p->core, .glow = p->glow, .sharpness = 45.0f,
						.falloff = 60.0f, .edge_fade = 0.02f };
	struct energy_beam_arc *a = &beam.arc[0];

	energy_beam_defaults(&beam, p->radius * width);
	beam.meander_amplitude = 0.0f;
	beam.spiral_pitch = p->turn * (head - tail);
	beam.spin = p->spin;
	beam.emitter_scale = 0.0f;
	beam.impact_scale = 0.0f;
	beam.end_roundness = 1.0f;
	beam.taper_edge = p->taper * (head - tail);
	beam.narcs = 1;
	a->amplitude = p->wander * width;
	a->offset_radius = p->apart * width;
	a->offset_phase = p->phase;
	a->flicker = 0.0f;
	a->restrike = p->restrike;
	a->brightness = brightness;
	a->half_width = BOLT_STRIP_WIDTH * p->radius * width;
	vec3_mul(&beam.emitter, dir, tail);
	vec3_add_self(&beam.emitter, from);
	vec3_mul(&beam.impact, dir, head);
	vec3_add_self(&beam.impact, from);
	energy_beam_build(&beam, &scene->camera_pos, scene->time + number, curves);
	add_strip(scene, 0, view, BOLT_SMOOTH, color, &profile);
}

/* The light of what flies, on the first so many things in the scene. */
static void light_things(struct hdr_scene *scene, int nthings, const union vec3 *at, const float color[3],
			float gain)
{
	int i;

	for (i = 0; i < nthings; i++) {
		float r = vec3_dist(&scene->drawable[i].pos, at), edge = 1.0f - r / BOLT_LIGHT_REACH;

		if (edge > 0.0f)
			light(&scene->drawable[i], at, color,
				gain * edge * edge / (1.0f + r / BOLT_LIGHT_NEAR), 0.0f);
	}
}

static void add_bolt(struct hdr_scene *scene, const struct shot *s, const struct beam_ribbon_view *view,
			int nthings)
{
	float first = 0.0f, last = s->length;
	float width = s->width * (s->look == &weapon_looks[WEAPON_LOOK_ANY] ? 1.0f : RACE_BOLT_SIZE);
	union vec3 middle;
	int i;

	for (i = 0; i < BOLT_PARTS; i++) {
		const struct bolt_part *p = &s->look->bolt[i];
		float head = s->length - p->behind, tail = fmaxf(head - p->length, 0.0f);

		if (p->length <= 0.0f || head - tail < 0.1f)
			continue;
		first = fmaxf(first, head);
		last = fminf(last, tail);
		add_streak(scene, view, p, s->look->bolt_color, &s->from, &s->dir, tail, head, width, 1.0f,
				s->number);
	}
	vec3_mul(&middle, &s->dir, 0.5f * (first + last));
	vec3_add_self(&middle, &s->from);
	light_things(scene, nthings, &middle, s->look->bolt_color, BOLT_LIGHT);
}

/* 0 to 1, always the same for spark i of a torpedo. */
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

/* What has come off a torpedo by now and not yet gone out: it flew for so long, age seconds ago. */
static void add_trail(const union vec3 *from, const union vec3 *dir, float flew, float age, uint32_t seed)
{
	int i, first = (int) (fmaxf(age - TRAIL_LIFE, 0.0f) * TRAIL_RATE), last = (int) (flew * TRAIL_RATE);

	for (i = first; i < last; i++) {
		float left = ((float) i + chance(seed, i, 1)) / TRAIL_RATE;	/* when it did */
		float life = TRAIL_LIFE * (0.3f + 0.7f * chance(seed, i, 2)), t = age - left, heat;
		union vec3 aside, way;
		struct particle *p;

		if (t < 0.0f || t >= life)
			continue;
		p = particle_batch_add(sparks);
		if (!p)
			return;
		vec3_init(&aside, chance(seed, i, 3) - 0.5f, chance(seed, i, 4) - 0.5f,
				chance(seed, i, 5) - 0.5f);
		vec3_mul(&way, dir, TORPEDO_SPEED * TRAIL_CARRY * chance(seed, i, 6));
		vec3_mul_self(&aside, 2.0f * TRAIL_SPREAD);
		vec3_add_self(&way, &aside);
		heat = 1.0f - t / life;
		p->kind = PARTICLE_SPARK;
		vec3_mul(&p->streak, &way, TRAIL_SHUTTER);
		vec3_mul(&p->pos, dir, TORPEDO_SPEED * left);
		vec3_add_self(&p->pos, from);
		vec3_mul_self(&way, t);
		vec3_add_self(&p->pos, &way);
		p->radius = 0.03f + 0.05f * chance(seed, i, 7);
		p->emission = TRAIL_BRIGHTNESS * heat * heat;
		p->temperature = TRAIL_KELVIN * (0.5f + 0.5f * heat);
		p->seed = chance(seed, i, 8);
	}
}

static void add_torpedo(struct hdr_scene *scene, const struct flight *f, const struct beam_ribbon_view *view,
			int nthings)
{
	float gone, flicker, since = (float) (now - f->seen);
	union vec3 from, at, dir;
	int i;

	vec3_init(&from, f->first[0] - scene->origin[0], f->first[1] - scene->origin[1],
			f->first[2] - scene->origin[2]);
	vec3_init(&at, f->last[0] - scene->origin[0], f->last[1] - scene->origin[1],
			f->last[2] - scene->origin[2]);
	vec3_sub(&dir, &at, &from);
	gone = vec3_magnitude(&dir);
	if (gone < 0.1f || since > TRAIL_LIFE)
		return;
	vec3_mul_self(&dir, 1.0f / gone);
	add_trail(&from, &dir, gone / TORPEDO_SPEED, gone / TORPEDO_SPEED + since, f->number);
	if (since > 0.0f)
		return;
	flicker = 0.8f + 0.4f * chance(f->number, (int) (fmod(now, 1000.0) * TORPEDO_FLICKER_HZ), 9);
	light_things(scene, nthings, &at, torpedo_color, TORPEDO_LIGHT * flicker);
	for (i = 0; i <= TORPEDO_TAIL; i++)
		add_streak(scene, view, &torpedo_part[i], torpedo_color, &from, &dir,
				fmaxf(gone - torpedo_part[i].length, 0.0f), gone, 1.0f, flicker, f->number);
}

/* All the torpedoes, and their sparks as one drawable. */
static void add_torpedoes(struct hdr_scene *scene, const struct beam_ribbon_view *view, int nthings)
{
	struct hdr_drawable *d;
	int i;

	if (!sparks) {
		sparks = particle_batch_new(MAX_SPARKS);
		if (!sparks)
			return;
		mesh_graph_dev_init(sparks->m);
		material_init_particles(&sparks_material);
	}
	particle_batch_clear(sparks);
	for (i = 0; i < MAX_FLIGHTS; i++)
		if (flight[i].seen > 0.0)
			add_torpedo(scene, &flight[i], view, nthings);
	if (sparks->n == 0 || scene->ndrawables - nthings >= HDR_SHOTS_MAX_DRAWABLES)
		return;
	particle_batch_build(sparks, &scene->camera_pos, &scene->camera_forward, &scene->camera_up);
	((struct mesh_gl_info *) sparks->m->graph_ptr)->generation++;
	sparks_material.particles.time = (float) fmod(now, 1000.0);
	d = &scene->drawable[scene->ndrawables++];
	memset(d, 0, sizeof(*d));
	d->m = sparks->m;
	d->material = &sparks_material;
	d->scale = 1.0f;
	d->orientation = identity_quat;
	d->alpha = 1.0f;
	d->no_cast_shadow = 1;
}

/* Whether there is any torpedo, or sparks of one, to draw. */
static int any_torpedo(void)
{
	int i;

	for (i = 0; i < MAX_FLIGHTS; i++)
		if (flight[i].seen > 0.0 && now - flight[i].seen <= TRAIL_LIFE)
			return 1;
	return 0;
}

/* The one look for all, and the tractor's: thin, fast and crackling, or slow, broad and running back
 * toward the ship that pulls. */
static void shape_arcs(int tractor)
{
	int i;

	beam.meander_amplitude *= 0.35f;
	beam.emitter_scale = 0.6f;
	beam.impact_scale = 1.0f;
	for (i = 0; i < beam.narcs; i++) {
		struct energy_beam_arc *a = &beam.arc[i];

		a->restrike = tractor ? 0.0f : i == 0 ? 0.05f : 0.1f;
		a->speed *= tractor ? 1.0f : 6.0f;
		a->drift *= tractor ? -1.0f : 5.0f;
		a->amplitude *= tractor ? 1.4f : 1.0f;
		a->half_width *= i == 0 ? 1.4f : 5.0f;
		a->brightness *= tractor ? 0.35f : 1.0f;
	}
}

/* Ends a beam where it meets something, and its flash with it. */
static float end_beam(struct hdr_scene *scene, const struct shot *s)
{
	float length = hdr_shield_beam_reach(&s->from, &s->dir, s->length);
	union vec3 old, end;
	int i;

	if (length >= s->length)
		return length;
	vec3_mul(&old, &s->dir, s->length);
	vec3_add_self(&old, &s->from);
	vec3_mul(&end, &s->dir, length);
	vec3_add_self(&end, &s->from);
	for (i = 0; i < nflashes; i++) {
		struct hdr_drawable *d = &scene->drawable[flash_drawable[i]];

		if (d->material == flash_material && vec3_dist(&d->pos, &old) < 10.0f)
			d->pos = end;
	}
	return length;
}

/* A race's tractor beam: as wide at its end as what is there. */
static void add_tractor(struct hdr_scene *scene, const struct shot *s, int nthings)
{
	const union vec3 x = { { 1.0f, 0.0f, 0.0f } };
	struct hdr_tractor *b;
	struct hdr_drawable *d;
	union vec3 end, off;
	float held = 0.0f, along;
	int i, c;

	if (ntractors >= MAX_SHOTS || nstrips + ntractors >= HDR_SHOTS_MAX_DRAWABLES - 1)
		return;
	b = &race_tractor[ntractors];
	vec3_mul(&end, &s->dir, s->length);
	vec3_add_self(&end, &s->from);
	for (i = 0; i < nthings; i++) {
		float r;

		d = &scene->drawable[i];
		if (!d->m || d->shadow_only || d->shield || d->jet)
			continue;
		/* The largest thing whose middle is about there, not a part of it. */
		r = d->m->radius * d->scale;
		if (r > held && vec3_dist(&d->pos, &end) < TRACTOR_LEAST + 0.2f * r)
			held = r;
		/* It shines on what is by it, from the nearest it comes. */
		vec3_sub(&off, &d->pos, &s->from);
		along = fminf(fmaxf(vec3_dot(&off, &s->dir), 0.0f), 0.8f * s->length);
		vec3_mul(&off, &s->dir, along);
		vec3_add_self(&off, &s->from);
		r = vec3_dist(&d->pos, &off) / BEAM_LIGHT_REACH;
		if (r < 2.0f)
			light(d, &off, s->look->tractor_color,
				TRACTOR_LIGHT * (1.0f - 0.5f * r) / (1.0f + r * r), 0.5f);
	}
	b->kind = s->look->tractor;
	b->length = s->length;
	b->root = TRACTOR_ROOT;
	b->radius = fminf(fmaxf(TRACTOR_WRAP * held, TRACTOR_LEAST), TRACTOR_MOST);
	b->time = (float) fmod(scene->time, 3600.0);
	b->seed = (float) (s->number % 97);
	for (c = 0; c < 3; c++)
		b->color[c] = TRACTOR_POWER * s->look->tractor_color[c];
	d = &scene->drawable[scene->ndrawables++];
	memset(d, 0, sizeof(*d));
	d->pos = s->from;
	quat_from_u2v(&d->orientation, &x, &s->dir, NULL);
	d->scale = 1.0f;
	d->alpha = 1.0f;
	d->no_cast_shadow = 1;
	d->tractor = b;
	ntractors++;
}

static void add_beam(struct hdr_scene *scene, const struct shot *s, const struct beam_ribbon_view *view,
			float pixel, int nthings)
{
	static const float blue[3] = { 0.12f, 0.45f, 1.0f };
	int i, tractor = s->kind == TRACTOR, any = s->look == &weapon_looks[WEAPON_LOOK_ANY];
	const struct beam_look *look = &s->look->beam;
	const float *color = tractor ? blue : s->look->beam_color;
	float radius = any ? BEAM_CORE_RADIUS : RACE_BEAM_CORE_RADIUS;
	float length = tractor ? s->length : end_beam(scene, s);

	energy_beam_defaults(&beam, radius);
	beam.falloff = BEAM_LIGHT_REACH;
	beam.end_roundness = 1.0f;
	beam.taper_edge = 3.0f * radius;
	if (any)
		shape_arcs(tractor);
	else
		weapon_look_beam(&beam, look, length);
	beam.angular_sample = BEAM_SAMPLE_PIXELS * pixel;
	if (!any && look->turn > 0.0f)
		beam.angular_sample *= 0.3f;	/* a wound strand has corners with fewer */
	beam.emitter = s->from;
	vec3_mul(&beam.impact, &s->dir, length);
	vec3_add_self(&beam.impact, &s->from);
	energy_beam_build(&beam, &scene->camera_pos, scene->time + s->number, curves);
	for (i = 0; i < nthings; i++) {
		struct energy_beam_light l;

		energy_beam_light_arcs(&beam, curves, &scene->drawable[i].pos, &l);
		if (l.intensity > 0.0f)
			light(&scene->drawable[i], &l.pos, color, l.intensity * BEAM_LIGHT_GAIN, l.wrap);
	}
	for (i = 0; i < curves->narcs; i++) {
		const struct hdr_streak profile = { .core = 9.0f, .glow = 0.7f,
			.sharpness = !any ? look->sharpness[i > 0] : i == 0 ? 12.0f : 200.0f,
			.falloff = 40.0f, .edge_fade = 0.02f };

		add_strip(scene, i, view, BEAM_SMOOTH, color, &profile);
	}
}

void hdr_shots_add(struct hdr_scene *scene, int width, int height)
{
	struct beam_ribbon_view view;
	int i, nthings = scene->ndrawables;	/* that they can light */

	nstrips = 0;
	ntractors = 0;
	if ((nshots == 0 && !any_torpedo()) || height <= 0)
		return;
	if (!curves) {
		curves = calloc(1, sizeof(*curves));
		if (!curves)
			return;
		if (energy_beam_init(&beam, 0x5eed6ea3) != 0) {
			free(curves);
			curves = NULL;
			return;
		}
	}
	beam_ribbon_look(&view, &scene->camera_pos, &scene->camera_forward, &scene->camera_up, scene->fov,
				width, height);
	for (i = 0; i < nshots; i++) {
		if (shot[i].kind == BOLT)
			add_bolt(scene, &shot[i], &view, nthings);
		else if (shot[i].kind == TRACTOR && shot[i].look != &weapon_looks[WEAPON_LOOK_ANY])
			add_tractor(scene, &shot[i], nthings);
		else
			add_beam(scene, &shot[i], &view, scene->fov / height, nthings);
	}
	if (any_torpedo())
		add_torpedoes(scene, &view, nthings);
}
