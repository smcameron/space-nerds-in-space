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
#include "hdr_scene.h"
#include "hdr_models.h"
#include "hdr_beam_ribbon.h"
#include "hdr_weapon_look.h"
#include "hdr_shots.h"

#define MAX_SHOTS 64

/* Of a bolt, in the game's units. */
#define BOLT_STRIP_WIDTH 3.0f		/* to its core's radius: room for its glow */
#define BOLT_SMOOTH 14.0f		/* points to each sample: fewer, and a drawn out end has teeth */
#define BOLT_LIGHT 0.45f
#define BOLT_LIGHT_NEAR 10.0f		/* half as bright by here */
#define BOLT_LIGHT_REACH 90.0f		/* and nothing past here */

/* And of a beam. */
#define BEAM_CORE_RADIUS 0.7f
#define BEAM_LIGHT_REACH 60.0f
#define BEAM_LIGHT_GAIN 0.3f
#define BEAM_SMOOTH 3.0f
#define BEAM_SAMPLE_PIXELS 6.0f
#define BEAM_FLASH 0.3f

#define MIN_PIXELS 2.0f

enum shot_kind { BOLT, BEAM, TRACTOR };

static const struct material *bolt_material, *beam_material, *tractor_material, *flash_material;

static struct shot {
	enum shot_kind kind;
	int number;			/* apart from the others */
	const struct weapon_look *look;
	union vec3 from, dir;		/* from the camera; and a unit vector */
	float length;			/* how far it has gone, or how long the beam is */
	float width;			/* of what it would be */
} shot[MAX_SHOTS];
static int nshots;

static struct strip {
	struct mesh *m;
	struct hdr_streak streak;
} strip[HDR_SHOTS_MAX_DRAWABLES];
static int nstrips;

static struct energy_beam beam;		/* the one being built */
static struct energy_beam_curves *curves;

void hdr_shots_are(const struct material *bolt, const struct material *beam_strip,
			const struct material *tractor, const struct material *flash)
{
	bolt_material = bolt;
	beam_material = beam_strip;
	tractor_material = tractor;
	flash_material = flash;
}

float hdr_shots_flash_scale(const struct entity *e)
{
	return e->material_ptr && e->material_ptr == flash_material ? BEAM_FLASH : 1.0f;
}

void hdr_shots_begin(void)
{
	nshots = 0;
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
	struct shot *s = &shot[nshots];

	if (!m || (m != bolt_material && m != beam_material && m != tractor_material))
		return 0;
	if (nshots >= MAX_SHOTS)
		return 1;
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
	struct strip *s = &strip[nstrips];
	struct hdr_drawable *d;
	int c;

	if (nstrips >= HDR_SHOTS_MAX_DRAWABLES)
		return;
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

static void add_bolt(struct hdr_scene *scene, const struct shot *s, const struct beam_ribbon_view *view,
			int nthings)
{
	float first = 0.0f, last = s->length;
	union vec3 middle;
	int i;

	for (i = 0; i < BOLT_PARTS; i++) {
		const struct bolt_part *p = &s->look->bolt[i];
		const struct hdr_streak profile = { .core = p->core, .glow = p->glow, .sharpness = 45.0f,
							.falloff = 60.0f, .edge_fade = 0.02f };
		struct energy_beam_arc *a = &beam.arc[0];
		float head = s->length - p->behind, tail = fmaxf(head - p->length, 0.0f);

		if (p->length <= 0.0f || head - tail < 0.1f)
			continue;
		first = fmaxf(first, head);
		last = fminf(last, tail);
		energy_beam_defaults(&beam, p->radius * s->width);
		beam.meander_amplitude = 0.0f;
		beam.spiral_pitch = p->turn * (head - tail);
		beam.spin = 0.0f;
		beam.emitter_scale = 0.0f;
		beam.impact_scale = 0.0f;
		beam.end_roundness = 1.0f;
		beam.taper_edge = p->taper * (head - tail);
		beam.narcs = 1;
		a->amplitude = p->wander;
		a->offset_radius = p->apart;
		a->offset_phase = p->phase;
		a->flicker = 0.0f;
		a->restrike = p->restrike;
		a->brightness = 1.0f;
		a->half_width = BOLT_STRIP_WIDTH * p->radius * s->width;
		vec3_mul(&beam.emitter, &s->dir, tail);
		vec3_add_self(&beam.emitter, &s->from);
		vec3_mul(&beam.impact, &s->dir, head);
		vec3_add_self(&beam.impact, &s->from);
		energy_beam_build(&beam, &scene->camera_pos, scene->time + s->number, curves);
		add_strip(scene, 0, view, BOLT_SMOOTH, s->look->bolt_color, &profile);
	}
	vec3_mul(&middle, &s->dir, 0.5f * (first + last));
	vec3_add_self(&middle, &s->from);
	for (i = 0; i < nthings; i++) {
		float r = vec3_dist(&scene->drawable[i].pos, &middle), edge = 1.0f - r / BOLT_LIGHT_REACH;

		if (edge > 0.0f)
			light(&scene->drawable[i], &middle, s->look->bolt_color,
				BOLT_LIGHT * edge * edge / (1.0f + r / BOLT_LIGHT_NEAR), 0.0f);
	}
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

static void add_beam(struct hdr_scene *scene, const struct shot *s, const struct beam_ribbon_view *view,
			float pixel, int nthings)
{
	static const float blue[3] = { 0.12f, 0.45f, 1.0f };
	int i, tractor = s->kind == TRACTOR, any = tractor || s->look == &weapon_looks[WEAPON_LOOK_ANY];
	const float *color = tractor ? blue : s->look->beam_color;

	energy_beam_defaults(&beam, BEAM_CORE_RADIUS);
	beam.falloff = BEAM_LIGHT_REACH;
	beam.end_roundness = 1.0f;
	beam.taper_edge = 3.0f * BEAM_CORE_RADIUS;
	if (any)
		shape_arcs(tractor);
	else
		weapon_look_beam(&beam, s->look, s->length, 1.0f);
	beam.angular_sample = BEAM_SAMPLE_PIXELS * pixel;
	if (!any && s->look->beam.turn > 0.0f)
		beam.angular_sample *= 0.3f;	/* a wound strand has corners with fewer */
	beam.emitter = s->from;
	vec3_mul(&beam.impact, &s->dir, s->length);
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
			.sharpness = !any ? s->look->beam.sharpness[i > 0] : i == 0 ? 12.0f : 200.0f,
			.falloff = 40.0f, .edge_fade = 0.02f };

		add_strip(scene, i, view, BEAM_SMOOTH, color, &profile);
	}
}

void hdr_shots_add(struct hdr_scene *scene, int width, int height)
{
	struct beam_ribbon_view view;
	int i, nthings = scene->ndrawables;	/* that they can light */

	nstrips = 0;
	if (nshots == 0 || height <= 0)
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
		else
			add_beam(scene, &shot[i], &view, scene->fov / height, nthings);
	}
}
