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

#ifndef HDR_HULL_LEAKS_H__
#define HDR_HULL_LEAKS_H__

struct entity;
struct hdr_drawable;
struct hdr_scene;
union vec3;

/* Air getting out of a hull that a weapon has holed, for as long as it takes the crew to shut the place off.
 * It comes out narrow and fast, and spreads and thins as it goes, there being nothing out here to stop it;
 * what one sees is the ice in it, white in the sun and dark out of it. */

/* The most drawables that a frame's leaks come to. */
#define HDR_HULL_LEAKS_MAX_DRAWABLES 1

/* E's hull has a hole at AT, where it faces along NORMAL, both as its mesh has them; SIZE is 1 for a
 * torpedo's. */
void hdr_hull_leak_open(const struct entity *e, const union vec3 *at, const union vec3 *normal, float size);

/* For each frame: first; then for each D, a ship made from E and dressed; and then all their leaks, into the
 * scene, with its camera set. */
void hdr_hull_leaks_begin(void);
void hdr_hull_leaks_ship(const struct hdr_drawable *d, const struct entity *e);
void hdr_hull_leaks_add(struct hdr_scene *scene);

#endif
