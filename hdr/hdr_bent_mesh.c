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
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hdr_bent_mesh.h"

#define MAX_VERTICES 4000000

struct file_header {
	char magic[8];
	uint32_t vertex_size, nshapes, nlevels;
	float length;
};

struct file_level {
	uint32_t nvertices, nindices;
	float error;
};

static int read_level(struct hdr_bent_level *l, FILE *f)
{
	struct file_level fl;
	uint32_t i;

	if (fread(&fl, sizeof(fl), 1, f) != 1 || fl.nvertices == 0 || fl.nvertices > MAX_VERTICES ||
			fl.nindices == 0 || fl.nindices > 6 * MAX_VERTICES || fl.nindices % 3 != 0 ||
			!isfinite(fl.error))
		return -1;
	l->nvertices = (int) fl.nvertices;
	l->nindices = (int) fl.nindices;
	l->error = fl.error;
	l->v = malloc(fl.nvertices * sizeof(*l->v));
	l->index = malloc(fl.nindices * sizeof(*l->index));
	if (!l->v || !l->index || fread(l->v, sizeof(*l->v), fl.nvertices, f) != fl.nvertices ||
			fread(l->index, sizeof(*l->index), fl.nindices, f) != fl.nindices)
		return -1;
	for (i = 0; i < fl.nindices; i++)
		if (l->index[i] >= fl.nvertices)
			return -1;
	return 0;
}

struct hdr_bent_mesh *hdr_bent_mesh_read(const char *path)
{
	struct hdr_bent_mesh *m;
	struct file_header h;
	uint32_t i;
	FILE *f;

	f = fopen(path, "rb");
	if (!f) {
		fprintf(stderr, "hdr_bent_mesh: cannot open %s\n", path);
		return NULL;
	}
	m = calloc(1, sizeof(*m));
	if (!m || fread(&h, sizeof(h), 1, f) != 1 || memcmp(h.magic, "SNBENT1", 8) != 0 ||
			h.vertex_size != sizeof(struct hdr_bent_vertex) || h.nshapes != HDR_BENT_SHAPES ||
			h.nlevels == 0 || h.nlevels > HDR_BENT_LEVELS || !(h.length > 0.0f) || !isfinite(h.length))
		goto bad;
	m->length = h.length;
	for (i = 0; i < h.nlevels; i++) {
		m->nlevels++;		/* first, so that it is freed if it is only half read */
		if (read_level(&m->level[i], f))
			goto bad;
	}
	fclose(f);
	return m;
bad:
	fprintf(stderr, "hdr_bent_mesh: %s is not a bent mesh this version can read\n", path);
	hdr_bent_mesh_free(m);
	fclose(f);
	return NULL;
}

void hdr_bent_mesh_free(struct hdr_bent_mesh *m)
{
	int i;

	if (!m)
		return;
	for (i = 0; i < m->nlevels; i++) {
		free(m->level[i].v);
		free(m->level[i].index);
	}
	free(m);
}

struct hdr_bent_level *hdr_bent_mesh_pick(struct hdr_bent_mesh *m, float allowed)
{
	int i;

	for (i = m->nlevels - 1; i > 0; i--)
		if (m->level[i].error <= allowed)
			break;
	return &m->level[i];
}
