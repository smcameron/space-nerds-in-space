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
#ifndef HDR_SHOTS_H__
#define HDR_SHOTS_H__

struct material;
struct entity;
struct camera_info;
struct hdr_scene;

/* The game's laser bolts and beams, its torpedoes and its tractor beam, drawn by the HDR renderer as light: bright
 * cores, or crackling arcs, that light what they pass, in place of the game's sprites.  Their colours
 * and shapes are in hdr_weapon_look.c, one for all, or if hdr_models.txt says so one for each race. */

/* The materials the game draws them with, by which an entity is known for one: a bolt, which is a rod
 * along x, growing to its full length; a beam and the tractor's, strips along x as long as their
 * scale; a torpedo, which only has a place; and the flash where a beam strikes.  An entity's variant is
 * the race whose it is. */
void hdr_shots_are(const struct material *bolt, const struct material *beam,
			const struct material *tractor, const struct material *torpedo,
			const struct material *flash);

/* The most drawables that a frame's shots come to. */
#define HDR_SHOTS_MAX_DRAWABLES 128

/* For each frame: begin it; offer each entity, which is kept if it is a shot and then not to be drawn
 * otherwise; and then, with everything else in the scene and its camera set, add what was kept, for a
 * picture of that many pixels. */
void hdr_shots_begin(void);
int hdr_shots_take(const struct entity *e, int number, const struct camera_info *c);
void hdr_shots_add(struct hdr_scene *scene, int width, int height);

/* Whether an entity is a beam's flash; and to say which of the scene's drawables one is: it is moved to
 * where the beam ends.  Returns how large to draw it, as the game's strip needs it larger. */
int hdr_shots_is_flash(const struct entity *e);
float hdr_shots_flash(int drawable);

#endif
