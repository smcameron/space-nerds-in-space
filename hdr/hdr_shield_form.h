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
#ifndef HDR_SHIELD_FORM_H__
#define HDR_SHIELD_FORM_H__

#include "quat.h"

/* A shield's shape, in one of several styles, as triangles that belong to panels: what is drawn, what
 * is struck.  Only geometry. */

enum shield_style {
	SHIELD_GLASS,		/* twenty triangles, or eighty; see hdr_shield_shell.h */
	SHIELD_ROUNDED,		/* one smooth skin, all of it one panel */
	SHIELD_FACETS,		/* a cut stone: triangles all much of a size and a shape */
	SHIELD_CUBES,		/* the outside of all the cubes of a grid that the hull is in */
	SHIELD_BUBBLE,		/* a ball round all of it, one panel, fine enough to ripple */
	SHIELD_PANELS,		/* large thick plates hung off the hull, that move; see
				 * hdr_shield_motion.h */
	SHIELD_CELLS,		/* the rounded skin again; a hit opens spots in it, that slowly close */
	SHIELD_NET,		/* and again, with threads wound round it both ways; a hit's light runs
				 * along those it struck */
	SHIELD_NSTYLES
};

#define SHIELD_FORM_MAX_PANELS 512
#define SHIELD_FORM_MAX_PARTS 128	/* of a style that has them */

/* What a triangle is of; only a style with parts has any but the first. */
enum shield_kind {
	SHIELD_KIND_PANE,
	SHIELD_KIND_WALL		/* a plate's thickness */
};

struct shield_form_triangle {
	union vec3 at[3];		/* anticlockwise seen from outside */
	union vec3 normal[3];
	float edge[3][3];		/* each corner's distance to three of its panel's sides,
					 * the nearest ones anywhere in the triangle */
	int panel;
	enum shield_kind kind;
	int follows[3];			/* the panel each corner moves with */
};

/* A face of the closed shape that strikes, where that is not what is drawn: there are gaps between
 * plates, but nothing gets through them. */
struct shield_form_cover {
	union vec3 at[3];
	int panel;
};

struct shield_form {
	enum shield_style style;
	int npanels, ntriangles;
	struct shield_form_triangle *triangle;
	int ncovers;			/* 0 if the triangles are themselves what is struck */
	struct shield_form_cover *cover;
	int nparts;			/* the first so many panels are parts; 0 if it has none */
	union vec3 middle[SHIELD_FORM_MAX_PANELS];	/* of each part */
	union vec3 outward[SHIELD_FORM_MAX_PANELS];	/* of each part */
	union vec3 center;
	float radius;			/* of all of it, about the center */
};

struct shield_fit {
	enum shield_style style;
	int split;	/* SHIELD_GLASS: 0 for twenty panels, 1 for eighty */
	float hug;	/* how closely it follows the hull, 0 to 1; not SHIELD_CUBES, SHIELD_BUBBLE */
	float margin;	/* its least distance from the hull */
	int count;	/* about how many faces, for SHIELD_FACETS, or for SHIELD_CUBES how many
			 * cubes or plates to the hull's length */
};

/* Fits a shield round a hull's n triangles, three corners each.  Up is y, and port and starboard
 * are z: SHIELD_FACETS are the same on both.  Returns 0, or -1 if it cannot, with f empty.  f must
 * be all zeroes or have been through this before. */
int shield_form_fit(struct shield_form *f, const union vec3 *corner, int n, const struct shield_fit *how);

/* Whether it is one smooth skin, all of it one panel, that lights by the pixel. */
int shield_form_smooth(enum shield_style style);

/* The closed shape's triangles, by number: its corners, and its panel. */
int shield_form_nfaces(const struct shield_form *f);
int shield_form_face(const struct shield_form *f, int i, union vec3 at[3]);

void shield_form_free(struct shield_form *f);

/* The panel that something flying from here in this direction meets first from outside, and where
 * on it, if at is not NULL; -1 if it misses, or is flying out from inside. */
int shield_form_strike(const struct shield_form *f, const union vec3 *from,
			const union vec3 *direction, union vec3 *at);

#endif
