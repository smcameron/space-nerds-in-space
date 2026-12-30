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
#define VK_FORMAT_BC4_UNORM_BLOCK 139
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

#define MAX_SHARED 4096

static struct {
	uint64_t hash;
	size_t size;
	int srgb;
	GLuint id;
} shared[MAX_SHARED];
static int nshared;

static unsigned char *read_file(const char *path, size_t *size)
{
	unsigned char *data = NULL;
	FILE *f = fopen(path, "rb");
	long n;

	if (!f)
		return NULL;
	n = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : 0;
	if (n > HEADER_SIZE && fseek(f, 0, SEEK_SET) == 0) {
		data = malloc((size_t) n);
		if (data && fread(data, 1, (size_t) n, f) != (size_t) n) {
			free(data);
			data = NULL;
		}
		*size = (size_t) n;
	}
	fclose(f);
	return data;
}

/* FNV-1a, eight bytes at a time, for speed. */
static uint64_t hash_of(const unsigned char *data, size_t size)
{
	uint64_t h = 0xcbf29ce484222325ull, v;
	size_t i;

	for (i = 0; i + 8 <= size; i += 8) {
		memcpy(&v, data + i, 8);
		h = (h ^ v) * 0x100000001b3ull;
		h ^= h >> 32;
	}
	for (; i < size; i++)
		h = (h ^ data[i]) * 0x100000001b3ull;
	return h;
}

static uint32_t largest = MAX_WIDTH;

void hdr_ktx2_set_largest(int width)
{
	largest = width < 4 ? 4 : (uint32_t) width;
}

/* Every level no larger than that into the 2-D texture bound.  Returns how many, or 0. */
static int upload_2d(const unsigned char *data, size_t size, int srgb)
{
	uint32_t vk = get32(data + 12), w = get32(data + 20), h = get32(data + 24);
	uint32_t skip = 0, levels = get32(data + 40), block = vk == VK_FORMAT_BC4_UNORM_BLOCK ? 8 : 16, i;
	GLenum format;

	if (vk == VK_FORMAT_BC4_UNORM_BLOCK)
		format = GL_COMPRESSED_RED_RGTC1;
	else if (vk == VK_FORMAT_BC5_UNORM_BLOCK)
		format = GL_COMPRESSED_RG_RGTC2;
	else if (vk == VK_FORMAT_BC7_UNORM_BLOCK)
		format = srgb ? GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM_ARB : GL_COMPRESSED_RGBA_BPTC_UNORM_ARB;
	else
		return 0;
	if (memcmp(data, "\xabKTX 20\xbb\r\n\x1a\n", 12) != 0 || w == 0 || h == 0 || w > MAX_WIDTH ||
			h > MAX_WIDTH || get32(data + 28) != 0 || get32(data + 32) != 0 ||
			get32(data + 36) != 1 || get32(data + 44) != 0 || levels == 0 ||
			levels > MAX_LEVELS || HEADER_SIZE + 24ul * levels > size)
		return 0;
	while (skip < levels - 1 && (w >> skip > largest || h >> skip > largest))
		skip++;
	while (glGetError() != GL_NO_ERROR)
		;
	for (i = skip; i < levels; i++) {
		uint64_t offset = get64(data + HEADER_SIZE + 24 * i);
		uint32_t lw = w >> i ? w >> i : 1, lh = h >> i ? h >> i : 1;
		uint64_t need = (uint64_t) ((lw + 3) / 4) * ((lh + 3) / 4) * block;

		if (offset > size || need > size - offset)
			return 0;
		glCompressedTexImage2D(GL_TEXTURE_2D, (GLint) (i - skip), format, (GLsizei) lw, (GLsizei) lh, 0,
					(GLsizei) need, data + offset);
	}
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, (GLint) (levels - skip) - 1);
	if (format == GL_COMPRESSED_RED_RGTC1) {	/* grey */
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_G, GL_RED);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_B, GL_RED);
	}
	return glGetError() == GL_NO_ERROR ? (int) levels : 0;
}

void hdr_ktx2_read(struct hdr_ktx2_file *file, const char *path)
{
	file->size = 0;
	file->data = read_file(path, &file->size);
	file->hash = file->data ? hash_of(file->data, file->size) : 0;
}

unsigned int hdr_ktx2_upload(struct hdr_ktx2_file *file, int srgb, const char *path)
{
	unsigned char *data = file->data;
	size_t size = file->size;
	uint64_t hash = file->hash;
	GLuint id;
	int i;

	file->data = NULL;
	if (!data)
		return 0;
	for (i = 0; i < nshared; i++) {
		if (shared[i].hash == hash && shared[i].size == size && shared[i].srgb == srgb) {
			free(data);
			return shared[i].id;
		}
	}
	glGenTextures(1, &id);
	glBindTexture(GL_TEXTURE_2D, id);
	if (!upload_2d(data, size, srgb)) {
		fprintf(stderr, "ktx2: %s is not whole, or not BC4, BC5 or BC7, or this card cannot take it\n",
			path);
		glBindTexture(GL_TEXTURE_2D, 0);
		glDeleteTextures(1, &id);
		free(data);
		return 0;
	}
	free(data);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
	glBindTexture(GL_TEXTURE_2D, 0);
	if (nshared < MAX_SHARED) {
		shared[nshared].hash = hash;
		shared[nshared].size = size;
		shared[nshared].srgb = srgb;
		shared[nshared++].id = id;
	}
	return id;
}
