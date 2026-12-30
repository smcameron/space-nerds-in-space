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
#ifndef HDR_KTX2_H__
#define HDR_KTX2_H__

#include <stddef.h>
#include <stdint.h>

/* A KTX2 cubemap of linear light into a GL cubemap: half floats, as StarCanopy writes its skies,
 * whose mipmaps are made here, or BC6H blocks with the mipmaps in the file.  Anything else is
 * refused with a message rather than guessed at.  Returns the texture, or 0. */
unsigned int hdr_ktx2_load_cubemap(const char *path);

/* A 2-D KTX2 file of BC5 or BC7 blocks with all its mipmaps, as the labs' compress_maps -c writes
 * a face of a cube map, as that face (GL_TEXTURE_CUBE_MAP_POSITIVE_X and on) of the cube map bound.
 * A colour's BC7 blocks are decoded from sRGB, if srgb is given.  Returns how many levels it has,
 * or 0. */
int hdr_ktx2_load_face(unsigned int face, const char *path, int srgb);

/* A 2-D KTX2 file of BC4, BC5 or BC7 blocks with all its mipmaps, rows bottom first, as
 * compress_maps writes them, as a texture that repeats; or 0.  Files with the same contents share
 * one texture, as many ships have the same tiles of bare paint and worn metal: never delete one.
 *
 * In two halves, as reading one can take longer than a frame: hdr_ktx2_read() may be called from any
 * thread, and leaves data NULL if there is no such file, which is not an error; and
 * hdr_ktx2_upload(), of the thread that draws, frees what was read.  path is only named in errors. */
struct hdr_ktx2_file {
	unsigned char *data;
	size_t size;
	uint64_t hash;
};
/* From now on leave out the mipmaps of 2-D files that are wider than this, for a graphics card with
 * less memory. */
void hdr_ktx2_set_largest(int width);
void hdr_ktx2_read(struct hdr_ktx2_file *file, const char *path);
unsigned int hdr_ktx2_upload(struct hdr_ktx2_file *file, int srgb, const char *path);

#endif
