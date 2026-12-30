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

#include <glad/gl.h>

#include "hdr_ktx2.h"

#define VK_FORMAT_R16G16B16A16_SFLOAT 97
#define VK_FORMAT_BC5_UNORM_BLOCK 141
#define VK_FORMAT_BC6H_UFLOAT_BLOCK 143
#define VK_FORMAT_BC7_UNORM_BLOCK 145

#define HEADER_SIZE 80		/* and then 24 bytes for each level */
#define MAX_LEVELS 15
#define MAX_WIDTH 16384

static uint32_t get32(const unsigned char *p)
{
	return (uint32_t) p[0] | (uint32_t) p[1] << 8 | (uint32_t) p[2] << 16 |
		(uint32_t) p[3] << 24;
}

static uint64_t get64(const unsigned char *p)
{
	return (uint64_t) get32(p) | (uint64_t) get32(p + 4) << 32;
}

/* The layout, from the KTX 2.0 specification: a twelve byte identifier, nine 32 bit words of
 * header (format, type size, width, height, depth, layers, faces, levels, supercompression), the
 * offsets of the descriptors, and then for each level its offset and length.  A level of a cubemap
 * holds its six faces one after another, +x -x +y -y +z -z, which is GL's order, and rows top
 * first, which is what GL expects of a cube face. */
static int check_header(const unsigned char *header, const char *path, uint32_t faces,
			uint32_t format1, uint32_t format2)
{
	static const unsigned char identifier[12] = {
		0xab, 'K', 'T', 'X', ' ', '2', '0', 0xbb, '\r', '\n', 0x1a, '\n'
	};
	uint32_t format = get32(header + 12), width = get32(header + 20), levels = get32(header + 40);

	if (memcmp(header, identifier, sizeof(identifier)) != 0) {
		fprintf(stderr, "ktx2: %s is not a KTX2 file\n", path);
		return -1;
	}
	if ((format != format1 && format != format2) || get32(header + 36) != faces || width != get32(header + 24) ||
			get32(header + 28) != 0 || get32(header + 32) != 0 || get32(header + 44) != 0 ||
			width == 0 || width > MAX_WIDTH || levels == 0 || levels > MAX_LEVELS) {
		fprintf(stderr, faces == 6 ? "ktx2: %s is not a cubemap of RGBA16F or BC6H\n" :
				"ktx2: %s is not a square picture in BC5 or BC7\n", path);
		return -1;
	}
	return 0;
}

static int upload_level(FILE *f, const unsigned char *header, uint32_t level, unsigned char *data)
{
	int compressed = get32(header + 12) == VK_FORMAT_BC6H_UFLOAT_BLOCK;
	uint32_t width = get32(header + 20) >> level;
	size_t face;
	int i;

	width = width ? width : 1;
	if (compressed)
		face = (size_t) ((width + 3) / 4) * ((width + 3) / 4) * 16;
	else
		face = (size_t) width * width * 8;
	if (fseek(f, (long) get64(header + HEADER_SIZE + 24 * level), SEEK_SET) != 0)
		return -1;
	/* A face at a time, as a whole level can be hundreds of megabytes. */
	for (i = 0; i < 6; i++) {
		if (fread(data, 1, face, f) != face)
			return -1;
		if (compressed)
			glCompressedTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, (GLint) level,
				GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT_ARB, (GLsizei) width,
				(GLsizei) width, 0, (GLsizei) face, data);
		else
			glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, (GLint) level, GL_RGBA16F,
				(GLsizei) width, (GLsizei) width, 0, GL_RGBA, GL_HALF_FLOAT, data);
	}
	return 0;
}

unsigned int hdr_ktx2_load_cubemap(const char *path)
{
	unsigned char header[HEADER_SIZE + 24 * MAX_LEVELS] = { 0 }, *data = NULL;
	uint32_t width, levels, i;
	GLuint texture = 0;
	int failed = 0;
	FILE *f;

	f = fopen(path, "rb");
	if (!f) {
		fprintf(stderr, "ktx2: cannot open %s\n", path);
		return 0;
	}
	if (fread(header, 1, sizeof(header), f) < HEADER_SIZE + 24 || check_header(header, path, 6,
			VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_BC6H_UFLOAT_BLOCK) != 0)
		goto out;
	width = get32(header + 20);
	levels = get32(header + 12) == VK_FORMAT_BC6H_UFLOAT_BLOCK ? get32(header + 40) : 1;
	data = malloc((size_t) width * width * 8 + 1024);
	if (!data)
		goto out;
	while (glGetError() != GL_NO_ERROR)
		;
	glGenTextures(1, &texture);
	glBindTexture(GL_TEXTURE_CUBE_MAP, texture);
	for (i = 0; i < levels && !failed; i++)
		failed = upload_level(f, header, i, data);
	if (failed || glGetError() != GL_NO_ERROR) {
		fprintf(stderr, "ktx2: %s is short, or this card cannot take it\n", path);
		glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
		glDeleteTextures(1, &texture);
		texture = 0;
		goto out;
	}
	if (get32(header + 12) == VK_FORMAT_BC6H_UFLOAT_BLOCK)
		glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAX_LEVEL, (GLint) levels - 1);
	else
		glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
	glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
	glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
	glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
out:
	free(data);
	fclose(f);
	return texture;
}

int hdr_ktx2_load_face(unsigned int face, const char *path, int srgb)
{
	unsigned char header[HEADER_SIZE + 24 * MAX_LEVELS] = { 0 }, *data = NULL;
	uint32_t width, levels, i;
	GLenum format;
	int loaded = 0;
	FILE *f;

	f = fopen(path, "rb");
	if (!f)
		return 0;
	if (fread(header, 1, sizeof(header), f) < HEADER_SIZE + 24 || check_header(header, path, 1,
			VK_FORMAT_BC5_UNORM_BLOCK, VK_FORMAT_BC7_UNORM_BLOCK) != 0)
		goto out;
	width = get32(header + 20);
	levels = get32(header + 40);
	if (get32(header + 12) == VK_FORMAT_BC5_UNORM_BLOCK)
		format = GL_COMPRESSED_RG_RGTC2;
	else
		format = srgb ? GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM_ARB : GL_COMPRESSED_RGBA_BPTC_UNORM_ARB;
	data = malloc((size_t) ((width + 3) / 4) * ((width + 3) / 4) * 16);
	if (!data)
		goto out;
	while (glGetError() != GL_NO_ERROR)
		;
	for (i = 0; i < levels; i++) {
		uint32_t w = width >> i ? width >> i : 1;
		size_t size = (size_t) ((w + 3) / 4) * ((w + 3) / 4) * 16;

		if (fseek(f, (long) get64(header + HEADER_SIZE + 24 * i), SEEK_SET) != 0 ||
				fread(data, 1, size, f) != size)
			break;
		glCompressedTexImage2D(face, (GLint) i, format, (GLsizei) w, (GLsizei) w, 0,
					(GLsizei) size, data);
	}
	if (i == levels && glGetError() == GL_NO_ERROR)
		loaded = (int) levels;
	else
		fprintf(stderr, "ktx2: %s is short, or this card cannot take it\n", path);
out:
	free(data);
	fclose(f);
	return loaded;
}
