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
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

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
#include "hdr_material.h"
#include "hdr_scene.h"
#include "hdr_ktx2.h"
#include "mesh_slide.h"
#include "mesh_slide_file.h"
#include "hdr_models.h"

#define MAX_MODELS 256

enum model_state { UNWANTED, LOADING, READY, FAILED };

static struct hdr_model {
	char file[64];			/* the game's */
	char prefix[PATH_MAX];		/* ours */
	const struct mesh *game_mesh;	/* NULL until the game has read it */
	struct thrust_attachment_point *ports;
	enum model_state state;
	int step;			/* of loading it */
	struct mesh_slide *slide;
	struct mesh stand_in;		/* what the renderer needs of a mesh beside its slide */
	struct hdr_material surface;
	struct mesh *glass;		/* its windows, or NULL */
	struct hdr_material pane;
} model[MAX_MODELS];
static int nmodels;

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

void hdr_models_read_list(const char *asset_dir)
{
	char path[PATH_MAX + 32], line[1024], file[64], prefix[512];
	FILE *f;

	nmodels = 0;
	snprintf(path, sizeof(path), "%s/hdr_models.txt", asset_dir);
	f = fopen(path, "r");
	if (!f)
		return;
	while (fgets(line, sizeof(line), f) && nmodels < MAX_MODELS) {
		struct hdr_model *h = &model[nmodels];

		if (line[0] == '#')
			continue;
		if (sscanf(line, "%63s %511s", file, prefix) != 2)
			continue;
		memset(h, 0, sizeof(*h));
		snprintf(h->file, sizeof(h->file), "%s", file);
		snprintf(h->prefix, sizeof(h->prefix), "%s/%s", asset_dir, prefix);
		snprintf(path, sizeof(path), "%s-ports.h", h->prefix);
		h->ports = read_thrust_attachments(path, 1.0f);
		nmodels++;
	}
	fclose(f);
}

void hdr_model_attach(const struct mesh *m, const char *file)
{
	int i;

	for (i = 0; i < nmodels; i++) {
		if (!model[i].game_mesh && strcmp(model[i].file, file) == 0) {
			model[i].game_mesh = m;
			return;
		}
	}
	/* The game reads some files more than once, for ship types that differ in little else:
	 * each is a model of its own. */
	for (i = 0; i < nmodels && nmodels < MAX_MODELS; i++) {
		if (strcmp(model[i].file, file) == 0) {
			struct hdr_model *h = &model[nmodels++];

			memset(h, 0, sizeof(*h));
			memcpy(h->file, model[i].file, sizeof(h->file));
			memcpy(h->prefix, model[i].prefix, sizeof(h->prefix));
			h->ports = model[i].ports;
			h->game_mesh = m;
			return;
		}
	}
}

static struct hdr_model *lookup(const struct mesh *m)
{
	int i;

	for (i = 0; i < nmodels; i++)
		if (m && model[i].game_mesh == m)
			return &model[i];
	return NULL;
}

struct thrust_attachment_point *hdr_model_ports(const struct mesh *m)
{
	struct hdr_model *h = lookup(m);

	return h ? h->ports : NULL;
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
	read_glass(h);
	if (!s->detail_albedo[0] || !s->detail_albedo[1] || !s->detail_normal[0] ||
			!s->detail_normal[1] || s->detail_scale <= 0.0f)
		s->detail_mask = 0;
	h->state = READY;
}

/* Loads its next file.  Returns whether there was one. */
static int load_step(struct hdr_model *h)
{
	char path[PATH_MAX + 32];
	float radius;

	if (h->step == 0) {
		h->step = 1;
		snprintf(path, sizeof(path), "%s.slide", h->prefix);
		h->slide = mesh_slide_read(path, &radius);
		if (!h->slide) {
			h->state = FAILED;
			return 1;
		}
		h->stand_in.geometry_mode = MESH_GEOMETRY_TRIANGLES;
		h->stand_in.radius = radius;
		return 1;
	}
	while (h->step <= NMAPS) {
		const struct map *m = &maps[h->step++ - 1];
		unsigned int id;
		int missing;

		snprintf(path, sizeof(path), "%s-%s.ktx2", h->prefix, m->name);
		id = hdr_ktx2_load(path, m->srgb, &missing);
		memcpy((char *) &h->surface + m->where, &id, sizeof(id));
		if (!missing)
			return 1;
	}
	finish(h);
	return 0;
}

void hdr_models_load_some(void)
{
	int i;

	for (i = 0; i < nmodels; i++)
		if (model[i].state == LOADING && load_step(&model[i]))
			return;
}

void hdr_model_dress(struct hdr_drawable *d)
{
	struct hdr_model *h = lookup(d->m);

	if (!h)
		return;
	if (h->state == UNWANTED)
		h->state = LOADING;
	if (h->state != READY)
		return;
	d->m = &h->stand_in;
	d->slide = h->slide;
	d->pbr = &h->surface;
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
