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
#ifndef HDR_SHIELD_MOTION_H__
#define HDR_SHIELD_MOTION_H__

#include "hdr_shield_form.h"

/* How the parts of a shield that has them move: where each is now, worked out afresh from the hits so
 * far and how long ago they were, with nothing kept from one moment to the next.  Only how strong the
 * whole shield is counts for how many parts are left; a hit shows where it landed, but it does not
 * leave the shield any weaker there than elsewhere. */

#define SHIELD_MOTION_LIFE 5.0f		/* seconds until a hit has nothing left to move */

struct shield_hit {
	union vec3 at;
	int panel;
	float power;			/* 0 to 1 */
	float age;			/* seconds */
};

struct shield_part_motion {
	float row[3][4];		/* takes a place on the part as it was made to where it is now */
	float shown;			/* how much of it there is, 0 to 1 */
};

/* For every panel of a form with parts. */
void shield_motion(const struct shield_form *f, const struct shield_hit *hit, int nhits, float strength,
			float time, struct shield_part_motion *m);

#endif
