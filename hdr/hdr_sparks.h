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
#ifndef HDR_SPARKS_H__
#define HDR_SPARKS_H__

struct material;
struct entity;
struct camera_info;
struct hdr_scene;
struct hdr_drawable;
struct mesh;

/* The sparks that the game throws from explosions and damaged ships, drawn by the HDR renderer as small
 * hot streaks, in place of sprites that are often larger than the ships they come from and hide them. */

/* The material that the game draws them with, by which an entity is known for one; and the two meshes of
 * the debris that it throws out with them. */
void hdr_sparks_are(const struct material *spark_with, const struct mesh *debris1, const struct mesh *debris2);

/* Makes scorched metal of a drawable that is debris. */
void hdr_sparks_dress_debris(struct hdr_drawable *d);

/* The most drawables that a frame's sparks come to. */
#define HDR_SPARKS_MAX_DRAWABLES 1

/* For each frame: begin it, when so many entities may exist; offer each entity, by its number, which is
 * kept if it is a spark and then not to be drawn otherwise; and then, with the scene's camera set, add
 * what was kept, for a picture this many pixels high. */
void hdr_sparks_begin(int max_entities);
int hdr_sparks_take(const struct entity *e, int number, const struct camera_info *c);
void hdr_sparks_add(struct hdr_scene *scene, int height);

#endif
