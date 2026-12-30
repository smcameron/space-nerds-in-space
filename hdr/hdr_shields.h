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
#ifndef HDR_SHIELDS_H__
#define HDR_SHIELDS_H__

struct entity;
struct hdr_drawable;
union vec3;

/* Shields for the HDR renderer: a shell fitted to each ship, next to nothing to see until something
 * strikes it, when it lights from there outward and slowly settles; redder, thinner and stuttering as it
 * weakens.  It is only there for as long as a hit's light lasts, as of most ships that is all that a
 * client knows of their shields.  What it is made of is one style for all, or if hdr_models.txt says so
 * one for each race; a station's is of eighty panes. */

enum hdr_hit_kind { HDR_HIT_BOLT, HDR_HIT_BEAM, HDR_HIT_TORPEDO };

/* A ship, or a station, has been struck by one of these from this way, a vector from it to the hit, with
 * a shield as strong as this now, 0 to 1.  From any thread. */
void hdr_shield_struck(const struct entity *e, const union vec3 *way, enum hdr_hit_kind kind,
			float strength, int is_station);

/* For each frame, first of all. */
void hdr_shields_begin(void);

/* How excited the shield of the ship E is: 1 when it is struck, and slowly down to 0. */
float hdr_shield_excited(const struct entity *e);

/* The shell of the ship that D has been made from entity E for, if it has one to be seen; 0 if not. */
int hdr_shield_dress(struct hdr_drawable *shell, const struct hdr_drawable *d, const struct entity *e);

/* How far along its way a beam of this length goes, from from in the unit direction dir, before it meets
 * the shield of what it ends in the middle of, or if that is down the hull: the whole length if that is
 * nothing lately struck.  Once every ship in the scene has been dressed; places are the scene's. */
float hdr_shield_beam_reach(const union vec3 *from, const union vec3 *dir, float length);

/* The hits on hulls whose shields are down, after that; returns how many, at most max. */
struct hdr_bare_hit {
	enum hdr_hit_kind kind;
	union vec3 at, normal;		/* in the scene; and a unit vector off the hull */
	float age;			/* seconds */
	unsigned int seed;
};
int hdr_shields_bare_hits(struct hdr_bare_hit *hit, int max);

#endif
