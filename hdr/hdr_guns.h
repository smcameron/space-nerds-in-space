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
#ifndef HDR_GUNS_H__
#define HDR_GUNS_H__

/* Where on a ship its shots come out.  PREFIX-guns.txt, beside the model's other files, has a line for
 * each place, in the game's units, x ahead and y up:
 *
 *	beam 14.1 0 0
 *	missile 4.4 1.1 2.4
 *
 * They are for the eye alone: the game has every shot start at the middle of the ship. */

enum hdr_gun_kind { HDR_GUN_BEAM, HDR_GUN_TORPEDO, HDR_GUN_MISSILE };

#define HDR_MAX_GUNS 24

struct hdr_guns {
	int n;
	struct {
		enum hdr_gun_kind kind;
		float pos[3];
	} gun[HDR_MAX_GUNS];
};

/* No file is no guns.  Returns how many lines it could not read. */
int hdr_guns_read(struct hdr_guns *g, const char *path);

/* One of KIND for the shot numbered SHOT, so that they take turns.  TOWARD is what it is aimed at, from
 * the middle of the ship and in its own frame, or NULL if it finds its own way: all of them look ahead,
 * and one that has its target behind it is not taken, or it would shoot through its own ship.  Returns
 * its number, or -1 if there is none. */
int hdr_guns_pick(const struct hdr_guns *g, enum hdr_gun_kind kind, unsigned int shot, const float toward[3]);

/* How much of the way from its gun to the path that it really flies a shot still has to go, 1 to 0, this
 * many seconds after it was fired. */
float hdr_guns_ease(double seconds);

#endif
