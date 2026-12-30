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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <limits.h>

#include <glad/gl.h>

#include "quat.h"
#include "matrix.h"
#include "shader.h"
#include "graph_dev/context.h"
#include "hdr_gl.h"

#define HDR_GLSL_VERSION "#version 150\n#define TEXTURES_ARE_LINEAR 1\n"

void hdr_mat44_identity(struct mat44 *m)
{
	int i, j;

	for (i = 0; i < 4; i++)
		for (j = 0; j < 4; j++)
			m->m[i][j] = (i == j) ? 1.0f : 0.0f;
}

void hdr_mat44_perspective(struct mat44 *m, float fov_radians, float aspect, float near, float far)
{
	float f = 1.0f / tanf(fov_radians * 0.5f);

	memset(m, 0, sizeof(*m));
	m->m[0][0] = f / aspect;
	m->m[1][1] = f;
	m->m[2][2] = (far + near) / (near - far);
	m->m[2][3] = -1.0f;
	m->m[3][2] = (2.0f * far * near) / (near - far);
}

void hdr_mat44_look_at(struct mat44 *m, const union vec3 *eye, const union vec3 *center,
			const union vec3 *up)
{
	union vec3 f, s, u;

	vec3_sub(&f, center, eye);
	vec3_normalize_self(&f);
	vec3_cross(&s, &f, up);
	vec3_normalize_self(&s);
	vec3_cross(&u, &s, &f);

	hdr_mat44_identity(m);
	m->m[0][0] = s.v.x;
	m->m[1][0] = s.v.y;
	m->m[2][0] = s.v.z;
	m->m[0][1] = u.v.x;
	m->m[1][1] = u.v.y;
	m->m[2][1] = u.v.z;
	m->m[0][2] = -f.v.x;
	m->m[1][2] = -f.v.y;
	m->m[2][2] = -f.v.z;
	m->m[3][0] = -vec3_dot(&s, eye);
	m->m[3][1] = -vec3_dot(&u, eye);
	m->m[3][2] = vec3_dot(&f, eye);
}

void hdr_mat44_stretch(struct mat44 *m, const union vec3 *nscale)
{
	int i;

	if (nscale->v.x == 0.0f && nscale->v.y == 0.0f && nscale->v.z == 0.0f)
		return;
	for (i = 0; i < 3; i++) {
		m->m[0][i] *= nscale->v.x;
		m->m[1][i] *= nscale->v.y;
		m->m[2][i] *= nscale->v.z;
	}
}

void hdr_mat44_from_quat_pos(struct mat44 *m, const union quat *q, const union vec3 *pos, float scale)
{
	union vec3 axis[3];
	int i;

	vec3_init(&axis[0], 1.0f, 0.0f, 0.0f);
	vec3_init(&axis[1], 0.0f, 1.0f, 0.0f);
	vec3_init(&axis[2], 0.0f, 0.0f, 1.0f);

	hdr_mat44_identity(m);
	for (i = 0; i < 3; i++) {
		quat_rot_vec_self(&axis[i], q);
		m->m[i][0] = axis[i].v.x * scale;
		m->m[i][1] = axis[i].v.y * scale;
		m->m[i][2] = axis[i].v.z * scale;
	}
	m->m[3][0] = pos->v.x;
	m->m[3][1] = pos->v.y;
	m->m[3][2] = pos->v.z;
}

int hdr_mat44_invert(struct mat44 *out, const struct mat44 *m)
{
	const float *a = &m->m[0][0];
	float inv[16], det;
	int i;

	inv[0] = a[5] * a[10] * a[15] - a[5] * a[11] * a[14] - a[9] * a[6] * a[15] +
		a[9] * a[7] * a[14] + a[13] * a[6] * a[11] - a[13] * a[7] * a[10];
	inv[4] = -a[4] * a[10] * a[15] + a[4] * a[11] * a[14] + a[8] * a[6] * a[15] -
		a[8] * a[7] * a[14] - a[12] * a[6] * a[11] + a[12] * a[7] * a[10];
	inv[8] = a[4] * a[9] * a[15] - a[4] * a[11] * a[13] - a[8] * a[5] * a[15] +
		a[8] * a[7] * a[13] + a[12] * a[5] * a[11] - a[12] * a[7] * a[9];
	inv[12] = -a[4] * a[9] * a[14] + a[4] * a[10] * a[13] + a[8] * a[5] * a[14] -
		a[8] * a[6] * a[13] - a[12] * a[5] * a[10] + a[12] * a[6] * a[9];
	inv[1] = -a[1] * a[10] * a[15] + a[1] * a[11] * a[14] + a[9] * a[2] * a[15] -
		a[9] * a[3] * a[14] - a[13] * a[2] * a[11] + a[13] * a[3] * a[10];
	inv[5] = a[0] * a[10] * a[15] - a[0] * a[11] * a[14] - a[8] * a[2] * a[15] +
		a[8] * a[3] * a[14] + a[12] * a[2] * a[11] - a[12] * a[3] * a[10];
	inv[9] = -a[0] * a[9] * a[15] + a[0] * a[11] * a[13] + a[8] * a[1] * a[15] -
		a[8] * a[3] * a[13] - a[12] * a[1] * a[11] + a[12] * a[3] * a[9];
	inv[13] = a[0] * a[9] * a[14] - a[0] * a[10] * a[13] - a[8] * a[1] * a[14] +
		a[8] * a[2] * a[13] + a[12] * a[1] * a[10] - a[12] * a[2] * a[9];
	inv[2] = a[1] * a[6] * a[15] - a[1] * a[7] * a[14] - a[5] * a[2] * a[15] +
		a[5] * a[3] * a[14] + a[13] * a[2] * a[7] - a[13] * a[3] * a[6];
	inv[6] = -a[0] * a[6] * a[15] + a[0] * a[7] * a[14] + a[4] * a[2] * a[15] -
		a[4] * a[3] * a[14] - a[12] * a[2] * a[7] + a[12] * a[3] * a[6];
	inv[10] = a[0] * a[5] * a[15] - a[0] * a[7] * a[13] - a[4] * a[1] * a[15] +
		a[4] * a[3] * a[13] + a[12] * a[1] * a[7] - a[12] * a[3] * a[5];
	inv[14] = -a[0] * a[5] * a[14] + a[0] * a[6] * a[13] + a[4] * a[1] * a[14] -
		a[4] * a[2] * a[13] - a[12] * a[1] * a[6] + a[12] * a[2] * a[5];
	inv[3] = -a[1] * a[6] * a[11] + a[1] * a[7] * a[10] + a[5] * a[2] * a[11] -
		a[5] * a[3] * a[10] - a[9] * a[2] * a[7] + a[9] * a[3] * a[6];
	inv[7] = a[0] * a[6] * a[11] - a[0] * a[7] * a[10] - a[4] * a[2] * a[11] +
		a[4] * a[3] * a[10] + a[8] * a[2] * a[7] - a[8] * a[3] * a[6];
	inv[11] = -a[0] * a[5] * a[11] + a[0] * a[7] * a[9] + a[4] * a[1] * a[11] -
		a[4] * a[3] * a[9] - a[8] * a[1] * a[7] + a[8] * a[3] * a[5];
	inv[15] = a[0] * a[5] * a[10] - a[0] * a[6] * a[9] - a[4] * a[1] * a[10] +
		a[4] * a[2] * a[9] + a[8] * a[1] * a[6] - a[8] * a[2] * a[5];

	det = a[0] * inv[0] + a[1] * inv[4] + a[2] * inv[8] + a[3] * inv[12];
	if (fabsf(det) < 1e-20f)
		return -1;
	det = 1.0f / det;
	for (i = 0; i < 16; i++)
		(&out->m[0][0])[i] = inv[i] * det;
	return 0;
}

static int load_program(struct hdr_program *p, const char *vert, const char *frag,
			const char *prelude, const char *defines)
{
	char list[HDR_PRELUDE_LEN], *save = NULL, *tok;
	const char *vfiles[HDR_MAX_PRELUDES + 1], *ffiles[HDR_MAX_PRELUDES + 1];
	char vs_header[1024], fs_header[1024];
	int n = 0;
	GLuint id;

	snprintf(list, sizeof(list), "%s", prelude);
	for (tok = strtok_r(list, " ", &save); tok; tok = strtok_r(NULL, " ", &save)) {
		if (n >= HDR_MAX_PRELUDES) {
			fprintf(stderr, "hdr: more than %d preludes in '%s'\n", HDR_MAX_PRELUDES, prelude);
			return -1;
		}
		vfiles[n] = tok;
		ffiles[n] = tok;
		n++;
	}
	vfiles[n] = vert;
	ffiles[n] = frag;
	n++;
	snprintf(vs_header, sizeof(vs_header), "%s#define INCLUDE_VS 1\n%s", HDR_GLSL_VERSION, defines);
	snprintf(fs_header, sizeof(fs_header), "%s#define INCLUDE_FS 1\n%s", HDR_GLSL_VERSION, defines);
	id = load_concat_shaders(shader_directory, vs_header, n, vfiles, fs_header, n, ffiles);
	if (id == 0) {
		fprintf(stderr, "hdr: could not load shader %s\n", frag);
		return -1;
	}
	if (p->id)
		glDeleteProgram(p->id);
	p->id = id;
	memset(p->uniform, 0, sizeof(p->uniform));
	return 0;
}

int hdr_program_load_pair(struct hdr_program *p, const char *vert, const char *frag,
			const char *prelude, const char *defines)
{
	snprintf(p->vert, sizeof(p->vert), "%s", vert);
	snprintf(p->frag, sizeof(p->frag), "%s", frag);
	snprintf(p->prelude, sizeof(p->prelude), "%s", prelude ? prelude : "");
	snprintf(p->defines, sizeof(p->defines), "%s", defines ? defines : "");
	return load_program(p, p->vert, p->frag, p->prelude, p->defines);
}

int hdr_program_load(struct hdr_program *p, const char *basename, const char *prelude,
			const char *defines)
{
	char file[64];

	snprintf(file, sizeof(file), "%s.shader", basename);
	return hdr_program_load_pair(p, file, file, prelude, defines);
}

int hdr_program_reload(struct hdr_program *p)
{
	if (p->vert[0] == '\0')
		return -1;
	return load_program(p, p->vert, p->frag, p->prelude, p->defines);
}

GLint hdr_uniform(struct hdr_program *p, const char *name)
{
	unsigned int i, at = (unsigned int) (((uintptr_t) name * 2654435761u) >> 8);

	for (i = 0; i < HDR_UNIFORM_CACHE; i++) {
		unsigned int slot = (at + i) & (HDR_UNIFORM_CACHE - 1);

		if (p->uniform[slot].name == name)
			return p->uniform[slot].at;
		if (!p->uniform[slot].name) {
			p->uniform[slot].name = name;
			p->uniform[slot].at = glGetUniformLocation(p->id, name);
			return p->uniform[slot].at;
		}
	}
	return glGetUniformLocation(p->id, name);
}

void hdr_draw_fullscreen_triangle(void)
{
	static GLuint empty_vao;

	/* Core profile insists on a bound vertex array even when the vertex
	 * shader makes its positions up out of gl_VertexID. */
	if (empty_vao == 0)
		glGenVertexArrays(1, &empty_vao);
	glBindVertexArray(empty_vao);
	glDrawArrays(GL_TRIANGLES, 0, 3);
	glBindVertexArray(0);
}

int hdr_check_gl_errors(const char *where)
{
	int count = 0;
	GLenum e;

	while ((e = glGetError()) != GL_NO_ERROR) {
		fprintf(stderr, "hdr_gl: GL error 0x%x at %s\n", e, where);
		count++;
		if (count > 16)
			break;
	}
	return count;
}
