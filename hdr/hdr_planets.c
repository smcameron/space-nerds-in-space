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
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <glad/gl.h>

#include "png_utils.h"
#include "quat.h"
#include "hdr_material.h"
#include "hdr_ktx2.h"
#include "hdr_planets.h"

#define MAX_PLANETS 64
#define EARTHS_RADIUS_KM 6371.0f
#define NO_AIR 1e-6f	/* 0 stands for Earth's */

static struct hdr_planet {
	char kind[16];
	char maps[PATH_MAX];		/* "" for none */
	int loaded;
	struct hdr_material surface, air;
} planet[MAX_PLANETS];
static int nplanets;

/* A planet's Bond albedo by its kind, from the bodies the kinds are modelled on: Earth 0.30, Mars
 * 0.25, Saturn 0.34, Neptune 0.29; how its disc darkens toward the limb; and its air: the
 * molecules against Earth's, and how far their colour goes toward white, as dust scatters.  Set
 * against spacecraft photographs. */
static const struct kind {
	const char *name;
	float bond_albedo, minnaert, air_density, air_whiten;
} kinds[] = {
	{ "earthlike", 0.30f, 0.0f, 1.0f, 0.0f },	/* the first is for a kind not known */
	{ "rocky", 0.25f, 0.0f, 0.5f, 0.7f },
	{ "gas-giant", 0.34f, 1.2f, 0.3f, 0.0f },
	{ "ice-giant", 0.29f, 1.15f, 1.0f, 0.0f },
};

static void set_kind(struct hdr_planet *p)
{
	const struct kind *k = &kinds[0];
	size_t i;

	for (i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++)
		if (strcmp(p->kind, kinds[i].name) == 0)
			k = &kinds[i];
	p->surface.bond_albedo = k->bond_albedo;
	p->surface.minnaert = k->minnaert;
	p->surface.regolith = strcmp(p->kind, "rocky") == 0;
	p->surface.ocean = strcmp(p->kind, "earthlike") == 0;
	p->air.atmosphere_density = k->air_density;
	p->air.atmosphere_whiten = k->air_whiten;
	p->air.haze_depth = 0.025f;
	p->air.earth_air = p->surface.ocean;
}

/* MAPS-planet.txt: "key value" a line, and # comments.  Some of what it says, the planet's rings
 * and the tilt of its pole, are the server's to decide here. */
static void read_planet_file(struct hdr_planet *p)
{
	char path[PATH_MAX + 32], line[256], key[64], value[128];
	float radius = EARTHS_RADIUS_KM, scale_height = 0.0f;
	struct hdr_material *air = &p->air;
	FILE *f;

	snprintf(path, sizeof(path), "%s-planet.txt", p->maps);
	f = fopen(path, "r");
	if (!f)
		return;
	air->atmosphere_density = 0.0f;
	air->haze_depth = 0.0f;
	air->atmosphere_whiten = 0.0f;
	p->surface.cloud_height = 0.0f;
	while (fgets(line, sizeof(line), f)) {
		if (line[0] == '#' || sscanf(line, "%63s %127s", key, value) != 2)
			continue;
		if (strcmp(key, "kind") == 0) {
			struct hdr_material before = *air;

			snprintf(p->kind, sizeof(p->kind), "%.15s", value);
			set_kind(p);
			before.earth_air = air->earth_air;
			*air = before;
		} else if (strcmp(key, "radius_km") == 0) {
			radius = strtof(value, NULL);
		} else if (strcmp(key, "cloud_height") == 0) {
			p->surface.cloud_height = strtof(value, NULL);
		} else if (strcmp(key, "air_density") == 0) {
			air->atmosphere_density = strtof(value, NULL);
		} else if (strcmp(key, "air_haze") == 0) {
			air->haze_depth = strtof(value, NULL);
		} else if (strcmp(key, "air_whiten") == 0) {
			air->atmosphere_whiten = strtof(value, NULL);
		} else if (strcmp(key, "air_haze_tint") == 0) {
			if (sscanf(line, "%*s %f %f %f", &air->haze_tint[0], &air->haze_tint[1],
					&air->haze_tint[2]) != 3)
				memset(air->haze_tint, 0, sizeof(air->haze_tint));
		} else if (strcmp(key, "air_scale_height_km") == 0) {
			scale_height = strtof(value, NULL);
		} else if (strcmp(key, "detail_km") == 0) {
			p->surface.pdetail_scale = strtof(value, NULL);
		}
	}
	fclose(f);
	if (!(air->atmosphere_density > 0.0f))
		air->atmosphere_density = NO_AIR;
	if (!(air->haze_depth > 0.0f))
		air->haze_depth = NO_AIR;
	if (radius > 0.0f)
		air->air_scale_height = scale_height / radius;
	p->surface.pdetail_scale = p->surface.pdetail_scale > 0.0f && radius > 0.0f ?
					radius / p->surface.pdetail_scale : 0.0f;
}

/* A PNG as a face of the cube map bound, premultiplied by its alpha as the game's textures are.
 * Returns 1, or 0 if there is none. */
static int load_png_face(unsigned int face, const char *path, int srgb)
{
	char whynot[256];
	int w, h, alpha;
	char *pixels;

	pixels = png_utils_read_png_image(path, 0, 0, 1, &w, &h, &alpha, whynot, sizeof(whynot));
	if (!pixels)
		return 0;
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glTexImage2D(face, 0, srgb ? GL_SRGB8_ALPHA8 : GL_RGBA8, w, h, 0, alpha ? GL_RGBA : GL_RGB,
			GL_UNSIGNED_BYTE, pixels);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
	free(pixels);
	return 1;
}

/* Six faces, MAPS-WHAT0 to 5, as a cube map, or 0 if they are not all there. */
static unsigned int load_cube(const struct hdr_planet *p, const char *what, int srgb)
{
	/* The game numbers a cube's faces its own way: see load_cubemap_textures(). */
	static const int number[6] = { 1, 3, 4, 5, 0, 2 };
	char path[PATH_MAX + 32];
	int i, levels = 0, pngs = 0;
	GLuint id;

	glGenTextures(1, &id);
	glBindTexture(GL_TEXTURE_CUBE_MAP, id);
	for (i = 0; i < 6; i++) {
		snprintf(path, sizeof(path), "%s-%s%d.ktx2", p->maps, what, number[i]);
		levels = hdr_ktx2_load_face(GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, path, srgb);
		if (levels)
			continue;
		snprintf(path, sizeof(path), "%s-%s%d.png", p->maps, what, number[i]);
		if (!load_png_face(GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, path, srgb))
			break;
		pngs++;
	}
	if (i < 6 || (pngs != 0 && pngs != 6)) {
		if (i > 0)
			fprintf(stderr, "hdr: %s-%s: want six faces, all .ktx2 or all .png\n",
				p->maps, what);
		glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
		glDeleteTextures(1, &id);
		return 0;
	}
	if (pngs)
		glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
	else
		glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAX_LEVEL, levels - 1);
	glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
	glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
	glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
	return id;
}

/* The tiles of close detail, MAPS-detail-MATERIAL-WHAT.png, as a texture array. */
static unsigned int load_tiles(const struct hdr_planet *p, const char *what, int seven)
{
	static const char *const five[] = { "rock", "soil", "ice", "plants", "cloud" };
	static const char *const all[] = { "rock", "soil", "ice", "grass", "forest", "water", "cloud" };
	int i, w, h, alpha, width = 0, n = seven ? 7 : 5;
	char path[PATH_MAX + 64], whynot[256];
	GLuint id;

	glGenTextures(1, &id);
	glBindTexture(GL_TEXTURE_2D_ARRAY, id);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	for (i = 0; i < n; i++) {
		char *pixels;

		snprintf(path, sizeof(path), "%s-detail-%s-%s.png", p->maps, seven ? all[i] : five[i], what);
		pixels = png_utils_read_png_image(path, 0, 0, 0, &w, &h, &alpha, whynot, sizeof(whynot));
		if (!pixels || w != h || (width && w != width)) {
			fprintf(stderr, "hdr: %s: %s\n", path, pixels ? "not the size of the others" : whynot);
			free(pixels);
			break;
		}
		if (!width)
			glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, w, w, n, 0, GL_RGBA,
					GL_UNSIGNED_BYTE, NULL);
		width = w;
		glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, i, w, w, 1, alpha ? GL_RGBA : GL_RGB,
				GL_UNSIGNED_BYTE, pixels);
		free(pixels);
	}
	glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
	if (i == n) {
		glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_REPEAT);
		glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_REPEAT);
		glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
		glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
	}
	glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
	if (i < n) {
		glDeleteTextures(1, &id);
		return 0;
	}
	return id;
}

static void load_maps(struct hdr_planet *p)
{
	struct hdr_material *s = &p->surface;

	s->cloud_height = 0.0016f;	/* Earth's cloud tops, about 10 km up a 6371 km radius */
	read_planet_file(p);
	s->albedo_cube = load_cube(p, "albedo", 1);
	if (!s->albedo_cube) {
		fprintf(stderr, "hdr: no planet maps %s-albedo0 to 5\n", p->maps);
		s->pdetail_scale = 0.0f;
		return;
	}
	s->normal_cube = load_cube(p, "normal", 0);
	s->orm_cube = load_cube(p, "orm", 0);
	s->cloud_cube = load_cube(p, "clouds", 1);
	s->emission_cube = load_cube(p, "emission", 0);
	if (s->pdetail_scale > 0.0f)
		s->pdetail_mask_cube = load_cube(p, "detail", 0);
	if (s->pdetail_mask_cube) {
		s->pdetail_mask2_cube = load_cube(p, "detail2", 0);
		s->pdetail_albedo = load_tiles(p, "albedo", s->pdetail_mask2_cube != 0);
		s->pdetail_normal = load_tiles(p, "normal", s->pdetail_mask2_cube != 0);
	}
}

int hdr_planet_add(const char *kind, const char *maps)
{
	struct hdr_planet *p;

	if (nplanets >= MAX_PLANETS)
		return 0;
	p = &planet[nplanets++];
	memset(p, 0, sizeof(*p));
	snprintf(p->kind, sizeof(p->kind), "%s", kind);
	snprintf(p->maps, sizeof(p->maps), "%s", maps ? maps : "");
	set_kind(p);
	return nplanets;
}

void hdr_planets_forget(void)
{
	int i;

	for (i = 0; i < nplanets; i++) {
		const struct hdr_material *s = &planet[i].surface;
		const GLuint id[] = { s->albedo_cube, s->normal_cube, s->orm_cube, s->cloud_cube,
			s->emission_cube, s->pdetail_mask_cube, s->pdetail_mask2_cube,
			s->pdetail_albedo, s->pdetail_normal };

		if (planet[i].loaded)
			glDeleteTextures(sizeof(id) / sizeof(id[0]), id);	/* it ignores 0s */
	}
	nplanets = 0;
}

static struct hdr_planet *lookup(int number)
{
	struct hdr_planet *p;

	if (number < 1 || number > nplanets)
		return NULL;
	p = &planet[number - 1];
	if (!p->loaded && p->maps[0])
		load_maps(p);
	p->loaded = 1;
	return p;
}

const struct hdr_material *hdr_planet_surface(int number)
{
	struct hdr_planet *p = lookup(number);

	return p ? &p->surface : NULL;
}

const struct hdr_material *hdr_planet_air(int number)
{
	struct hdr_planet *p = lookup(number);

	return p ? &p->air : NULL;
}
