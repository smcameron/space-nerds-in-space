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
/* Makes the detailed model that the HDR renderer draws in place of one of the game's: the .slide
 * file of hdr_models.txt, a mesh that sheds its detail smoothly with distance. */
#include <stdio.h>
#include <stdlib.h>

#include "quat.h"
#include "vertex.h"
#include "triangle.h"
#include "mesh.h"
#include "material.h"
#include "graph_dev.h"
#include "snis_graph.h"
#include "stl_parser.h"
#include "hdr/mesh_slide.h"
#include "hdr/mesh_slide_file.h"

/* The mesh reader hands meshes and their textures to the game's renderer, which is not here. */
void mesh_graph_dev_init(__attribute__((unused)) struct mesh *m)
{
}

void mesh_graph_dev_cleanup(__attribute__((unused)) struct mesh *m)
{
}

unsigned int graph_dev_load_texture(__attribute__((unused)) const char *filename,
					__attribute__((unused)) int linear_colorspace)
{
	return 0;
}

unsigned int graph_dev_load_texture_no_mipmaps(__attribute__((unused)) const char *filename,
					__attribute__((unused)) int linear_colorspace)
{
	return 0;
}

void material_init_texture_mapped(__attribute__((unused)) struct material *m)
{
}

int main(int argc, char *argv[])
{
	struct mesh_slide *s;
	struct mesh *m;

	if (argc < 3 || argc > 4) {
		fprintf(stderr, "usage: make_slide_mesh MODEL.obj OUT.slide [SCALE]\n");
		return 1;
	}
	m = read_mesh(argv[1]);
	if (!m) {
		fprintf(stderr, "make_slide_mesh: cannot read %s\n", argv[1]);
		return 1;
	}
	if (argc == 4)
		mesh_scale(m, atof(argv[3]));
	if (m->tex)	/* a normal map is made for these tangents */
		mesh_set_mikktspace_tangents_and_bitangents(m);
	s = mesh_slide_build(m);
	if (!s || mesh_slide_write(s, m->radius, argv[2]) != 0) {
		fprintf(stderr, "make_slide_mesh: cannot make %s\n", argv[2]);
		return 1;
	}
	printf("%s: %d triangles, %d levels, the last of %d\n", argv[2], m->ntriangles, s->nlevels,
		s->level[s->nlevels - 1].nindices / 3);
	mesh_slide_free(s);
	mesh_free(m);
	return 0;
}
