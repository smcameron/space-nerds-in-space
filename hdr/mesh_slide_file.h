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
#ifndef MESH_SLIDE_FILE_H__
#define MESH_SLIDE_FILE_H__

struct mesh_slide;
union quat;

/* A sliding mesh in a file, as it takes seconds to make from a detailed model: make_slide_mesh
 * writes them.  radius is the full mesh's, from its origin.  Little endian, as every machine the
 * game runs on is. */
int mesh_slide_write(const struct mesh_slide *s, float radius, const char *path);	/* 0 if it did */
struct mesh_slide *mesh_slide_read(const char *path, float *radius);	/* or NULL */

/* Turn it, then scale it, as mesh_rotate() and mesh_scale() do a mesh. */
void mesh_slide_transform(struct mesh_slide *s, const union quat *turn, float scale);

#endif
