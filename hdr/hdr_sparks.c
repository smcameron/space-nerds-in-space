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
#include "particle_batch.h"
#include "graph_dev.h"
#include "graph_dev/mesh_cache.h"
#include "hdr_scene.h"
#include "hdr_material.h"
#include "hdr_sparks.h"

#define MAX_SPARKS 4096

/* In the game's units; an entity's scale is of a sprite 50 across. */
#define RADIUS 0.012f		/* to its scale, which is 4 at the most, */
#define LEAST_RADIUS 0.012f
#define LEAST_PIXELS 0.6f	/* and no less than this, so that a far explosion is still seen */
#define SHUTTER 0.75f		/* how much of its way since the game last moved it one is drawn along */
#define LONGEST 5.0f
#define KELVIN 2100.0f
#define BRIGHTNESS 3.0f
#define REACH 0.25f		/* It goes this much of the game's way: those fly past the camera. */
#define SPRAY 4			/* The game throws few: each is drawn as so many, */
#define SPRAY_SPREAD 0.45f	/* that part by this much of the way they have gone. */
#define CLOSE 40.0f		/* One nearer the camera than this fades, or it is a blob. */

/* An explosion's one great spark, that fades in half a second, is its flash. */
#define FLASH_SCALE 8.0f	/* larger than this is one */
#define FLASH_RADIUS 0.2f	/* to its scale, which is anything to 200 */
#define FLASH_LEAST 25.0f
#define FLASH_KELVIN 3600.0f
#define FLASH_BRIGHTNESS 8.0f

/* What else flies out: the game has flat grey splinters. */
#define DEBRIS_SCALE 0.4f

static const struct material *spark_material;
static const struct mesh *debris[2];
static struct hdr_material debris_surface;
static struct track {
	unsigned int frame;		/* when it was last seen */
	float first;			/* its scale at the first */
	double from[3];			/* where it was then, */
	double at[3];			/* where it is, */
	float step[3];			/* and how it had got there */
} *track;				/* for each entity that may be a spark */
static int ntracks;
static unsigned int frame = 1;

static struct spark {
	int number;
	union vec3 pos;
	float scale;
} spark[MAX_SPARKS];
static int nsparks;
static struct particle_batch *batch;
static struct material batch_material;

void hdr_sparks_are(const struct material *spark_with, const struct mesh *debris1, const struct mesh *debris2)
{
	int i;

	spark_material = spark_with;
	debris[0] = debris1;
	debris[1] = debris2;
	for (i = 0; i < 3; i++)
		debris_surface.albedo[i] = 0.16f;	/* scorched plate */
	debris_surface.roughness = 0.55f;
	debris_surface.metalness = 0.6f;
}

void hdr_sparks_dress_debris(struct hdr_drawable *d)
{
	if (!d->m || (d->m != debris[0] && d->m != debris[1]))
		return;
	d->pbr = &debris_surface;
	d->scale *= DEBRIS_SCALE;
}

void hdr_sparks_begin(int max_entities)
{
	nsparks = 0;
	frame++;
	if (max_entities <= ntracks)
		return;
	free(track);
	track = calloc(max_entities, sizeof(*track));
	ntracks = track ? max_entities : 0;
}

int hdr_sparks_take(const struct entity *e, int number, const struct camera_info *c)
{
	const double at[3] = { e->x, e->y, e->z };
	struct spark *s;
	struct track *t;
	int i, moved;

	if (!e->material_ptr || e->material_ptr != spark_material)
		return 0;
	if (nsparks >= MAX_SPARKS || number < 0 || number >= ntracks)
		return 1;
	t = &track[number];
	s = &spark[nsparks++];
	s->number = number;
	s->scale = e->scale.v.x;
	vec3_init(&s->pos, e->x - c->x, e->y - c->y, e->z - c->z);
	if (t->frame != frame - 1 || s->scale > t->first) {	/* a new one */
		memset(t, 0, sizeof(*t));
		t->first = s->scale;
		memcpy(t->at, at, sizeof(t->at));
		memcpy(t->from, at, sizeof(t->from));
	}
	t->frame = frame;
	moved = at[0] != t->at[0] || at[1] != t->at[1] || at[2] != t->at[2];
	for (i = 0; moved && i < 3; i++) {
		t->step[i] = (float) (at[i] - t->at[i]);
		t->at[i] = at[i];
	}
	return 1;
}

/* -1 to 1, always the same for one of the spray of a spark. */
static float stray(int number, int i, int axis)
{
	return 2.0f * fmodf(0.618034f * number + 0.754878f * i + 0.569840f * axis * (i + 1), 1.0f) - 1.0f;
}

/* One of the spray that a spark is drawn as; the first goes the spark's own way. */
static void add_spark(const struct spark *s, int i, float pixel)
{
	const struct track *t = &track[s->number];
	float heat = t->first > 0.0f ? s->scale / t->first : 0.0f, length, gone, thin;
	union vec3 way, aside, back;
	struct particle *p;

	if (i > 0 && t->first > FLASH_SCALE)
		return;
	p = particle_batch_add(batch);
	if (!p)
		return;
	p->pos = s->pos;
	p->seed = fmodf(0.618034f * s->number, 1.0f);
	if (t->first > FLASH_SCALE) {
		p->kind = PARTICLE_FLAME;
		/* It spreads as it fades. */
		p->radius = fmaxf(FLASH_RADIUS * t->first, FLASH_LEAST) * (1.0f - 0.5f * heat);
		p->emission = FLASH_BRIGHTNESS * heat;
		p->temperature = FLASH_KELVIN * (0.4f + 0.6f * heat);
		return;
	}
	p->kind = PARTICLE_SPARK;
	vec3_init(&way, t->at[0] - t->from[0], t->at[1] - t->from[1], t->at[2] - t->from[2]);
	vec3_mul(&back, &way, REACH - 1.0f);
	vec3_add_self(&p->pos, &back);
	vec3_mul_self(&way, REACH);
	vec3_init(&p->streak, t->step[0], t->step[1], t->step[2]);
	if (i > 0) {
		vec3_init(&aside, stray(s->number, i, 1), stray(s->number, i, 2), stray(s->number, i, 3));
		vec3_mul_self(&aside, SPRAY_SPREAD);
		gone = vec3_magnitude(&way);
		vec3_mul(&way, &aside, gone);
		vec3_add_self(&p->pos, &way);
		vec3_mul_self(&aside, vec3_magnitude(&p->streak));
		vec3_add_self(&p->streak, &aside);
		heat *= 0.7f + 0.3f * stray(s->number, i, 0);	/* some go out sooner */
	}
	length = SHUTTER * vec3_magnitude(&p->streak);
	vec3_mul_self(&p->streak, length > LONGEST ? SHUTTER * LONGEST / length : SHUTTER);
	thin = fmaxf(RADIUS * t->first, LEAST_RADIUS);
	p->radius = fmaxf(thin, LEAST_PIXELS * pixel * vec3_magnitude(&p->pos));
	/* One drawn wider than it is, so as to be seen at all, is as much dimmer. */
	p->opacity = heat * thin / p->radius * fminf(vec3_magnitude(&p->pos) / CLOSE, 1.0f);
	p->emission = BRIGHTNESS * heat * heat;
	p->temperature = KELVIN * (0.45f + 0.55f * heat);
}

void hdr_sparks_add(struct hdr_scene *scene, int height)
{
	struct hdr_drawable *d;
	int i, j;

	if (nsparks == 0 || height <= 0)
		return;
	if (!batch) {
		batch = particle_batch_new(2 * MAX_SPARKS);
		if (!batch)
			return;
		mesh_graph_dev_init(batch->m);
		material_init_particles(&batch_material);
	}
	particle_batch_clear(batch);
	for (j = 0; j < SPRAY; j++)	/* so that if there are too many, all have their first */
		for (i = 0; i < nsparks; i++)
			add_spark(&spark[i], j, scene->fov / height);
	particle_batch_build(batch, &scene->camera_pos, &scene->camera_forward, &scene->camera_up);
	((struct mesh_gl_info *) batch->m->graph_ptr)->generation++;
	batch_material.particles.time = (float) fmod(scene->time, 1000.0);
	d = &scene->drawable[scene->ndrawables++];
	memset(d, 0, sizeof(*d));
	d->m = batch->m;
	d->material = &batch_material;
	d->orientation = identity_quat;
	d->scale = 1.0f;
	d->alpha = 1.0f;
	d->no_cast_shadow = 1;
}
