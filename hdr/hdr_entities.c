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
#include <math.h>
#include <time.h>

#include <glad/gl.h>

#include "quat.h"
#include "matrix.h"
#include "mathutils.h"
#include "vertex.h"
#include "triangle.h"
#include "mesh.h"
#include "material.h"
#include "entity.h"
#include "snis_alloc.h"
#include "entity_private.h"
#include "snis_graph.h"
#include "graph_dev.h"
#include "hdr_material.h"
#include "hdr_scene.h"
#include "hdr_renderer.h"
#include "hdr_ktx2.h"
#include "hdr_planets.h"
#include "hdr_models.h"
#include "hdr_shots.h"
#include "hdr_shields.h"
#include "hdr_hull_hits.h"
#include "hdr_hull_leaks.h"
#include "hdr_sparks.h"
#include "hdr_entities.h"

#define MAX_IRRADIANCE_RATIO 4096.0f	/* 64 times nearer than the reference distance */

static float reference_distance = 240000.0f;

void hdr_set_star_reference_distance(float distance)
{
	reference_distance = distance;
}

static float exposure;

void hdr_set_exposure(float stops)
{
	exposure = stops;
}

static char *sky_file;
static unsigned int sky_cubemap;	/* sky_file, loaded; 0 if it is not, or could not be */
static int sky_tried;

void hdr_set_sky_file(const char *ktx2)
{
	if (ktx2 && sky_file && strcmp(ktx2, sky_file) == 0)
		return;
	free(sky_file);
	sky_file = ktx2 ? strdup(ktx2) : NULL;
	sky_tried = 0;
}

static unsigned int sky_to_draw(void)
{
	if (!sky_tried) {
		sky_tried = 1;
		if (sky_cubemap)
			glDeleteTextures(1, &sky_cubemap);
		sky_cubemap = sky_file ? hdr_ktx2_load_cubemap(sky_file) : 0;
	}
	return sky_cubemap ? sky_cubemap : graph_dev_skybox_texture();
}

/* Are the textures this material cannot be drawn without loaded yet? */
static int textures_ready(const struct material *m)
{
	int i, id = 0;

	if (!m)
		return 1;
	switch (m->type) {
	case MATERIAL_TEXTURE_MAPPED:
		return graph_dev_textures_ready((int []) { m->texture_mapped.texture_id,
				m->texture_mapped.emit_texture_id, m->texture_mapped.normalmap_id, -1 });
	case MATERIAL_TEXTURE_MAPPED_UNLIT:
		id = m->texture_mapped_unlit.texture_id;
		break;
	case MATERIAL_TEXTURE_CUBEMAP:
		id = m->texture_cubemap.texture_id;
		break;
	case MATERIAL_TEXTURED_PLANET:
		id = m->textured_planet.texture_id;
		break;
	case MATERIAL_TEXTURED_PLANET_RING:
		id = m->textured_planet_ring.texture_id;
		break;
	case MATERIAL_TEXTURED_PARTICLE:
		id = m->textured_particle.texture_id;
		break;
	case MATERIAL_TEXTURED_SHIELD:
		id = m->textured_shield.texture_id;
		break;
	case MATERIAL_PLANETARY_LIGHTNING:
		id = m->planetary_lightning.texture_id;
		break;
	case MATERIAL_WARP_GATE_EFFECT:
		id = m->warp_gate_effect.texture_id;
		break;
	case MATERIAL_CITY:
		id = m->city.texture_id;
		break;
	case MATERIAL_WRECK:
		id = m->wreck.texture_id;
		break;
	case MATERIAL_PLANETARY_RING_DUST:
		id = m->planetary_ring_dust.texture_id;
		break;
	case MATERIAL_NEBULA:
		for (i = 0; i < MATERIAL_NEBULA_NPLANES; i++)
			if (!graph_dev_texture_ready(m->nebula.texture_id[i]))
				return 0;
		break;
	default:
		break;
	}
	return graph_dev_texture_ready(id);
}

/* What draws a planet's air is also what draws the glow round a ship whose shield is hit. */
static int is_planets_air(const struct entity *e)
{
	return e->parent && e->parent->material_ptr &&
		e->parent->material_ptr->type == MATERIAL_TEXTURED_PLANET;
}

/* That are not made of an entity. */
#define PARTS_DRAWABLES 1024
#define EXTRA_DRAWABLES (HDR_SHOTS_MAX_DRAWABLES + HDR_HULL_HITS_MAX_DRAWABLES + \
				HDR_HULL_LEAKS_MAX_DRAWABLES + HDR_SPARKS_MAX_DRAWABLES)

/* The game's own shield effect, a ball and the glow round it, on something whose shield hdr_shields.c
 * draws: the game gives the ball a variant to say so.  Not when seen from inside, though, as our own is:
 * the ship is not drawn then, nor its shield, and the ball's tint is what tells of the hit. */
static int is_old_shield(const struct entity *e, const struct camera_info *c)
{
	const struct entity *ball = e->parent ? e->parent : e;
	float x = ball->x - c->x, y = ball->y - c->y, z = ball->z - c->z;
	float radius;

	if (!ball->variant || !ball->high_poly || !ball->material_ptr ||
			ball->material_ptr->type != MATERIAL_TEXTURED_SHIELD)
		return 0;
	radius = ball->high_poly->radius * ball->scale.v.x;
	return x * x + y * y + z * z > radius * radius;
}

static void drawable_from_entity(struct hdr_drawable *d, struct entity *e, const struct camera_info *c)
{
	memset(d, 0, sizeof(*d));
	d->m = e->m;
	d->material = e->material_ptr;
	vec3_init(&d->pos, e->x - c->x, e->y - c->y, e->z - c->z);
	d->orientation = e->orientation;
	d->scale = vec3_cwise_max(&e->scale);
	if (e->scale.v.x != e->scale.v.y || e->scale.v.x != e->scale.v.z)
		vec3_mul(&d->nscale, &e->scale, 1.0f / d->scale);
	d->alpha = e->alpha;
	d->in_shade = e->in_shade < 1.0f ? e->in_shade : 1.0f;
	d->emit = e->emit_intensity;
	/* As graph_dev has it: a model with no material is a light grey, or a like shade of one of the
	 * shade colors, and only lines and points are in the entity's own color. */
	d->color = e->m->geometry_mode == MESH_GEOMETRY_TRIANGLES ?
			240 + GRAY + NSHADESOFGRAY * e->shadecolor + 10 : e->color;
	d->shadow_only = !!(e->render_style & RENDER_SHADOWS_ONLY);
	d->no_cast_shadow = e->no_cast_shadow;
	if (!d->material)
		return;
	/* As entity_casts_shadow() has it. */
	if (d->material->billboard_type != MATERIAL_BILLBOARD_TYPE_NONE ||
			(d->material->type != MATERIAL_COLOR &&
			d->material->type != MATERIAL_TEXTURE_MAPPED &&
			d->material->type != MATERIAL_TEXTURE_CUBEMAP &&
			d->material->type != MATERIAL_WRECK))
		d->no_cast_shadow = 1;
	if (d->material->type == MATERIAL_TEXTURED_PLANET)
		d->pbr = hdr_planet_surface(d->material->textured_planet.hdr_planet);
	if (d->material->type == MATERIAL_ATMOSPHERE) {
		if (is_planets_air(e))
			d->pbr = hdr_planet_air(e->parent->material_ptr->textured_planet.hdr_planet);
		else
			d->game_effect = HDR_EFFECT_GAME;
	}
	if (d->material->type == MATERIAL_WRECK) {
		const struct material_wreck *w = &d->material->wreck;

		vec3_init(&d->aux_light_pos, w->aux_light_pos[0] - c->x, w->aux_light_pos[1] - c->y,
				w->aux_light_pos[2] - c->z);
		memcpy(d->aux_light_color, w->aux_light_color, sizeof(d->aux_light_color));
		d->aux_light_wrap = w->aux_light_wrap;
	}
}

/* The star's own radius, from the billboard the game draws it with, whose material says how much of
 * its width is the disc. */
static float star_radius(const struct entity *e)
{
	if (e->material_ptr->sun.disc_radius <= 0.0f)
		return 0.0f;
	/* A square mesh's width is the root of two times its radius, which reaches its corners. */
	return e->material_ptr->sun.disc_radius * M_SQRT2 * e->m->radius * vec3_cwise_max(&e->scale);
}

/* Where to divide the depth range: of three places, the one the fewest large things straddle, so
 * that no seam shows.  render_entities() does the same. */
static float choose_pass_boundary(const struct hdr_scene *s)
{
	static const float at[3] = { 4000.0f, 7000.0f, 10000.0f };
	int cut[3] = { 0, 0, 0 };
	int i, k, best = 0;

	if (s->far_plane / s->near_plane < 10000.0f)
		return 0.0f;
	for (i = 0; i < s->ndrawables; i++) {
		const struct hdr_drawable *d = &s->drawable[i];
		float r = d->m->radius * d->scale, z = vec3_dot(&d->pos, &s->camera_forward);

		/* Neither the small, nor the dust, nor a warp tunnel. */
		if (r < 500.0f || r >= 299999.0f || z < 0.0f || d->shadow_only ||
				d->m->geometry_mode == MESH_GEOMETRY_POINTS)
			continue;
		for (k = 0; k < 3; k++)
			if (fabsf(z - at[k] * s->near_plane) < r)
				cut[k]++;
	}
	for (k = 1; k < 3 && cut[0] > 0; k++)
		if (cut[k] <= cut[best])
			best = k;
	return at[best] * s->near_plane;
}

int hdr_render_entities(struct entity_context *cx)
{
	static struct hdr_scene scene;
	static struct hdr_settings settings = HDR_DEFAULTS;
	static int room;
	static unsigned int last_sky;
	static float last_level;
	struct camera_info *c = &cx->camera;
	struct hdr_target target;
	struct timespec now;
	union vec3 side;
	float nearest_sun = 0.0f, distance;
	int i, rc, n = cx->nnear_to_far_entity_depth;

	if (hdr_renderer_prepare() != 0)
		return -1;

	/* A ship's windows and shield are drawables too, and so are its moving parts. */
	if (3 * n + PARTS_DRAWABLES + EXTRA_DRAWABLES > room) {
		int want = 3 * n + PARTS_DRAWABLES + EXTRA_DRAWABLES;
		struct hdr_drawable *more = realloc(scene.drawable, want * sizeof(*more));

		if (!more)
			return -1;
		scene.drawable = more;
		room = want;
	}
	vec3_init(&scene.light_pos, cx->light.m[0] - c->x, cx->light.m[1] - c->y, cx->light.m[2] - c->z);
	scene.star_radius = 0.0f;
	scene.ndrawables = 0;
	hdr_jets_begin(cx->maxobjs);
	hdr_shots_begin();
	hdr_shields_begin();
	hdr_hull_leaks_begin();
	hdr_sparks_begin(cx->maxobjs);
	for (i = 0; i < n; i++) {
		struct entity *e = &cx->entity_list[cx->near_to_far_entity_depth[i]];
		struct hdr_drawable *d = &scene.drawable[scene.ndrawables], shell;
		int shielded;

		if (is_old_shield(e, c) || hdr_sparks_take(e, cx->near_to_far_entity_depth[i], c))
			continue;
		if (hdr_shots_take(e, cx->near_to_far_entity_depth[i], c))
			continue;
		if (hdr_model_is_limb(e))
			continue;
		drawable_from_entity(d, e, c);
		if (hdr_shots_is_flash(e))
			d->scale *= hdr_shots_flash(scene.ndrawables);
		if (d->material && d->material->type == MATERIAL_SUN) {
			float off = vec3_dist(&d->pos, &scene.light_pos);

			/* A ship's death has one of these too, for its flash. */
			if (star_radius(e) > 0.0f && (scene.star_radius == 0.0f || off < nearest_sun)) {
				nearest_sun = off;
				scene.star_radius = star_radius(e);
			}
			continue;	/* the sky has the star's disc in it */
		}
		hdr_jet_dress(d, cx, e);
		hdr_sparks_dress_debris(d);
		if (!hdr_model_dress(d, e))
			continue;
		hdr_lights_dress(d, cx, e);
		hdr_hull_leaks_ship(d, e);
		shielded = hdr_shield_dress(&shell, d, e);
		if (d->slide || textures_ready(d->material))
			scene.ndrawables++;
		if (hdr_model_glass(&scene.drawable[scene.ndrawables], d))
			scene.ndrawables++;
		/* Leave room for this one's shield, and for those to come */
		scene.ndrawables += hdr_model_parts(&scene.drawable[scene.ndrawables],
				room - EXTRA_DRAWABLES - 3 * (n - i - 1) - 1 - scene.ndrawables, d, cx, e);
		if (shielded)
			scene.drawable[scene.ndrawables++] = shell;
	}

	vec3_init(&scene.camera_pos, 0.0f, 0.0f, 0.0f);
	scene.origin[0] = c->x;
	scene.origin[1] = c->y;
	scene.origin[2] = c->z;
	vec3_init(&scene.camera_forward, c->lx - c->x, c->ly - c->y, c->lz - c->z);
	vec3_normalize_self(&scene.camera_forward);
	vec3_init(&scene.camera_up, c->ux, c->uy, c->uz);
	vec3_cross(&side, &scene.camera_forward, &scene.camera_up);
	vec3_normalize_self(&side);
	vec3_cross(&scene.camera_up, &side, &scene.camera_forward);
	scene.fov = c->angle_of_view;
	scene.near_plane = c->near;
	scene.far_plane = c->far;
	scene.pass_boundary = choose_pass_boundary(&scene);

	distance = vec3_magnitude(&scene.light_pos);
	scene.light_ratio = 1.0f;
	if (reference_distance > 0.0f)
		scene.light_ratio = fminf(reference_distance * reference_distance /
				fmaxf(distance * distance, 1.0f), MAX_IRRADIANCE_RATIO);
	memcpy(scene.star_color, cx->star_color, sizeof(scene.star_color));

	graph_dev_begin_other_renderer(&target.fbo, &target.x, &target.y, &target.width, &target.height);
	hdr_shots_add(&scene, target.width, target.height);
	hdr_hull_hits_add(&scene);
	hdr_hull_leaks_add(&scene);
	hdr_sparks_add(&scene, target.height);
	hdr_models_load_some();
	if (!sky_tried)
		last_sky = 0;	/* a new texture may be given an old one's number */
	scene.sky = sky_to_draw();
	if (scene.sky != last_sky) {
		last_sky = scene.sky;
		last_level = scene.sky ? hdr_sky_level(scene.sky) : 0.0f;
		hdr_renderer_sky_changed();
	}
	scene.sky_level = last_level;
	graph_dev_get_gravitational_lenses(scene.lens_dir, scene.lens_params);
	settings.exposure_compensation = exposure;
	settings.smaa = !graph_dev_antialiases();
	scene.pbr = &settings;
	clock_gettime(CLOCK_MONOTONIC, &now);
	scene.time = fmod(now.tv_sec, 86400.0) + now.tv_nsec * 1.0e-9;
	rc = hdr_renderer_draw(&scene, &target);
	graph_dev_end_other_renderer();
	return rc;
}
