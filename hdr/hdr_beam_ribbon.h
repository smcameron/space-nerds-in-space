/*
	Copyright (C) 2026 Stephen M. Cameron
	Author: Stephen M. Cameron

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
#ifndef HDR_BEAM_RIBBON_H__
#define HDR_BEAM_RIBBON_H__

#include "quat.h"

/* An energy beam's arcs as something to draw: each arc's curve, which energy_beam.c works out, as a
 * strip of triangles that faces the camera.  Shared by whatever has a beam. */

struct mesh;
struct energy_beam;
struct energy_beam_curves;

/* What the strips are made to face. */
struct beam_ribbon_view {
	union vec3 eye, fwd, up, right;
	float cos_limit;	/* nothing further from fwd than this is in the picture */
	float per_pixel;	/* world units to a pixel, at unit distance */
};

/* The camera's vectors are to be unit ones, square to each other. */
void beam_ribbon_look(struct beam_ribbon_view *v, const union vec3 *eye, const union vec3 *fwd,
			const union vec3 *up, float fov, int screen_width, int screen_height);

/* A strip with room for any arc, to be built anew each frame; NULL if there is no memory. */
struct mesh *beam_ribbon_alloc(void);

/* Builds an arc's strip, its vertices already in the world's place.  smooth is how many points it
 * has to each of the curve's samples; min_pixels the least it may be across on the screen, dimmed
 * to make up for being drawn wider than it is. */
void beam_ribbon_build(struct mesh *m, const struct energy_beam *beam,
			const struct energy_beam_curves *curves, int arc,
			const struct beam_ribbon_view *view, float smooth, float min_pixels);

#endif
