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
#ifndef HDR_BENT_MESH_H__
#define HDR_BENT_MESH_H__

/* A mesh for something long that bends, laid out along a straight spine in several shapes, point for
 * point alike.  The renderer blends the shapes and lays the result along a spine that curves:
 * pbr_bend.glsl.  pbr-lab-assets' layered/monster/curl/game.py writes them. */

#define HDR_BENT_SHAPES 3
#define HDR_BENT_FRAMES 48
#define HDR_BENT_LEVELS 3

/* As uploaded, and as in the file. */
struct hdr_bent_vertex {
	float pos[HDR_BENT_SHAPES][3];		/* along the spine, 0 to 1, towards its back, to its side */
	float uv[2];
	short normal[HDR_BENT_SHAPES][4];	/* ahead, back, side */
	short tangent[HDR_BENT_SHAPES][4];	/* w the bitangent's sign */
};

struct hdr_bent_level {
	int nvertices, nindices;
	float error;			/* how far it strays from the finest, in the mesh's units */
	struct hdr_bent_vertex *v;
	unsigned int *index;
	unsigned int buffer[2];		/* the renderer's: vertices and indices */
};

struct hdr_bent_mesh {
	int nlevels;
	float length;			/* of the spine that what sticks out beyond its ends was made for */
	struct hdr_bent_level level[HDR_BENT_LEVELS];
};

/* How one is bent now, in the mesh's units, about its own middle. */
struct hdr_bend {
	struct hdr_bent_mesh *mesh;
	float shape[HDR_BENT_SHAPES];		/* how much of each: 1 in all */
	float spine[HDR_BENT_FRAMES][3];	/* places evenly along it, from the tail, */
	float ahead[HDR_BENT_FRAMES][3];	/* and which way it goes and its back looks at each */
	float back[HDR_BENT_FRAMES][3];
};

struct hdr_bent_mesh *hdr_bent_mesh_read(const char *path);	/* or NULL */
void hdr_bent_mesh_free(struct hdr_bent_mesh *m);

/* The coarsest level that strays no further than this. */
struct hdr_bent_level *hdr_bent_mesh_pick(struct hdr_bent_mesh *m, float allowed);

#endif
