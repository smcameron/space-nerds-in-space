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
#include <limits.h>
#include <pthread.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <time.h>

#include "quat.h"
#include "matrix.h"
#include "mathutils.h"
#include "vertex.h"
#include "triangle.h"
#include "mesh.h"
#include "material.h"
#include "thrust_attachment.h"
#include "stl_parser.h"
#include "entity.h"
#include "snis_alloc.h"
#include "entity_private.h"
#include "hdr_material.h"
#include "hdr_scene.h"
#include "hdr_ktx2.h"
#include "mesh_slide.h"
#include "mesh_slide_file.h"
#include "hdr_bent_mesh.h"
#include "hdr_monster.h"
#include "hdr_parts.h"
#include "hdr_shields.h"
#include "hdr_models.h"

#define MAX_MODELS 256
#define MAX_RACES 16

enum model_state { UNWANTED, HIDDEN, ANY_ROCK, ANY_MONSTER, LOADING, READY, FAILED };

static struct hdr_model {
	char file[64];			/* the game's */
	char prefix[PATH_MAX];		/* ours */
	char part[32];			/* of them, or "" for the whole */
	unsigned int race;		/* whose design it is, if it is a ship: from 1, or 0 */
	unsigned int only_for;		/* the race that it is for, or 0 for any without its own */
	const struct mesh *game_mesh;	/* NULL until the game has read it */
	int jet;			/* enum hdr_jet_kind */
	float jet_wide;
	struct thrust_attachment_point *ports;
	struct hdr_guns guns;
	int nparts;			/* that move */
	struct moving {
		struct hdr_part part;
		struct mesh_slide *slide;
		struct mesh stand_in;
	} *moving;
	char rock;			/* the kind of rock it is, or 0 */
	char monster;			/* the kind of rock its hide is like, for the space monster, or 0 */
	struct hdr_bent_mesh *bent;	/* its mesh */
	float brightness;		/* of a rock, against its maps */
	enum model_state state;
	int step;			/* of loading it */
	float size;			/* the largest it is seen this frame: radius over distance */
	struct mesh_slide *slide;
	struct mesh stand_in;		/* what the renderer needs of a mesh beside its slide */
	struct hdr_material surface;
	struct mesh *glass;		/* its windows, or NULL */
	struct hdr_material pane;
} model[MAX_MODELS];
static int nmodels;
static unsigned int system_hash;	/* of the solar system's name */
static char system_rock;		/* the kind of rock it is said to have, or 0 */

/* The maps, where each goes in the material, and whether its colour is encoded for a display. */
static const struct map {
	const char *name;
	size_t where;
	int srgb;
} maps[] = {
	{ "albedo", offsetof(struct hdr_material, albedo_map), 1 },
	{ "normal", offsetof(struct hdr_material, normal_map), 0 },
	{ "orm", offsetof(struct hdr_material, orm_map), 0 },
	{ "emission", offsetof(struct hdr_material, emission_map), 1 },
	{ "ext", offsetof(struct hdr_material, ext_map), 0 },
	{ "detail_mask", offsetof(struct hdr_material, detail_mask), 0 },
	{ "detail_brush", offsetof(struct hdr_material, detail_brush), 0 },
	{ "detail_paint_albedo", offsetof(struct hdr_material, detail_albedo[0]), 0 },
	{ "detail_paint_normal", offsetof(struct hdr_material, detail_normal[0]), 0 },
	{ "detail_worn_albedo", offsetof(struct hdr_material, detail_albedo[1]), 0 },
	{ "detail_worn_normal", offsetof(struct hdr_material, detail_normal[1]), 0 },
	{ "detail_metal_albedo", offsetof(struct hdr_material, detail_albedo[2]), 0 },
	{ "detail_metal_normal", offsetof(struct hdr_material, detail_normal[2]), 0 },
	{ "detail_brushed_albedo", offsetof(struct hdr_material, detail_albedo[3]), 0 },
	{ "detail_brushed_normal", offsetof(struct hdr_material, detail_normal[3]), 0 },
};
#define NMAPS ((int) (sizeof(maps) / sizeof(maps[0])))

/* As the labs have them: how long each is, of the game's plume, and how many times a second what
 * comes out is all gone and new, idling and at full thrust. */
static const struct jet_kind {
	const char *name;
	float length, idle_rate, full_rate;
} jet_kind[HDR_JET_NKINDS] = {
	[HDR_JET_GAME] = { "game", 1.0f, 0.0f, 0.0f },
	[HDR_JET_FLAME] = { "flame", 1.05f, 1.2f, 2.6f },
	[HDR_JET_BLADE] = { "blade", 1.0f, 2.4f, 5.0f },
	[HDR_JET_PULSE] = { "pulse", 1.1f, 1.25f, 1.25f },
	[HDR_JET_VEIL] = { "veil", 0.26f, 0.91f, 0.91f },
	[HDR_JET_GLOW] = { "glow", 0.36f, 0.25f, 0.6f },
	[HDR_JET_RINGS] = { "rings", 0.50f, 0.22f, 0.55f },
	[HDR_JET_EMBERS] = { "embers", 0.55f, 0.25f, 0.7f },
	[HDR_JET_STREAM] = { "stream", 1.25f, 2.2f, 4.5f },
	[HDR_JET_TORCH] = { "torch", 1.12f, 3.0f, 6.0f },
	[HDR_JET_LANCE] = { "lance", 1.25f, 3.0f, 6.0f },
};

/* "KIND" or "KIND:WIDE" */
static void read_jet(struct hdr_model *h, const char *text)
{
	char word[32], *colon;
	int i;

	snprintf(word, sizeof(word), "%s", text);
	colon = strchr(word, ':');
	h->jet = HDR_JET_GAME;
	h->jet_wide = colon ? (float) atof(colon + 1) : 1.0f;
	if (colon)
		*colon = '\0';
	for (i = 0; i < HDR_JET_NKINDS; i++)
		if (strcmp(jet_kind[i].name, word) == 0) {
			h->jet = i;
			return;
		}
	fprintf(stderr, "hdr_models: no jet is called %s\n", word);
}

static char race_name[MAX_RACES][32];
static char race_weapons[MAX_RACES][32];	/* the name of their look, or "" */
static char race_shield[MAX_RACES][32];		/* and of their shields' style */

/* The number of the race of this name, from 1; 0 if there are too many. */
static unsigned int race_number(const char *name)
{
	int i;

	for (i = 0; i < MAX_RACES; i++) {
		if (!race_name[i][0])
			snprintf(race_name[i], sizeof(race_name[i]), "%s", name);
		if (strcmp(race_name[i], name) == 0)
			return i + 1;
	}
	fprintf(stderr, "hdr_models: too many races for %s\n", name);
	return 0;
}

unsigned int hdr_model_race_named(const char *name)
{
	int i;

	for (i = 0; i < MAX_RACES && race_name[i][0]; i++)
		if (strcasecmp(race_name[i], name) == 0)
			return i + 1;
	return 0;
}

const char *hdr_model_weapons(unsigned int race)
{
	return race > 0 && race <= MAX_RACES && race_weapons[race - 1][0] ? race_weapons[race - 1] : NULL;
}

const char *hdr_model_shield(unsigned int race)
{
	return race > 0 && race <= MAX_RACES && race_shield[race - 1][0] ? race_shield[race - 1] : NULL;
}

void hdr_models_read_list(const char *asset_dir)
{
	char path[PATH_MAX + 32], line[1024], file[64], prefix[512], jet[32], race[32];
	char *plus, *colon;
	int n;
	FILE *f;

	nmodels = 0;
	memset(race_weapons, 0, sizeof(race_weapons));
	memset(race_shield, 0, sizeof(race_shield));
	snprintf(path, sizeof(path), "%s/hdr_models.txt", asset_dir);
	f = fopen(path, "r");
	if (!f)
		return;
	while (fgets(line, sizeof(line), f) && nmodels < MAX_MODELS) {
		struct hdr_model *h = &model[nmodels];

		if (line[0] == '#')
			continue;
		n = sscanf(line, "%63s %511s %31s %31s", file, prefix, jet, race);
		if (n < 2)
			continue;
		if (strncmp(file, "weapons:", 8) == 0 || strncmp(file, "shield:", 7) == 0) {
			unsigned int whose = race_number(strchr(file, ':') + 1);

			if (whose)
				snprintf(file[0] == 'w' ? race_weapons[whose - 1] : race_shield[whose - 1],
						sizeof(race_shield[0]), "%.31s", prefix);
			continue;
		}
		memset(h, 0, sizeof(*h));
		snprintf(h->file, sizeof(h->file), "%s", file);
		snprintf(h->prefix, sizeof(h->prefix), "%s/%s", asset_dir, prefix);
		if (strcmp(prefix, "none") == 0) {
			h->state = HIDDEN;
			nmodels++;
			continue;
		}
		if (strcmp(prefix, "rocks") == 0) {
			h->state = ANY_ROCK;
			nmodels++;
			continue;
		}
		if (strcmp(prefix, "monster") == 0) {
			h->state = ANY_MONSTER;
			nmodels++;
			continue;
		}
		if (strncmp(file, "monster:", 8) == 0) {
			h->monster = file[8];
			nmodels++;
			continue;
		}
		if (strncmp(file, "rock:", 5) == 0) {
			h->rock = file[5];
			h->brightness = n >= 3 ? (float) atof(jet) : 1.0f;
			nmodels++;
			continue;
		}
		if (n >= 4)
			h->race = race_number(race);
		colon = strchr(h->file, ':');
		if (colon) {
			h->only_for = race_number(colon + 1);
			*colon = '\0';
		}
		plus = strrchr(h->prefix, '+');
		if (plus) {
			snprintf(h->part, sizeof(h->part), "-%s", plus + 1);
			*plus = '\0';
		}
		read_jet(h, n >= 3 ? jet : "game");
		snprintf(path, sizeof(path), "%s-ports.h", h->prefix);
		h->ports = read_thrust_attachments(path, 1.0f);
		snprintf(path, sizeof(path), "%s-guns.txt", h->prefix);
		if (hdr_guns_read(&h->guns, path))
			fprintf(stderr, "hdr_models: %s has lines that are not guns\n", path);
		nmodels++;
	}
	fclose(f);
}

int hdr_model_replaces(const char *file)
{
	int i;

	for (i = 0; i < nmodels; i++)
		if (strcmp(model[i].file, file) == 0)
			return 1;
	return 0;
}

void hdr_model_attach(const struct mesh *m, const char *file)
{
	int i, found = 0;

	for (i = 0; i < nmodels; i++) {		/* the races' own too */
		if (!model[i].game_mesh && strcmp(model[i].file, file) == 0) {
			model[i].game_mesh = m;
			found = 1;
		}
	}
	if (found)
		return;
	/* The game reads some files more than once, for ship types that differ in little else:
	 * each is a model of its own. */
	for (i = 0; i < nmodels && nmodels < MAX_MODELS; i++) {
		if (strcmp(model[i].file, file) == 0) {
			struct hdr_model *h = &model[nmodels++];

			memset(h, 0, sizeof(*h));
			memcpy(h->file, model[i].file, sizeof(h->file));
			memcpy(h->prefix, model[i].prefix, sizeof(h->prefix));
			memcpy(h->part, model[i].part, sizeof(h->part));
			h->state = model[i].state == HIDDEN || model[i].state == ANY_ROCK ||
					model[i].state == ANY_MONSTER ?
					model[i].state : UNWANTED;
			h->race = model[i].race;
			h->only_for = model[i].only_for;
			h->jet = model[i].jet;
			h->jet_wide = model[i].jet_wide;
			h->ports = model[i].ports;
			h->guns = model[i].guns;
			h->game_mesh = m;
			return;
		}
	}
}

/* The race's own, if it has one. */
static struct hdr_model *lookup(const struct mesh *m, unsigned int race)
{
	struct hdr_model *any = NULL;
	int i;

	for (i = 0; i < nmodels; i++) {
		if (!m || model[i].game_mesh != m)
			continue;
		if (model[i].only_for && model[i].only_for == race)
			return &model[i];
		if (!model[i].only_for && !any)
			any = &model[i];
	}
	return any;
}

unsigned int hdr_model_race(const struct mesh *m)
{
	const struct hdr_model *h = lookup(m, 0);

	return h ? h->race : 0;
}

struct thrust_attachment_point *hdr_model_ports(const struct mesh *m, unsigned int race)
{
	struct hdr_model *h = lookup(m, race);

	return h ? h->ports : NULL;
}

int hdr_model_muzzle(const struct entity *e, enum hdr_gun_kind kind, unsigned int shot,
			const union vec3 *toward, union vec3 *from)
{
	const struct hdr_model *h = lookup(e->high_poly, e->variant);
	float scale = vec3_cwise_max(&e->scale);
	union vec3 aim;
	int gun;

	if (!h || h->state != READY || h->guns.n == 0 || scale <= 0.0f)
		return 0;
	if (toward) {
		union quat back;

		quat_inverse(&back, &e->orientation);
		quat_rot_vec(&aim, toward, &back);
		vec3_mul_self(&aim, 1.0f / scale);
	}
	gun = hdr_guns_pick(&h->guns, kind, shot, toward ? aim.vec : NULL);
	if (gun < 0)
		return 0;
	vec3_init(from, h->guns.gun[gun].pos[0], h->guns.gun[gun].pos[1], h->guns.gun[gun].pos[2]);
	vec3_mul_self(from, scale);
	quat_rot_vec_self(from, &e->orientation);
	return 1;
}

/* PREFIX-detail.txt: "scale S", the tiles' repeats across the layout, and "brush F", how many times
 * finer than the others the brushed one repeats. */
static void read_detail(struct hdr_model *h)
{
	char path[PATH_MAX + 32];
	float scale = 0.0f, brush = 1.0f;
	FILE *f;

	snprintf(path, sizeof(path), "%s-detail.txt", h->prefix);
	f = fopen(path, "r");
	if (f) {
		if (fscanf(f, " scale %f brush %f", &scale, &brush) < 2 || brush <= 0.0f)
			brush = 1.0f;
		fclose(f);
	}
	h->surface.detail_scale = scale;
	h->surface.detail_brush_scale = brush;
	h->surface.detail_rough = 1;
}

#define GLASS_THICKNESS 2.2f	/* of the pane whose transmission -glass.txt gives, as the labs have it */

static void read_glass(struct hdr_model *h)
{
	float t[3] = { 0.32f, 0.46f, 0.58f };
	float *a = h->pane.albedo;
	char path[PATH_MAX + 32];
	int i;
	FILE *f;

	snprintf(path, sizeof(path), "%s-glass.obj", h->prefix);
	f = fopen(path, "r");
	if (!f)
		return;
	fclose(f);
	h->glass = read_mesh(path);
	a[0] = 0.030f;
	a[1] = 0.042f;
	a[2] = 0.050f;
	snprintf(path, sizeof(path), "%s-glass.txt", h->prefix);
	f = fopen(path, "r");
	if (f) {
		if (fscanf(f, "%f %f %f %f %f %f", &t[0], &t[1], &t[2], &a[0], &a[1], &a[2]) != 6)
			fprintf(stderr, "hdr_models: %s: not six numbers\n", path);
		fclose(f);
	}
	for (i = 0; i < 3; i++)
		h->pane.transmission[i] = powf(t[i], GLASS_THICKNESS);
	h->pane.roughness = 0.06f;
}

static void finish(struct hdr_model *h)
{
	struct hdr_material *s = &h->surface;
	int i;

	for (i = 0; i < 3; i++)
		s->albedo[i] = s->albedo_map ? 1.0f : 0.6f;
	s->roughness = s->orm_map ? 1.0f : 0.5f;
	s->metalness = s->orm_map ? 1.0f : 0.0f;
	s->emission = 1.0f;
	if (s->ext_map)
		s->clearcoat = s->clearcoat_roughness = s->iridescence = s->film_thickness = 1.0f;
	read_detail(h);
	if (h->rock) {
		s->regolith = 1;
		s->detail_rough = 0;
	}
	read_glass(h);
	if (!s->detail_albedo[0] || !s->detail_albedo[1] || !s->detail_normal[0] ||
			!s->detail_normal[1] || s->detail_scale <= 0.0f)
		s->detail_mask = 0;
	h->state = READY;
}

/* What the thread that reads files, as that can take longer than a frame, is to read next, and what
 * it has read.  Whose turn it is with it is all that the lock is for. */
static struct errand {
	enum { IDLE, ASKED, DONE } state;
	struct hdr_model *for_model;
	const struct map *map;		/* or NULL, for a mesh */
	int part;			/* the moving part whose mesh it is, or -1 for the model's */
	char path[PATH_MAX + 32];
	struct mesh_slide *slide;
	struct hdr_bent_mesh *bent;
	float radius;
	struct hdr_ktx2_file file;
} errand;
static pthread_mutex_t errand_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t errand_asked = PTHREAD_COND_INITIALIZER;

static void *run_errands(__attribute__((unused)) void *unused)
{
	pthread_mutex_lock(&errand_lock);
	for (;;) {
		while (errand.state != ASKED)
			pthread_cond_wait(&errand_asked, &errand_lock);
		pthread_mutex_unlock(&errand_lock);
		if (errand.map)
			hdr_ktx2_read(&errand.file, errand.path);
		else if (errand.for_model->monster)
			errand.bent = hdr_bent_mesh_read(errand.path);
		else
			errand.slide = mesh_slide_read(errand.path, &errand.radius);
		pthread_mutex_lock(&errand_lock);
		errand.state = DONE;
	}
	return NULL;
}

/* What moves on it, if its mesh is divided by that. */
static void read_parts(struct hdr_model *h)
{
	struct hdr_part part[HDR_MAX_PARTS];
	char path[PATH_MAX + 32];
	int i, n;

	if (h->part[0] || h->monster)
		return;
	snprintf(path, sizeof(path), "%s-parts.txt", h->prefix);
	n = hdr_parts_read(part, path);
	h->moving = n ? calloc(n, sizeof(*h->moving)) : NULL;
	if (!h->moving)
		return;
	h->nparts = n;
	for (i = 0; i < n; i++)
		h->moving[i].part = part[i];
}

/* Sends for the model's next file. */
static void ask(struct hdr_model *h)
{
	static int started;
	pthread_t thread;

	errand.map = NULL;
	errand.part = -1;
	if (h->step == 0) {
		read_parts(h);
		snprintf(errand.path, sizeof(errand.path), "%s%s.%s", h->prefix, h->part,
				h->monster ? "bent" : "slide");
	} else if (h->step > NMAPS) {
		errand.part = h->step - NMAPS - 1;
		snprintf(errand.path, sizeof(errand.path), "%s-%s.slide", h->prefix,
				h->moving[errand.part].part.name);
	} else {
		errand.map = &maps[h->step - 1];
		snprintf(errand.path, sizeof(errand.path), "%s-%s.ktx2", h->prefix, errand.map->name);
	}
	errand.for_model = h;
	h->step++;
	if (!started && pthread_create(&thread, NULL, run_errands, NULL) != 0) {
		fprintf(stderr, "hdr_models: cannot start a thread to read files\n");
		h->state = FAILED;
		return;
	}
	started = 1;
	errand.state = ASKED;
	pthread_cond_signal(&errand_asked);
}

/* Takes in what was sent for. */
static void receive(void)
{
	struct hdr_model *h = errand.for_model;
	unsigned int id;

	errand.state = IDLE;
	if (errand.map) {
		id = hdr_ktx2_upload(&errand.file, errand.map->srgb, errand.path);
		memcpy((char *) &h->surface + errand.map->where, &id, sizeof(id));
		return;
	}
	if (errand.part >= 0) {		/* without its mesh it is not drawn */
		struct moving *m = &h->moving[errand.part];

		m->slide = errand.slide;
		m->stand_in.geometry_mode = MESH_GEOMETRY_TRIANGLES;
		m->stand_in.radius = errand.radius;
		return;
	}
	h->slide = h->monster ? NULL : errand.slide;
	h->bent = h->monster ? errand.bent : NULL;
	if (!h->slide && !h->bent) {
		h->state = FAILED;
		return;
	}
	h->stand_in.geometry_mode = MESH_GEOMETRY_TRIANGLES;
	h->stand_in.radius = errand.radius;
}

void hdr_models_load_some(void)
{
	struct hdr_model *next = NULL;
	int i;

	pthread_mutex_lock(&errand_lock);
	if (errand.state == DONE)
		receive();
	for (i = 0; i < nmodels; i++)
		if (model[i].state == LOADING && (!next || model[i].size > next->size))
			next = &model[i];
	if (next && errand.state == IDLE) {
		if (next->step <= NMAPS + next->nparts)
			ask(next);
		else
			finish(next);
	}
	pthread_mutex_unlock(&errand_lock);
	for (i = 0; i < nmodels; i++)
		model[i].size = 0.0f;
}

/* Another number from N, and from that another, each as good as chance. */
static unsigned int scramble(unsigned int n)
{
	n = (n ^ (n >> 16)) * 0x7feb352du;
	n = (n ^ (n >> 15)) * 0x846ca68bu;
	return n ^ (n >> 16);
}

/* The most a rock's colour is turned by: degrees of hue, and fractions of its saturation and
 * brightness, either way. */
static const float rock_skew[3] = { 4.0f, 0.15f, 0.14f };

/* The kind of rock that this solar system has, or 0 if none are listed. */
static char rock_here(void)
{
	char kind[8] = "";
	int i, n = 0;

	for (i = 0; i < nmodels; i++)
		if (model[i].rock && !strchr(kind, model[i].rock) && n < (int) sizeof(kind) - 1)
			kind[n++] = model[i].rock;
	if (system_rock && strchr(kind, system_rock))
		return system_rock;
	return n ? kind[system_hash % n] : 0;
}

void hdr_models_set_system(const char *name, char rock)
{
	int i;

	system_rock = rock;
	system_hash = 2166136261u;	/* FNV-1a */
	while (*name)
		system_hash = (system_hash ^ (unsigned char) *name++) * 16777619u;
	system_hash ^= system_hash >> 15;

	/* Before any is seen, as there will be some. */
	rock = rock_here();
	for (i = 0; i < nmodels; i++)
		if (rock && model[i].rock == rock && model[i].state == UNWANTED)
			model[i].state = LOADING;
}

/* Which rock one of this variant is to be, and its colour. */
static struct hdr_model *choose_rock(unsigned int variant, float *skew)
{
	struct hdr_model *of_kind[MAX_MODELS];
	unsigned int r = scramble(variant + 0x9e3779b9u);
	char rock = rock_here();
	int i, n = 0;

	for (i = 0; i < nmodels; i++)
		if (rock && model[i].rock == rock)
			of_kind[n++] = &model[i];
	if (n == 0)
		return NULL;
	for (i = 0; i < 3; i++) {
		unsigned int s = scramble(r + i + 1);

		skew[i] = rock_skew[i] * (2.0f * (float) (s & 0xffff) / 65535.0f - 1.0f);
	}
	return of_kind[r % n];
}

/* The space monster whose hide is like the rock of this system. */
static struct hdr_model *monster_here(void)
{
	struct hdr_model *any = NULL;
	char rock = rock_here();
	int i;

	for (i = 0; i < nmodels; i++) {
		if (model[i].monster && model[i].monster == rock)
			return &model[i];
		if (model[i].monster && !any)
			any = &model[i];
	}
	return any;
}

int hdr_model_is_limb(const struct entity *e)
{
	const struct entity *body = e->parent;
	const struct hdr_model *h;

	while (body && body->parent)
		body = body->parent;
	h = body ? lookup(body->high_poly, 0) : NULL;
	if (!h || h->state != ANY_MONSTER)
		return 0;
	h = monster_here();
	return h && h->state == READY;
}

/* Radius over distance of what is a few pixels across: no need to load a model for that. */
#define SPECK 0.002f

int hdr_model_dress(struct hdr_drawable *d, const struct entity *e)
{
	/* Not e->m, as when it is small that may be a simpler mesh that the game made of it. */
	struct hdr_model *h = lookup(e->high_poly, e->variant);
	float skew[3] = { 0.0f, 0.0f, 0.0f }, size;

	if (!h)
		return 1;
	if (h->state == ANY_ROCK) {
		h = choose_rock(e->variant, skew);
		if (!h)
			return 1;
	}
	if (h->state == ANY_MONSTER) {
		h = monster_here();
		if (!h)
			return 1;
	}
	size = e->high_poly->radius * d->scale / fmaxf(vec3_magnitude(&d->pos), 1.0f);
	h->size = fmaxf(h->size, size);
	if (h->state == UNWANTED && size > SPECK)
		h->state = LOADING;
	if (h->state != READY) {
		/* Plain until it is, or while it is a speck: asking after the textures of the
		 * game's own model would have them loaded, for a moment's use. */
		if (h->state != FAILED && d->material && d->material->type == MATERIAL_TEXTURE_MAPPED)
			d->material = NULL;
		return h->state != HIDDEN;
	}
	if (h->monster) {
		hdr_monster_dress(d, e, h->bent, &h->surface);
		return 1;
	}
	if (h->rock) {
		if (h->stand_in.radius > 0.0f)
			d->scale *= e->high_poly->radius / h->stand_in.radius;
		memcpy(d->skew, skew, sizeof(d->skew));
		d->skew[2] = (1.0f + d->skew[2]) * h->brightness - 1.0f;
	}
	d->m = &h->stand_in;
	d->slide = h->slide;
	d->pbr = &h->surface;
	return 1;
}

int hdr_model_glass(struct hdr_drawable *glass, const struct hdr_drawable *d)
{
	int i;

	for (i = 0; d->slide && i < nmodels; i++) {
		if (d->pbr != &model[i].surface || !model[i].glass)
			continue;
		*glass = *d;
		glass->m = model[i].glass;
		glass->material = NULL;
		glass->pbr = &model[i].pane;
		glass->slide = NULL;
		glass->alpha = 0.3f;
		glass->no_cast_shadow = 1;
		return 1;
	}
	return 0;
}

/* The game's plume before it is stretched, as snis_client makes it: init_exhaust_cone_mesh(). */
#define PLUME_LENGTH 18.0f
#define PLUME_NOZZLE 1.3f

#define THRUST_LEAST 0.7f	/* the game's thrust_size, idling and at the most */
#define THRUST_MOST 3.5f
#define GLOW_THRUST 1.6f	/* a glow is always about as long as the plume is at this */

static struct hdr_jet *jet;
static int njets, room_for_jets;
/* The surfaces, this frame, of moving parts whose light is not their model's. */
#define MAX_LIT 512
#define HEAT_AT_END 0.78f	/* a hot part's temperature at its cool end, to that at its root */
static struct hdr_material lit[MAX_LIT];
static int nlit;
static struct ship_gone {
	double gone, at;	/* how many lives of what comes out have gone by, and when that was */
	float thrust;			/* the game's thrust_size */
	float power, throttle;		/* how hard its engines burn, and as its parts have it, which follow */
	double parts_at;
	float alert;			/* how far its lights have turned red */
	double alert_at;
} *ship_gone;			/* for each entity that may be a ship */
static double now;

void hdr_jets_begin(int max_entities)
{
	struct timespec t;

	njets = 0;
	nlit = 0;
	clock_gettime(CLOCK_MONOTONIC, &t);
	now = (double) t.tv_sec + 1e-9 * (double) t.tv_nsec;
	if (max_entities <= room_for_jets)
		return;
	free(jet);
	free(ship_gone);
	jet = calloc(max_entities, sizeof(*jet));
	ship_gone = calloc(max_entities, sizeof(*ship_gone));
	room_for_jets = jet && ship_gone ? max_entities : 0;
}

/* The labs' shorter plumes, as the jets were judged with, of the cone's own length. */
#define SHORT_LEAST 0.60f
#define SHORT_MOST 1.25f

static float stretch(float thrust)
{
	if (thrust < THRUST_LEAST)
		return thrust * SHORT_LEAST / THRUST_LEAST;
	return SHORT_LEAST + (SHORT_MOST - SHORT_LEAST) * (1.0f - expf(THRUST_LEAST - thrust));
}

/* The game's engines have a glare as well as a plume, five times as wide at full speed as when they
 * idle, and then all but the ship's outline is lost in it.  A race's own jet is bright enough to
 * make its own glare, so near to one the game's is held to FLARE_NEAR of thrust.  Far off, where it
 * is what there is to see of a ship, it is as the game has it. */
#define FLARE_NEAR 0.6f
#define FLARE_WHOLE 0.004f	/* the ship's radius over its distance when it is as the game has it */
#define FLARE_HELD 0.016f	/* and when it is held */

static void hold_flare(struct hdr_drawable *d, const struct entity *ship, float thrust)
{
	float seen, held;

	if (thrust <= FLARE_NEAR || !ship->m)
		return;
	seen = ship->m->radius * vec3_cwise_max(&ship->scale) / fmaxf(vec3_magnitude(&d->pos), 1.0f);
	held = clampf((seen - FLARE_WHOLE) / (FLARE_HELD - FLARE_WHOLE), 0.0f, 1.0f);
	d->scale *= 1.0f + (FLARE_NEAR / thrust - 1.0f) * held;
}

void hdr_jet_dress(struct hdr_drawable *d, const struct entity_context *cx, const struct entity *e)
{
	const struct jet_kind *k;
	const struct hdr_model *h;
	struct ship_gone *g;
	struct hdr_jet *j;
	float thrust;
	int ship, flare;

	if (!e->parent || !d->material)
		return;
	flare = d->material->type == MATERIAL_TEXTURE_MAPPED_UNLIT &&
			d->material->billboard_type == MATERIAL_BILLBOARD_TYPE_SPHERICAL;
	if (!flare && (d->material->type != MATERIAL_EXHAUST_PLUME || njets >= room_for_jets))
		return;
	h = lookup(e->parent->high_poly, e->parent->variant);
	ship = (int) (e->parent - cx->entity_list);
	if (!h || ship < 0 || ship >= room_for_jets || e->scale.v.y <= 0.0f)
		return;
	if (flare) {
		if (h->jet != HDR_JET_GAME)
			hold_flare(d, e->parent, ship_gone[ship].thrust);
		return;
	}
	thrust = e->scale.v.x / e->scale.v.y;
	ship_gone[ship].thrust = thrust;
	ship_gone[ship].power = clampf((thrust - THRUST_LEAST) / (THRUST_MOST - THRUST_LEAST), 0.0f, 1.0f);
	if (h->jet == HDR_JET_GAME)
		return;
	k = &jet_kind[h->jet];
	j = &jet[njets++];
	memset(j, 0, sizeof(*j));
	j->kind = h->jet;
	j->unit = PLUME_NOZZLE;
	j->power = ship_gone[ship].power;
	j->length = PLUME_LENGTH / PLUME_NOZZLE * k->length *
			(h->jet == HDR_JET_GLOW ? stretch(GLOW_THRUST) * (1.0f + 0.12f * j->power) :
				stretch(thrust));
	j->wide = h->jet_wide;
	j->time = (float) fmod(now, 1000.0);
	g = &ship_gone[ship];	/* all a ship's engines together */
	if (g->at != now) {
		g->gone = fmod(g->gone + fmin(now - g->at, 1.0) *
				(k->idle_rate + (k->full_rate - k->idle_rate) * j->power), 1024.0);
		g->at = now;
	}
	j->gone = (float) g->gone;
	j->seed = 17.0f * (float) (ship % 64) + 0.37f * (float) ((e - cx->entity_list) % 64);
	d->jet = j;
	d->scale = e->scale.v.y;
	memset(&d->nscale, 0, sizeof(d->nscale));
	d->no_cast_shadow = 1;
}

/* What entities are doing, by which their models' parts move, for those that the game has told of. */
#define MAX_BUSY 64
#define LAPSES 0.5		/* seconds: how long it takes to be told again */
static struct busy {
	const struct entity *e;
	float work;
	double work_at, fired_at;
} busy[MAX_BUSY];
static pthread_mutex_t busy_lock = PTHREAD_MUTEX_INITIALIZER;

static double clock_now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double) t.tv_sec + 1e-9 * (double) t.tv_nsec;
}

/* This entity's, or the one that has done nothing for longest.  With the lock. */
static struct busy *busy_with(const struct entity *e)
{
	struct busy *oldest = &busy[0];
	int i;

	for (i = 0; i < MAX_BUSY; i++) {
		if (busy[i].e == e)
			return &busy[i];
		if (fmax(busy[i].work_at, busy[i].fired_at) < fmax(oldest->work_at, oldest->fired_at))
			oldest = &busy[i];
	}
	oldest->e = e;
	oldest->work = 0.0f;
	oldest->work_at = oldest->fired_at = -1000.0;
	return oldest;
}

void hdr_model_works(const struct entity *e, float work)
{
	struct busy *b;

	pthread_mutex_lock(&busy_lock);
	b = busy_with(e);
	b->work = work;
	b->work_at = clock_now();
	pthread_mutex_unlock(&busy_lock);
}

void hdr_model_fired(const struct entity *e)
{
	pthread_mutex_lock(&busy_lock);
	busy_with(e)->fired_at = clock_now();
	pthread_mutex_unlock(&busy_lock);
}

#define ROUND_SECONDS 12.0	/* a turn of what goes round */
#define THROTTLE_SECONDS 0.6	/* how slowly paddles follow the engines */
#define PARTS_SEEN 0.006f	/* radius over distance of a ship whose parts are worth drawing: a few pixels */

static void drive_parts(struct hdr_drive drive[HDR_NDRIVERS], int ship, const struct entity *e)
{
	struct ship_gone *g = &ship_gone[ship];
	int i;

	memset(drive, 0, HDR_NDRIVERS * sizeof(*drive));
	g->throttle += (g->power - g->throttle) *
			(1.0f - expf(-(float) (fmin(now - g->parts_at, 5.0) / THROTTLE_SECONDS)));
	g->parts_at = now;
	drive[HDR_DRIVE_THROTTLE].at = drive[HDR_DRIVE_HEAT].at = g->throttle;
	drive[HDR_DRIVE_ROUND].at = (float) (fmod(now, ROUND_SECONDS) / ROUND_SECONDS);
	drive[HDR_DRIVE_CYCLE].at = 0.5f - 0.5f * cosf(2.0f * (float) M_PI * drive[HDR_DRIVE_ROUND].at);
	drive[HDR_DRIVE_THROTTLE].shown = drive[HDR_DRIVE_HEAT].shown = 1.0f;
	drive[HDR_DRIVE_ROUND].shown = drive[HDR_DRIVE_CYCLE].shown = 1.0f;
	drive[HDR_DRIVE_SHIELD].at = 1.0f;
	drive[HDR_DRIVE_SHIELD].shown = hdr_shield_excited(e);
	pthread_mutex_lock(&busy_lock);
	for (i = 0; i < MAX_BUSY; i++) {
		if (busy[i].e != e)
			continue;
		if (now - busy[i].work_at < LAPSES) {
			drive[HDR_DRIVE_WORK].at = busy[i].work;
			drive[HDR_DRIVE_WORK].shown = 1.0f;
		}
		drive[HDR_DRIVE_CHARGE] = hdr_parts_charge(fmax(now - busy[i].fired_at, 0.0));
	}
	pthread_mutex_unlock(&busy_lock);
}

#define COMPARTMENTS 11.0f	/* along a ship, for its power to fail in */
#define ALERT_TURNS 0.5		/* seconds for its lights to turn red */
/* The share of its power with which a ship's lights begin to fail, and with which the last is out: a busy
 * player's ship is often a little short, and that should not be seen. */
#define POWER_FAILS 0.8f
#define POWER_OUT 0.1f

void hdr_lights_dress(struct hdr_drawable *d, const struct entity_context *cx, const struct entity *e)
{
	int ship = (int) (e - cx->entity_list);
	struct ship_gone *g;
	float turned;

	if (ship < 0 || ship >= room_for_jets)
		return;
	g = &ship_gone[ship];
	turned = (float) (fmin(now - g->alert_at, ALERT_TURNS) / ALERT_TURNS);
	g->alert_at = now;
	g->alert = clampf(g->alert + (e->red_alert ? turned : -turned), 0.0f, 1.0f);
	d->alert = g->alert;
	d->power_lost = clampf((POWER_FAILS - e->lights_power) / (POWER_FAILS - POWER_OUT), 0.0f, 1.0f);
	d->compartment = 2.0f * d->m->radius / COMPARTMENTS;
	d->lights_time = (float) fmod(now, 1000.0);
}

int hdr_model_parts(struct hdr_drawable *parts, int room, const struct hdr_drawable *d,
			const struct entity_context *cx, const struct entity *e)
{
	struct hdr_part part[HDR_MAX_PARTS];
	struct hdr_part_place place[HDR_MAX_PARTS];
	struct hdr_drive drive[HDR_NDRIVERS];
	const struct hdr_model *h;
	int i, n = 0, ship = (int) (e - cx->entity_list);

	if (!d->slide || ship < 0 || ship >= room_for_jets)
		return 0;
	h = lookup(e->high_poly, e->variant);
	if (!h || !h->nparts || d->pbr != &h->surface ||
			h->stand_in.radius * d->scale < PARTS_SEEN * sqrtf(vec3_dot(&d->pos, &d->pos)))
		return 0;
	for (i = 0; i < h->nparts; i++)
		part[i] = h->moving[i].part;
	drive_parts(drive, ship, e);
	hdr_parts_place(part, h->nparts, drive, place);
	for (i = 0; i < h->nparts && n < room; i++) {
		struct hdr_drawable *p = &parts[n];
		union vec3 at = place[i].shift;

		if (!h->moving[i].slide)
			continue;
		*p = *d;
		p->m = &h->moving[i].stand_in;
		p->slide = h->moving[i].slide;
		quat_rot_vec_self(&at, &d->orientation);
		vec3_mul_self(&at, d->scale);
		vec3_add(&p->pos, &d->pos, &at);
		quat_mul(&p->orientation, &d->orientation, &place[i].turn);
		n++;
		if ((part[i].kind != HDR_PART_GLOWS && part[i].kind != HDR_PART_HEATS) || nlit >= MAX_LIT)
			continue;
		lit[nlit] = h->surface;
		p->pbr = &lit[nlit];
		if (part[i].kind == HDR_PART_GLOWS) {
			lit[nlit].emission *= place[i].light;
		} else {
			lit[nlit].heat = place[i].light;
			lit[nlit].heat_end = HEAT_AT_END * place[i].light;
			lit[nlit].heat_from = part[i].pivot;
			vec3_mul(&lit[nlit].heat_along, &part[i].axis, part[i].reach);
		}
		nlit++;
	}
	return n;
}
