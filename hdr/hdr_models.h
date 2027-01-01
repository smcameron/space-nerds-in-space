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
#ifndef HDR_MODELS_H__
#define HDR_MODELS_H__

#include "hdr_guns.h"

struct mesh;
struct entity_context;
struct entity;
struct hdr_drawable;
struct thrust_attachment_point;
union vec3;

/* Detailed models with physically based maps, which the HDR renderer draws in place of the game's.
 *
 * hdr_models.txt, in the asset directory, lists them, a line each: the name of one of the game's
 * model files; the start of the names of the files that take its place, in the asset directory;
 * and what its engines give out, "game", or no word, for the game's own plume, or one of the races'
 * jets, with how wide the outlet is for its height if it is not round:
 *
 *	destroyer.stl pbr/destroyer/destroyer blade:1.25
 *
 * That is pbr/destroyer/destroyer.slide, the mesh, which make_slide_mesh makes, facing along x in
 * the game's own units: ship_types.txt's turns and scaling, and the halving that every ship gets,
 * are for the game's model only.  destroyer-ports.h is where its engines are, in the same units.
 * destroyer-guns.txt, optional, is where its shots come out: hdr_guns.h.
 * And its maps, all optional, as the labs' compress_maps
 * makes them: destroyer-albedo.ktx2, -normal, -orm (occlusion, roughness, metalness), -emission,
 * -ext (clear coat and iridescence), and -detail_mask with the tiles it chooses between and
 * -detail.txt with their scale.
 *
 * destroyer-parts.txt, optional, is what moves on it: hdr_parts.h.  destroyer.slide is then the rest, and
 * each part has a mesh of its own, destroyer-NAME.slide.
 *
 * destroyer-glass.obj, if there is one, is its windows' panes, and -glass.txt what they are like:
 * what each lets through of red, green and blue, and the albedo of the film on them.
 *
 * A model in two parts that move apart from each other, as a turret's gun and base do, has one set
 * of maps: pbr/turret/turret+gun is the mesh turret-gun.slide with the maps of turret.
 *
 * A fourth word on a ship's line is the race whose design it is.  What comes from a ship may then have
 * a model for each race, with the race's name after its file's; the line without one is for the rest:
 *
 *	destroyer.stl pbr/destroyer/destroyer blade Zarkon
 *	missile.stl pbr/missile/missile
 *	missile.stl:Zarkon pbr/missile-z/missile-z blade
 *
 * And so may a ship's weapons have the look of its race, one of those in hdr_weapon_look.c:
 *
 *	weapons:Zarkon zarkon
 *
 * and its shields be one of the styles in hdr_shields.c:
 *
 *	shield:Zarkon facets
 *
 * "none" in place of the files' name is a model that is not to be drawn at all: a part that the
 * detailed ones have of their own.
 *
 * "rocks" in place of it is an asteroid, for which one of the lines
 *
 *	rock:C pbr/asteroid-potato-C/asteroid-potato-C 1.7
 *
 * is drawn, at the size of the game's own, so that the server need know nothing of it.  The letter
 * is a kind of rock, and a solar system has one kind.  The number is how much brighter than its maps
 * it is to be.  Which of them a rock is, and how far its colour is turned from their colour, goes by
 * its entity's variant.
 *
 * "monster" in place of it is the space monster's body, for which that one of the lines
 *
 *	monster:C pbr/monster-C/monster-C
 *
 * is drawn whose hide is like the system's kind of rock, without the limbs that the game has for its
 * own.  monster-C.bent is its mesh, as hdr_bent_mesh.h has it.
 *
 * One is loaded once it is first to be drawn at more than a few pixels, by a thread that reads its
 * files, what looks largest first; until then the game's own is drawn. */

/* The name of the look that this race's weapons have, or NULL for the one for all. */
const char *hdr_model_weapons(unsigned int race);

/* And its shields' style, likewise. */
const char *hdr_model_shield(unsigned int race);

/* Read the list; no file is no list.  Call it before the models are read. */
void hdr_models_read_list(const char *asset_dir);

/* Does the list have a model to draw in the place of the game's model file FILE? */
int hdr_model_replaces(const char *file);

/* The game has read model file FILE as M. */
void hdr_model_attach(const struct mesh *m, const char *file);

/* The race whose design the ship with mesh M is, for hdr_model_ports() and as the variant of an entity
 * that comes from such a ship; 0 if the list does not say. */
unsigned int hdr_model_race(const struct mesh *m);

/* The race of this name, in any case, as the game has factions in capitals; 0 if the list has none of its designs. */
unsigned int hdr_model_race_named(const char *name);

/* Where the engines of what is drawn for M are, if it is from a ship of that race, or NULL if that is M. */
struct thrust_attachment_point *hdr_model_ports(const struct mesh *m, unsigned int race);

/* Is E one of the game's own limbs of a space monster that is drawn whole? */
int hdr_model_is_limb(const struct entity *e);

/* Where a shot leaves the ship drawn as E: how far from its middle, turned as it is.  SHOT is any number
 * of the shot's own; TOWARD, from the ship's middle to what it is aimed at, or NULL.  Returns 0 if that
 * model has no such place, or one that looks that way. */
int hdr_model_muzzle(const struct entity *e, enum hdr_gun_kind kind, unsigned int shot,
			const union vec3 *toward, union vec3 *from);

/* The solar system is now the one of this name, and has this kind of rock (0: go by the name). */
void hdr_models_set_system(const char *name, char rock);

/* Of the thread that draws: load a little of what is wanted, once a frame; and put a drawable's
 * detailed model in the place of its mesh, if it has one and it is ready.  Returns 0 if D, made from
 * E, is not to be drawn. */
void hdr_models_load_some(void);
int hdr_model_dress(struct hdr_drawable *d, const struct entity *e);

/* Give D, made from E and dressed, that ship's lights as they are now: red, or failing.  Before its panes and
 * parts are made from it. */
void hdr_lights_dress(struct hdr_drawable *d, const struct entity_context *cx, const struct entity *e);

/* Make GLASS the panes of D, once that is dressed.  Returns whether it has any. */
int hdr_model_glass(struct hdr_drawable *glass, const struct hdr_drawable *d);

/* The moving parts of D, made from E and dressed, each a drawable of its own: how many of them it has put
 * in PARTS, which has room for ROOM. */
int hdr_model_parts(struct hdr_drawable *parts, int room, const struct hdr_drawable *d,
			const struct entity_context *cx, const struct entity *e);

/* What moves its parts, beside its engines and its shield, which are seen to here.  WORK, 0 to 1, is
 * how far what it is for has gone, and lapses if it is not told again and again; and it has fired. */
void hdr_model_works(const struct entity *e, float work);
void hdr_model_fired(const struct entity *e);

/* The jets of the ships of races that have their own: once a frame, how many entities there may be;
 * and then D, made from E, if it is the plume of such a ship. */
void hdr_jets_begin(int max_entities);
void hdr_jet_dress(struct hdr_drawable *d, const struct entity_context *cx, const struct entity *e);

#endif
