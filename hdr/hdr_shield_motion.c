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

#include "quat.h"
#include "hdr_shield_motion.h"

/* 0 to 1, the same for the same n and channel. */
static float hash(uint32_t n, uint32_t channel)
{
	uint32_t h = n * 0x9e3779b1u ^ channel * 0x85ebca6bu;

	h ^= h >> 16;
	h *= 0x7feb352du;
	h ^= h >> 15;
	h *= 0x846ca68bu;
	h ^= h >> 16;
	return (float) (h >> 8) / (float) (1 << 24);
}

static float smooth(float from, float to, float x)
{
	x = fminf(fmaxf((x - from) / (to - from), 0.0f), 1.0f);
	return x * x * (3.0f - 2.0f * x);
}

/* A spring let go at 0: out quickly, and back through nothing until it is still. */
static float spring(float age, float hz, float fade)
{
	if (age <= 0.0f)
		return 0.0f;
	return smooth(0.0f, 0.05f, age) * cosf(2.0f * (float) M_PI * hz * age) * expf(-age / fade) *
			(1.0f - smooth(0.6f * SHIELD_MOTION_LIFE, SHIELD_MOTION_LIFE, age));
}

/* How far a hit's light goes, in the shield's radii: as for the other styles. */
static float hit_reach(float power)
{
	return 0.1f + 0.62f * power;
}

/* Across a way out, any way round it. */
static void along_skin(union vec3 *v, const union vec3 *outward, uint32_t n)
{
	union vec3 any;

	vec3_init(&any, hash(n, 71) - 0.5f, hash(n, 72) - 0.5f, hash(n, 73) - 0.5f);
	vec3_cross(v, outward, &any);
	vec3_normalize_self(v);
}

/* The motion that turns something about its middle, sizes it, and then moves it. */
static void set_motion(struct shield_part_motion *m, const union vec3 *middle, const union quat *turn,
			float size, const union vec3 *shift)
{
	union vec3 axis, turned, from;
	int i, j;

	for (j = 0; j < 3; j++) {
		vec3_init(&axis, j == 0, j == 1, j == 2);
		quat_rot_vec(&turned, &axis, turn);
		for (i = 0; i < 3; i++)
			m->row[i][j] = turned.vec[i] * size;
	}
	quat_rot_vec(&from, middle, turn);
	for (i = 0; i < 3; i++)
		m->row[i][3] = middle->vec[i] + shift->vec[i] - size * from.vec[i];
}

/* How much there is of part i at this strength: each fades in its own time as the shield fails, but none
 * goes out while there is any shield at all. */
static float faded(int i, float strength)
{
	float from = 0.3f + 0.6f * hash(i, 5);

	return 0.3f + 0.7f * smooth(from - 0.3f, from, strength);
}

/* Plates hang where they are put, and a little crooked when the shield is weak.  What a hit
 * moves starts under it and runs outward. */
static void hang(const struct shield_form *f, const struct shield_hit *hit, int nhits, float weak, float time,
			int part, union vec3 *shift, union quat *turn)
{
	const union vec3 *out = &f->outward[part];
	union vec3 tilt, axis;
	float angle;
	int i;

	along_skin(&axis, out, part);
	vec3_mul(&tilt, &axis, (0.35f * weak + 0.012f) * sinf(time * (0.5f + hash(part, 6)) + 6.3f * hash(part, 7)));
	vec3_mul(shift, out, 0.004f * f->radius * sinf(time * (0.7f + hash(part, 8)) + 6.3f * hash(part, 9)));
	for (i = 0; i < nhits; i++) {
		union vec3 away, step;
		float far, x, share, back, power = 0.3f + 0.7f * hit[i].power;

		vec3_sub(&away, &f->middle[part], &f->middle[hit[i].panel]);
		vec3_mul(&step, out, vec3_dot(&away, out));
		vec3_sub_self(&away, &step);		/* along the skin */
		far = vec3_magnitude(&away);
		x = vec3_dist(&f->middle[part], &f->middle[hit[i].panel]) / f->radius;
		share = expf(-2.2f * x * x / (hit_reach(hit[i].power) * hit_reach(hit[i].power)));
		/* They are heavy, and slow to settle. */
		back = share * power * spring(hit[i].age - 0.3f * x, 0.9f, 0.9f);
		vec3_mul(&step, out, -0.075f * f->radius * back);	/* punched in */
		vec3_add_self(shift, &step);
		if (far > 1.0e-3f * f->radius) {		/* and the rest shoved aside, and rocked */
			vec3_mul_self(&away, 1.0f / far);
			vec3_mul(&step, &away, 0.03f * f->radius * back);
			vec3_add_self(shift, &step);
			vec3_cross(&step, out, &away);
			vec3_mul_self(&step, 0.55f * back);
			vec3_add_self(&tilt, &step);
		} else {
			vec3_mul(&step, &axis, 0.4f * back);
			vec3_add_self(&tilt, &step);
		}
	}
	angle = vec3_magnitude(&tilt);
	*turn = identity_quat;
	if (angle > 1.0e-5f)
		quat_init_axis(turn, tilt.v.x / angle, tilt.v.y / angle, tilt.v.z / angle, angle);
}

void shield_motion(const struct shield_form *f, const struct shield_hit *hit, int nhits, float strength,
			float time, struct shield_part_motion *m)
{
	float weak = 1.0f - smooth(0.1f, 0.7f, strength);
	union vec3 shift;
	union quat turn;
	int i;

	for (i = 0; i < f->nparts && i < SHIELD_FORM_MAX_PARTS; i++) {
		m[i].shown = faded(i, strength);
		hang(f, hit, nhits, weak, time, i, &shift, &turn);
		set_motion(&m[i], &f->middle[i], &turn, 1.0f, &shift);
	}
}
