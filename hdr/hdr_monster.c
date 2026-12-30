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
#include <string.h>
#include <time.h>

#include "quat.h"
#include "matrix.h"
#include "vertex.h"
#include "triangle.h"
#include "mesh.h"
#include "mathutils.h"
#include "entity.h"
#include "snis_alloc.h"
#include "entity_private.h"
#include "hdr_scene.h"
#include "hdr_material.h"
#include "hdr_bent_mesh.h"
#include "hdr_monster.h"

/* In metres, and the monster is drawn a metre to a unit, so larger beside a ship than it was drawn with
 * one: the game has it strike from 200 units off, and only so does it reach. */
#define LONG 186.0f		/* swimming, */
#define CURLED_LONG 108.0f	/* and curled up, its plates pushed under one another */
#define REACH 140.0f		/* nothing of it is further from its middle */

/* Swimming: one wave, that grows towards the tail, as far to the sides as it is there, and less up and down. */
#define SWAY 25.0f
#define WAVES 1.15f
#define LIFT 0.45f
#define LIFT_LATE 1.1f
#define SLOW_STROKE 0.22f	/* strokes a second, drifting and at full speed */
#define FAST_STROKE 0.75f
#define FULL_SPEED 900.0f	/* units a second */

/* Curled up: a spiral of this radius at the tail and at the head, the tail this far to one side. */
#define COIL_INNER 5.0f
#define COIL_OUTER 18.0f
#define COIL_RISE 6.0f

#define WAKING 2.5f		/* seconds */
#define FALLING_ASLEEP 7.0f
#define OPENING 0.5f
#define SEES_SHIP 900.0f	/* units: begins to open, and is quite open */
#define AT_SHIP 350.0f

#define MAX_MONSTERS 16

static struct monster {
	const struct entity *e;
	int asleep;
	float nearest_ship;
	float awake, open, swum, speed;
	double at, pos[3];		/* when it was last drawn, and where */
	struct hdr_bend bend;
	struct hdr_material surface;
} monster[MAX_MONSTERS];

/* This entity's, or the one that has gone unseen for longest. */
static struct monster *find(const struct entity *e)
{
	struct monster *oldest = &monster[0];
	int i;

	for (i = 0; i < MAX_MONSTERS; i++) {
		if (monster[i].e == e)
			return &monster[i];
		if (monster[i].at < oldest->at)
			oldest = &monster[i];
	}
	memset(oldest, 0, sizeof(*oldest));
	oldest->e = e;
	oldest->nearest_ship = 1.0e9f;
	oldest->awake = -1.0f;		/* not known yet */
	return oldest;
}

void hdr_monster_mood(const struct entity *e, int asleep, float nearest_ship)
{
	struct monster *m = find(e);

	m->asleep = asleep;
	m->nearest_ship = nearest_ship;
}

static float ease(float x)
{
	x = clampf(x, 0.0f, 1.0f);
	return x * x * (3.0f - 2.0f * x);
}

/* Towards WANT, all the way in SECONDS. */
static float towards(float now, float want, float dt, float seconds)
{
	return now + clampf(want - now, -dt / seconds, dt / seconds);
}

/* Bends the spine a little at a time: its heading is a wave's while it swims and a spiral's when it is
 * curled up, and between the two when it is between them, so that it unrolls as a thing would. */
void hdr_monster_bend(struct hdr_bend *b, float awake, float open, float swum, float vigour)
{
	const int n = HDR_BENT_FRAMES;
	float curl = 1.0f - ease(awake), swim = (1.0f - curl) * vigour;
	float length = LONG + (CURLED_LONG - LONG) * curl, step = length / (n - 1);
	float round = 0.0f, whole = 0.0f, middle[3] = { 0.0f, 0.0f, 0.0f };
	int i, k;

	for (i = 0; i < n; i++)
		whole += CURLED_LONG / n / (COIL_INNER + (COIL_OUTER - COIL_INNER) * powf((i + 0.5f) / n, 0.8f));
	for (i = 0; i < n; i++) {
		float s = (float) i / (n - 1), left = 1.0f - s;
		float wave = 2.0f * (float) M_PI * (WAVES * left - swum);
		float turn = 2.0f * (float) M_PI * WAVES;
		float side = -SWAY / LONG * (sinf(wave) + (0.18f + left) * turn * cosf(wave));
		float up = -LIFT * SWAY / LONG * (sinf(wave + LIFT_LATE) +
				(0.1f + left) * turn * cosf(wave + LIFT_LATE));
		float pitch = swim * atanf(up) + curl * (whole - round);
		float yaw = swim * atanf(side) - curl * atanf(2.0f * COIL_RISE * left / CURLED_LONG);

		round += CURLED_LONG / n / (COIL_INNER + (COIL_OUTER - COIL_INNER) * powf((i + 0.5f) / n, 0.8f));
		b->ahead[i][0] = cosf(pitch) * cosf(yaw);
		b->ahead[i][1] = sinf(pitch) * cosf(yaw);
		b->ahead[i][2] = sinf(yaw);
		b->back[i][0] = -sinf(pitch);
		b->back[i][1] = cosf(pitch);
		b->back[i][2] = 0.0f;
		for (k = 0; k < 3; k++) {
			b->spine[i][k] = i == 0 ? 0.0f : b->spine[i - 1][k] +
				0.5f * step * (b->ahead[i - 1][k] + b->ahead[i][k]);
			middle[k] += b->spine[i][k] / n;
		}
	}
	for (i = 0; i < n; i++)
		for (k = 0; k < 3; k++)
			b->spine[i][k] -= middle[k];
	b->shape[2] = curl;
	b->shape[1] = open * (1.0f - curl);
	b->shape[0] = 1.0f - b->shape[1] - b->shape[2];
}

void hdr_monster_dress(struct hdr_drawable *d, const struct entity *e, struct hdr_bent_mesh *mesh,
			const struct hdr_material *surface)
{
	static struct mesh stand_in = { .geometry_mode = MESH_GEOMETRY_TRIANGLES, .radius = REACH };
	struct monster *m = find(e);
	struct timespec t;
	double now, x = e->x - m->pos[0], y = e->y - m->pos[1], z = e->z - m->pos[2];
	float dt, vigour, near;

	clock_gettime(CLOCK_MONOTONIC, &t);
	now = (double) t.tv_sec + 1e-9 * (double) t.tv_nsec;
	dt = (float) fmin(now - m->at, 0.1);
	if (dt > 0.0f && m->awake >= 0.0f)	/* smoothed, as the game moves it in steps */
		m->speed += (clampf((float) sqrt(x * x + y * y + z * z) / dt, 0.0f, FULL_SPEED) - m->speed) *
				fminf(2.0f * dt, 1.0f);
	m->at = now;
	m->pos[0] = e->x;
	m->pos[1] = e->y;
	m->pos[2] = e->z;
	if (m->awake < 0.0f)
		m->awake = m->asleep ? 0.0f : 1.0f;
	m->awake = towards(m->awake, m->asleep ? 0.0f : 1.0f, dt, m->asleep ? FALLING_ASLEEP : WAKING);
	near = m->asleep ? 0.0f : ease((SEES_SHIP - m->nearest_ship) / (SEES_SHIP - AT_SHIP));
	m->open = towards(m->open, near, dt, OPENING);
	vigour = 0.45f + 0.55f * m->speed / FULL_SPEED;
	m->swum = fmodf(m->swum + dt * m->awake * (SLOW_STROKE +
				(FAST_STROKE - SLOW_STROKE) * m->speed / FULL_SPEED), 1.0f);

	hdr_monster_bend(&m->bend, m->awake, m->open, m->swum, vigour);
	m->bend.mesh = mesh;
	m->surface = *surface;
	/* Asleep its fire is out: nothing gives it away. */
	m->surface.emission = surface->emission * m->awake * m->awake * (0.7f + 0.6f * m->open);
	d->m = &stand_in;
	d->material = NULL;
	d->pbr = &m->surface;
	d->bend = &m->bend;
	d->scale = 1.0f;
	memset(&d->nscale, 0, sizeof(d->nscale));
	d->alpha = 1.0f;
	d->no_cast_shadow = 0;
}
