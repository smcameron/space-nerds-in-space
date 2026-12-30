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
#include <string.h>

#include "arraysize.h"
#include "mathutils.h"
#include "hdr_parts.h"

#define FLASH 0.35		/* seconds */
#define FILLING 3.0
#define FULL 0.78f		/* of the charge: the rest of the way is the flash */
#define HELD 8.0		/* when it begins to be forgotten */
#define FORGOTTEN 14.0

/* One line.  N is how many parts there are before it. */
static int read_part(struct hdr_part *p, const char *line, int n)
{
	static const char * const kinds[] = { "turn", "slide", "glow", "heat", "ram" };
	static const char * const drivers[] = { "throttle", "shield", "work", "aim", "heat", "cycle", "round" };
	char kind[8], driver[16], on[8];
	int i, k, got;

	memset(p, 0, sizeof(*p));
	p->last = 1.0f;
	got = sscanf(line, "%7s %31s %15s %7s %f %f %f %f %f %f %f %f %f %f", kind, p->name, driver, on,
			&p->pivot.v.x, &p->pivot.v.y, &p->pivot.v.z, &p->axis.v.x, &p->axis.v.y, &p->axis.v.z,
			&p->from, &p->to, &p->first, &p->last);
	if ((got != 12 && got != 14) || !(p->first >= 0.0f && p->last <= 1.0f && p->first < p->last))
		return -1;
	for (k = 0; k < (int) ARRAYSIZE(kinds) && strcmp(kind, kinds[k]) != 0; k++)
		;
	for (i = 0; i < (int) ARRAYSIZE(drivers) && strcmp(driver, drivers[i]) != 0; i++)
		;
	if (k == (int) ARRAYSIZE(kinds) || i == (int) ARRAYSIZE(drivers))
		return -1;
	p->kind = (enum hdr_part_kind) k;
	p->driver = (enum hdr_driver) i;
	if (p->kind == HDR_PART_GLOWS && p->driver == HDR_DRIVE_WORK)
		p->driver = HDR_DRIVE_CHARGE;
	p->on = -1;
	if (strcmp(on, "-") != 0 && (sscanf(on, "%d", &p->on) != 1 || p->on < 0 || p->on >= n))
		return -1;
	p->reach = vec3_magnitude(&p->axis);
	if (!(p->reach > 0.0f) || !isfinite(p->reach) || !isfinite(vec3_magnitude(&p->pivot)) ||
		!isfinite(p->from) || !isfinite(p->to) || (p->kind == HDR_PART_RAMS && p->on < 0))
		return -1;
	vec3_normalize_self(&p->axis);
	if (p->kind == HDR_PART_TURNS) {
		p->from *= (float) M_PI / 180.0f;
		p->to *= (float) M_PI / 180.0f;
	}
	return 0;
}

int hdr_parts_read(struct hdr_part *part, const char *path)
{
	char line[512];
	int n = 0, number = 0;
	FILE *f = fopen(path, "r");

	if (!f)
		return 0;
	while (fgets(line, sizeof(line), f)) {
		number++;
		if (line[0] == '#' || line[strspn(line, " \t\r\n")] == '\0')
			continue;
		if (n >= HDR_MAX_PARTS || read_part(&part[n], line, n) != 0) {
			fprintf(stderr, "%s:%d: cannot use this line, nor so this file\n", path, number);
			n = 0;
			break;
		}
		n++;
	}
	fclose(f);
	return n;
}

/* Half of a ram: turned about its foot to point at its pin on the part it pushes, wherever that has got
 * to, and, if it is the rod, moved as far along as the pin has gone from the foot. */
static void place_ram(const struct hdr_part *p, const struct hdr_part_place *pushed, struct hdr_part_place *at)
{
	union vec3 pin, moved;
	float along;

	vec3_mul(&pin, &p->axis, p->reach);
	vec3_add_self(&pin, &p->pivot);
	quat_rot_vec_self(&pin, &pushed->turn);
	vec3_add_self(&pin, &pushed->shift);
	vec3_sub_self(&pin, &p->pivot);		/* now from the foot */
	along = p->to * (vec3_magnitude(&pin) - p->reach);
	vec3_normalize_self(&pin);
	quat_from_u2v(&at->turn, &p->axis, &pin, NULL);
	quat_rot_vec(&moved, &p->pivot, &at->turn);
	vec3_sub(&at->shift, &p->pivot, &moved);
	vec3_mul_self(&pin, along);
	vec3_add_self(&at->shift, &pin);
}

void hdr_parts_place(const struct hdr_part *part, int n, const struct hdr_drive drive[HDR_NDRIVERS],
			struct hdr_part_place *place)
{
	int i;

	for (i = 0; i < n; i++) {
		const struct hdr_part *p = &part[i];
		const struct hdr_drive *d = &drive[p->driver];
		struct hdr_part_place *at = &place[i];
		float t = clampf((d->at - p->first) / (p->last - p->first), 0.0f, 1.0f);
		/* Eased at both ends, as anything heavy starts and stops, but for what never does. */
		float ease = p->driver == HDR_DRIVE_ROUND ? t : t * t * (3.0f - 2.0f * t);
		float value = p->from + (p->to - p->from) * ease;

		at->turn = identity_quat;
		vec3_init(&at->shift, 0.0f, 0.0f, 0.0f);
		at->light = p->kind == HDR_PART_GLOWS ? 1.0f + d->shown * (value - 1.0f) : d->shown * value;
		if (p->kind == HDR_PART_RAMS) {
			place_ram(p, &place[p->on], at);
			continue;
		}
		if (p->kind == HDR_PART_SLIDES) {
			vec3_mul(&at->shift, &p->axis, d->shown * value);
		} else if (p->kind == HDR_PART_TURNS) {
			union vec3 moved = p->pivot;

			quat_init_axis(&at->turn, p->axis.v.x, p->axis.v.y, p->axis.v.z, d->shown * value);
			quat_rot_vec_self(&moved, &at->turn);
			vec3_sub(&at->shift, &p->pivot, &moved);
		}
		if (p->on >= 0) {
			const struct hdr_part_place *under = &place[p->on];
			union quat turn = at->turn;

			quat_mul(&at->turn, &under->turn, &turn);
			quat_rot_vec_self(&at->shift, &under->turn);
			vec3_add_self(&at->shift, &under->shift);
		}
	}
}

struct hdr_drive hdr_parts_charge(double seconds)
{
	struct hdr_drive d = { 0.0f, 0.0f };

	if (seconds < 0.0 || seconds > FORGOTTEN)
		return d;
	d.shown = 1.0f - clampf((float) ((seconds - HELD) / (FORGOTTEN - HELD)), 0.0f, 1.0f);
	if (seconds < FLASH)
		d.at = 1.0f;
	else
		d.at = FULL * clampf((float) ((seconds - FLASH) / FILLING), 0.0f, 1.0f);
	return d;
}
