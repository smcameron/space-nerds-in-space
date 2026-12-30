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
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "quat.h"
#include "mesh_slide.h"
#include "mesh_slide_file.h"

#define MAX_VERTICES 8000000

struct file_header {
	char magic[8];
	uint32_t vertex_size, nlevels;
	float radius;
};

struct file_level {
	uint32_t nvertices, nindices;
	float error, end_error;
};

static const char magic[8] = "SNSLIDE";
static const uint32_t vertex_size = sizeof(struct mesh_slide_vertex);

int mesh_slide_write(const struct mesh_slide *s, float radius, const char *path)
{
	struct file_header h = { .vertex_size = vertex_size, .nlevels = s->nlevels, .radius = radius };
	int i, ok;
	FILE *f;

	f = fopen(path, "wb");
	if (!f)
		return -1;
	memcpy(h.magic, magic, sizeof(magic));
	ok = fwrite(&h, sizeof(h), 1, f) == 1;
	for (i = 0; i < s->nlevels && ok; i++) {
		const struct mesh_slide_level *l = &s->level[i];
		struct file_level fl = { l->nvertices, l->nindices, l->error, l->end_error };

		ok = fwrite(&fl, sizeof(fl), 1, f) == 1 &&
			fwrite(l->v, sizeof(*l->v), l->nvertices, f) == (size_t) l->nvertices &&
			fwrite(l->index, sizeof(*l->index), l->nindices, f) == (size_t) l->nindices;
	}
	if (fclose(f) != 0)
		ok = 0;
	return ok ? 0 : -1;
}

static int read_level(struct mesh_slide_level *l, FILE *f)
{
	struct file_level fl;
	uint32_t i;

	if (fread(&fl, sizeof(fl), 1, f) != 1 || fl.nvertices == 0 || fl.nvertices > MAX_VERTICES ||
			fl.nindices > 6 * MAX_VERTICES || fl.nindices % 3 != 0 ||
			!isfinite(fl.error) || !isfinite(fl.end_error))
		return -1;
	l->nvertices = (int) fl.nvertices;
	l->nindices = (int) fl.nindices;
	l->error = fl.error;
	l->end_error = fl.end_error;
	l->v = malloc(fl.nvertices * sizeof(*l->v));
	l->index = malloc((fl.nindices + 1) * sizeof(*l->index));	/* never of nothing */
	if (!l->v || !l->index || fread(l->v, sizeof(*l->v), fl.nvertices, f) != fl.nvertices ||
			fread(l->index, sizeof(*l->index), fl.nindices, f) != fl.nindices)
		return -1;
	for (i = 0; i < fl.nindices; i++)
		if (l->index[i] >= fl.nvertices)
			return -1;
	return 0;
}

struct mesh_slide *mesh_slide_read(const char *path, float *radius)
{
	struct mesh_slide *s = NULL;
	struct file_header h;
	uint32_t i;
	FILE *f;

	f = fopen(path, "rb");
	if (!f) {
		fprintf(stderr, "mesh_slide: cannot open %s\n", path);
		return NULL;
	}
	if (fread(&h, sizeof(h), 1, f) != 1 || memcmp(h.magic, magic, sizeof(magic)) != 0 ||
			h.vertex_size != vertex_size || h.nlevels == 0 ||
			h.nlevels > MESH_SLIDE_MAX_LEVELS || !(h.radius > 0.0f) || !isfinite(h.radius))
		goto bad;
	s = calloc(1, sizeof(*s));
	if (!s)
		goto bad;
	for (i = 0; i < h.nlevels; i++) {
		s->nlevels++;		/* first, so that it is freed if it is only half read */
		if (read_level(&s->level[i], f))
			goto bad;
	}
	fclose(f);
	*radius = h.radius;
	return s;
bad:
	fprintf(stderr, "mesh_slide: %s is not a sliding mesh this version can read\n", path);
	mesh_slide_free(s);
	fclose(f);
	return NULL;
}

static void transform_place(float *p, const union quat *turn, float scale)
{
	union vec3 v = { { p[0], p[1], p[2] } };

	quat_rot_vec_self(&v, turn);
	p[0] = v.v.x * scale;
	p[1] = v.v.y * scale;
	p[2] = v.v.z * scale;
}

static void turn_direction(short *n, const union quat *turn)
{
	union vec3 v = { { n[0], n[1], n[2] } };
	int i;

	quat_rot_vec_self(&v, turn);
	for (i = 0; i < 3; i++)
		n[i] = (short) lrintf(fmaxf(-32767.0f, fminf(32767.0f, v.vec[i])));
}

void mesh_slide_transform(struct mesh_slide *s, const union quat *turn, float scale)
{
	int i, j;

	for (i = 0; i < s->nlevels; i++) {
		struct mesh_slide_level *l = &s->level[i];

		l->error *= scale;
		l->end_error *= scale;
		for (j = 0; j < l->nvertices; j++) {
			struct mesh_slide_vertex *v = &l->v[j];

			transform_place(v->pos, turn, scale);
			transform_place(v->pos2, turn, scale);
			turn_direction(v->normal, turn);
			turn_direction(v->normal2, turn);
			turn_direction(v->tangent, turn);
			turn_direction(v->tangent2, turn);
		}
	}
}

#ifdef TEST_MESH_SLIDE_FILE

/* A mesh that is written comes back the same, and one cut short does not come back. */
static int test_mesh_slide_file(const char *path)
{
	struct mesh_slide_vertex v[3] = { { .pos = { 1, 2, 3 } }, { .pos = { 4, 5, 6 } }, { .pos = { 7, 8, 9 } } };
	unsigned int index[3] = { 0, 1, 2 };
	struct mesh_slide s = { .nlevels = 1 }, *r;
	union quat turn;
	float radius = 0.0f;
	int failures = 0;
	FILE *f;

	s.level[0].v = v;
	s.level[0].nvertices = 3;
	s.level[0].index = index;
	s.level[0].nindices = 3;
	s.level[0].end_error = 0.5f;
	v[1].normal[0] = 32767;
	if (mesh_slide_write(&s, 12.0f, path) != 0)
		return 1;
	r = mesh_slide_read(path, &radius);
	if (!r)
		return 1;
	if (radius != 12.0f || r->nlevels != 1 || memcmp(r->level[0].v, v, sizeof(v)) != 0 ||
			memcmp(r->level[0].index, index, sizeof(index)) != 0)
		failures++;
	quat_init_axis(&turn, 0.0f, 0.0f, 1.0f, M_PI / 2.0);
	mesh_slide_transform(r, &turn, 2.0f);
	if (fabsf(r->level[0].v[0].pos[0] + 4.0f) > 1e-4f || fabsf(r->level[0].v[0].pos[1] - 2.0f) > 1e-4f ||
			fabsf(r->level[0].v[0].pos[2] - 6.0f) > 1e-4f || r->level[0].end_error != 1.0f ||
			r->level[0].v[1].normal[1] < 32760)
		failures++;
	mesh_slide_free(r);

	index[2] = 3;		/* one more than there are */
	if (mesh_slide_write(&s, 12.0f, path) != 0 || mesh_slide_read(path, &radius))
		failures++;
	f = fopen(path, "wb");	/* cut short */
	if (!f || fwrite(magic, sizeof(magic), 1, f) != 1 || fclose(f) != 0 || mesh_slide_read(path, &radius))
		failures++;
	return failures;
}

int main(int argc, char *argv[])
{
	const char *path = argc == 2 ? argv[1] : "bin/test_mesh_slide_file.tmp";
	int failures = test_mesh_slide_file(path);

	remove(path);
	printf("mesh_slide_file: %s\n", failures ? "FAILED" : "passed");
	return failures != 0;
}
#endif
