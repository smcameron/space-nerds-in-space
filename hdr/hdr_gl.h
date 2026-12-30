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
#ifndef HDR_GL_H__
#define HDR_GL_H__

/* The GL plumbing the HDR renderer needs: shader programs, a few matrices and a full screen
 * triangle.  It keeps none of graph_dev's cached state; see hdr_renderer.h for how the two share
 * a context. */

#include <glad/gl.h>

#include "quat.h"
#include "matrix.h"

/* Column major, as matrix.h's: m[i] is column i. */
void hdr_mat44_identity(struct mat44 *m);
void hdr_mat44_perspective(struct mat44 *m, float fov_radians, float aspect, float near, float far);
void hdr_mat44_look_at(struct mat44 *m, const union vec3 *eye, const union vec3 *center,
			const union vec3 *up);
void hdr_mat44_from_quat_pos(struct mat44 *m, const union quat *q, const union vec3 *pos, float scale);
/* Stretch a model matrix by a scale per axis in the model's own frame, as entity.c's non-uniform
 * scale does.  All zero is no stretch. */
void hdr_mat44_stretch(struct mat44 *m, const union vec3 *nscale);
/* Returns -1 if m has no inverse. */
int hdr_mat44_invert(struct mat44 *out, const struct mat44 *m);

#define HDR_MAX_PRELUDES 4
#define HDR_PRELUDE_LEN 128
#define HDR_UNIFORM_CACHE 256	/* a power of 2, over twice what any shader has */

struct hdr_program {
	GLuint id;
	char vert[64], frag[64];	/* the same file, for a .shader */
	char prelude[HDR_PRELUDE_LEN];
	char defines[512];
	/* Where each uniform is, by its name's address, which for a string literal does not
	 * change: asking the driver for some sixty of them a draw costs more than the draw. */
	struct {
		const char *name;
		GLint at;
	} uniform[HDR_UNIFORM_CACHE];
};

/* basename names a <basename>.shader, both stages in one file, picked by INCLUDE_VS and
 * INCLUDE_FS.  prelude is a space separated list of files put in front of it, or NULL.  Returns 0,
 * or -1, having said why, with whatever program p already had left as it was. */
int hdr_program_load(struct hdr_program *p, const char *basename, const char *prelude,
			const char *defines);
/* The same for a separate .vert and .frag. */
int hdr_program_load_pair(struct hdr_program *p, const char *vert, const char *frag,
			const char *prelude, const char *defines);
int hdr_program_reload(struct hdr_program *p);
/* name must be a string literal; see struct hdr_program. */
GLint hdr_uniform(struct hdr_program *p, const char *name);

/* A triangle over the whole viewport, its corners made up from gl_VertexID. */
void hdr_draw_fullscreen_triangle(void);

/* Prints and clears any GL errors.  Returns how many. */
int hdr_check_gl_errors(const char *where);

#endif
