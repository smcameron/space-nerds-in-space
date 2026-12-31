/*
	Copyright (C) 2026 Stephen M. Cameron
	Author: Stephen M. Cameron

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
#ifndef HDR_SCENE_H__
#define HDR_SCENE_H__

struct hdr_material;
struct hdr_settings;
struct hdr_readout;

#include "quat.h"
#include "graph_dev.h"

struct mesh;
struct material;

/* What the HDR renderer draws a frame from: the camera, the star, the sky and a list of things,
 * remade each frame by hdr_entities.c out of an entity context.  Positions are from the camera,
 * not from the middle of the solar system, whose far reaches a float is too coarse for. */

#define HDR_EFFECT_NONE 0
#define HDR_EFFECT_GAME 1	/* one of today's game effects */
#define HDR_EFFECT_WEAPON 2	/* one of today's weapons' sprites */

/* A shield round a ship; see features/shield.  Its mesh has, for each vertex, the
 * number of the panel it is part of in w, and its distances to that panel's sides in the tangent.
 * Lengths are the mesh's. */
#define HDR_SHIELD_MAX_PANELS 512		/* a multiple of 4 */
#define HDR_SHIELD_MAX_HITS 12
#define HDR_SHIELD_MAX_MOVED 128		/* panels, of a style whose parts move */
struct hdr_shield {
	int style;				/* enum shield_style, in shield_form.h */
	float color[3];
	float hit_color[3];			/* of the light of a hit: another when it is weak */
	float pane_nits, edge_nits, hit_nits;
	float strength;				/* 0 to 1 */
	float rest;				/* how much shows where nothing hits it, 0 to 1 */
	float time;				/* seconds, for what moves by itself */
	float size;				/* the shell's radius */
	float center[3];			/* and its middle, in the mesh's space */
	int npanels;
	float idle[HDR_SHIELD_MAX_PANELS];	/* how strong each panel is, 0 to 1 */
	float panel[HDR_SHIELD_MAX_PANELS];	/* how much hits light it, 1 the one just hit */
	int nmoved;				/* 0 if it has no moving parts */
	float move[HDR_SHIELD_MAX_MOVED][3][4];	/* where each panel is, as a matrix's rows */
	int nhits;
	float hit[HDR_SHIELD_MAX_HITS][4];	/* where each hit is, and its age in seconds */
	float power[HDR_SHIELD_MAX_HITS];	/* how hard it was, 0 to 1 */
	float attended[HDR_SHIELD_MAX_HITS];	/* how much of its light newer hits leave it, 0 to 1 */
};

/* What a warp gate holds in its ring; see features/gate and pbr_gate.shader. */
enum hdr_gate_kind {
	HDR_GATE_SKY,		/* a hole with another system's sky in it */
	HDR_GATE_POOL,		/* a skin of light, stirred */
	HDR_GATE_THROAT,	/* a passage that narrows away behind the ring */
	HDR_GATE_THROUGH,	/* the pool, clearing on a ringed passage with the other sky at its end */
	HDR_GATE_NKINDS
};

struct hdr_gate {
	int kind;		/* enum hdr_gate_kind */
	float time;		/* seconds */
	float open;		/* 0 shut to 1 open */
	float nits;
};

/* An engine's exhaust in a race's own style; see features/thrust and
 * pbr_jet.shader.  Lengths are in half the outlet's height. */
enum hdr_jet_kind {
	HDR_JET_GAME,		/* the game's own plume, a coherent blue jet */
	HDR_JET_FLAME,		/* loose, torn, red and orange fire */
	HDR_JET_BLADE,		/* a flat sheet from a slot, yellow to red */
	HDR_JET_PULSE,		/* puffs of steam, one for each beat */
	HDR_JET_VEIL,		/* a hollow skirt of steam from all round a rim */
	HDR_JET_GLOW,		/* a soft gold light behind the outlet, no flame */
	HDR_JET_RINGS,		/* rings of that light let go astern, one after another */
	HDR_JET_EMBERS,		/* a drift of slow sparks in a faint glow */
	HDR_JET_STREAM,		/* a steady blue stream that thins away to nothing */
	HDR_JET_TORCH,		/* the same drawn to a cone, crossed by shocks, that flickers */
	HDR_JET_LANCE,		/* a torch pinched to a long needle */
	HDR_JET_NKINDS
};

struct hdr_jet {
	int kind;		/* enum hdr_jet_kind */
	float length;
	float power;		/* how hard they run, 0 to 1 */
	float wide;		/* the outlet's width over its height */
	float unit;		/* half its height, in the drawable's mesh's units */
	float time;		/* seconds */
	float gone;		/* how many lives of what comes out have gone by */
	float seed;		/* apart from its neighbours */
};

/* One arc of light, on a strip that faces the camera, whose mesh's texture coordinates are its
 * brightness there and how far across it is, -1 to 1; see hdr_shots.h. */
struct hdr_streak {
	float color[3];
	float core, glow;	/* how bright the core is, and the glow round it, in weapon_nits */
	float sharpness, falloff;	/* the core's, and the glow's */
	float edge_fade;	/* where across the strip it starts to close to nothing */
};

/* A race's tractor beam, a volume along the drawable's x from where it is; see pbr_tractor.shader. */
enum hdr_tractor_kind {
	HDR_TRACTOR_SMOOTH,	/* a cone of haze with rings running back to the ship */
	HDR_TRACTOR_PRISM,	/* three straight beams and the sheets between them */
	HDR_TRACTOR_ARCS,	/* a cone that lightning crawls over */
	HDR_TRACTOR_WOUND,	/* strands wound round a soft core */
	HDR_TRACTOR_GRAINS,	/* a whirl of bright grains */
	HDR_TRACTOR_NKINDS
};

struct hdr_tractor {
	int kind;		/* enum hdr_tractor_kind */
	float color[3];		/* by its power */
	float length;
	float root, radius;	/* how wide it is at the ship and at the far end */
	float time;		/* seconds */
	float seed;
};

struct mesh_slide;
struct hdr_drawable {
	struct mesh *m;
	struct material *material;	/* the game's struct material, verbatim */
	union vec3 pos;
	union quat orientation;
	float scale;
	/* A scale per axis as well, multiplying scale: entity.c's non-uniform scale, which a
	 * beam weapon's strip is stretched by.  Zero, as hdr_scene_add() leaves it, for none. */
	union vec3 nscale;
	/* What sort of game effect this is, for how bright it is.  HDR_EFFECT_GAME is also not the
	 * physical thing its material describes: a shield effect's rim, which has an atmosphere's
	 * material, is drawn as the effect rather than as an atmosphere. */
	int game_effect;
	float alpha;
	float in_shade;			/* 0 fully lit, 1 fully shadowed by an occluder */
	float emit;			/* how far its lights are up, 0 to 1 */
	int color;			/* an sng palette index, as entity.c takes */
	int shadow_only;		/* not seen, but casts a shadow */
	/* Its surface's colour, turned a little from its maps' so that one model does for many
	 * rocks: hue in degrees, and how much more saturation and brightness as a fraction,
	 * below 0 for less.  0, 0, 0 is as its maps have it.  For hdr_renderer. */
	float skew[3];

	/* A ship's own lights, all 0 for as made: how far they have turned to red alert, and how
	 * much of their power is lost, both 0 to 1.  It goes compartment by compartment, each a
	 * stretch of compartment units along the mesh's x, and flickers as it goes, by lights_time
	 * in seconds. */
	float alert, power_lost, compartment, lights_time;

	/* Keep this out of the shadow map.  A caster comparable in size to the whole
	 * cascade is not a shadow, it is a wall: a planet left casting sweeps its edge
	 * across the map and blacks out entire ships as the cascades move.  Bodies that
	 * large are shaded analytically instead, which is what in_shade is. */
	int no_cast_shadow;

	/* The surface.  NULL lets the renderer work out what it can from the game's material. */
	const struct hdr_material *pbr;

	/* Coarser meshes to draw it with when it is small; NULL for none. */
	const struct hdr_lods *lods;

	/* The same mesh made to shed its detail smoothly, which draws it in
	 * place of m and lods unless lod_slide is off; NULL for none.  See mesh_slide.h. */
	struct mesh_slide *slide;

	/* A long thing that bends, which draws it in place of m; NULL for anything else. */
	const struct hdr_bend *bend;

	/* A shield's shell, which draws the drawable as one; NULL for anything
	 * else. */
	const struct hdr_shield *shield;

	/* A warp gate's window, on a square 2 across; NULL for anything else. */
	const struct hdr_gate *gate;

	/* An exhaust drawn as one of the races' own, in place of m, which is the
	 * game's plume and what the others draw; NULL for anything else. */
	const struct hdr_jet *jet;

	/* A strip of light, with no material; NULL for anything else. */
	const struct hdr_streak *streak;

	/* A tractor beam, with neither mesh nor material; NULL for anything else. */
	const struct hdr_tractor *tractor;

	/* A second light, from something in the scene that is not the star: where it is, its colour
	 * times its intensity, zero for none, and how far it wraps round, 0 an ordinary hard
	 * terminator, 1 the whole sphere. */
	union vec3 aux_light_pos;
	float aux_light_color[3];
	float aux_light_wrap;
};

/* Coarser versions of a drawable's mesh, coarsest last, each with how far its surface strays
 * from the full one's in the mesh's units, and its own surface where it does not share the
 * full one's (NULL if it does).  The coarsest is drawn whose error
 * cannot be seen: under a pixel or so on the screen, under a texel in a shadow map. */
#define HDR_MAX_LODS 4
struct hdr_lod_level {
	struct mesh *m;
	float error;
	const struct hdr_material *pbr;
};

struct hdr_lods {
	int n;
	struct hdr_lod_level level[HDR_MAX_LODS];
};

struct hdr_scene {
	struct hdr_drawable *drawable;
	int ndrawables;

	union vec3 camera_pos;
	union vec3 camera_forward, camera_up;	/* unit, and square to each other */
	float fov;			/* radians, vertical */
	float near_plane, far_plane;
	/* Where to divide the range from near to far in two, each drawn with a depth buffer to
	 * itself; 0 to draw it in one. */
	float pass_boundary;
	/* Where the scene's origin is in the world, for what must stay put as the camera moves. */
	double origin[3];

	union vec3 light_pos;
	/* The star's light at the camera against what it is at the reference distance, by the
	 * inverse square; 0, unset, is 1. */
	float light_ratio;
	float star_color[3];		/* linear; all 0 takes it from the settings' temperature */
	float star_radius;		/* 0 is the Sun's from Earth */

	/* A cubemap that reads as linear light, and its hdr_sky_level(), or 0 for not known. */
	unsigned int sky;
	float sky_level;
	/* Black holes' lenses, as graph_dev_set_gravitational_lenses() takes them; an Einstein
	 * radius of 0 is an empty one. */
	float lens_dir[MAX_GRAVITATIONAL_LENSES][3];
	float lens_params[MAX_GRAVITATIONAL_LENSES][3];

	const struct hdr_settings *pbr;		/* NULL for HDR_DEFAULTS */
	struct hdr_readout *pbr_readout;	/* filled in, if not NULL */
	double time;			/* seconds, for what animates itself and for adapting */
};

#endif
