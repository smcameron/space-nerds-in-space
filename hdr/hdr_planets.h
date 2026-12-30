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
#ifndef HDR_PLANETS_H__
#define HDR_PLANETS_H__

struct hdr_material;

/* What the HDR renderer needs to know of a planet that the game's material does not say: what kind
 * it is ("rocky", "earthlike", "gas-giant" or "ice-giant", as in a solar system's assets.txt),
 * which sets how it and its air scatter light, and its own maps, if it has them.
 *
 * maps is the start of their files' names, or NULL: MAPS-albedo0.ktx2 to 5, and likewise normal,
 * orm (occlusion, roughness, metalness), clouds and emission, of which all but albedo may be
 * missing.  They are cubes' faces numbered as the game's planet textures are, either .png or, much
 * quicker to load, .ktx2 as the labs' compress_maps -c makes them.  MAPS-planet.txt, as Ecumene
 * writes it, says more of the planet and its air, and has the last word on its kind.
 *
 * Returns a number for the planet's textured_planet.hdr_planet, or 0 if there is no room.  The maps
 * are loaded when the planet is first drawn. */
int hdr_planet_add(const char *kind, const char *maps);

/* Forget them all, and their textures: on going to another solar system. */
void hdr_planets_forget(void);

/* The planet's surface and its air, or NULL if there is nothing to say.  Of the thread that
 * draws. */
const struct hdr_material *hdr_planet_surface(int planet);
const struct hdr_material *hdr_planet_air(int planet);

#endif
