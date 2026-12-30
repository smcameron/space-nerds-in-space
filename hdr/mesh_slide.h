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
#ifndef MESH_SLIDE_H__
#define MESH_SLIDE_H__

struct mesh;

/* A mesh that sheds its detail smoothly as it gets smaller on the screen.
 *
 * It is a progressive mesh (Hoppe 1996): the edge whose loss shows least is collapsed, one end
 * onto the other, again and again until almost nothing is left.  Rather than keep every step,
 * the run is cut into levels, each with about 0.6 of the triangles of the one before; and each
 * vertex of a level holds, beside its own place, normal and texture coordinates, those it has
 * by the level's end.  A vertex shader slides it from one to the other.  With the slide at 1
 * a level is, to the bit, the next level at 0, its collapsed triangles shrunk to nothing, so
 * there is never a step to see, and only ever one level to draw.
 *
 * error is how far a level strays from the full mesh, in the mesh's units: a root mean square
 * over the surface each vertex has come to stand for, not a strict bound. */

#define MESH_SLIDE_MAX_LEVELS 24

/* As uploaded: every second member is where the first slides to. */
struct mesh_slide_vertex {
	float pos[3], pos2[3];
	float uv[2], uv2[2];
	short normal[4], normal2[4];
	short tangent[4], tangent2[4];	/* w the bitangent's sign */
};

struct mesh_slide_level {
	int nvertices, nindices;
	struct mesh_slide_vertex *v;
	unsigned int *index;
	float error, end_error;	/* at the slide's 0 and at its 1 */
	unsigned int buffer[2];	/* the renderer's: vertices and indices */
};

struct mesh_slide {
	int nlevels;
	struct mesh_slide_level level[MESH_SLIDE_MAX_LEVELS];
};

/* From a triangle mesh with its normals and tangents already set; NULL if it cannot be done. */
struct mesh_slide *mesh_slide_build(const struct mesh *m);
void mesh_slide_free(struct mesh_slide *s);

/* The level to draw, and in *slide how far along it, for an error of ALLOWED mesh units. */
int mesh_slide_pick(const struct mesh_slide *s, float allowed, float *slide);

#endif
