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
#ifndef HDR_HULL_HITS_H__
#define HDR_HULL_HITS_H__

struct hdr_scene;

/* What a weapon does to a hull whose shield is down: a fireball the size of the hole, sparks thrown off
 * the plate, the place left glowing, and the fire's light on what is near. */

/* The most drawables that a frame's hits come to. */
#define HDR_HULL_HITS_MAX_DRAWABLES 16

/* Into the scene, with its ships in it and its camera set, those that hdr_shields.c tells of. */
void hdr_hull_hits_add(struct hdr_scene *scene);

#endif
