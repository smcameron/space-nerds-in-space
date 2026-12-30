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
#ifndef HDR_PARTS_H__
#define HDR_PARTS_H__

#include "quat.h"

/* A model's moving parts: paddles in a drive, drums that turn, lamps that brighten.  Each is a mesh of
 * its own which wears the model's maps, and something about the ship moves it.
 *
 * PREFIX-parts.txt has a line for each, # beginning a comment, in the model's own frame and units:
 *
 *	turn  NAME DRIVER ON  PX PY PZ  AX AY AZ  FROM TO	about the axis A through P, degrees
 *	slide NAME DRIVER ON  0 0 0     AX AY AZ  FROM TO	along A, units
 *	glow  NAME DRIVER ON  0 0 0     1 0 0     FROM TO	stays, and its own light is scaled
 *	heat  NAME DRIVER ON  PX PY PZ  AX AY AZ  FROM TO	stays, and shines as a thing that hot,
 *								kelvin, at P, cooler all along A
 *	ram   NAME DRIVER ON  PX PY PZ  AX AY AZ  0 0 or 0 1	half of a ram with its foot at P and, A
 *								from there, a pin on part ON, which it
 *								follows: 0 0 the barrel, 0 1 the rod
 *
 * PREFIX-NAME.slide is its mesh, as it lies in the whole model.  ON is the number, from 0, of an earlier
 * part that it rides on, or - for none.  DRIVER takes it from FROM to TO; two more numbers after TO, such
 * as 0.2 0.4, have it go in that stretch of the driver alone, so that parts follow one another. */

enum hdr_driver {
	HDR_DRIVE_THROTTLE,
	HDR_DRIVE_SHIELD,		/* how lately it was struck */
	HDR_DRIVE_WORK,			/* whatever the model is for: a missile's opening */
	HDR_DRIVE_AIM,
	HDR_DRIVE_HEAT,
	HDR_DRIVE_CYCLE,
	HDR_DRIVE_ROUND,		/* evenly round and round */
	HDR_DRIVE_CHARGE,		/* of its guns: what glows by "work" */
	HDR_NDRIVERS
};

enum hdr_part_kind { HDR_PART_TURNS, HDR_PART_SLIDES, HDR_PART_GLOWS, HDR_PART_HEATS, HDR_PART_RAMS };

#define HDR_MAX_PARTS 64

struct hdr_part {
	char name[32];
	enum hdr_part_kind kind;
	enum hdr_driver driver;
	int on;				/* the part it rides on, or a ram pushes, or -1 */
	union vec3 pivot, axis;
	float reach;			/* how long the axis was given */
	float from, to;			/* radians, units, the light's scale, or kelvin */
	float first, last;		/* the stretch of its driver that takes it there */
};

/* How far a driver has gone, 0 to 1, and how much of what that does is to be seen: at 0 a part is as it
 * was made, with its light as it was painted. */
struct hdr_drive {
	float at, shown;
};

/* Where a part is, in the model's frame, and how bright, or how hot. */
struct hdr_part_place {
	union quat turn;
	union vec3 shift;
	float light;
};

/* Reads the parts, HDR_MAX_PARTS at the most.  Returns how many; none if there is no file, or if any
 * line of it cannot be used, as the numbers of those after it would be wrong. */
int hdr_parts_read(struct hdr_part *part, const char *path);

/* Where all N are, with DRIVE for each driver. */
void hdr_parts_place(const struct hdr_part *part, int n, const struct hdr_drive drive[HDR_NDRIVERS],
			struct hdr_part_place *place);

/* A gun's charge SECONDS after it was fired: it flashes, is empty, fills again, and is forgotten. */
struct hdr_drive hdr_parts_charge(double seconds);

#endif
