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
#ifndef HDR_SHIELD_SHELL_H__
#define HDR_SHIELD_SHELL_H__

#include "quat.h"

/* A shield as a shell of a few flat panels fitted to a hull: an icosahedron's twenty faces, or
 * eighty with each split in four, stretched to the hull's box and drawn in to its shape.  Only
 * geometry. */

#define SHIELD_MAX_VERTICES 42
#define SHIELD_MAX_PANELS 80

struct shield_shell {
	int nvertices, npanels;
	union vec3 vertex[SHIELD_MAX_VERTICES];
	int panel[SHIELD_MAX_PANELS][3];	/* its corners, anticlockwise seen from outside */
	int neighbour[SHIELD_MAX_PANELS][3];	/* across the edge from corner i to corner i + 1 */
	union vec3 center;			/* that every panel is seen whole from */
};

/* Fits a shell round the n points at p.  split is 0 for twenty panels, 1 for eighty; hug is how
 * closely it follows the hull, 0 the ellipsoid round its box, 1 as near as so few panels can go;
 * no point is nearer to its panel than margin.  Returns 0, or -1 if there are no points, or all
 * of them are at one place, or there is no memory. */
int shield_shell_fit(struct shield_shell *s, const union vec3 *p, int n, int split, float hug,
			float margin);

/* The panel that lies in this direction from the shell's center, and in *at, if at is not NULL,
 * where on it. */
int shield_shell_panel(const struct shield_shell *s, const union vec3 *direction, union vec3 *at);

#endif
