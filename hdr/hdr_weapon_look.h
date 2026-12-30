#ifndef HDR_WEAPON_LOOK_H__
#define HDR_WEAPON_LOOK_H__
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

struct energy_beam;

/* How each race's weapons look.  Only that: every race's shots are as fast, last as long, and are of
 * the same power, which what draws them sees to by evening out their light.
 *
 *	Wallunni	the game's own green, straight and steady, nothing wasted
 *	Zarkon		red and hard edged: a bolt is three short ones, a beam three parallel lines
 *	Schaazbaut	orange and barely held in, throwing arcs about
 *	Vekkazi		blue-green, two strands wound round each other
 *	Tovari		pale gold heat: a heavy shot and what trails off it, a beam that swells along
 *			its length
 *
 * A tractor beam is a body of haze, narrow at the ship and wide at what it holds, with its race's form
 * in it, and what moves in it runs back toward the ship that pulls: see pbr_tractor.shader.  It is pale
 * and cool, whoever's it is, and no weapon's colour is near it: it does no harm.
 */
#define WEAPON_LOOK_ANY 0	/* one for all: green bolts, red beams */
#define WEAPON_LOOK_WALLUNNI 1
#define WEAPON_LOOK_ZARKON 2
#define WEAPON_LOOK_SCHAAZBAUT 3
#define WEAPON_LOOK_VEKKAZI 4
#define WEAPON_LOOK_TOVARI 5
#define WEAPON_LOOKS 6

#define BOLT_PARTS 3

/* One streak of a bolt, in the scene's units. */
struct bolt_part {
	float behind, length;	/* its head from the bolt's, and how long it is; 0 is no streak */
	float radius, core, glow;	/* of its core, and how bright that and its glow are */
	float taper;		/* how much of it each end takes to close */
	float wander, restrike;	/* how far its middle strays, and seconds between its jumps */
	float apart, phase, turn;	/* how far off the bolt's line, which way, radians a unit */
	float spin;		/* radians a second round that line */
};

/* A beam's strands: 0 is the middle one, the others alike. */
struct beam_look {
	int strands;
	float width[2], brightness[2], sharpness[2];	/* the middle one's, the others' */
	float wander[2];
	float apart, turn, spin;
	float restrike, flow;	/* core radii a second along the beam */
	float swell, swell_length;	/* how much it varies along its length, and over how far */
};

struct weapon_look {
	const char *name;
	float bolt_color[3], beam_color[3], tractor_color[3];
	struct bolt_part bolt[BOLT_PARTS];
	struct beam_look beam;
	int tractor;		/* enum hdr_tractor_kind, but for WEAPON_LOOK_ANY */
};

extern const struct weapon_look weapon_looks[WEAPON_LOOKS];

/* Gives a beam, just set to the defaults for its core's radius, a race's strands; not for
 * WEAPON_LOOK_ANY's. */
void weapon_look_beam(struct energy_beam *beam, const struct beam_look *b, float length);

#endif
