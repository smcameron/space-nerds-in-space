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
#ifndef HDR_MONSTER_H__
#define HDR_MONSTER_H__

struct entity;
struct hdr_bend;
struct hdr_bent_mesh;
struct hdr_drawable;
struct hdr_material;

/* The space monster: a spine of stone plates with a fire inside its ribs.  It swims, throws its ribs and
 * its mouth open at a ship that is near, and sleeps curled up, when it might be a rock. */

/* From the game, as often as it likes: whether this one, by its body's entity, is asleep, and how far off
 * the nearest ship is. */
void hdr_monster_mood(const struct entity *e, int asleep, float nearest_ship);

/* Makes D, drawn for the entity E, the monster, of this mesh and surface.  What it points D at is good
 * until the next frame. */
void hdr_monster_dress(struct hdr_drawable *d, const struct entity *e, struct hdr_bent_mesh *mesh,
			const struct hdr_material *surface);

/* How it lies: AWAKE 0 curled up to 1; OPEN its ribs and mouth, 0 to 1; SWUM how many strokes it has made;
 * VIGOUR of its stroke, 0 to 1. */
void hdr_monster_bend(struct hdr_bend *b, float awake, float open, float swum, float vigour);

#endif
