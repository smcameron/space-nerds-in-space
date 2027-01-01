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

/* The physically based HDR renderer.  See hdr_renderer.h for how the game uses it.
 *
 * Everything is drawn as radiance, in nits, into a floating point framebuffer: surfaces
 * metal/roughness under a sun whose illuminance is in lux and whose colour is its
 * temperature's, against a sky whose luminance is set rather than taken as a brightness.
 * Only the last pass turns that into a picture, through a camera's exposure and a filmic
 * curve.  The sky lights surfaces too, through image based lighting baked from it whenever
 * it changes.  The camera meters the light and adapts to it, and the frame is bloomed before
 * the curve, so that the sun's glow is the sun's own light; see meter() and bloom().
 *
 * It owes graph_dev nothing but the textures it loads and the context they share.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <limits.h>
#include <time.h>

#include <SDL.h>
#include <glad/gl.h>

#include "quat.h"
#include "matrix.h"
#include "vec4.h"
#include "mathutils.h"
#include "arraysize.h"
#include "vertex.h"
#include "triangle.h"
#include "mesh.h"
#include "material.h"
#include "star_light.h"
#include "hdr_gl.h"
#include "hdr_scene.h"
#include "hdr_material.h"
#include "hdr_renderer.h"
#include "mesh_slide.h"
#include "hdr_bent_mesh.h"
#include "hdr_blackbody.h"
#include "graph_dev.h"
#include "graph_dev/mesh_cache.h"

/* Position, normal, texture coordinate, tangent with the bitangent's sign, and the vertex's w. */
#define VERTEX_FLOATS 13

/* A mesh as this renderer uploads it, hung on graph_dev's own record of it so that it goes when
 * the mesh does and is made again when the mesh is changed; see mesh_gl(). */
struct gl_mesh {
	GLuint vbo, ibo;
	int nvertices;
	unsigned int generation;
};

static GLuint shared_vao;
static struct hdr_program lit_program, planet_program, sky_program, resolve_program;
/* The game's SMAA (Jimenez et al. 2012), on the tone-mapped frame: edges, blend weights,
 * then each pixel blended with its neighbours by them.  After tone mapping, not before, as
 * a bright edge against black space averaged in linear light still steps. */
static struct hdr_program smaa_edge_program, smaa_blend_program, smaa_neighbour_program;
static struct hdr_program particle_program;	/* laser bolts, as light; pbr_particle */
/* Today's weapons, shield hits and other effects, as light; see pbr_effect.shader. */
static struct hdr_program sprite_program, shield_program, rim_program, streak_program;
static struct hdr_program lightning_program, warpgate_program, city_program;
static struct hdr_program by_normal_program, dust_program, line_program;
static struct hdr_program plume_program;	/* exhaust plumes, the game's, as light */
/* A ship's death, the game's shaders as light; see draw_shrapnel() and its neighbours. */
static struct hdr_program shrapnel_program, particles_program, explosion_program;
/* Its broken pieces: pbr_lit built with WRECK; see pbr_fire.glsl. */
static struct hdr_program wreck_program;
/* One mesh turning into a coarser one: pbr_lit built with LOD_FADE, which leaves out some of the
 * pixels.  A program of its own, as a shader that may discard costs every mesh its early depth. */
static struct hdr_program fade_program;
/* A window's panes: pbr_lit built with GLASS, which has a second output for the light let through. */
static struct hdr_program glass_program;
static struct hdr_program jet_program;	/* the races' own exhausts; pbr_jet */
static struct hdr_program tractor_program;	/* and tractor beams; pbr_tractor */
static struct mesh *jet_box;	/* for either */
static struct hdr_program shell_program;	/* a shield's panels; pbr_shield */
#define SHIELD_UBO_BINDING 0
static GLuint shield_ubo;
static struct hdr_program gate_program;		/* the way through a warp gate; pbr_gate */
static float lod_fade;		/* draw_one()'s u_LodFade; 0 for none */
/* A mesh whose vertices slide together as it shrinks, instead: pbr_lit built with SLIDE. */
static struct hdr_program slide_program, slide_depth_program;
static struct mesh_slide_level *slide_level;	/* what draw_one() draws; NULL for d->m */
static float slide_share;			/* and how far along it is */
/* One laid along a spine that bends: pbr_lit built with BENT. */
static struct hdr_program bent_program, bent_depth_program;
static void bake_fire_luminance(void);
static void bake_blackbody_lut(void);
static GLuint smaa_edge_fbo, smaa_edge_tex, smaa_blend_fbo, smaa_blend_tex;
static GLuint smaa_area_tex, smaa_search_tex, smaa_quad_vao, smaa_quad_vbo;
static struct hdr_program prefilter_program, irradiance_program, brdf_program;
static struct hdr_program meter_program, downsample_program, upsample_program, bloom_sun_program;
static struct hdr_program black_hole_program, clouds_program;
static int bind_transmittance_output(struct hdr_program *p);
static float planet_sky_scale(void);
static struct hdr_program depth_program;
static struct hdr_program atmosphere_program;
static struct hdr_program ring_program;

/* The scene's planetary ring, if it has one, for the shadow it throws; see
 * pbr_ring_shadow.glsl.  Found afresh each frame. */
static const struct hdr_drawable *frame_ring;
static int is_ring(const struct hdr_drawable *d);

/* Display space, after the curve: what SMAA reads. */
static GLuint ldr_fbo, ldr_color;
static struct mesh *sky_mesh;
static unsigned int seen_sky;	/* the sky this frame draws, 0 for none */

/* The frame, and its depth.  It holds radiance already multiplied by the frame's exposure
 * ("pre-exposed", as Frostbite has it): the sun's disc is about 1.6 billion nits, and half
 * floats stop at 65504, so raw nits would overflow at the sun and lose the darks besides.
 * Exposed first, a sunlit hull comes out near 0.5 and the sun near 40,000. */
static GLuint hdr_fbo, hdr_color, hdr_depth;

static int screen_w, screen_h;
static struct mat44 view_matrix, proj_matrix;
static union vec3 eye_pos, light_pos;
/* The part of the camera's range being drawn: the depth buffer has not the precision for all of it
 * at once, so it is drawn in two passes, the far part first, as entity.c does. */
static float pass_near = 1.0f, pass_far = 1.0f;

#define SUN_ANGULAR_RADIUS 0.004652f	/* radians: the Sun from 1 AU */

/* This frame's light, worked out once in begin_frame from the scene's settings. */
static const struct hdr_settings default_settings = HDR_DEFAULTS;
static const struct hdr_settings *settings = &default_settings;
static float sun_illuminance[3];
static float sun_angular_radius;
static union vec3 sun_dir;		/* from the eye, unit */
static float sun_luminance[3];		/* nits at the centre of the disc */
static float exposure;

/* Image based lighting, baked from the sky; see pbr_ibl.shader.  Remade whenever the sky's
 * texture changes.  A sky whose texture is redrawn in place, as the nebula sky's progressive
 * bake is, is not noticed. */
#define PREFILTER_SIZE 256
#define PREFILTER_LEVELS 6	/* roughness 0, 0.2 ... 1, one to a mip */
#define IRRADIANCE_SIZE 32
#define BRDF_LUT_SIZE 128
static GLuint prefiltered, irradiance, brdf_lut, ibl_fbo;
static unsigned int ibl_source;
static float sky_light;		/* nits: what the sky lights things as, see begin_frame() */
static float sky_mean;		/* the sky's mean, in its own units, for the incident meter */

/* The light meter's view of the frame: small, since it only has to find a percentile. */
#define METER_W 160
#define METER_H 90
static GLuint meter_fbo, meter_tex;
static float meter_log[METER_W * METER_H];
static float metered_ev100 = 15.0f, adapted_ev100;
static int adapted;
/* The scene's clock at the last frame, which the exposure adapts by. */
static double last_frame_time = -1.0;
static struct hdr_readout *readout;
static void adapt(float dt);
static void meter_incident(float sun_lux, float reference_lux);
static void make_shadow_map(void);
static double shade_at(const union vec3 *at, const struct hdr_drawable *self);
static const struct hdr_scene *frame_scene;
static float star_radius_world;

/* Cascaded shadow maps, the game's: entity.c's cascade fitting, ported below, and
 * graph_dev_opengl.c's depth pass and csm.shader's sampling, used as they are, with the same
 * sizes and the same defaults.  The shadow takes the sun's light, diffuse and specular; the
 * sky's is the occlusion map's business. */
#define SHADOW_MAP_SIZE 4096
#define MAX_CASCADES 6
#define PCF_MAX_RADIUS 3
#define CSM_DEFINES "#define USE_CSM 1\n#define MAX_SHADOW_CASCADES 6\n" \
	"#define SHADOW_MAP_SIZE textureSize(u_ShadowMap, 0).x\n#define CSM_PCF_MAX_RADIUS 3\n"
/* As the settings last asked for them; see make_shadow_map(). */
static int shadow_size = SHADOW_MAP_SIZE, shadow_depth;
static const GLenum shadow_format[] = { GL_DEPTH_COMPONENT24, GL_DEPTH_COMPONENT16,
	GL_DEPTH_COMPONENT32F };
static GLuint shadow_fbo, shadow_tex;
static const struct {
	int enabled;
	int debug_mode;			/* 0 off, 1 shadow factor, 2 cascade index */
	float max_distance;		/* how far from the camera shadows are drawn at all */
	int num_cascades;
	float split_lambda;		/* 1 purely logarithmic, 0 purely uniform */
	float bias_slope, bias_units;	/* depth bias, in polygon-offset units */
	float normal_offset;		/* along the surface normal, in world units */
	int pcf_radius;			/* percentage-closer filtering, in texels */
	float blend;			/* width of the band that hides a cascade seam */
} shadow = {
	.enabled = 1,
	.max_distance = 14000.0f,
	.num_cascades = 6,
	.split_lambda = 1.0f,
	.bias_slope = 2.0f,
	.bias_units = 4.0f,
	.normal_offset = 1.5f,
	.pcf_radius = 1,
	.blend = 0.2f,
};
static int ncascades;
static struct mat44d cascade_w2l[MAX_CASCADES];
static double cascade_texel_size(const struct mat44d *w2l);
static int is_translucent(const struct hdr_drawable *d);
static float cascade_far[MAX_CASCADES];
static union vec3 camera_fwd, camera_up;
static float camera_fov, camera_near, camera_far;

/* The bloom chain: half the frame, a quarter, and so on.
 *
 * What it adds up to is the lens's point spread function, and its shape matters as much as
 * its amount.  Summed at equal weight, every octave of width carries the same light, so a
 * blur half the frame across holds as much as the halo hugging the source; against a black
 * sky, a light a million times mid grey then washes out the whole frame.  A lens's glare
 * falls away much faster -- its tail goes as the inverse cube of the angle or so, which is
 * about half the light in each octave wider (Spencer et al. 1995).  So each level is
 * weighted half the one inside it: most of the glare stays close round what makes it.
 *
 * It covers more than the frame, by BLOOM_MARGIN of it on every side, so that the sun's glow
 * does not go out, all at once, as the sun leaves the picture. */
#define BLOOM_LEVELS 7
#define BLOOM_OCTAVE_WEIGHT 0.5f
#define BLOOM_MARGIN 0.25f
static GLuint bloom_fbo[BLOOM_LEVELS], bloom_tex[BLOOM_LEVELS];
static int bloom_w[BLOOM_LEVELS], bloom_h[BLOOM_LEVELS];
static int bloom_margin_x, bloom_margin_y;	/* texels of the first level */

/* The game's particle animations, laid out as mesh_cache.c does: each line of the mesh is one
 * particle's flight, from its start to its end, and becomes a camera-facing quad of four vertices
 * that carry both ends, its tint, its additivity and opacity and its time offset. */
struct particle_vertex {
	GLubyte multi_one[4];		/* texture u, v, time offset */
	union vec3 start_position;
	GLubyte start_tint_color[3];
	GLubyte start_apm[2];		/* additivity, opacity */
	union vec3 end_position;
	GLubyte end_tint_color[3];
	GLubyte end_apm[2];
};

static void upload_particles(struct gl_mesh *g, const struct mesh *m)
{
	struct particle_vertex *v;
	GLuint *idx;
	int i, n = m->nvertices / 2, k;

	g->nvertices = 0;
	v = calloc(n * 4 + 1, sizeof(*v));
	idx = calloc(n * 6 + 1, sizeof(*idx));
	if (!v || !idx) {
		free(v);
		free(idx);
		return;
	}
	for (i = 0; i < n; i++) {
		const struct mesh_line *l = &m->l[i];
		static const GLubyte corner[4][2] = { { 0, 0 }, { 255, 0 }, { 255, 255 }, { 0, 255 } };
		GLubyte tint[3] = { (int) (l->tint_color.red * 255) & 255,
				(int) (l->tint_color.green * 255) & 255,
				(int) (l->tint_color.blue * 255) & 255 };
		GLubyte apm[2] = { (int) (l->additivity * 255) & 255, (int) (l->opacity * 255) & 255 };

		for (k = 0; k < 4; k++) {
			struct particle_vertex *q = &v[i * 4 + k];

			q->multi_one[0] = corner[k][0];
			q->multi_one[1] = corner[k][1];
			q->multi_one[2] = (int) (l->time_offset * 255) & 255;
			vec3_init(&q->start_position, m->v[i * 2].x, m->v[i * 2].y, m->v[i * 2].z);
			vec3_init(&q->end_position, m->v[i * 2 + 1].x, m->v[i * 2 + 1].y,
					m->v[i * 2 + 1].z);
			memcpy(q->start_tint_color, tint, 3);
			memcpy(q->end_tint_color, tint, 3);
			memcpy(q->start_apm, apm, 2);
			memcpy(q->end_apm, apm, 2);
		}
		idx[i * 6 + 0] = i * 4 + 0;
		idx[i * 6 + 1] = i * 4 + 1;
		idx[i * 6 + 2] = i * 4 + 3;
		idx[i * 6 + 3] = i * 4 + 1;
		idx[i * 6 + 4] = i * 4 + 2;
		idx[i * 6 + 5] = i * 4 + 3;
	}
	if (!g->ibo)
		glGenBuffers(1, &g->ibo);
	glBindBuffer(GL_ARRAY_BUFFER, g->vbo);
	glBufferData(GL_ARRAY_BUFFER, n * 4 * sizeof(*v), v, GL_STATIC_DRAW);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g->ibo);
	glBufferData(GL_ELEMENT_ARRAY_BUFFER, n * 6 * sizeof(*idx), idx, GL_STATIC_DRAW);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	g->nvertices = n * 6;
	free(v);
	free(idx);
}

/* Lines and points: a position and a colour each. */
static void upload_lines(struct gl_mesh *g, const struct mesh *m)
{
	int i, n = 0, npoints = m->geometry_mode == MESH_GEOMETRY_LINES ? 0 : m->nvertices;
	float *data;

	g->nvertices = 0;
	/* A strip is a line from each vertex to the next, start to end. */
	for (i = 0; !npoints && i < m->nlines; i++)
		n += m->l[i].flag & MESH_LINE_STRIP ? 2 * (int) (m->l[i].end - m->l[i].start) : 2;
	n += npoints;
	data = malloc((n + 1) * 3 * sizeof(*data));
	if (!data)
		return;
	n = 0;
	for (i = 0; i < npoints; i++) {
		data[n++] = m->v[i].x;
		data[n++] = m->v[i].y;
		data[n++] = m->v[i].z;
	}
	for (i = 0; !npoints && i < m->nlines; i++) {
		const struct vertex *v = m->l[i].start, *end = m->l[i].end;

		do {
			const struct vertex *next = m->l[i].flag & MESH_LINE_STRIP ? v + 1 : end;

			data[n++] = v->x;
			data[n++] = v->y;
			data[n++] = v->z;
			data[n++] = next->x;
			data[n++] = next->y;
			data[n++] = next->z;
			v = next;
		} while (v < end);
	}
	glBindBuffer(GL_ARRAY_BUFFER, g->vbo);
	glBufferData(GL_ARRAY_BUFFER, n * sizeof(*data), data, GL_DYNAMIC_DRAW);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	g->nvertices = n / 3;
	free(data);
}

static struct gl_mesh *mesh_gl(struct mesh *m)
{
	struct mesh_gl_info *info = m->graph_ptr;
	struct gl_mesh *g;
	float *data;
	int i, n;

	if (!info) {
		mesh_graph_dev_init(m);
		info = m->graph_ptr;
	}
	g = info->hdr;
	if (g && g->generation == info->generation)
		return g;
	if (!g) {
		g = calloc(1, sizeof(*g));
		glGenBuffers(1, &g->vbo);
		info->hdr = g;
	}
	g->generation = info->generation;
	if (m->geometry_mode == MESH_GEOMETRY_PARTICLE_ANIMATION) {
		upload_particles(g, m);
		return g;
	}
	if (m->geometry_mode != MESH_GEOMETRY_TRIANGLES) {
		upload_lines(g, m);
		return g;
	}
	n = m->ntriangles * 3;
	g->nvertices = n;
	data = malloc((size_t) n * VERTEX_FLOATS * sizeof(*data));
	for (i = 0; i < m->ntriangles; i++) {
		int v;

		for (v = 0; v < 3; v++) {
			float *d = &data[(i * 3 + v) * VERTEX_FLOATS];
			const struct vertex *nv = &m->t[i].vnormal[v];
			const struct vertex *tv = &m->t[i].vtangent[v];
			const struct vertex *bv = &m->t[i].vbitangent[v];

			d[0] = m->t[i].v[v]->x;
			d[1] = m->t[i].v[v]->y;
			d[2] = m->t[i].v[v]->z;
			d[3] = m->t[i].vnormal[v].x;
			d[4] = m->t[i].vnormal[v].y;
			d[5] = m->t[i].vnormal[v].z;
			d[6] = m->tex ? m->tex[i * 3 + v].u : 0.0f;
			d[7] = m->tex ? m->tex[i * 3 + v].v : 0.0f;
			/* The tangent, and in w which way the bitangent runs: mesh.c keeps the
			 * bitangent itself, as MikkTSpace's sign times n x t. */
			d[8] = tv->x;
			d[9] = tv->y;
			d[10] = tv->z;
			d[11] = (nv->y * tv->z - nv->z * tv->y) * bv->x +
				(nv->z * tv->x - nv->x * tv->z) * bv->y +
				(nv->x * tv->y - nv->y * tv->x) * bv->z < 0.0f ? -1.0f : 1.0f;
			/* The vertex's w, which only a ship's death uses: a broken piece's
			 * distance to its torn edge, a particle's kind and seed.  See
			 * mesh_fracture.h and particle_batch.h. */
			d[12] = m->t[i].v[v]->w;
		}
	}
	glBindBuffer(GL_ARRAY_BUFFER, g->vbo);
	glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr) n * VERTEX_FLOATS * sizeof(*data), data,
			info->generation > 1 ? GL_STREAM_DRAW : GL_STATIC_DRAW);
	free(data);
	return g;
}

/* Bitmask of vertex attribute arrays currently enabled on shared_vao. */
static unsigned long long shared_vao_attribs;

static void reset_shared_attribs(void)
{
	unsigned long long mask = shared_vao_attribs;
	GLuint slot = 0;

	while (mask) {
		if (mask & 1ULL)
			glDisableVertexAttribArray(slot);
		mask >>= 1;
		slot++;
	}
	shared_vao_attribs = 0;
}

static void enable_shared_attrib(GLint loc)
{
	glEnableVertexAttribArray((GLuint) loc);
	if (loc >= 0 && loc < (GLint) (sizeof(shared_vao_attribs) * CHAR_BIT))
		shared_vao_attribs |= 1ULL << (unsigned int) loc;
}

/* Arrays this program does not use are disabled, so that none is left
 * pointing at the last mesh's smaller buffer.  See bind_attributes() there. */
static void bind_attributes(const struct hdr_program *p, const struct gl_mesh *g)
{
	GLint pos = glGetAttribLocation(p->id, "a_Position");
	GLint normal = glGetAttribLocation(p->id, "a_Normal");
	GLint uv = glGetAttribLocation(p->id, "a_TexCoord");
	GLint tangent = glGetAttribLocation(p->id, "a_Tangent");
	GLint edge = glGetAttribLocation(p->id, "a_Edge");

	reset_shared_attribs();
	glBindBuffer(GL_ARRAY_BUFFER, g->vbo);
	if (pos >= 0) {
		enable_shared_attrib(pos);
		glVertexAttribPointer((GLuint) pos, 3, GL_FLOAT, GL_FALSE, VERTEX_FLOATS * sizeof(float),
					(void *) 0);
	}
	if (normal >= 0) {
		enable_shared_attrib(normal);
		glVertexAttribPointer((GLuint) normal, 3, GL_FLOAT, GL_FALSE, VERTEX_FLOATS * sizeof(float),
					(void *) (3 * sizeof(float)));
	}
	if (uv >= 0) {
		enable_shared_attrib(uv);
		glVertexAttribPointer((GLuint) uv, 2, GL_FLOAT, GL_FALSE, VERTEX_FLOATS * sizeof(float),
					(void *) (6 * sizeof(float)));
	}
	if (tangent >= 0) {
		enable_shared_attrib(tangent);
		glVertexAttribPointer((GLuint) tangent, 4, GL_FLOAT, GL_FALSE,
					VERTEX_FLOATS * sizeof(float), (void *) (8 * sizeof(float)));
	}
	if (edge >= 0) {
		enable_shared_attrib(edge);
		glVertexAttribPointer((GLuint) edge, 1, GL_FLOAT, GL_FALSE,
					VERTEX_FLOATS * sizeof(float), (void *) (12 * sizeof(float)));
	}
}

/* A sliding mesh's arrays, for a program that may use only some of them.  Uploaded when first
 * seen; the level keeps the buffers. */
static void bind_slide(const struct hdr_program *p, struct mesh_slide_level *l)
{
	static const struct {
		const char *name;
		int count;
		GLenum type;
		size_t offset;
	} array[] = {
		{ "a_Position", 3, GL_FLOAT, offsetof(struct mesh_slide_vertex, pos) },
		{ "a_Position2", 3, GL_FLOAT, offsetof(struct mesh_slide_vertex, pos2) },
		{ "a_TexCoord", 2, GL_FLOAT, offsetof(struct mesh_slide_vertex, uv) },
		{ "a_TexCoord2", 2, GL_FLOAT, offsetof(struct mesh_slide_vertex, uv2) },
		{ "a_Normal", 3, GL_SHORT, offsetof(struct mesh_slide_vertex, normal) },
		{ "a_Normal2", 3, GL_SHORT, offsetof(struct mesh_slide_vertex, normal2) },
		{ "a_Tangent", 4, GL_SHORT, offsetof(struct mesh_slide_vertex, tangent) },
		{ "a_Tangent2", 4, GL_SHORT, offsetof(struct mesh_slide_vertex, tangent2) },
	};
	unsigned int i;

	reset_shared_attribs();
	if (!l->buffer[0]) {
		glGenBuffers(2, l->buffer);
		glBindBuffer(GL_ARRAY_BUFFER, l->buffer[0]);
		glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr) l->nvertices * sizeof(*l->v), l->v,
				GL_STATIC_DRAW);
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, l->buffer[1]);
		glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr) l->nindices * sizeof(*l->index),
				l->index, GL_STATIC_DRAW);
	}
	glBindBuffer(GL_ARRAY_BUFFER, l->buffer[0]);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, l->buffer[1]);
	for (i = 0; i < ARRAYSIZE(array); i++) {
		GLint at = glGetAttribLocation(p->id, array[i].name);

		if (at < 0)
			continue;
		enable_shared_attrib(at);
		glVertexAttribPointer((GLuint) at, array[i].count, array[i].type, GL_TRUE,
				sizeof(struct mesh_slide_vertex), (void *) array[i].offset);
	}
}

/* The same for one that bends, and how it is bent. */
static void bind_bent(struct hdr_program *p, const struct hdr_bend *b, struct hdr_bent_level *l)
{
	static const struct {
		const char *name;
		int count;
		GLenum type;
		size_t offset;
	} array[] = {
		{ "a_Position", 3, GL_FLOAT, offsetof(struct hdr_bent_vertex, pos[0]) },
		{ "a_Position2", 3, GL_FLOAT, offsetof(struct hdr_bent_vertex, pos[1]) },
		{ "a_Position3", 3, GL_FLOAT, offsetof(struct hdr_bent_vertex, pos[2]) },
		{ "a_TexCoord", 2, GL_FLOAT, offsetof(struct hdr_bent_vertex, uv) },
		{ "a_Normal", 3, GL_SHORT, offsetof(struct hdr_bent_vertex, normal[0]) },
		{ "a_Normal2", 3, GL_SHORT, offsetof(struct hdr_bent_vertex, normal[1]) },
		{ "a_Normal3", 3, GL_SHORT, offsetof(struct hdr_bent_vertex, normal[2]) },
		{ "a_Tangent", 4, GL_SHORT, offsetof(struct hdr_bent_vertex, tangent[0]) },
		{ "a_Tangent2", 4, GL_SHORT, offsetof(struct hdr_bent_vertex, tangent[1]) },
		{ "a_Tangent3", 4, GL_SHORT, offsetof(struct hdr_bent_vertex, tangent[2]) },
	};
	unsigned int i;

	reset_shared_attribs();
	if (!l->buffer[0]) {
		glGenBuffers(2, l->buffer);
		glBindBuffer(GL_ARRAY_BUFFER, l->buffer[0]);
		glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr) l->nvertices * sizeof(*l->v), l->v,
				GL_STATIC_DRAW);
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, l->buffer[1]);
		glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr) l->nindices * sizeof(*l->index),
				l->index, GL_STATIC_DRAW);
	}
	glBindBuffer(GL_ARRAY_BUFFER, l->buffer[0]);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, l->buffer[1]);
	for (i = 0; i < ARRAYSIZE(array); i++) {
		GLint at = glGetAttribLocation(p->id, array[i].name);

		if (at < 0)
			continue;
		enable_shared_attrib(at);
		glVertexAttribPointer((GLuint) at, array[i].count, array[i].type, GL_TRUE,
				sizeof(struct hdr_bent_vertex), (void *) array[i].offset);
	}
	glUniform3fv(hdr_uniform(p, "u_Shape"), 1, b->shape);
	glUniform1f(hdr_uniform(p, "u_SpineLength"), b->mesh->length);
	glUniform3fv(hdr_uniform(p, "u_Spine"), HDR_BENT_FRAMES, &b->spine[0][0]);
	glUniform3fv(hdr_uniform(p, "u_Ahead"), HDR_BENT_FRAMES, &b->ahead[0][0]);
	glUniform3fv(hdr_uniform(p, "u_Back"), HDR_BENT_FRAMES, &b->back[0][0]);
}

static GLuint make_target(GLuint *fbo, GLenum format, int width, int height)
{
	GLuint t;

	glGenTextures(1, &t);
	glBindTexture(GL_TEXTURE_2D, t);
	glTexImage2D(GL_TEXTURE_2D, 0, format, width, height, 0, GL_RGBA, GL_FLOAT, NULL);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glGenFramebuffers(1, fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, *fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	return t;
}

static void make_bloom_chain(int width, int height)
{
	int i;

	bloom_margin_x = (int) (BLOOM_MARGIN * width / 2);
	bloom_margin_y = (int) (BLOOM_MARGIN * height / 2);
	width = 2 * (width / 2 + 2 * bloom_margin_x);
	height = 2 * (height / 2 + 2 * bloom_margin_y);
	for (i = 0; i < BLOOM_LEVELS; i++) {
		if (bloom_fbo[i]) {
			glDeleteFramebuffers(1, &bloom_fbo[i]);
			glDeleteTextures(1, &bloom_tex[i]);
		}
		bloom_w[i] = width >> (i + 1) > 1 ? width >> (i + 1) : 1;
		bloom_h[i] = height >> (i + 1) > 1 ? height >> (i + 1) : 1;
		bloom_tex[i] = make_target(&bloom_fbo[i], GL_RGBA16F, bloom_w[i], bloom_h[i]);
	}
}

/* The frame's own framebuffer: half floats for colour, which holds luminance from the
 * starlit dark to the sun's disc without clipping, and a depth buffer. */
static int make_hdr_target(int width, int height)
{
	if (hdr_fbo) {
		glDeleteFramebuffers(1, &hdr_fbo);
		glDeleteTextures(1, &hdr_color);
		glDeleteRenderbuffers(1, &hdr_depth);
	}
	glGenTextures(1, &hdr_color);
	glBindTexture(GL_TEXTURE_2D, hdr_color);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, width, height, 0, GL_RGBA, GL_FLOAT, NULL);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	/* Black past its edges, for the bloom's margin. */
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
	glGenRenderbuffers(1, &hdr_depth);
	glBindRenderbuffer(GL_RENDERBUFFER, hdr_depth);
	glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
	glGenFramebuffers(1, &hdr_fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, hdr_fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, hdr_color, 0);
	glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, hdr_depth);
	if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
		fprintf(stderr, "hdr_renderer: the HDR framebuffer is incomplete\n");
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		return -1;
	}
	if (ldr_fbo) {
		glDeleteFramebuffers(1, &ldr_fbo);
		glDeleteTextures(1, &ldr_color);
	}
	glGenTextures(1, &ldr_color);
	glBindTexture(GL_TEXTURE_2D, ldr_color);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glGenFramebuffers(1, &ldr_fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, ldr_fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ldr_color, 0);
	glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, hdr_depth);
	if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
		fprintf(stderr, "hdr_renderer: the display framebuffer is incomplete\n");
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		return -1;
	}
	/* SMAA reads the display frame with bilinear fetches. */
	glBindTexture(GL_TEXTURE_2D, ldr_color);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	if (smaa_edge_fbo) {
		glDeleteFramebuffers(1, &smaa_edge_fbo);
		glDeleteTextures(1, &smaa_edge_tex);
		glDeleteFramebuffers(1, &smaa_blend_fbo);
		glDeleteTextures(1, &smaa_blend_tex);
	}
	smaa_edge_tex = make_target(&smaa_edge_fbo, GL_RGBA8, width, height);
	smaa_blend_tex = make_target(&smaa_blend_fbo, GL_RGBA8, width, height);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	return 0;
}

/* SMAA's two lookup tables, as the game makes them (graph_dev_opengl.c), and the quad its
 * shaders draw: they take a position and a texture coordinate, as the game's full-screen
 * effects give them, not a triangle made up out of gl_VertexID. */
static int smaa_init(void)
{
	static const float quad[] = {
		-1, -1, 0, 1, 0, 0,	1, -1, 0, 1, 1, 0,	1, 1, 0, 1, 1, 1,
		-1, -1, 0, 1, 0, 0,	1, 1, 0, 1, 1, 1,	-1, 1, 0, 1, 0, 1,
	};
	struct hdr_program *p[3] = { &smaa_edge_program, &smaa_blend_program,
					&smaa_neighbour_program };
	int i;

	if (hdr_program_load(&smaa_edge_program, "smaa-edge", "smaa-high.shader SMAA.hlsl", "") ||
	    hdr_program_load(&smaa_blend_program, "smaa-blend", "smaa-high.shader SMAA.hlsl", "") ||
	    hdr_program_load(&smaa_neighbour_program, "smaa-neighborhood",
				"smaa-high.shader SMAA.hlsl", ""))
		return -1;
#include "smaa/gl3/AreaTex.h"
	glGenTextures(1, &smaa_area_tex);
	glBindTexture(GL_TEXTURE_2D, smaa_area_tex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RG8, AREATEX_WIDTH, AREATEX_HEIGHT, 0, GL_RG,
			GL_UNSIGNED_BYTE, areaTexBytes);
#include "smaa/gl3/SearchTex.h"
	glGenTextures(1, &smaa_search_tex);
	glBindTexture(GL_TEXTURE_2D, smaa_search_tex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, 0, GL_RED,
			GL_UNSIGNED_BYTE, searchTexBytes);

	glGenVertexArrays(1, &smaa_quad_vao);
	glGenBuffers(1, &smaa_quad_vbo);
	glBindVertexArray(smaa_quad_vao);
	glBindBuffer(GL_ARRAY_BUFFER, smaa_quad_vbo);
	glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
	for (i = 0; i < 3; i++) {
		glBindAttribLocation(p[i]->id, 0, "a_Position");
		glBindAttribLocation(p[i]->id, 1, "a_TexCoord");
		glLinkProgram(p[i]->id);
	}
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void *) 0);
	glEnableVertexAttribArray(1);
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 6 * sizeof(float),
				(void *) (4 * sizeof(float)));
	glBindVertexArray(0);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	return 0;
}

/* One SMAA pass: prog over the quad into fbo, reading t0..t2 on units 0..2. */
static void smaa_pass(struct hdr_program *prog, GLuint fbo, int x, int y, const char *n0, GLuint t0,
			const char *n1, GLuint t1, const char *n2, GLuint t2)
{
	static const float identity[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

	glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	glViewport(x, y, screen_w, screen_h);
	if (prog != &smaa_neighbour_program) {
		glClearColor(0, 0, 0, 0);
		glClear(GL_COLOR_BUFFER_BIT);
	}
	glUseProgram(prog->id);
	glUniformMatrix4fv(hdr_uniform(prog, "u_MVPMatrix"), 1, GL_FALSE, identity);
	glUniform4f(hdr_uniform(prog, "u_Viewport"), 1.0f / screen_w, 1.0f / screen_h,
			(float) screen_w, (float) screen_h);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, t0);
	glUniform1i(hdr_uniform(prog, n0), 0);
	if (n1) {
		glActiveTexture(GL_TEXTURE1);
		glBindTexture(GL_TEXTURE_2D, t1);
		glUniform1i(hdr_uniform(prog, n1), 1);
	}
	if (n2) {
		glActiveTexture(GL_TEXTURE2);
		glBindTexture(GL_TEXTURE_2D, t2);
		glUniform1i(hdr_uniform(prog, n2), 2);
	}
	glBindVertexArray(smaa_quad_vao);
	glDrawArrays(GL_TRIANGLES, 0, 6);
	glBindVertexArray(0);
	glActiveTexture(GL_TEXTURE0);
}

#define STRING_(x) #x
#define STRING(x) STRING_(x)
#define SHIELD_DEFINES "#define MAX_PANELS " STRING(HDR_SHIELD_MAX_PANELS) "\n" \
			"#define MAX_HITS " STRING(HDR_SHIELD_MAX_HITS) "\n" \
			"#define MAX_MOVED " STRING(HDR_SHIELD_MAX_MOVED) "\n"

/* Matches layout(std140) uniform ShieldPanels in pbr_shield.shader:
 * all three arrays are vec4[], so std140 stride and alignment are 16 bytes with no padding. */
struct shield_ubo {
	float idle[HDR_SHIELD_MAX_PANELS];
	float panel[HDR_SHIELD_MAX_PANELS];
	float move[HDR_SHIELD_MAX_MOVED][3][4];
};

static void bind_shield_ubo(const struct hdr_program *p)
{
	GLuint block = glGetUniformBlockIndex(p->id, "ShieldPanels");

	if (block != GL_INVALID_INDEX)
		glUniformBlockBinding(p->id, block, SHIELD_UBO_BINDING);
}

#define BENT_DEFINES "#define BENT 1\n#define BENT_FRAMES " STRING(HDR_BENT_FRAMES) "\n"

static int load_programs(void)
{
	{
		GLint units = 0;

		glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &units);
		if (units < 23)
			fprintf(stderr, "hdr_renderer: %d fragment texture units, short of the 23 needed\n",
				(int) units);
	}
	if (hdr_program_load(&lit_program, "pbr_lit",
			"csm.shader pbr_ring_shadow.glsl pbr_sun_transmittance.glsl",
				CSM_DEFINES) != 0)
		return -1;
	if (hdr_program_load(&planet_program, "pbr_lit",
			"csm.shader pbr_ring_shadow.glsl pbr_sun_transmittance.glsl",
				CSM_DEFINES "#define PLANET 1\n") != 0)
		return -1;
	if (hdr_program_load(&wreck_program, "pbr_lit",
			"csm.shader pbr_ring_shadow.glsl pbr_sun_transmittance.glsl pbr_fire.glsl",
				CSM_DEFINES "#define WRECK 1\n") != 0)
		return -1;
	if (hdr_program_load(&fade_program, "pbr_lit",
			"csm.shader pbr_ring_shadow.glsl pbr_sun_transmittance.glsl",
				CSM_DEFINES "#define LOD_FADE 1\n") != 0)
		return -1;
	if (hdr_program_load(&glass_program, "pbr_lit",
			"csm.shader pbr_ring_shadow.glsl pbr_sun_transmittance.glsl",
				CSM_DEFINES "#define GLASS 1\n") != 0 ||
			bind_transmittance_output(&glass_program) != 0)
		return -1;
	if (hdr_program_load(&slide_program, "pbr_lit",
			"csm.shader pbr_ring_shadow.glsl pbr_sun_transmittance.glsl",
				CSM_DEFINES "#define SLIDE 1\n") != 0 ||
	    hdr_program_load(&slide_depth_program, "pbr_slide_depth", NULL, "") != 0)
		return -1;
	if (hdr_program_load(&bent_program, "pbr_lit",
			"csm.shader pbr_ring_shadow.glsl pbr_sun_transmittance.glsl pbr_bend.glsl",
				CSM_DEFINES BENT_DEFINES) != 0 ||
	    hdr_program_load(&bent_depth_program, "pbr_slide_depth", "pbr_bend.glsl", BENT_DEFINES) != 0)
		return -1;
	if (hdr_program_load_pair(&depth_program, "csm_depth.vert", "csm_depth.frag", NULL, "") != 0)
		return -1;
	if (hdr_program_load(&sky_program, "pbr_sky", NULL, GRAVITATIONAL_LENS_HEADER) != 0)
		return -1;
	if (hdr_program_load(&resolve_program, "pbr_resolve", NULL, "") != 0)
		return -1;
	if (hdr_program_load(&atmosphere_program, "pbr_atmosphere", "pbr_ring_shadow.glsl", "") != 0 ||
			bind_transmittance_output(&atmosphere_program) != 0)
		return -1;
	if (hdr_program_load(&black_hole_program, "pbr_black_hole", NULL, "") != 0)
		return -1;
	if (hdr_program_load(&clouds_program, "pbr_clouds", "pbr_sun_transmittance.glsl", "") != 0)
		return -1;
	if (hdr_program_load(&ring_program, "pbr_ring", NULL, "") != 0)
		return -1;
	if (smaa_init() != 0)
		return -1;
	if (hdr_program_load(&jet_program, "pbr_jet", NULL, "") != 0 ||
	    hdr_program_load(&tractor_program, "pbr_tractor", NULL, "") != 0)
		return -1;
	jet_box = mesh_unit_cube(1);
	if (!jet_box)
		return -1;
	if (hdr_program_load(&gate_program, "pbr_gate", NULL, "") != 0)
		return -1;
	if (hdr_program_load(&shell_program, "pbr_shield", NULL, SHIELD_DEFINES) != 0)
		return -1;
	bind_shield_ubo(&shell_program);
	if (hdr_program_load(&particle_program, "pbr_particle", NULL, "") != 0)
		return -1;
	if (hdr_program_load(&sprite_program, "pbr_effect", NULL, "") != 0 ||
	    hdr_program_load(&shield_program, "pbr_effect", NULL, "#define SHIELD 1\n") != 0 ||
	    hdr_program_load(&rim_program, "pbr_effect", NULL, "#define RIM 1\n") != 0 ||
	    hdr_program_load(&lightning_program, "pbr_effect", NULL, "#define LIGHTNING 1\n") != 0 ||
	    hdr_program_load(&warpgate_program, "pbr_effect", NULL, "#define WARPGATE 1\n") != 0 ||
	    hdr_program_load(&streak_program, "pbr_effect", NULL, "#define BEAM 1\n") != 0 ||
	    hdr_program_load(&city_program, "pbr_effect", NULL, "#define CITY 1\n") != 0)
		return -1;
	if (hdr_program_load(&by_normal_program, "pbr_effect", NULL, "#define BY_NORMAL 1\n") != 0 ||
	    hdr_program_load(&line_program, "pbr_line", NULL, "") != 0 ||
	    hdr_program_load(&dust_program, "planetary-ring-dust", "pbr_emission.glsl",
				"#define NO_FIRE 1\n") != 0)
		return -1;
	/* The game's exhaust plume shader, verbatim, with pbr_emission.glsl in place of the
	 * filmic.glsl graph_dev gives it: the same plume, as radiance. */
	if (hdr_program_load_pair(&plume_program, "exhaust-plume.vert", "exhaust-plume.frag",
					"pbr_fire.glsl pbr_emission.glsl", "") != 0)
		return -1;
	/* The game's ship death shaders, likewise verbatim through pbr_emission.glsl. */
	if (hdr_program_load(&shrapnel_program, "shrapnel", "pbr_fire.glsl pbr_emission.glsl",
				"") != 0 ||
	    hdr_program_load(&particles_program, "particles", "pbr_fire.glsl pbr_emission.glsl",
				"") != 0 ||
	    hdr_program_load(&explosion_program, "explosion", "pbr_fire.glsl pbr_emission.glsl",
				"") != 0)
		return -1;
	bake_fire_luminance();
	bake_blackbody_lut();
	if (hdr_program_load(&prefilter_program, "pbr_ibl", NULL, "#define PREFILTER\n") != 0)
		return -1;
	if (hdr_program_load(&irradiance_program, "pbr_ibl", NULL, "#define IRRADIANCE\n") != 0)
		return -1;
	if (hdr_program_load(&brdf_program, "pbr_ibl", NULL, "#define BRDF_LUT\n") != 0)
		return -1;
	if (hdr_program_load(&meter_program, "pbr_meter", NULL, "") != 0)
		return -1;
	if (hdr_program_load(&downsample_program, "pbr_bloom", NULL, "#define DOWNSAMPLE\n") != 0)
		return -1;
	if (hdr_program_load(&upsample_program, "pbr_bloom", NULL, "#define UPSAMPLE\n") != 0)
		return -1;
	if (hdr_program_load(&bloom_sun_program, "pbr_bloom", NULL, "#define SUN\n") != 0)
		return -1;
	sky_mesh = mesh_unit_cube(1);
	glGenVertexArrays(1, &shared_vao);
	glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
	meter_tex = make_target(&meter_fbo, GL_R32F, METER_W, METER_H);
	make_shadow_map();
	return 0;
}

static int resize(int width, int height)
{
	if (width == screen_w && height == screen_h)
		return 0;
	make_bloom_chain(width, height);
	if (make_hdr_target(width, height) != 0) {
		screen_w = 0;
		screen_h = 0;
		return -1;
	}
	screen_w = width;
	screen_h = height;
	return 0;
}

static GLuint make_cubemap(int size, int levels)
{
	GLuint t;
	int level, face;

	glGenTextures(1, &t);
	glBindTexture(GL_TEXTURE_CUBE_MAP, t);
	for (level = 0; level < levels; level++)
		for (face = 0; face < 6; face++)
			glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, level, GL_RGBA16F,
					size >> level, size >> level, 0, GL_RGBA, GL_FLOAT, NULL);
	glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER,
			levels > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
	glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAX_LEVEL, levels - 1);
	glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
	return t;
}

/* Every face of every level of target, through prog, which samples the sky. */
static void bake_cubemap(struct hdr_program *prog, GLuint target, int size, int levels,
			unsigned int sky, int sky_size, int is_srgb, int samples)
{
	int level, face;

	glUseProgram(prog->id);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_CUBE_MAP, sky);
	glUniform1i(hdr_uniform(prog, "u_Sky"), 0);
	glUniform1i(hdr_uniform(prog, "u_IsSrgb"), is_srgb);
	glUniform1f(hdr_uniform(prog, "u_SkySize"), (float) sky_size);
	glUniform1i(hdr_uniform(prog, "u_Samples"), samples);
	for (level = 0; level < levels; level++) {
		glViewport(0, 0, size >> level, size >> level);
		glUniform1f(hdr_uniform(prog, "u_Roughness"),
				levels > 1 ? (float) level / (float) (levels - 1) : 1.0f);
		for (face = 0; face < 6; face++) {
			glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
					GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, target, level);
			glUniform1i(hdr_uniform(prog, "u_Face"), face);
			hdr_draw_fullscreen_triangle();
		}
	}
}

/* The split sum's lookup table depends on nothing but the BRDF, so it is made once. */
static void bake_brdf_lut(void)
{
	glGenTextures(1, &brdf_lut);
	glBindTexture(GL_TEXTURE_2D, brdf_lut);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RG16F, BRDF_LUT_SIZE, BRDF_LUT_SIZE, 0, GL_RG, GL_FLOAT,
			NULL);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, brdf_lut, 0);
	glViewport(0, 0, BRDF_LUT_SIZE, BRDF_LUT_SIZE);
	glUseProgram(brdf_program.id);
	glUniform1i(hdr_uniform(&brdf_program, "u_Samples"), 512);
	hdr_draw_fullscreen_triangle();
}

static void srgb_to_linear3(float *c)
{
	int i;

	for (i = 0; i < 3; i++)
		c[i] = c[i] <= 0.04045f ? c[i] / 12.92f : powf((c[i] + 0.055f) / 1.055f, 2.4f);
}

float hdr_sky_level(unsigned int cubemap)
{
	GLint size = 0, format = 0;
	float *texel, median = 0.0f;
	int *bin, i, face, b, n = 0, seen = 0, srgb;

	/* A histogram of its log, a twentieth of a stop a bin, from -40 stops to 20. */
	bin = calloc(1200, sizeof(*bin));
	if (!bin)
		return 0.0f;
	glBindTexture(GL_TEXTURE_CUBE_MAP, cubemap);
	glGetTexLevelParameteriv(GL_TEXTURE_CUBE_MAP_POSITIVE_X, 0, GL_TEXTURE_WIDTH, &size);
	glGetTexLevelParameteriv(GL_TEXTURE_CUBE_MAP_POSITIVE_X, 0, GL_TEXTURE_INTERNAL_FORMAT, &format);
	srgb = format == GL_SRGB8 || format == GL_SRGB8_ALPHA8;
	texel = size > 0 ? malloc((size_t) size * size * 3 * sizeof(*texel)) : NULL;
	for (face = 0; texel && face < 6; face++) {
		glGetTexImage(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, 0, GL_RGB, GL_FLOAT, texel);
		for (i = 0; i < size * size; i += 13, n++) {
			float *c = &texel[i * 3], lum;

			if (srgb)
				srgb_to_linear3(c);
			lum = 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
			b = lum > 0.0f ? (int) ((log2f(lum) + 40.0f) * 20.0f) : 0;
			bin[b < 0 ? 0 : b > 1199 ? 1199 : b]++;
		}
	}
	for (b = 0; b < 1200 && n > 0; b++) {
		seen += bin[b];
		if (2 * seen >= n) {
			median = b ? exp2f((b + 0.5f) / 20.0f - 40.0f) : 0.0f;
			break;
		}
	}
	free(texel);
	free(bin);
	/* An 8 bit sky was painted for the screen, and half of it or more is pure black.  Its white
	 * is then four times as bright as sunlit white paint, which shows its nebulae as bright as
	 * graph_dev does: at the contrast it is set by, that is this level. */
	if (srgb)
		return fmaxf(median, 0.25f * exp2f(-default_settings.sky_contrast));
	return median;
}

/* Remake the sky's lighting if the sky has changed.  The sky is given mips first, since
 * the bake reads blurred levels of it; it is the sky's owner's texture, but mips are all
 * that is added and the sky draws the same with them. */
static void update_ibl(unsigned int sky)
{
	GLint sky_size = 0;
	Uint32 start;

	if (sky == ibl_source)
		return;
	ibl_source = sky;
	if (!sky)
		return;
	start = SDL_GetTicks();
	glBindTexture(GL_TEXTURE_CUBE_MAP, sky);
	glGetTexLevelParameteriv(GL_TEXTURE_CUBE_MAP_POSITIVE_X, 0, GL_TEXTURE_WIDTH, &sky_size);
	glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
	glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
	if (!ibl_fbo) {
		glGenFramebuffers(1, &ibl_fbo);
		prefiltered = make_cubemap(PREFILTER_SIZE, PREFILTER_LEVELS);
		irradiance = make_cubemap(IRRADIANCE_SIZE, 1);
	}
	glBindFramebuffer(GL_FRAMEBUFFER, ibl_fbo);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_BLEND);
	glDisable(GL_CULL_FACE);
	if (!brdf_lut)
		bake_brdf_lut();
	bake_cubemap(&prefilter_program, prefiltered, PREFILTER_SIZE, PREFILTER_LEVELS, sky,
			sky_size, 0, 512);
	bake_cubemap(&irradiance_program, irradiance, IRRADIANCE_SIZE, 1, sky, sky_size,
			0, 1024);
	/* Irradiance over pi, averaged over every way a surface could face, is the sky's mean
	 * luminance. */
	{
		float texel[IRRADIANCE_SIZE * IRRADIANCE_SIZE * 4];
		double sum = 0.0;
		int face, i;

		glBindTexture(GL_TEXTURE_CUBE_MAP, irradiance);
		for (face = 0; face < 6; face++) {
			glGetTexImage(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, 0, GL_RGBA, GL_FLOAT,
					texel);
			for (i = 0; i < IRRADIANCE_SIZE * IRRADIANCE_SIZE; i++)
				sum += 0.2126 * texel[i * 4] + 0.7152 * texel[i * 4 + 1] +
					0.0722 * texel[i * 4 + 2];
		}
		sky_mean = (float) (sum / (6.0 * IRRADIANCE_SIZE * IRRADIANCE_SIZE));
	}
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glUseProgram(0);
	fprintf(stderr, "hdr_renderer: baked the sky's lighting in %u ms\n",
		(unsigned int) (SDL_GetTicks() - start));
}

/* The sun's colour, as a blackbody's, scaled to unit luminance so that the illuminance
 * setting alone says how bright it is. */
static void sun_color(float kelvin, const float *star, float *rgb)
{
	float lum;

	/* The scene's star, if it has one: the sun feature gives the system's own colour, its
	 * blackbody and the tint a star off the blackbody locus is allowed (star_light.h).
	 * That is the star's colour, an asset, and stays; what the game also does with it --
	 * tinting the sunlit side further toward it, and the shade toward its complement -- is
	 * a painter's convention the sky's own light makes unnecessary here. */
	if (star[0] > 0.0f || star[1] > 0.0f || star[2] > 0.0f)
		memcpy(rgb, star, 3 * sizeof(float));
	else
		star_light_blackbody_color(kelvin, &rgb[0], &rgb[1], &rgb[2]);
	lum = 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
	if (lum <= 0.0f)
		lum = 1.0f;
	rgb[0] /= lum;
	rgb[1] /= lum;
	rgb[2] /= lum;
}

static void begin_frame(const struct hdr_scene *s)
{
	union vec3 fwd, up, center, to_sun;
	float color[3], scale, dist;
	int i;

	fwd = s->camera_forward;
	up = s->camera_up;
	vec3_add(&center, &s->camera_pos, &fwd);
	hdr_mat44_look_at(&view_matrix, &s->camera_pos, &center, &up);
	hdr_mat44_perspective(&proj_matrix, s->fov, (float) screen_w / (float) screen_h,
				s->near_plane, s->far_plane);
	eye_pos = s->camera_pos;
	light_pos = s->light_pos;
	pass_near = s->near_plane;
	pass_far = s->far_plane;
	camera_fwd = fwd;
	camera_up = up;
	camera_fov = s->fov;
	camera_near = s->near_plane;
	camera_far = s->far_plane;

	{
		static struct hdr_settings mine;

		mine = s->pbr ? *s->pbr : default_settings;
		/* The sky set by its contrast with sunlit paint, if asked; see hdr_material.h. */
		if (mine.sky_contrast > 0.0f && s->sky_level > 0.0f)
			mine.sky_luminance = 0.65f * mine.sun_illuminance / (float) M_PI /
						exp2f(mine.sky_contrast) / s->sky_level;
		settings = &mine;
	}
	frame_scene = s;
	star_radius_world = s->star_radius;
	frame_ring = NULL;
	{
		float most = 0.0f;

		/* The one that looks largest from here, if there are several. */
		for (i = 0; i < s->ndrawables; i++) {
			const struct hdr_drawable *d = &s->drawable[i];
			union vec3 rel;
			float size;

			if (!is_ring(d))
				continue;
			vec3_sub(&rel, (union vec3 *) &d->pos, &eye_pos);
			size = d->scale / fmaxf(vec3_magnitude(&rel), 1e-3f);
			if (size > most) {
				most = size;
				frame_ring = d;
			}
		}
	}
	update_ibl(s->sky);
	/* Ships are lit by the sky as it is seen, but no less than if all of it were as bright as it
	 * is set to be ordinarily: a painted one is mostly black, and by its own light alone the
	 * shaded side of a ship could not be seen at all. */
	sky_light = settings->sky_luminance;
	if (s->sky_level > 0.0f && settings->sky_contrast > 0.0f && sky_mean > 0.0f)
		sky_light *= fmaxf(1.0f, 0.65f * settings->sun_illuminance / (float) M_PI /
				exp2f(settings->sky_contrast) / (sky_mean * settings->sky_luminance));
	sun_color(settings->sun_temperature, s->star_color, color);
	/* The exact inverse square from the reference distance: the scene's, or the sun-distance
	 * setting's when the scene has none.  Not light_scale, which has the game's compression
	 * built in; here that is the camera's business (meter_incident()). */
	scale = s->light_ratio > 0.0f ? s->light_ratio :
		1.0f / fmaxf(settings->sun_distance * settings->sun_distance, 1e-6f);
	for (i = 0; i < 3; i++)
		sun_illuminance[i] = settings->sun_illuminance * scale * color[i];
	vec3_sub(&to_sun, &light_pos, &eye_pos);
	dist = vec3_magnitude(&to_sun);
	/* The star's angular radius as the scene gives it, or, with no star in the scene, the
	 * Sun's from Earth: 696,000 km at 149.6 million, 0.27 degrees. */
	if (s->star_radius > 0.0f)
		sun_angular_radius = dist > 0.0f ? atanf(s->star_radius / dist) : 0.0f;
	else
		sun_angular_radius = SUN_ANGULAR_RADIUS / fmaxf(settings->sun_distance, 1e-3f);
	if (dist > 0.0f)
		vec3_mul(&sun_dir, &to_sun, 1.0f / dist);
	else
		vec3_init(&sun_dir, 0.0f, 1.0f, 0.0f);
	/* The disc's luminance is its illuminance over its solid angle, 2 pi (1 - cos r); limb
	 * darkening (u = 0.6) leaves the disc's mean at 1 - u / 3 of its centre, so the centre
	 * is raised to keep the total.  A sun too small to see is given a floor of a tenth of a
	 * degree so that it still draws. */
	{
		float r = fmaxf(sun_angular_radius, 0.1f * (float) M_PI / 180.0f);
		float omega = 2.0f * (float) M_PI * (1.0f - cosf(r));

		sun_angular_radius = r;
		for (i = 0; i < 3; i++)
			sun_luminance[i] = sun_illuminance[i] / omega / (1.0f - 0.6f / 3.0f);
	}
	/* EV100 to a multiplier on nits: 1 / (1.2 * 2^EV), the 1.2 being the usual lens and
 * sensor constant (Lagarde and de Rousiers 2014).  With auto exposure the EV is the one
	 * the camera has adapted to, from what it metered; see meter_incident() and meter(). */
	{
		float dt = last_frame_time >= 0.0 ? (float) (s->time - last_frame_time) : 0.0f;
		float ev = settings->ev100;

		last_frame_time = s->time;
		if (settings->auto_exposure == HDR_EXPOSURE_INCIDENT)
			meter_incident(settings->sun_illuminance * scale *
					(1.0f - (float) shade_at(&eye_pos, NULL)),
					settings->sun_illuminance);
		if (settings->auto_exposure != HDR_EXPOSURE_MANUAL) {
			adapt(dt);
			ev = adapted_ev100;
		} else {
			adapted = 0;
		}
		ev -= settings->exposure_compensation;
		exposure = 1.0f / (1.2f * powf(2.0f, ev));
		readout = s->pbr_readout;
		if (readout) {
			readout->valid = 1;
			readout->ev100 = ev;
		}
	}

	glBindFramebuffer(GL_FRAMEBUFFER, hdr_fbo);
	glViewport(0, 0, screen_w, screen_h);
	glEnable(GL_DEPTH_TEST);
	glEnable(GL_CULL_FACE);
	glCullFace(GL_BACK);
	glDisable(GL_BLEND);
	glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

static void draw_sky(const struct hdr_scene *s)
{
	struct mat44 mvp, view = view_matrix;
	unsigned int texture = s->sky;
	struct gl_mesh *g;
	int i;

	seen_sky = texture;
	if (!texture || !sky_mesh)
		return;
	view.m[3][0] = 0.0f;
	view.m[3][1] = 0.0f;
	view.m[3][2] = 0.0f;
	/* Clear of the near plane. */
	for (i = 0; i < 3; i++) {
		view.m[i][0] *= pass_near * 10.0f;
		view.m[i][1] *= pass_near * 10.0f;
		view.m[i][2] *= pass_near * 10.0f;
	}
	mat44_product(&proj_matrix, &view, &mvp);
	g = mesh_gl(sky_mesh);
	glUseProgram(sky_program.id);
	glDepthMask(GL_FALSE);
	glDisable(GL_CULL_FACE);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_CUBE_MAP, texture);
	glUniform1i(hdr_uniform(&sky_program, "u_Sky"), 0);
	glUniform1f(hdr_uniform(&sky_program, "u_Scale"),
			settings->sky_visible ? settings->sky_luminance : 0.0f);
	glUniform1i(hdr_uniform(&sky_program, "u_IsSrgb"), 0);
	glUniform3f(hdr_uniform(&sky_program, "u_SunDir"), sun_dir.v.x, sun_dir.v.y, sun_dir.v.z);
	glUniform1f(hdr_uniform(&sky_program, "u_SunCosRadius"), cosf(sun_angular_radius));
	glUniform3fv(hdr_uniform(&sky_program, "u_SunLuminance"), 1, sun_luminance);
	glUniform1f(hdr_uniform(&sky_program, "u_Exposure"), exposure);
	glUniformMatrix4fv(hdr_uniform(&sky_program, "u_MVP"), 1, GL_FALSE, &mvp.m[0][0]);
	glUniform3fv(hdr_uniform(&sky_program, "u_LensDir"), MAX_GRAVITATIONAL_LENSES,
			&s->lens_dir[0][0]);
	glUniform3fv(hdr_uniform(&sky_program, "u_LensParams"), MAX_GRAVITATIONAL_LENSES,
			&s->lens_params[0][0]);
	glBindVertexArray(shared_vao);
	bind_attributes(&sky_program, g);
	glDrawArrays(GL_TRIANGLES, 0, g->nvertices);
	glBindVertexArray(0);
	glEnable(GL_CULL_FACE);
	glDepthMask(GL_TRUE);
}

/* What a drawable's surface is: its own hdr_material if it has one, and otherwise what
 * can be read off the game's material -- a hull's texture for albedo, painted dielectric.
 * With maps, the constants scale them, as glTF's factors do. */
struct surface {
	float albedo[3], roughness, metalness, emission;
	unsigned int albedo_map, normal_map, orm_map, emission_map;
	unsigned int ext_map;		/* clear coat and iridescence; see hdr_material.h */
	float clearcoat, clearcoat_roughness, iridescence, film_thickness;
	unsigned int height_map;	/* recesses, for parallax occlusion */
	float height_depth;		/* their depth at 1, model units */
	float transmission[3];		/* a pane of glass; see hdr_material.h */
	const struct hdr_material *vessel;	/* and one with water behind it, or NULL */
	float heat, heat_end;		/* a hot thing; see hdr_material.h */
	union vec3 heat_from, heat_along;
	int parallax_steps;		/* the march's layers; 0 draws the normal map alone */
	int parallax_shadows;
	unsigned int albedo_cube;	/* a planet's or an asteroid's, by direction */
	unsigned int game_emit;		/* the model's own lights, map_Ke, when it has no maps */
	int unshadowed;			/* a planet: shadows neither cast on it nor by it */
	unsigned int detail_mask, detail_brush, detail_albedo[4], detail_normal[4];
	float detail_scale, detail_brush_scale;
	int detail_rough;		/* the albedo tiles' alpha scales roughness */
	int regolith;			/* dusty rock; see pbr_lit.shader */
	float minnaert;			/* a giant's limb darkening; see pbr_lit.shader */
	float game_emit_intensity;
	int water;			/* a planet: blue enough is water, smooth */
	float water_color[3];
	unsigned int normal_cube;	/* a planet's normal map, by direction */
	float bond_albedo;		/* a planet's, which its texture is scaled to */
	unsigned int game_cube;		/* a planet's game texture, which sets that scale */
	unsigned int orm_cube, cloud_cube;	/* a planet's own maps; see hdr_material.h */
	unsigned int emission_cube, height_cube;	/* a planet's own light and relief, by direction */
	float cloud_height;
	float height_min, height_max;
	unsigned int pdetail_mask_cube, pdetail_mask2_cube, pdetail_albedo, pdetail_normal;	/* its detail tiles */
	float pdetail_scale;
};

#define HEAT_SEEN 800.0f	/* kelvin: colder than this, nothing shows */

/* A hot thing's light, in nits, at both ends of the way it cools along.  Between them the shader
 * goes by ratio, as a blackbody's light very nearly does over so short a range. */
static void set_heat(struct hdr_program *p, const struct surface *sf)
{
	float near[3] = { 0.0f, 0.0f, 0.0f }, far[3] = { 0.0f, 0.0f, 0.0f };
	float reach2 = vec3_dot(&sf->heat_along, &sf->heat_along);
	union vec3 along = { { 0.0f, 0.0f, 0.0f } };

	if (sf->heat > HEAT_SEEN) {
		hdr_blackbody_nits(sf->heat, near);
		hdr_blackbody_nits(fmaxf(sf->heat_end, 0.5f * HEAT_SEEN), far);
		if (reach2 > 0.0f)
			vec3_mul(&along, &sf->heat_along, 1.0f / reach2);
	}
	glUniform3fv(hdr_uniform(p, "u_HeatNear"), 1, near);
	glUniform3fv(hdr_uniform(p, "u_HeatFar"), 1, far);
	glUniform3f(hdr_uniform(p, "u_HeatFrom"), sf->heat_from.v.x, sf->heat_from.v.y,
			sf->heat_from.v.z);
	glUniform3f(hdr_uniform(p, "u_HeatAlong"), along.v.x, along.v.y, along.v.z);
}

/* A drawable's skew as one matrix on its linear colour: turned about the grey axis for hue,
 * then drawn away from its own luminance for saturation, then scaled. */
static void set_skew(struct hdr_program *p, const float *skew)
{
	static const float lum[3] = { 0.2126f, 0.7152f, 0.0722f };
	float c = cosf(skew[0] * M_PI / 180.0), s = sinf(skew[0] * M_PI / 180.0) / sqrtf(3.0f);
	float t = (1.0f - c) / 3.0f, sat = 1.0f + skew[1];
	float turn[3][3] = {	/* rows */
		{ c + t, t - s, t + s }, { t + s, c + t, t - s }, { t - s, t + s, c + t },
	};
	float m[9];
	int i, j, k;

	for (i = 0; i < 3; i++) {
		for (j = 0; j < 3; j++) {
			float grey = 0.0f;

			for (k = 0; k < 3; k++)
				grey += lum[k] * turn[k][j];
			m[j * 3 + i] = (1.0f + skew[2]) * (grey + sat * (turn[i][j] - grey));
		}
	}
	glUniformMatrix3fv(hdr_uniform(p, "u_Skew"), 1, GL_FALSE, m);
}

/* Light is painted into the textures of the game's own models, so they are too bright for paint. */
#define PAINTED_LIGHT 0.6f
#define BARE_HULL 0.4f

static void surface_of(const struct hdr_drawable *d, struct surface *sf)
{
	int i;

	memset(sf, 0, sizeof(*sf));
	{
		struct sng_color c = sng_get_color(d->color);

		sf->albedo[0] = c.red;
		sf->albedo[1] = c.green;
		sf->albedo[2] = c.blue;
	}
	srgb_to_linear3(sf->albedo);
	sf->roughness = 0.5f;
	/* The game's models with nothing on them are nearly white, which no hull is. */
	if (!d->material)
		for (i = 0; i < 3; i++)
			sf->albedo[i] *= BARE_HULL;
	sf->emission = 1.0f;
	sf->bond_albedo = settings->planet_albedo;
	/* A planet's hdr_material says only what kind of planet it is; its surface is
	 * still read off the game's material, below. */
	if (d->pbr && d->material && d->material->type == MATERIAL_TEXTURED_PLANET) {
		if (d->pbr->bond_albedo > 0.0f)
			sf->bond_albedo = d->pbr->bond_albedo;
		sf->regolith = d->pbr->regolith && settings->regolith;
		sf->minnaert = settings->limb_darkening ? d->pbr->minnaert : 0.0f;
	} else if (d->pbr) {
		memcpy(sf->albedo, d->pbr->albedo, sizeof(d->pbr->albedo));
		sf->roughness = d->pbr->roughness;
		sf->metalness = d->pbr->metalness;
		sf->emission = d->pbr->emission;
		sf->albedo_map = d->pbr->albedo_map;
		/* Ablation: the game's own texture in place of the new albedo. */
		if (!settings->map_albedo && d->material &&
				d->material->type == MATERIAL_TEXTURE_MAPPED &&
				d->material->texture_mapped.texture_id)
			sf->albedo_map = d->material->texture_mapped.texture_id;
		sf->normal_map = d->pbr->normal_map;
		sf->orm_map = d->pbr->orm_map;
		sf->emission_map = d->pbr->emission_map;
		sf->heat = d->pbr->heat;
		sf->heat_end = d->pbr->heat_end;
		sf->heat_from = d->pbr->heat_from;
		sf->heat_along = d->pbr->heat_along;
		sf->ext_map = d->pbr->ext_map;
		memcpy(sf->transmission, d->pbr->transmission, sizeof(sf->transmission));
		sf->vessel = d->pbr->water_radius > 0.0f ? d->pbr : NULL;
		sf->clearcoat = d->pbr->clearcoat;
		sf->clearcoat_roughness = d->pbr->clearcoat_roughness;
		sf->iridescence = d->pbr->iridescence;
		sf->film_thickness = d->pbr->film_thickness;
		sf->height_map = d->pbr->height_map;
		sf->height_depth = d->pbr->height_depth;
		sf->parallax_steps = d->pbr->parallax_steps;
		sf->parallax_shadows = d->pbr->parallax_shadows;
		sf->detail_mask = settings->detail ? d->pbr->detail_mask : 0;
		sf->detail_brush = d->pbr->detail_albedo[3] && d->pbr->detail_normal[3] ?
				   d->pbr->detail_brush : 0;
		memcpy(sf->detail_albedo, d->pbr->detail_albedo, sizeof(sf->detail_albedo));
		memcpy(sf->detail_normal, d->pbr->detail_normal, sizeof(sf->detail_normal));
		sf->detail_scale = d->pbr->detail_scale;
		sf->detail_brush_scale = d->pbr->detail_brush_scale > 0.0f ?
					 d->pbr->detail_brush_scale : 1.0f;
		sf->detail_rough = d->pbr->detail_rough;
		sf->regolith = d->pbr->regolith && settings->regolith;
		/* A broken ship's lights are out. */
		if (d->material && d->material->type == MATERIAL_WRECK)
			sf->emission_map = 0;
		return;
	}
	if (!d->material)
		return;
	switch (d->material->type) {
	case MATERIAL_WRECK:
		/* A broken ship's piece with no maps of its own: the ship's game texture, and none
		 * of its lights. */
		sf->albedo_map = (unsigned int) d->material->wreck.texture_id;
		sf->albedo[0] = sf->albedo[1] = sf->albedo[2] = 1.0f;
		break;
	case MATERIAL_TEXTURE_MAPPED:
		sf->albedo_map = d->material->texture_mapped.texture_id;
		sf->albedo[0] = sf->albedo[1] = sf->albedo[2] = PAINTED_LIGHT;
		sf->normal_map = d->material->texture_mapped.normalmap_id;
		sf->game_emit = d->material->texture_mapped.emit_texture_id;
		sf->game_emit_intensity = d->material->texture_mapped.emit_intensity * d->emit;
		break;
	case MATERIAL_TEXTURE_CUBEMAP:
		/* An asteroid: bare rock, rough. */
		sf->albedo_cube = (unsigned int) d->material->texture_cubemap.texture_id;
		sf->albedo[0] = d->material->texture_cubemap.tint.red;
		sf->albedo[1] = d->material->texture_cubemap.tint.green;
		sf->albedo[2] = d->material->texture_cubemap.tint.blue;
		if (sf->albedo[0] + sf->albedo[1] + sf->albedo[2] <= 0.0f)
			sf->albedo[0] = sf->albedo[1] = sf->albedo[2] = 1.0f;
		sf->roughness = 0.9f;
		break;
	case MATERIAL_TEXTURED_PLANET:
		/* Land rough, water smooth, told apart as the game's planet shader tells them:
		 * by how close the albedo is to the water colour. */
		sf->albedo_cube = (unsigned int) d->material->textured_planet.texture_id;
		sf->albedo[0] = sf->albedo[1] = sf->albedo[2] = 1.0f;
		sf->roughness = 0.85f;
		sf->unshadowed = 1;
		sf->water = 1;
		sf->water_color[0] = d->material->textured_planet.water_color_r;
		sf->water_color[1] = d->material->textured_planet.water_color_g;
		sf->water_color[2] = d->material->textured_planet.water_color_b;
		sf->normal_cube = (unsigned int) d->material->textured_planet.normalmap_id;
		/* Only a planet with seas has water: a rocky or giant planet's colour can come
		 * near the water colour too, and would shine like a sea. */
		if (d->pbr)
			sf->water = d->pbr->ocean;
		sf->game_cube = sf->albedo_cube;
		/* The planet's own maps, if it has them, in place of the game's.  Their roughness
		 * says where the sea is, so the game's colour test is not wanted. */
		if (d->pbr && d->pbr->albedo_cube) {
			sf->albedo_cube = d->pbr->albedo_cube;
			sf->normal_cube = d->pbr->normal_cube;
			sf->orm_cube = d->pbr->orm_cube;
			sf->cloud_cube = settings->clouds ? d->pbr->cloud_cube : 0;
			sf->cloud_height = d->pbr->cloud_height;
			sf->emission_cube = d->pbr->emission_cube;
			sf->height_cube = d->pbr->height_cube;
			sf->height_min = d->pbr->height_min;
			sf->height_max = d->pbr->height_max;
			sf->pdetail_mask_cube = d->pbr->pdetail_mask_cube;
			sf->pdetail_mask2_cube = d->pbr->pdetail_mask2_cube;
			sf->pdetail_albedo = d->pbr->pdetail_albedo;
			sf->pdetail_normal = d->pbr->pdetail_normal;
			sf->pdetail_scale = d->pbr->pdetail_scale;
			sf->water = 0;
			sf->roughness = 1.0f;	/* the map's own */
		}
		break;
	default:
		break;
	}
}

/* A mapped ship's draw timed on the GPU, with time_ships: a timestamp either side, waited for,
 * summed into the readout. */
static GLuint ship_timer[2];

static int ship_timed(const struct hdr_drawable *d)
{
	if (!settings->time_ships || !readout || !d->pbr || !d->pbr->normal_map)
		return 0;
	if (!ship_timer[0])
		glGenQueries(2, ship_timer);
	glQueryCounter(ship_timer[0], GL_TIMESTAMP);
	return 1;
}

static void ship_time_end(double *ms, long *draws)
{
	GLuint64 a, b;

	glQueryCounter(ship_timer[1], GL_TIMESTAMP);
	glGetQueryObjectui64v(ship_timer[0], GL_QUERY_RESULT, &a);
	glGetQueryObjectui64v(ship_timer[1], GL_QUERY_RESULT, &b);
	*ms += (double) (b - a) / 1.0e6;
	(*draws)++;
}

static void bind_map(struct hdr_program *p, int unit, const char *sampler, const char *has,
			unsigned int map)
{
	glActiveTexture(GL_TEXTURE0 + unit);
	glBindTexture(GL_TEXTURE_2D, map);
	glUniform1i(hdr_uniform(p, sampler), unit);
	glUniform1i(hdr_uniform(p, has), map != 0);
}

static int drawn_here(const struct hdr_drawable *d)
{
	int type;

	if (d->pbr || !d->material)
		return 1;
	type = d->material->type;
	switch (type) {
	case MATERIAL_COLOR:
	case MATERIAL_TEXTURED_PARTICLE:
	case MATERIAL_TEXTURED_SHIELD:
	case MATERIAL_PLANETARY_LIGHTNING:
	case MATERIAL_WARP_GATE_EFFECT:
	case MATERIAL_ALPHA_BY_NORMAL:
	case MATERIAL_PLANETARY_RING_DUST:
	case MATERIAL_NEBULA:
	case MATERIAL_CITY:
	case MATERIAL_EXHAUST_PLUME:
	case MATERIAL_SHRAPNEL:
	case MATERIAL_PARTICLES:
	case MATERIAL_EXPLOSION:
	case MATERIAL_WRECK:
	case MATERIAL_TEXTURE_MAPPED:
	case MATERIAL_TEXTURE_CUBEMAP:
	case MATERIAL_TEXTURED_PLANET:
	case MATERIAL_ATMOSPHERE:
	case MATERIAL_TEXTURED_PLANET_RING:
	case MATERIAL_BLACK_HOLE:
		return 1;
	case MATERIAL_SUN:
		/* The game's sun billboard paints its own glow.  This renderer's sun is a disc at
		 * its true luminance, with its glow left to the bloom. */
		return 0;
	case MATERIAL_TEXTURE_MAPPED_UNLIT:
		return 1;
	default:
		return 0;
	}
}

/* The cascades' depth, one layer of a texture array each, compared in hardware. */
static void make_shadow_map(void)
{
	glGenTextures(1, &shadow_tex);
	glBindTexture(GL_TEXTURE_2D_ARRAY, shadow_tex);
	glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, shadow_format[shadow_depth],
			shadow_size, shadow_size, MAX_CASCADES, 0, GL_DEPTH_COMPONENT, GL_FLOAT, NULL);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
	glGenFramebuffers(1, &shadow_fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, shadow_fbo);
	glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, shadow_tex, 0, 0);
	glDrawBuffer(GL_NONE);
	glReadBuffer(GL_NONE);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

/* entity.c's compute_cascade_splits(): the far edge of each cascade, a blend of
 * logarithmic and uniform spacing. */
static void cascade_splits(float near_d, float far_d, int n, float *split_far)
{
	int i;

	for (i = 0; i < n; i++) {
		float p = (float) (i + 1) / (float) n;
		float log_split = near_d * powf(far_d / near_d, p);
		float uni_split = near_d + (far_d - near_d) * p;

		split_far[i] = shadow.split_lambda * log_split +
				(1.0f - shadow.split_lambda) * uni_split;
	}
}

static int casts_shadow(const struct hdr_drawable *d);
static int in_view(const struct hdr_drawable *d);
static float largest_scale(const struct hdr_drawable *d);

/* A cascade's window, CX, CY and RADIUS across the light, drawn in to what is seen between NEAR_D
 * and FAR_D: a slice of the view is mostly empty space, and a ship alone in it would have only a
 * few of the map's texels.  In steps, so that the texels do not swim as a ship turns.  The game's
 * windows are the whole slices. */
static void fit_window(const struct hdr_scene *s, float near_d, float far_d, const union vec3 *lu,
			const union vec3 *lv, double *cx, double *cy, double *radius)
{
	double lo[2] = { 1e30, 1e30 }, hi[2] = { -1e30, -1e30 }, c[2] = { *cx, *cy }, half, step;
	int i, j;

	for (i = 0; i < s->ndrawables; i++) {
		const struct hdr_drawable *d = &s->drawable[i];
		union vec3 rel;
		double at[2], r, z;

		if (!casts_shadow(d) || !in_view(d))
			continue;
		if (!d->m || d->m->radius <= 0.0f)
			return;		/* no telling how large it is */
		r = d->m->radius * largest_scale(d);
		vec3_sub(&rel, &d->pos, &eye_pos);
		z = vec3_dot(&rel, &camera_fwd);
		if (z + r < near_d || z - r > far_d)
			continue;
		at[0] = vec3_dot(&d->pos, lu);
		at[1] = vec3_dot(&d->pos, lv);
		if (fabs(at[0] - c[0]) > *radius + r || fabs(at[1] - c[1]) > *radius + r)
			continue;
		for (j = 0; j < 2; j++) {
			lo[j] = fmin(lo[j], fmax(at[j] - r, c[j] - *radius));
			hi[j] = fmax(hi[j], fmin(at[j] + r, c[j] + *radius));
		}
	}
	half = 0.5 * fmax(hi[0] - lo[0], hi[1] - lo[1]);
	if (half <= 0.0 || half >= *radius)
		return;
	step = floor(4.0 * log2(*radius / half));
	if (step < 1.0)
		return;
	*cx = 0.5 * (lo[0] + hi[0]);
	*cy = 0.5 * (lo[1] + hi[1]);
	*radius *= exp2(-0.25 * step);
}

/* entity.c's compute_shadow_light_matrix(), ported: see there for the reasoning, which is
 * not repeated.  An orthographic window fitted to the bounding sphere of the frustum slice,
 * snapped to whole texels, looking along the sun's direction to the camera, and reaching
 * back toward the sun by the shadow distance so that far casters still cast. */
static int cascade_matrix(const struct hdr_scene *s, float near_d, float far_d, struct mat44d *w2l)
{
	union vec3 n = camera_fwd, u, v, corners[8], center, ldir, lup, lu, lv, neg_ldir, tmp;
	union vec3 snapped;
	float aspect = (float) screen_w / (float) screen_h;
	float dist[2] = { near_d, far_d };
	double radius = 0.0, texel, cx_l, cy_l, cz_l, zmin = 1e30, zmax = -1e30;
	double ortho_near, ortho_far, zrange, l, r, b, t;
	int i, di, sx, sy, ci = 0;

	if (far_d <= near_d)
		return 0;
	vec3_cross(&u, &n, &camera_up);
	if (vec3_dot(&u, &u) < 1e-12f)
		return 0;
	vec3_normalize_self(&u);
	vec3_cross(&v, &u, &n);
	vec3_normalize_self(&v);
	for (di = 0; di < 2; di++) {
		float h = tanf(camera_fov * 0.5f) * dist[di];
		float w = aspect * h;

		for (sy = -1; sy <= 1; sy += 2) {
			for (sx = -1; sx <= 1; sx += 2) {
				vec3_mul(&corners[ci], &n, dist[di]);
				vec3_mul(&tmp, &u, w * sx);
				vec3_add_self(&corners[ci], &tmp);
				vec3_mul(&tmp, &v, h * sy);
				vec3_add_self(&corners[ci], &tmp);
				vec3_add_self(&corners[ci], &eye_pos);
				ci++;
			}
		}
	}
	vec3_init(&center, 0.0f, 0.0f, 0.0f);
	for (i = 0; i < 8; i++)
		vec3_add_self(&center, &corners[i]);
	vec3_mul_self(&center, 1.0f / 8.0f);

	vec3_sub(&ldir, &eye_pos, &light_pos);
	if (vec3_dot(&ldir, &ldir) < 1e-6f)
		return 0;
	vec3_normalize_self(&ldir);
	vec3_init(&lup, 0.0f, 1.0f, 0.0f);
	if (fabsf(vec3_dot(&ldir, &lup)) > 0.99f)
		vec3_init(&lup, 1.0f, 0.0f, 0.0f);
	vec3_cross(&lu, &ldir, &lup);
	vec3_normalize_self(&lu);
	vec3_cross(&lv, &lu, &ldir);
	vec3_normalize_self(&lv);

	for (i = 0; i < 8; i++) {
		vec3_sub(&tmp, &corners[i], &center);
		if (vec3_magnitude(&tmp) > radius)
			radius = vec3_magnitude(&tmp);
	}
	if (radius < 1e-6)
		return 0;
	vec3_mul(&neg_ldir, &ldir, -1.0f);
	cx_l = vec3_dot(&center, &lu);
	cy_l = vec3_dot(&center, &lv);
	if (settings->shadow_fit)
		fit_window(s, near_d * (1.0f - shadow.blend), far_d, &lu, &lv, &cx_l, &cy_l, &radius);
	texel = 2.0 * radius / (double) shadow_size;
	/* Whole texels from the world's origin, not the scene's, which goes with the camera. */
	{
		double ox = s->origin[0] * lu.v.x + s->origin[1] * lu.v.y + s->origin[2] * lu.v.z;
		double oy = s->origin[0] * lv.v.x + s->origin[1] * lv.v.y + s->origin[2] * lv.v.z;

		cx_l = round((cx_l + ox) / texel) * texel - ox;
		cy_l = round((cy_l + oy) / texel) * texel - oy;
	}
	cz_l = vec3_dot(&center, &neg_ldir);
	vec3_mul(&snapped, &lu, (float) cx_l);
	vec3_mul(&tmp, &lv, (float) cy_l);
	vec3_add_self(&snapped, &tmp);
	vec3_mul(&tmp, &neg_ldir, (float) cz_l);
	vec3_add_self(&snapped, &tmp);

	{
		struct mat44d lrot = {{
			{ lu.v.x, lv.v.x, -ldir.v.x, 0 },
			{ lu.v.y, lv.v.y, -ldir.v.y, 0 },
			{ lu.v.z, lv.v.z, -ldir.v.z, 0 },
			{ 0, 0, 0, 1 } } };
		struct mat44d ltrans = {{
			{ 1, 0, 0, 0 },
			{ 0, 1, 0, 0 },
			{ 0, 0, 1, 0 },
			{ -snapped.v.x, -snapped.v.y, -snapped.v.z, 1 } } };
		struct mat44d lview, ortho = {{ { 0 } } };

		mat44_product_ddd(&lrot, &ltrans, &lview);
		for (i = 0; i < 8; i++) {
			union vec4 cw;
			union vec3 cv;

			cw.v.x = corners[i].v.x;
			cw.v.y = corners[i].v.y;
			cw.v.z = corners[i].v.z;
			cw.v.w = 1.0f;
			mat44_x_vec4_into_vec3_dff(&lview, &cw, &cv);
			if (cv.v.z < zmin)
				zmin = cv.v.z;
			if (cv.v.z > zmax)
				zmax = cv.v.z;
		}
		zrange = zmax - zmin;
		if (zrange < 1e-6)
			return 0;
		ortho_near = -zmax - shadow.max_distance;
		ortho_far = -zmin + 0.01 * zrange;
		l = -radius - texel;
		r = radius + texel;
		b = -radius - texel;
		t = radius + texel;
		ortho.m[0][0] = 2.0 / (r - l);
		ortho.m[1][1] = 2.0 / (t - b);
		ortho.m[2][2] = -2.0 / (ortho_far - ortho_near);
		ortho.m[3][0] = -(r + l) / (r - l);
		ortho.m[3][1] = -(t + b) / (t - b);
		ortho.m[3][2] = -(ortho_far + ortho_near) / (ortho_far - ortho_near);
		ortho.m[3][3] = 1.0;
		mat44_product_ddd(&ortho, &lview, w2l);
	}
	return 1;
}

static void model_matrix_d(const struct hdr_drawable *d, struct mat44 *model, struct mat44d *md)
{
	int i, j;

	hdr_mat44_from_quat_pos(model, &d->orientation, &d->pos, d->scale);
	hdr_mat44_stretch(model, &d->nscale);
	for (i = 0; i < 4; i++)
		for (j = 0; j < 4; j++)
			md->m[i][j] = model->m[i][j];
}

/* As entity_casts_shadow(): the scene keeps planets out, their shadows on ships being
 * worked out analytically. */
static int casts_shadow(const struct hdr_drawable *d)
{
	if (d->m && d->m->geometry_mode != MESH_GEOMETRY_TRIANGLES)
		return 0;
	/* Smoke, flame and the fireball are soft; the depth pass would cast their quads. */
	if (d->material && (d->material->type == MATERIAL_PARTICLES ||
				d->material->type == MATERIAL_EXPLOSION))
		return 0;
	return d->m && !d->no_cast_shadow && drawn_here(d);
}

/* ---- what each frame costs, and not drawing what cannot be seen ---- */

#define COST_FRAMES 8	/* in flight at most */
#define COST_STAMPS 4	/* begin, shadows done, scene done, end */
static struct {
	GLuint query[COST_STAMPS];
	struct hdr_frame_cost cost;
	int waiting;
} cost_ring[COST_FRAMES];
static struct hdr_frame_cost cost;	/* this frame's, as it is drawn */
static long cost_frame;
static double cost_began;

static double now_ms(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double) t.tv_sec * 1.0e3 + (double) t.tv_nsec / 1.0e6;
}

static void cost_stamp(int which)
{
	int slot = (int) (cost_frame % COST_FRAMES);

	if (!settings->time_frames)
		return;
	if (!cost_ring[slot].query[0])
		glGenQueries(COST_STAMPS, cost_ring[slot].query);
	if (which == 0) {
		GLuint64 t[COST_STAMPS];
		int i;

		/* The slot's last frame, COST_FRAMES ago, is long done. */
		if (cost_ring[slot].waiting && readout) {
			for (i = 0; i < COST_STAMPS; i++)
				glGetQueryObjectui64v(cost_ring[slot].query[i], GL_QUERY_RESULT, &t[i]);
			readout->cost = cost_ring[slot].cost;
			readout->cost.shadow_ms = (double) (t[1] - t[0]) / 1.0e6;
			readout->cost.scene_ms = (double) (t[2] - t[1]) / 1.0e6;
			readout->cost.post_ms = (double) (t[3] - t[2]) / 1.0e6;
		}
		memset(&cost, 0, sizeof(cost));
		cost.frame = cost_frame;
		cost_began = now_ms();
	}
	glQueryCounter(cost_ring[slot].query[which], GL_TIMESTAMP);
	if (which == COST_STAMPS - 1) {
		cost.cpu_ms = now_ms() - cost_began;
		cost_ring[slot].cost = cost;
		cost_ring[slot].waiting = 1;
		cost_frame++;
	}
}

static float largest_scale(const struct hdr_drawable *d)
{
	float s = fmaxf(d->nscale.v.x, fmaxf(d->nscale.v.y, d->nscale.v.z));

	return d->scale * (s > 0.0f ? s : 1.0f);
}

/* Is any of d's bounding sphere in the view?  A billboard's or a black hole's reach is its
 * shader's business rather than its mesh's, so only what is lit and solid is ever left out. */
static int in_view(const struct hdr_drawable *d)
{
	union vec3 rel, side;
	float r, x, y, z, ty, tx;

	if (!settings->cull || !d->m || is_translucent(d) || d->m->radius <= 0.0f)
		return 1;
	r = d->m->radius * largest_scale(d);
	vec3_sub(&rel, &d->pos, &eye_pos);
	z = vec3_dot(&rel, &camera_fwd);
	if (z < -r)
		return 0;
	vec3_cross(&side, &camera_fwd, &camera_up);
	vec3_normalize_self(&side);
	x = fabsf(vec3_dot(&rel, &side));
	y = fabsf(vec3_dot(&rel, &camera_up));
	ty = tanf(camera_fov * 0.5f);
	tx = ty * (float) screen_w / (float) screen_h;
	/* Distance outside the side planes, whose normals are (1, -t) over their length. */
	return (x - z * tx) / sqrtf(1.0f + tx * tx) <= r &&
		(y - z * ty) / sqrtf(1.0f + ty * ty) <= r;
}

/* Can d's bounding sphere shade anything in cascade k?  Not if it is beside the window, or
 * past its far side from the sun, or so far toward the sun that it is before the near plane,
 * shadow.max_distance from the cascade, where all of it would be clipped away. */
static int in_cascade(const struct hdr_drawable *d, int k)
{
	const struct mat44d *m = &cascade_w2l[k];
	double c[3], r;
	int i;

	if (!settings->cull || d->m->radius <= 0.0f)
		return 1;
	r = (double) d->m->radius * largest_scale(d);
	for (i = 0; i < 3; i++) {
		double s = r * sqrt(m->m[0][i] * m->m[0][i] + m->m[1][i] * m->m[1][i] +
					m->m[2][i] * m->m[2][i]);

		c[i] = m->m[0][i] * d->pos.v.x + m->m[1][i] * d->pos.v.y +
			m->m[2][i] * d->pos.v.z + m->m[3][i];
		if (c[i] - s > 1.0 || c[i] + s < -1.0)
			return 0;
	}
	return 1;
}

/* The coarsest of d's meshes whose error, in the world's units, is under this. */
static struct mesh *lod_mesh(const struct hdr_drawable *d, float allowed,
				const struct hdr_material **pbr)
{
	int i;

	if (settings->lod_pixels > 0.0f && d->lods) {
		for (i = d->lods->n - 1; i >= 0; i--) {
			const struct hdr_lod_level *l = &d->lods->level[i];

			if (l->m && l->error * d->scale <= allowed) {
				if (pbr && l->pbr)
					*pbr = l->pbr;
				return l->m;
			}
		}
	}
	return d->m;
}

/* What lod_pixels is in the world at d's nearest point. */
static float lod_allowed(const struct hdr_drawable *d)
{
	union vec3 rel;
	float dist;

	vec3_sub(&rel, &d->pos, &eye_pos);
	dist = vec3_magnitude(&rel) - d->m->radius * largest_scale(d);
	return settings->lod_pixels * fmaxf(dist, camera_near) *
		2.0f * tanf(camera_fov * 0.5f) / (float) screen_h;
}

/* The level of D's sliding mesh whose error, in the world's units, is ALLOWED, and how far along
 * it is, into slide_share; NULL if it has none to use. */
static struct mesh_slide_level *slide_for(const struct hdr_drawable *d, float allowed)
{
	if (!d->slide || !settings->lod_slide)
		return NULL;
	if (settings->lod_pixels <= 0.0f)
		allowed = 0.0f;
	return &d->slide->level[mesh_slide_pick(d->slide, allowed / d->scale, &slide_share)];
}

/* entity.c's render_shadow_map(): fit the cascades to this frame's view, then draw every
 * caster into each that it can shade. */
static void render_shadow_map(const struct hdr_scene *s)
{
	float far_d = camera_far < shadow.max_distance ? camera_far : shadow.max_distance;
	float slice_near = camera_near;
	int n = shadow.num_cascades, k, i, timed;

	ncascades = 0;
	if (!shadow.enabled)
		return;
	if (settings->shadow_map_size != shadow_size || settings->shadow_depth != shadow_depth) {
		shadow_size = settings->shadow_map_size;
		shadow_depth = settings->shadow_depth;
		glDeleteTextures(1, &shadow_tex);
		glDeleteFramebuffers(1, &shadow_fbo);
		make_shadow_map();
	}
	if (n > MAX_CASCADES)
		n = MAX_CASCADES;
	if (n < 1)
		n = 1;
	cascade_splits(camera_near, far_d, n, cascade_far);
	for (k = 0; k < n; k++) {
		if (!cascade_matrix(s, slice_near, cascade_far[k], &cascade_w2l[k]))
			return;
		slice_near = cascade_far[k];
	}
	ncascades = n;

	glBindFramebuffer(GL_FRAMEBUFFER, shadow_fbo);
	glViewport(0, 0, shadow_size, shadow_size);
	glEnable(GL_DEPTH_TEST);
	glDepthMask(GL_TRUE);
	glEnable(GL_CULL_FACE);
	glEnable(GL_POLYGON_OFFSET_FILL);
	glPolygonOffset(shadow.bias_slope, shadow.bias_units);
	glUseProgram(depth_program.id);
	glBindVertexArray(shared_vao);
	for (k = 0; k < ncascades; k++) {
		glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, shadow_tex, 0, k);
		glClear(GL_DEPTH_BUFFER_BIT);
		for (i = 0; i < s->ndrawables; i++) {
			const struct hdr_drawable *d = &s->drawable[i];
			struct mat44 model, mvp;
			struct mat44d md, mvp_d;
			struct mesh_slide_level *l;
			struct hdr_bent_level *bent;
			struct hdr_program *p;
			int nvertices;
			float allowed;

			if (!casts_shadow(d) || !in_cascade(d, k))
				continue;
			/* Half a texel, which the depth pass's own bias more than covers. */
			allowed = 0.5f * settings->lod_pixels *
					(float) cascade_texel_size(&cascade_w2l[k]);
			l = slide_for(d, allowed);
			bent = d->bend ? hdr_bent_mesh_pick(d->bend->mesh, allowed / d->scale) : NULL;
			p = bent ? &bent_depth_program : l ? &slide_depth_program : &depth_program;
			glUseProgram(p->id);
			model_matrix_d(d, &model, &md);
			mat44_product_ddd(&cascade_w2l[k], &md, &mvp_d);
			mat44_convert_df(&mvp_d, &mvp);
			glUniformMatrix4fv(hdr_uniform(p, "u_ShadowMVP"), 1, GL_FALSE, &mvp.m[0][0]);
			if (bent) {
				bind_bent(p, d->bend, bent);
				nvertices = bent->nindices;
			} else if (l) {
				glUniform1f(hdr_uniform(p, "u_Slide"), slide_share);
				bind_slide(p, l);
				nvertices = l->nindices;
			} else {
				struct gl_mesh *g = mesh_gl(lod_mesh(d, allowed, NULL));

				bind_attributes(p, g);
				nvertices = g->nvertices;
			}
			timed = ship_timed(d);
			if (l || bent)
				glDrawElements(GL_TRIANGLES, nvertices, GL_UNSIGNED_INT, NULL);
			else
				glDrawArrays(GL_TRIANGLES, 0, nvertices);
			cost.shadow_tris += nvertices / 3;
			cost.shadow_draws++;
			if (timed)
				ship_time_end(&readout->ship_shadow_ms, &readout->ship_shadow_draws);
		}
	}
	glBindVertexArray(0);
	glDisable(GL_POLYGON_OFFSET_FILL);
	glPolygonOffset(0.0f, 0.0f);
	glBindFramebuffer(GL_FRAMEBUFFER, hdr_fbo);
	glViewport(0, 0, screen_w, screen_h);
}

/* graph_dev's cascade_texel_size(): a texel's width in world units, from the length of the
 * matrix's first row, which is the ortho window's scale whichever way the light points. */
static double cascade_texel_size(const struct mat44d *w2l)
{
	double x = w2l->m[0][0], y = w2l->m[1][0], z = w2l->m[2][0];
	double s = sqrt(x * x + y * y + z * z);

	return s < 1e-12 ? 0.0 : 2.0 / (s * (double) shadow_size);
}

/* graph_dev's upload_shadow_receive_uniforms(), for one drawable: each cascade's matrix
 * from its model space, and the normal offset, a number of world texels, in its units. */
static void shadow_uniforms(struct hdr_program *p, const struct mat44d *md, float scale)
{
	struct mat44 mvp[MAX_CASCADES];
	float offset[MAX_CASCADES];
	int k;

	for (k = 0; k < ncascades; k++) {
		struct mat44d mvp_d;
		double texel = cascade_texel_size(&cascade_w2l[k]);

		mat44_product_ddd(&cascade_w2l[k], md, &mvp_d);
		mat44_convert_df(&mvp_d, &mvp[k]);
		offset[k] = (float) (shadow.normal_offset * texel / (scale > 0.0f ? scale : 1.0f));
	}
	glUniform1i(hdr_uniform(p, "u_ShadowMapEnabled"), ncascades > 0);
	glUniform1i(hdr_uniform(p, "u_NumCascades"), ncascades);
	if (ncascades > 0) {
		glUniformMatrix4fv(hdr_uniform(p, "u_ShadowMVP"), ncascades, GL_FALSE, &mvp[0].m[0][0]);
		glUniform1fv(hdr_uniform(p, "u_ShadowNormalOffset"), ncascades, offset);
		glUniform1fv(hdr_uniform(p, "u_CascadeSplitFar"), ncascades, cascade_far);
	}
	glUniform1i(hdr_uniform(p, "u_ShadowDebug"), shadow.debug_mode);
	glUniform1i(hdr_uniform(p, "u_ShadowPcfRadius"), shadow.pcf_radius);
	glUniform1f(hdr_uniform(p, "u_ShadowBlend"), shadow.blend);
	glUniform3f(hdr_uniform(p, "u_CameraForward"), camera_fwd.v.x, camera_fwd.v.y,
			camera_fwd.v.z);
	glActiveTexture(GL_TEXTURE7);
	glBindTexture(GL_TEXTURE_2D_ARRAY, shadow_tex);
	glUniform1i(hdr_uniform(p, "u_ShadowMap"), 7);
}

/* The atmosphere's scatterers, from the game's material: the shell's radius is the top of
 * the atmosphere, and the scale heights are Earth's in proportion to its depth (8 km for
 * molecules and 1.2 km for haze, in about 60 km).  Densities give Earth's vertical optical
 * depth, 0.265 in the bluest channel for molecules and 0.025 for haze, the molecules'
 * colour being the material's own -- Earth's sky is blue because molecules scatter blue,
 * and an atmosphere the game paints red scatters red -- and brightness_modifier scaling
 * them both.  See pbr_atmosphere.shader.
 *
 * The colour is taken straight, channel against brightest channel: it is the colour of the
 * light the sky scatters, which already carries the molecules' 1/lambda^4, so the depths
 * follow it linearly.  (Cubing it, to thin the red, turned Earth a saturated blue where
 * photographs show a blue grey wash -- pbr-planets-real-1.)  The planet's kind then sets the
 * molecules' density and the haze's depth: see the scene's atmosphere_of(). */
static int is_ring(const struct hdr_drawable *d)
{
	return d->material && d->material->type == MATERIAL_TEXTURED_PLANET_RING;
}

/* The ring's plane, size and cross section, for a program built with pbr_ring_shadow.glsl.
 * Its normal is the planet's z axis, the ring mesh lying in the planet's xy plane. */
static void ring_shadow_uniforms(struct hdr_program *p)
{
	const struct hdr_drawable *r = frame_ring;
	const struct material_textured_planet_ring *m;
	union vec3 normal, x, y;

	glUniform1i(hdr_uniform(p, "u_HasRing"), r != NULL);
	glUniform1i(hdr_uniform(p, "u_RingShadowTex"), 15);
	if (!r)
		return;
	m = &r->material->textured_planet_ring;
	vec3_init(&normal, 0.0f, 0.0f, 1.0f);
	quat_rot_vec_self(&normal, &r->orientation);
	glUniform3f(hdr_uniform(p, "u_RingCenter"), r->pos.v.x, r->pos.v.y, r->pos.v.z);
	glUniform3f(hdr_uniform(p, "u_RingNormal"), normal.v.x, normal.v.y, normal.v.z);
	glUniform1f(hdr_uniform(p, "u_RingPlanetRadius"), r->scale);
	glUniform1f(hdr_uniform(p, "u_RingInner"), m->inner_radius);
	glUniform1f(hdr_uniform(p, "u_RingOuter"), m->outer_radius);
	glUniform1f(hdr_uniform(p, "u_RingV"), m->texture_v);
	vec3_init(&x, 1.0f, 0.0f, 0.0f);
	vec3_init(&y, 0.0f, 1.0f, 0.0f);
	quat_rot_vec_self(&x, &r->orientation);
	quat_rot_vec_self(&y, &r->orientation);
	glUniform1i(hdr_uniform(p, "u_RingPolar"), settings->ring_polar);
	glUniform3f(hdr_uniform(p, "u_RingX"), x.v.x, x.v.y, x.v.z);
	glUniform3f(hdr_uniform(p, "u_RingY"), y.v.x, y.v.y, y.v.z);
	glUniform1f(hdr_uniform(p, "u_RingAlpha"), m->alpha);
	glActiveTexture(GL_TEXTURE15);
	glBindTexture(GL_TEXTURE_2D, (GLuint) m->texture_id);
	glUniform1i(hdr_uniform(p, "u_RingShadowTex"), 15);
	glActiveTexture(GL_TEXTURE0);
}

/* A planetary ring, as a layer of particles; see pbr_ring.shader.  Its planet is its parent:
 * the same centre, and the ring's scale is the planet's radius. */
static void draw_ring(const struct hdr_drawable *d, const struct mat44 *model,
			const struct mat44 *mvp)
{
	const struct material_textured_planet_ring *m = &d->material->textured_planet_ring;
	struct hdr_program *p = &ring_program;
	struct gl_mesh *g = mesh_gl(d->m);

	glUseProgram(p->id);
	glUniformMatrix4fv(hdr_uniform(p, "u_MVP"), 1, GL_FALSE, &mvp->m[0][0]);
	glUniformMatrix4fv(hdr_uniform(p, "u_Model"), 1, GL_FALSE, &model->m[0][0]);
	glUniform1f(hdr_uniform(p, "u_V"), m->texture_v);
	glUniform1i(hdr_uniform(p, "u_Polar"), settings->ring_polar);
	glUniform1f(hdr_uniform(p, "u_Inner"), m->inner_radius);
	glUniform1f(hdr_uniform(p, "u_Outer"), m->outer_radius);
	glUniform1f(hdr_uniform(p, "u_Alpha"), m->alpha);
	glUniform3f(hdr_uniform(p, "u_Tint"), m->tint.red, m->tint.green, m->tint.blue);
	glUniform1f(hdr_uniform(p, "u_AlbedoScale"), settings->ring_albedo);
	glUniform3f(hdr_uniform(p, "u_EyePos"), eye_pos.v.x, eye_pos.v.y, eye_pos.v.z);
	glUniform3f(hdr_uniform(p, "u_LightPos"), light_pos.v.x, light_pos.v.y, light_pos.v.z);
	glUniform3fv(hdr_uniform(p, "u_SunIlluminance"), 1, sun_illuminance);
	glUniform1f(hdr_uniform(p, "u_SunAngularRadius"), sun_angular_radius);
	glUniform3f(hdr_uniform(p, "u_PlanetCenter"), d->pos.v.x, d->pos.v.y, d->pos.v.z);
	glUniform1f(hdr_uniform(p, "u_PlanetRadius"), d->scale);
	glUniform1i(hdr_uniform(p, "u_HasIbl"), ibl_source != 0 && settings->ibl);
	glUniform1f(hdr_uniform(p, "u_SkyScale"), planet_sky_scale());
	glUniform1f(hdr_uniform(p, "u_Exposure"), exposure);
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_CUBE_MAP, irradiance);
	glUniform1i(hdr_uniform(p, "u_Irradiance"), 1);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, (GLuint) m->texture_id);
	glUniform1i(hdr_uniform(p, "u_RingTex"), 0);
	glDisable(GL_CULL_FACE);
	glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	glBindVertexArray(shared_vao);
	bind_attributes(p, g);
	glDrawArrays(GL_TRIANGLES, 0, g->nvertices);
	glBindVertexArray(0);
	glEnable(GL_CULL_FACE);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

/* The atmosphere shader's second output, its transmittance per channel, is the blend's second
 * source (ONE, SRC1_COLOR).  GLSL 1.50 cannot say so itself, so it is bound here, before a
 * link -- which means linking again, after every load. */
static int bind_transmittance_output(struct hdr_program *p)
{
	GLint ok = 0;

	glBindFragDataLocationIndexed(p->id, 0, 0, "f_FragColor");
	glBindFragDataLocationIndexed(p->id, 0, 1, "f_Transmittance");
	glLinkProgram(p->id);
	glGetProgramiv(p->id, GL_LINK_STATUS, &ok);
	if (!ok)
		fprintf(stderr, "hdr_renderer: a transmittance output will not bind\n");
	return ok ? 0 : -1;
}

/* An atmosphere's shell and scattering, as its shader and the sunlight below it use them. */
struct atmosphere_params {
	float r_planet, r_atm, hr, hm;
	float beta_r[3], beta_m;
	float beta_o[3], o_center, o_width;	/* ozone; width 0 for none */
};

static void atmosphere_params(const struct hdr_drawable *d, struct atmosphere_params *ap)
{
	const struct material_atmosphere *a = &d->material->atmosphere;
	float depth, c[3] = { a->r, a->g, a->b }, cmax, k, haze;
	int i;

	ap->r_atm = d->scale;
	ap->r_planet = d->scale / (a->scale > 1.0f ? a->scale : 1.03f);
	depth = ap->r_atm - ap->r_planet;
	ap->hr = depth * 8.0f / 60.0f;
	ap->hm = depth * 1.2f / 60.0f;
	/* A planet that states its air's scale height (Ecumene's planet.txt) keeps it: the game's
	 * shell is 3% of the radius, 191 km on Earth, and its 8/60 a scale height of 25 km where
	 * Earth's is 8, which made the limb's band three times too thick and the horizon too
	 * clear, a grazing ray crossing about 20 air masses, not 35.  The scattering is then
	 * marched only through the 12 scale heights that matter, the mesh staying where it is. */
	if (d->pbr && d->pbr->air_scale_height > 0.0f) {
		ap->hr = d->pbr->air_scale_height * ap->r_planet;
		ap->hm = ap->hr * 0.15f;
		if (ap->r_planet + 12.0f * ap->hr < ap->r_atm)
			ap->r_atm = ap->r_planet + 12.0f * ap->hr;
	}
	if (d->pbr && d->pbr->atmosphere_whiten > 0.0f) {
		int tinted = d->pbr->haze_tint[0] > 0.0f || d->pbr->haze_tint[1] > 0.0f || d->pbr->haze_tint[2] > 0.0f;
		for (i = 0; i < 3; i++) {
			float tgt = tinted ? d->pbr->haze_tint[i] : 1.0f;
			c[i] += (tgt - c[i]) * d->pbr->atmosphere_whiten;
		}
	}
	cmax = fmaxf(fmaxf(c[0], c[1]), fmaxf(c[2], 1e-6f));
	/* The game scales its atmosphere's glow by both: the planet's own modifier, and the
	 * brightness every atmosphere shares.  Here they scale its density. */
	k = a->brightness_modifier > 0.0f ? a->brightness_modifier : 1.0f;
	if (a->brightness)
		k *= *a->brightness;
	haze = d->pbr && d->pbr->haze_depth > 0.0f ? d->pbr->haze_depth : 0.025f;
	haze *= k;
	if (d->pbr && d->pbr->atmosphere_density > 0.0f)
		k *= d->pbr->atmosphere_density;
	for (i = 0; i < 3; i++)
		ap->beta_r[i] = k * 0.265f * c[i] / cmax / ap->hr;
	/* Earth's air, measured: vertical Rayleigh depths at a display's red, green and blue
	 * (about 612, 549 and 465 nm; Bucholtz 1995) of 0.06, 0.10 and 0.19.  The game's colours
	 * are a sky's colour and make red and green far too deep; and taken at 450 nm, and scaled
	 * to 0.265, the blue was too deep as well -- the light crosses the air twice, and the
	 * planet came out brown (pbr-atmosphere-1). */
	memset(ap->beta_o, 0, sizeof(ap->beta_o));
	ap->o_center = ap->o_width = 0.0f;
	if (d->pbr && d->pbr->earth_air) {
		static const float earth[3] = { 0.06f, 0.10f, 0.19f };
		/* And Earth's ozone: 300 Dobson units, whose Chappuis band takes vertical
		 * depths of about 0.038, 0.027 and 0.005 at a display's red, green and blue,
		 * in a layer peaking about 25 km up and some 15 km either side (Hillaire
		 * 2020) -- in Earth's scale heights of 8 km, 3.1 and 1.9 of ours.  It absorbs
		 * the orange and red of light that crosses much of it, low across the
		 * terminator, and deepens the twilight blue. */
		static const float ozone[3] = { 0.038f, 0.027f, 0.005f };

		for (i = 0; i < 3; i++)
			ap->beta_r[i] = k * earth[i] / ap->hr;
		if (settings->ozone > 0.0f) {
			ap->o_center = 3.1f * ap->hr;
			ap->o_width = 1.9f * ap->hr;
			for (i = 0; i < 3; i++)
				ap->beta_o[i] = settings->ozone * ozone[i] / ap->o_width;
		}
	}
	ap->beta_m = haze / ap->hm;
}

/* Multiple scattering, after Hillaire (2020, "A Scalable and Production Ready Sky and
 * Atmosphere Rendering Technique", section 5.5): light scattered more than once is most of
 * what fills a thick atmosphere with blue, and single scattering alone leaves the sunlit
 * planet warmed by the extinction of the sunlight and the view, with nothing to offset it.
 * For each altitude and sun angle, the light scattered twice toward a point -- gathered over
 * the sphere of directions, with the ground's bounce -- and the share f of light that is
 * scattered again; the orders after the second go as a geometric series, so all of them
 * together are L2 / (1 - f).  A 32 x 32 table per atmosphere, made on the CPU when it is
 * first seen, for illuminance 1; the atmosphere shader adds it at each sample, times the
 * scattering coefficient there. */
#define MS_LUT_SIZE 32
#define MS_DIRECTIONS 64
#define MS_STEPS 20
#define MS_GROUND_ALBEDO 0.3f

/* And the air between a point and the sun, which both the shader and the table above need at every
 * step: for each scatterer the optical depth, in planet radii.  By altitude, closer together near
 * the ground, and by the sun's angle, from the horizon as it is seen from there to overhead, closer
 * together near the horizon.  See sun_depth() in pbr_atmosphere.shader. */
#define DEPTH_LUT_ANGLES 64
#define DEPTH_LUT_HEIGHTS 32

/* The game's planets each have an atmosphere of their own, and a solar system has dozens. */
static struct air_tables {
	struct atmosphere_params air;
	GLuint ms, depth;
	unsigned int used;
} air_tables[32];
static int nair_tables;
static unsigned int air_tables_used;

/* Where a ray from o along unit d meets a sphere at the origin, or 0. */
static int ray_sphere(const float o[3], const float d[3], float r, float *t0, float *t1)
{
	float b = o[0] * d[0] + o[1] * d[1] + o[2] * d[2];
	float c = o[0] * o[0] + o[1] * o[1] + o[2] * o[2] - r * r;
	float h = b * b - c;

	if (h < 0.0f)
		return 0;
	h = sqrtf(h);
	*t0 = -b - h;
	*t1 = -b + h;
	return 1;
}

/* Optical depth (molecules, haze) from p toward s out of the atmosphere; -1 if the planet is
 * in the way. */
/* Ozone's density at height h, relative to its peak. */
static float ozone_at(const struct atmosphere_params *ap, float h)
{
	if (ap->o_width <= 0.0f)
		return 0.0f;
	return fmaxf(1.0f - fabsf(h - ap->o_center) / ap->o_width, 0.0f);
}

static void ms_sun_depth(const struct atmosphere_params *ap, const float p[3], const float s[3],
			float *dr, float *dm, float *dz)
{
	float t0 = 0.0f, t1 = 0.0f, ds;
	int i;

	*dr = *dm = *dz = 0.0f;
	if (ray_sphere(p, s, ap->r_planet * 0.999f, &t0, &t1) && t0 > 0.0f) {
		*dr = -1.0f;
		return;
	}
	ray_sphere(p, s, ap->r_atm, &t0, &t1);
	ds = t1 / 8.0f;
	for (i = 0; i < 8; i++) {
		float q[3], h;
		int k;

		for (k = 0; k < 3; k++)
			q[k] = p[k] + s[k] * ((float) i + 0.5f) * ds;
		h = fmaxf(sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]) - ap->r_planet, 0.0f);
		*dr += expf(-h / ap->hr) * ds;
		*dm += expf(-h / ap->hm) * ds;
		*dz += ozone_at(ap, h) * ds;
	}
}

static void depth_compute(const struct atmosphere_params *ap, float *out)
{
	int ix, iy;

	for (iy = 0; iy < DEPTH_LUT_HEIGHTS; iy++) {
		float y = (float) iy / (DEPTH_LUT_HEIGHTS - 1);
		float r = ap->r_planet + y * y * (ap->r_atm - ap->r_planet);
		float sine = ap->r_planet / r;
		float horizon = -sqrtf(fmaxf(1.0f - sine * sine, 0.0f));
		float p[3] = { 0.0f, r, 0.0f };

		for (ix = 0; ix < DEPTH_LUT_ANGLES; ix++, out += 3) {
			float x = (float) ix / (DEPTH_LUT_ANGLES - 1);
			float mu = fminf(horizon + x * x * (1.0f - horizon), 1.0f);
			float s[3] = { sqrtf(fmaxf(1.0f - mu * mu, 0.0f)), mu, 0.0f };

			ms_sun_depth(ap, p, s, &out[0], &out[1], &out[2]);
			out[0] /= ap->r_planet;
			out[1] /= ap->r_planet;
			out[2] /= ap->r_planet;
		}
	}
}

/* As ms_sun_depth(), from the table. */
static void depth_lookup(const struct atmosphere_params *ap, const float *table, const float p[3],
			const float s[3], float *dr, float *dm, float *dz)
{
	float r = fmaxf(sqrtf(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]), ap->r_planet);
	float mu = (p[0] * s[0] + p[1] * s[1] + p[2] * s[2]) / r;
	float sine = ap->r_planet / r;
	float horizon = -sqrtf(fmaxf(1.0f - sine * sine, 0.0f));
	float x, y, d[3];
	int ix, iy, k;

	if (mu < horizon) {
		*dr = -1.0f;
		*dm = *dz = 0.0f;
		return;
	}
	x = sqrtf(fminf((mu - horizon) / (1.0f - horizon), 1.0f)) * (DEPTH_LUT_ANGLES - 1);
	y = sqrtf(fminf((r - ap->r_planet) / (ap->r_atm - ap->r_planet), 1.0f)) * (DEPTH_LUT_HEIGHTS - 1);
	ix = x < DEPTH_LUT_ANGLES - 2 ? (int) x : DEPTH_LUT_ANGLES - 2;
	iy = y < DEPTH_LUT_HEIGHTS - 2 ? (int) y : DEPTH_LUT_HEIGHTS - 2;
	x -= ix;
	y -= iy;
	table += (iy * DEPTH_LUT_ANGLES + ix) * 3;
	for (k = 0; k < 3; k++) {
		const float *above = table + DEPTH_LUT_ANGLES * 3;

		d[k] = (1.0f - y) * ((1.0f - x) * table[k] + x * table[k + 3]) +
			y * ((1.0f - x) * above[k] + x * above[k + 3]);
	}
	*dr = d[0] * ap->r_planet;
	*dm = d[1] * ap->r_planet;
	*dz = d[2] * ap->r_planet;
}

static void ms_compute(const struct atmosphere_params *ap, const float *depth, float *out)
{
	int ix, iy, k, i, c;

	for (iy = 0; iy < MS_LUT_SIZE; iy++) {
		float h = ((float) iy + 0.5f) / MS_LUT_SIZE * (ap->r_atm - ap->r_planet);
		float x[3] = { 0.0f, ap->r_planet + h, 0.0f };

		for (ix = 0; ix < MS_LUT_SIZE; ix++) {
			float mus = ((float) ix + 0.5f) / MS_LUT_SIZE * 2.0f - 1.0f;
			float s[3] = { sqrtf(fmaxf(1.0f - mus * mus, 0.0f)), mus, 0.0f };
			double l2[3] = { 0, 0, 0 }, lf[3] = { 0, 0, 0 };

			for (k = 0; k < MS_DIRECTIONS; k++) {
				/* A Fibonacci sphere of directions. */
				float z = 1.0f - 2.0f * ((float) k + 0.5f) / MS_DIRECTIONS;
				float r = sqrtf(fmaxf(1.0f - z * z, 0.0f));
				float phi = (float) k * 2.39996323f;
				float d[3] = { r * cosf(phi), z, r * sinf(phi) };
				float t0 = 0.0f, t1 = 0.0f, tend, dt;
				float tr[3] = { 1.0f, 1.0f, 1.0f };
				int ground = 0;

				ray_sphere(x, d, ap->r_atm, &t0, &t1);
				tend = t1;
				if (ray_sphere(x, d, ap->r_planet, &t0, &t1) && t0 > 0.0f) {
					tend = t0;
					ground = 1;
				}
				dt = tend / MS_STEPS;
				for (i = 0; i < MS_STEPS; i++) {
					float y[3], hy, rr, rm, ro, dr, dm, dz;

					for (c = 0; c < 3; c++)
						y[c] = x[c] + d[c] * ((float) i + 0.5f) * dt;
					hy = fmaxf(sqrtf(y[0] * y[0] + y[1] * y[1] + y[2] * y[2]) -
							ap->r_planet, 0.0f);
					rr = expf(-hy / ap->hr);
					rm = expf(-hy / ap->hm);
					ro = ozone_at(ap, hy);
					depth_lookup(ap, depth, y, s, &dr, &dm, &dz);
					for (c = 0; c < 3; c++) {
						float ss = ap->beta_r[c] * rr + ap->beta_m * rm;
						float st = ap->beta_r[c] * rr + 1.1f * ap->beta_m * rm +
							ap->beta_o[c] * ro;
						float sun = dr < 0.0f ? 0.0f :
							expf(-(ap->beta_r[c] * dr + 1.1f * ap->beta_m * dm +
								ap->beta_o[c] * dz));
						float step_t = expf(-st * dt);

						/* Scattered within this step, toward x: the step's own
						 * share, (1 - e^-st dt) ss / st. */
						float w = ss * tr[c] * (1.0f - step_t) / fmaxf(st, 1e-12f);

						l2[c] += w * sun / (4.0 * M_PI);
						lf[c] += w / (4.0 * M_PI);
						tr[c] *= step_t;
					}
				}
				if (ground) {
					float g[3], n[3], nl, dr, dm, dz, len;

					for (c = 0; c < 3; c++)
						g[c] = x[c] + d[c] * tend;
					len = sqrtf(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]);
					for (c = 0; c < 3; c++)
						n[c] = g[c] / len;
					nl = fmaxf(n[0] * s[0] + n[1] * s[1] + n[2] * s[2], 0.0f);
					depth_lookup(ap, depth, g, s, &dr, &dm, &dz);
					for (c = 0; c < 3; c++) {
						float sun = dr < 0.0f ? 0.0f :
							expf(-(ap->beta_r[c] * dr + 1.1f * ap->beta_m * dm +
								ap->beta_o[c] * dz));

						l2[c] += tr[c] * MS_GROUND_ALBEDO / M_PI * sun * nl;
					}
				}
			}
			/* The directions' average is the sphere's integral over 4 pi. */
			for (c = 0; c < 3; c++) {
				double l2c = l2[c] * 4.0 * M_PI / MS_DIRECTIONS;
				double f = lf[c] * 4.0 * M_PI / MS_DIRECTIONS;

				out[(iy * MS_LUT_SIZE + ix) * 3 + c] =
					(float) (l2c / (4.0 * M_PI) / fmax(1.0 - f, 1e-3));
			}
		}
	}
}

static void table_texture(GLuint *id, int width, int height, const float *data)
{
	if (!*id)
		glGenTextures(1, id);
	glBindTexture(GL_TEXTURE_2D, *id);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB16F, width, height, 0, GL_RGB, GL_FLOAT, data);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glBindTexture(GL_TEXTURE_2D, 0);
}

/* The tables for this atmosphere, made the first time it is seen, or again if it has not been
 * seen for longer than any other when there is no more room. */
static const struct air_tables *air_tables_for(const struct atmosphere_params *ap)
{
	static float depth[3 * DEPTH_LUT_ANGLES * DEPTH_LUT_HEIGHTS], ms[3 * MS_LUT_SIZE * MS_LUT_SIZE];
	struct air_tables *a = &air_tables[0];
	int i;

	air_tables_used++;
	for (i = 0; i < nair_tables; i++) {
		if (memcmp(&air_tables[i].air, ap, sizeof(*ap)) == 0) {
			air_tables[i].used = air_tables_used;
			return &air_tables[i];
		}
		if (air_tables[i].used < a->used)
			a = &air_tables[i];
	}
	if (nair_tables < (int) ARRAYSIZE(air_tables))
		a = &air_tables[nair_tables++];
	a->air = *ap;
	a->used = air_tables_used;
	depth_compute(ap, depth);
	ms_compute(ap, depth, ms);
	table_texture(&a->depth, DEPTH_LUT_ANGLES, DEPTH_LUT_HEIGHTS, depth);
	table_texture(&a->ms, MS_LUT_SIZE, MS_LUT_SIZE, ms);
	return a;
}

static const struct hdr_scene *frame_scene;	/* this frame's, while it is drawn */

/* The sky's light on a planet, its clouds and its ring.  The sky is lifted for the look --
 * sky-contrast, some 22 stops brighter than a real starry sky -- which gives a ship the fill
 * light the blind rounds liked, but lights a planet's night side far beyond anything real:
 * spacecraft photographs at Himawari's, Voyager's and Cassini's phases show it black, and the
 * lifted sky showed it as a bluish disc and Neptune's crescent as a whole planet
 * (pbr-planets-complete-1).  physical gives a planet the starry sky's own light, which is all
 * but nothing beside the sun's, so 0; lifted gives it the ships'. */
static float planet_sky_scale(void)
{
	return settings->planet_sky ? settings->sky_luminance : 0.0f;
}

/* The atmosphere round a planet, if the scene gives it one: the shell at the planet's place. */
static const struct hdr_drawable *atmosphere_of(const struct hdr_drawable *planet)
{
	int i;

	if (!frame_scene)
		return NULL;
	for (i = 0; i < frame_scene->ndrawables; i++) {
		const struct hdr_drawable *a = &frame_scene->drawable[i];
		union vec3 dp;

		if (!a->material || a->material->type != MATERIAL_ATMOSPHERE)
			continue;
		vec3_sub(&dp, (union vec3 *) &a->pos, (union vec3 *) &planet->pos);
		if (vec3_magnitude(&dp) < 1e-3f * planet->scale)
			return a;
	}
	return NULL;
}

/* The sunlight's way down through a planet's atmosphere, for pbr_sun_transmittance.glsl. */
static void sun_transmittance_uniforms(struct hdr_program *p, const struct hdr_drawable *planet)
{
	const struct hdr_drawable *a = planet ? atmosphere_of(planet) : NULL;
	struct atmosphere_params ap;

	glUniform1i(hdr_uniform(p, "u_AtmHas"), a != NULL);
	if (!a)
		return;
	atmosphere_params(a, &ap);
	glUniform3f(hdr_uniform(p, "u_AtmCenter"), a->pos.v.x, a->pos.v.y, a->pos.v.z);
	glUniform1f(hdr_uniform(p, "u_AtmRPlanet"), ap.r_planet);
	glUniform1f(hdr_uniform(p, "u_AtmR"), ap.r_atm);
	glUniform3fv(hdr_uniform(p, "u_AtmBetaR"), 1, ap.beta_r);
	glUniform1f(hdr_uniform(p, "u_AtmBetaM"), ap.beta_m);
	glUniform1f(hdr_uniform(p, "u_AtmHR"), ap.hr);
	glUniform1f(hdr_uniform(p, "u_AtmHM"), ap.hm);
	glUniform3fv(hdr_uniform(p, "u_AtmBetaO"), 1, ap.beta_o);
	glUniform1f(hdr_uniform(p, "u_AtmOzoneCenter"), ap.o_center);
	glUniform1f(hdr_uniform(p, "u_AtmOzoneWidth"), ap.o_width);
}

static void draw_atmosphere(const struct hdr_drawable *d, const struct mat44 *model,
				const struct mat44 *mvp)
{
	struct hdr_program *p = &atmosphere_program;
	struct gl_mesh *g = mesh_gl(d->m);
	const struct air_tables *tables;
	struct atmosphere_params ap;
	union vec3 to_eye;

	atmosphere_params(d, &ap);
	glUseProgram(p->id);
	glUniformMatrix4fv(hdr_uniform(p, "u_MVP"), 1, GL_FALSE, &mvp->m[0][0]);
	glUniformMatrix4fv(hdr_uniform(p, "u_Model"), 1, GL_FALSE, &model->m[0][0]);
	glUniform3f(hdr_uniform(p, "u_EyePos"), eye_pos.v.x, eye_pos.v.y, eye_pos.v.z);
	glUniform3f(hdr_uniform(p, "u_Center"), d->pos.v.x, d->pos.v.y, d->pos.v.z);
	glUniform1f(hdr_uniform(p, "u_RPlanet"), ap.r_planet);
	glUniform1f(hdr_uniform(p, "u_RAtmosphere"), ap.r_atm);
	glUniform3f(hdr_uniform(p, "u_LightPos"), light_pos.v.x, light_pos.v.y, light_pos.v.z);
	glUniform3fv(hdr_uniform(p, "u_SunIlluminance"), 1, sun_illuminance);
	glUniform3fv(hdr_uniform(p, "u_BetaR"), 1, ap.beta_r);
	glUniform1f(hdr_uniform(p, "u_BetaM"), ap.beta_m);
	{
		float ht[3] = { 1.0f, 1.0f, 1.0f };
		if (d->pbr && (d->pbr->haze_tint[0] > 0.0f || d->pbr->haze_tint[1] > 0.0f ||
				d->pbr->haze_tint[2] > 0.0f)) {
			ht[0] = d->pbr->haze_tint[0];
			ht[1] = d->pbr->haze_tint[1];
			ht[2] = d->pbr->haze_tint[2];
		}
		glUniform3fv(hdr_uniform(p, "u_HazeTint"), 1, ht);
	}
	glUniform1f(hdr_uniform(p, "u_HR"), ap.hr);
	glUniform1f(hdr_uniform(p, "u_HM"), ap.hm);
	glUniform1f(hdr_uniform(p, "u_G"), 0.76f);
	glUniform3fv(hdr_uniform(p, "u_BetaO"), 1, ap.beta_o);
	glUniform1f(hdr_uniform(p, "u_OzoneCenter"), ap.o_center);
	glUniform1f(hdr_uniform(p, "u_OzoneWidth"), ap.o_width);
	tables = air_tables_for(&ap);
	glActiveTexture(GL_TEXTURE3);
	glBindTexture(GL_TEXTURE_2D, tables->depth);
	glUniform1i(hdr_uniform(p, "u_DepthLut"), 3);
	glActiveTexture(GL_TEXTURE2);
	glBindTexture(GL_TEXTURE_2D, tables->ms);
	glUniform1i(hdr_uniform(p, "u_MsLut"), 2);
	glUniform1i(hdr_uniform(p, "u_HasMs"), settings->multiple_scattering);
	glActiveTexture(GL_TEXTURE0);
	ring_shadow_uniforms(p);
	glUniform1f(hdr_uniform(p, "u_Exposure"), exposure);
	/* The shell's near face from outside, its far face from within: either way, every
	 * pixel the atmosphere covers, once. */
	vec3_sub(&to_eye, &eye_pos, &d->pos);
	glEnable(GL_CULL_FACE);
	glCullFace(vec3_magnitude(&to_eye) > d->scale ? GL_BACK : GL_FRONT);	/* the mesh's */
	glBlendFunc(GL_ONE, GL_SRC1_COLOR);
	glBindVertexArray(shared_vao);
	bind_attributes(p, g);
	glDrawArrays(GL_TRIANGLES, 0, g->nvertices);
	glBindVertexArray(0);
	glCullFace(GL_BACK);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

static int is_planet(const struct hdr_drawable *d)
{
	return d->material && d->material->type == MATERIAL_TEXTURED_PLANET;
}

/* How much of the star planets hide from a point, 0 none to 1 all: the client's
 * update_shading_planet(), by the angular overlap of the two discs (disc_occlusion_fraction()),
 * so that the penumbra is as wide as the star and the umbra cone has its true length.  The
 * deepest over every planet but self. */
static double shade_at(const union vec3 *at, const struct hdr_drawable *self)
{
	const struct hdr_scene *s = frame_scene;
	union vec3 to_sun, to_planet;
	double sun_dist, alpha_sun, deepest = 0.0;
	int i;

	if (!s)
		return 0.0;
	vec3_sub(&to_sun, &light_pos, (union vec3 *) at);
	sun_dist = vec3_magnitude(&to_sun);
	if (sun_dist <= 0.0)
		return 0.0;
	alpha_sun = star_radius_world > 0.0f ?
			asin(fmin(star_radius_world / sun_dist, 1.0)) : SUN_ANGULAR_RADIUS;
	/* As if the star were wider than it is, for a shadow with a softer edge. */
	alpha_sun = fmin(alpha_sun * settings->penumbra, 0.5);
	for (i = 0; i < s->ndrawables; i++) {
		const struct hdr_drawable *p = &s->drawable[i];
		double planet_dist, alpha_planet, theta, occlusion;

		if (!is_planet(p) || p == self)
			continue;
		vec3_sub(&to_planet, (union vec3 *) &p->pos, (union vec3 *) at);
		planet_dist = vec3_magnitude(&to_planet);
		if (planet_dist >= sun_dist)
			continue;	/* beyond the star, it hides nothing */
		if (planet_dist <= p->scale) {
			occlusion = 1.0;
		} else {
			alpha_planet = asin(fmin(p->scale / planet_dist, 1.0));
			theta = acos(fmax(-1.0, fmin(1.0, vec3_dot(&to_sun, &to_planet) /
						(sun_dist * planet_dist))));
			occlusion = disc_occlusion_fraction(alpha_sun, alpha_planet, theta);
		}
		if (occlusion > deepest)
			deepest = occlusion;
	}
	return deepest;
}

/* A planet's albedo, as the mean of its texture, linear; worked out once per texture.  The
 * cubemap is read whole, which is a
 * few milliseconds the first time a planet is seen. */
static void planet_albedo(unsigned int texture, float *albedo)
{
	static unsigned int known[8];
	static float known_albedo[8][3];
	static int nknown;
	unsigned char *texels;
	double sum[3] = { 0.0, 0.0, 0.0 };
	GLint w = 0, h = 0;
	long count = 0;
	int i, face;

	for (i = 0; i < nknown; i++)
		if (known[i] == texture) {
			memcpy(albedo, known_albedo[i], sizeof(known_albedo[i]));
			return;
		}
	albedo[0] = albedo[1] = albedo[2] = 0.3f;	/* Earth's, if the texture will not say */
	glBindTexture(GL_TEXTURE_CUBE_MAP, texture);
	glGetTexLevelParameteriv(GL_TEXTURE_CUBE_MAP_POSITIVE_X, 0, GL_TEXTURE_WIDTH, &w);
	glGetTexLevelParameteriv(GL_TEXTURE_CUBE_MAP_POSITIVE_X, 0, GL_TEXTURE_HEIGHT, &h);
	texels = w > 0 && h > 0 ? malloc((size_t) w * h * 3) : NULL;
	if (texels) {
		glPixelStorei(GL_PACK_ALIGNMENT, 1);
		for (face = 0; face < 6; face++) {
			glGetTexImage(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, 0, GL_RGB,
					GL_UNSIGNED_BYTE, texels);
			for (i = 0; i < w * h; i += 7, count++) {
				int c;

				for (c = 0; c < 3; c++) {
					float v = texels[i * 3 + c] / 255.0f;

					sum[c] += v <= 0.04045f ? v / 12.92f :
						powf((v + 0.055f) / 1.055f, 2.4f);
				}
			}
		}
		glPixelStorei(GL_PACK_ALIGNMENT, 4);
		free(texels);
		for (i = 0; i < 3 && count; i++)
			albedo[i] = (float) (sum[i] / count);
	}
	if (nknown < 8) {
		known[nknown] = texture;
		memcpy(known_albedo[nknown++], albedo, 3 * sizeof(float));
	}
}

/* The planet that matters most for planetshine: the one that fills most of the camera's sky.
 * NULL if there are none. */
static const struct hdr_drawable *shining_planet(void)
{
	const struct hdr_scene *s = frame_scene;
	const struct hdr_drawable *best = NULL;
	float best_size = 0.0f;
	int i;

	for (i = 0; s && i < s->ndrawables; i++) {
		const struct hdr_drawable *p = &s->drawable[i];
		union vec3 to;
		float size;

		if (!is_planet(p))
			continue;
		vec3_sub(&to, (union vec3 *) &p->pos, &eye_pos);
		size = p->scale / fmaxf(vec3_magnitude(&to), 1e-3f);
		if (size > best_size) {
			best_size = size;
			best = p;
		}
	}
	return best;
}

/* A drawable's shade: the planets', or the scene's own figure if that is deeper -- the
 * shadow feature works it out the same way, with planet shading's other modes. */
static float in_shade(const struct hdr_drawable *d)
{
	double shade = shade_at(&d->pos, d);

	return (float) (shade > d->in_shade ? shade : d->in_shade);
}

static void display_model(const struct hdr_drawable *d, struct mat44 *model);

/* A planet's cloud layer, a shell cloud_height above its ground, straight after the ground
 * and over it; see pbr_clouds.shader. */
static void draw_clouds(const struct hdr_drawable *d, struct gl_mesh *g,
			const struct mat44 *ground, const struct surface *sf, float albedo_scale)
{
	struct hdr_program *p = &clouds_program;
	struct mat44 model = *ground, mvp;
	float k = 1.0f + sf->cloud_height;
	int i, j;

	for (i = 0; i < 3; i++)
		for (j = 0; j < 3; j++)
			model.m[i][j] *= k;
	{
		struct mat44 mv;

		mat44_product(&view_matrix, &model, &mv);
		mat44_product(&proj_matrix, &mv, &mvp);
	}
	glUseProgram(p->id);
	glUniformMatrix4fv(hdr_uniform(p, "u_MVP"), 1, GL_FALSE, &mvp.m[0][0]);
	glUniformMatrix4fv(hdr_uniform(p, "u_Model"), 1, GL_FALSE, &model.m[0][0]);
	glUniform3f(hdr_uniform(p, "u_Center"), d->pos.v.x, d->pos.v.y, d->pos.v.z);
	glUniform3f(hdr_uniform(p, "u_LightPos"), light_pos.v.x, light_pos.v.y, light_pos.v.z);
	glUniform3fv(hdr_uniform(p, "u_SunIlluminance"), 1, sun_illuminance);
	glUniform1f(hdr_uniform(p, "u_SunAngularRadius"), sun_angular_radius);
	glUniform1f(hdr_uniform(p, "u_InShade"), d->in_shade);
	glUniform1f(hdr_uniform(p, "u_AlbedoScale"), albedo_scale);
	glUniform1f(hdr_uniform(p, "u_CloudRelief"), settings->cloud_relief);
	sun_transmittance_uniforms(p, d);
	glUniform1f(hdr_uniform(p, "u_SkyScale"), planet_sky_scale());
	glUniform1i(hdr_uniform(p, "u_HasIbl"), ibl_source != 0 && settings->ibl);
	glUniform1f(hdr_uniform(p, "u_Exposure"), exposure);
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_CUBE_MAP, irradiance);
	glUniform1i(hdr_uniform(p, "u_Irradiance"), 1);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_CUBE_MAP, sf->cloud_cube);
	glUniform1i(hdr_uniform(p, "u_CloudCube"), 0);
	/* The cloud tile, the detail arrays' last layer, for the edges and tops close up. */
	glActiveTexture(GL_TEXTURE2);
	glBindTexture(GL_TEXTURE_2D_ARRAY, sf->pdetail_albedo);
	glUniform1i(hdr_uniform(p, "u_PDetailAlbedo"), 2);
	glActiveTexture(GL_TEXTURE3);
	glBindTexture(GL_TEXTURE_2D_ARRAY, sf->pdetail_normal);
	glUniform1i(hdr_uniform(p, "u_PDetailNormal"), 3);
	glActiveTexture(GL_TEXTURE0);
	glUniform1i(hdr_uniform(p, "u_HasPDetail"), sf->pdetail_albedo && sf->pdetail_normal &&
		settings->planet_detail > 0.0f);
	glUniform1f(hdr_uniform(p, "u_PDetailScale"), sf->pdetail_scale);
	glUniform1f(hdr_uniform(p, "u_PDetailStrength"), settings->planet_detail);
	glEnable(GL_BLEND);
	glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	glDepthMask(GL_FALSE);
	/* From some way off, the shell is nearer the ground than the depth buffer can tell, and
	 * the two would fight, differently every frame.  So it is drawn as if a few of the
	 * buffer's steps nearer, which close by is next to nothing. */
	glEnable(GL_POLYGON_OFFSET_FILL);
	glPolygonOffset(-1.0f, -8.0f);
	glBindVertexArray(shared_vao);
	bind_attributes(p, g);
	glDrawArrays(GL_TRIANGLES, 0, g->nvertices);
	glBindVertexArray(0);
	glPolygonOffset(0.0f, 0.0f);
	glDisable(GL_POLYGON_OFFSET_FILL);
	glDepthMask(GL_TRUE);
	glDisable(GL_BLEND);
}

/* A black hole's shadow, a billboard facing the camera; see pbr_black_hole.shader. */
static void draw_black_hole(const struct hdr_drawable *d, struct gl_mesh *g)
{
	struct hdr_program *p = &black_hole_program;
	struct mat44 model, mv, mvp;

	display_model(d, &model);
	mat44_product(&view_matrix, &model, &mv);
	mat44_product(&proj_matrix, &mv, &mvp);
	glUseProgram(p->id);
	glUniformMatrix4fv(hdr_uniform(p, "u_MVP"), 1, GL_FALSE, &mvp.m[0][0]);
	glUniform1f(hdr_uniform(p, "u_DiscRadius"), d->material->black_hole.disc_radius);
	glUniform1f(hdr_uniform(p, "u_EdgeSoftness"), d->material->black_hole.edge_softness);
	glDisable(GL_CULL_FACE);
	glBindVertexArray(shared_vao);
	bind_attributes(p, g);
	glDrawArrays(GL_TRIANGLES, 0, g->nvertices);
	glBindVertexArray(0);
	glEnable(GL_CULL_FACE);
}

static void particle_attribute(struct hdr_program *p, const char *name, int size, GLenum type,
				GLboolean normalized, size_t offset)
{
	GLint loc = glGetAttribLocation(p->id, name);

	if (loc < 0)
		return;
	enable_shared_attrib(loc);
	glVertexAttribPointer((GLuint) loc, size, type, normalized, sizeof(struct particle_vertex),
				(void *) offset);
}

static void draw_particle_quads(const struct gl_mesh *b, struct hdr_program *p,
			const struct mat44 *mvp, const struct mat44 *mv,
			unsigned int texture, float radius, float anim_time)
{
	float up[3], right[3], len;
	int i;

	/* The camera's up and right in the model's own space: the rows of the model-view
	 * rotation, as graph_dev transposes it; normalised, as the model may be scaled. */
	for (i = 0; i < 3; i++) {
		right[i] = mv->m[i][0];
		up[i] = mv->m[i][1];
	}
	len = sqrtf(right[0] * right[0] + right[1] * right[1] + right[2] * right[2]);
	for (i = 0; i < 3; i++)
		right[i] /= len > 0.0f ? len : 1.0f;
	len = sqrtf(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
	for (i = 0; i < 3; i++)
		up[i] /= len > 0.0f ? len : 1.0f;
	glUniformMatrix4fv(hdr_uniform(p, "u_MVPMatrix"), 1, GL_FALSE, &mvp->m[0][0]);
	glUniform3f(hdr_uniform(p, "u_CameraUpVec"), up[0], up[1], up[2]);
	glUniform3f(hdr_uniform(p, "u_CameraRightVec"), right[0], right[1], right[2]);
	glUniform1f(hdr_uniform(p, "u_Time"), anim_time);
	glUniform1f(hdr_uniform(p, "u_Radius"), radius);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, texture);
	glUniform1i(hdr_uniform(p, "u_AlbedoTex"), 0);
	glBindVertexArray(shared_vao);
	reset_shared_attribs();
	glBindBuffer(GL_ARRAY_BUFFER, b->vbo);
	particle_attribute(p, "a_MultiOne", 4, GL_UNSIGNED_BYTE, GL_TRUE,
			offsetof(struct particle_vertex, multi_one));
	particle_attribute(p, "a_StartPosition", 3, GL_FLOAT, GL_FALSE,
			offsetof(struct particle_vertex, start_position));
	particle_attribute(p, "a_StartTintColor", 3, GL_UNSIGNED_BYTE, GL_TRUE,
			offsetof(struct particle_vertex, start_tint_color));
	particle_attribute(p, "a_StartAPM", 2, GL_UNSIGNED_BYTE, GL_TRUE,
			offsetof(struct particle_vertex, start_apm));
	particle_attribute(p, "a_EndPosition", 3, GL_FLOAT, GL_FALSE,
			offsetof(struct particle_vertex, end_position));
	particle_attribute(p, "a_EndTintColor", 3, GL_UNSIGNED_BYTE, GL_TRUE,
			offsetof(struct particle_vertex, end_tint_color));
	particle_attribute(p, "a_EndAPM", 2, GL_UNSIGNED_BYTE, GL_TRUE,
			offsetof(struct particle_vertex, end_apm));
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, b->ibo);
	glDrawElements(GL_TRIANGLES, b->nvertices, GL_UNSIGNED_INT, NULL);
	glBindVertexArray(0);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
}

/* A particle animation -- a laser bolt's burst rod -- as light: pbr_particle at weapon_nits by
 * the frame's exposure, added (premultiplied, as the game blends it), testing depth but not
 * writing it. */
static void draw_particle_animation(const struct hdr_drawable *d, const struct mat44 *mvp,
				const struct mat44 *mv)
{
	struct hdr_program *p = &particle_program;
	double base = d->material->textured_particle.time_base > 0.0f ?
			d->material->textured_particle.time_base : 1.0;

	glUseProgram(p->id);
	glUniform1f(hdr_uniform(p, "u_Nits"), settings->weapon_nits);
	glUniform1f(hdr_uniform(p, "u_Exposure"), exposure);
	glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	glDisable(GL_CULL_FACE);
	draw_particle_quads(mesh_gl(d->m), p, mvp, mv, d->material->textured_particle.texture_id,
				d->material->textured_particle.radius * d->scale,
				(float) (fmod(frame_scene->time, base) / base));
	glEnable(GL_CULL_FACE);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

static void exhaust_plume_uniforms(struct hdr_program *p, const struct mat44 *mvp,
				const struct mat44 *mv, const struct material *m)
{
	const struct material_exhaust_plume *plume = &m->exhaust_plume;

	glUniformMatrix4fv(hdr_uniform(p, "u_MVPMatrix"), 1, GL_FALSE, &mvp->m[0][0]);
	glUniformMatrix4fv(hdr_uniform(p, "u_MVMatrix"), 1, GL_FALSE, &mv->m[0][0]);
	glUniform3f(hdr_uniform(p, "u_TintColor"), plume->tint.red, plume->tint.green,
			plume->tint.blue);
	glUniform1f(hdr_uniform(p, "u_CoreBrightness"), plume->core_brightness);
	glUniform1f(hdr_uniform(p, "u_PlumeLength"), plume->plume_length);
	glUniform1f(hdr_uniform(p, "u_NoiseSeed"), plume->noise_seed);
	glUniform1f(hdr_uniform(p, "u_DiamondSpacing"), plume->shock_diamond_spacing);
	glUniform1f(hdr_uniform(p, "u_DiamondIntensity"), plume->shock_diamond_intensity);
}

/* An exhaust plume as light: the game's shader through pbr_emission.glsl, at plume_nits per
 * unit of its emission by the frame's exposure, blended as the game blends it (premultiplied),
 * both faces, testing depth but not writing it. */
static void draw_plume(const struct gl_mesh *g, const struct material *m,
				const struct mat44 *mvp, const struct mat44 *mv)
{
	struct hdr_program *p = &plume_program;

	glUseProgram(p->id);
	glUniform1f(hdr_uniform(p, "u_Nits"), settings->plume_nits);
	glUniform1f(hdr_uniform(p, "u_Exposure"), exposure);
	exhaust_plume_uniforms(p, mvp, mv, m);
	glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	glDisable(GL_CULL_FACE);
	glBindVertexArray(shared_vao);
	bind_attributes(p, g);
	glDrawArrays(GL_TRIANGLES, 0, g->nvertices);
	glBindVertexArray(0);
	glEnable(GL_CULL_FACE);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

/* One of the races' own exhausts, a volume marched through inside a box: see pbr_jet.shader.  The
 * box's far faces are drawn, so that it is there from within too; the shader gives the depth. */
static void draw_jet(const struct hdr_drawable *d)
{
	const struct hdr_jet *j = d->jet;
	struct hdr_program *p = &jet_program;
	const struct gl_mesh *g = mesh_gl(jet_box);
	struct mat44 model, mv, mvp;

	if (!g)
		return;
	hdr_mat44_from_quat_pos(&model, &d->orientation, &d->pos, d->scale * j->unit);
	mat44_product(&view_matrix, &model, &mv);
	mat44_product(&proj_matrix, &mv, &mvp);
	glUseProgram(p->id);
	glUniformMatrix4fv(hdr_uniform(p, "u_MVP"), 1, GL_FALSE, &mvp.m[0][0]);
	glUniformMatrix4fv(hdr_uniform(p, "u_MV"), 1, GL_FALSE, &mv.m[0][0]);
	glUniform1f(hdr_uniform(p, "u_Nits"), settings->plume_nits);
	glUniform1f(hdr_uniform(p, "u_Exposure"), exposure);
	glUniform1i(hdr_uniform(p, "u_Kind"), j->kind);
	glUniform1f(hdr_uniform(p, "u_Length"), j->length);
	glUniform1f(hdr_uniform(p, "u_Power"), j->power);
	glUniform1f(hdr_uniform(p, "u_Wide"), j->wide);
	glUniform1f(hdr_uniform(p, "u_Time"), j->time);
	glUniform1f(hdr_uniform(p, "u_Gone"), j->gone);
	glUniform1f(hdr_uniform(p, "u_Seed"), j->seed);
	glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	glCullFace(GL_FRONT);
	glBindVertexArray(shared_vao);
	bind_attributes(p, g);
	glDrawArrays(GL_TRIANGLES, 0, g->nvertices);
	glBindVertexArray(0);
	glCullFace(GL_BACK);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

/* ------------------------------------------------------------------------ a ship's death
 *
 * The game's shaders for it -- shrapnel, particles (smoke, flame and sparks) and explosion (the
 * fireball) -- verbatim, through pbr_fire.glsl and pbr_emission.glsl: their glow is a blackbody's
 * luminance at the temperature each shader gives it, over the part of it that glows (see
 * fire_glow() in filmic.glsl), carried in units of FIRE_UNIT_NITS.  They light what they show by
 * the star and an ambient, added to the glow before it is tone mapped, so those are given in the
 * same units -- illuminance over pi FIRE_UNIT_NITS, the star's and the sky's -- and what they light
 * comes out at its physical luminance too.  The flash is the game's star glare, a MATERIAL_SUN,
 * which this renderer leaves to the bloom, as it does the star's own: a fireball's white heart, at
 * its true luminance, is its own flash.
 *
 * Drawn as graph_dev_raster_shrapnel(), _particles() and _explosion() draw them, at full
 * resolution, where graph_dev draws the fireball at half. */
#define FIRE_UNIT_NITS HDR_FIRE_UNIT_NITS

/* A blackbody's luminance and colour by temperature, for pbr_fire.glsl: hdr_blackbody_nits(),
 * baked into a table. */
#define FIRE_LUT_TEXELS 1024
#define FIRE_LUT_MIN_K 400.0
#define FIRE_LUT_MAX_K 16000.0
static GLuint fire_lut;

static void bake_fire_luminance(void)
{
	static float texel[FIRE_LUT_TEXELS * 3];
	int i;

	for (i = 0; i < FIRE_LUT_TEXELS; i++)
		hdr_blackbody_nits(FIRE_LUT_MIN_K + (FIRE_LUT_MAX_K - FIRE_LUT_MIN_K) *
				(double) i / (FIRE_LUT_TEXELS - 1), &texel[i * 3]);
	glGenTextures(1, &fire_lut);
	glBindTexture(GL_TEXTURE_2D, fire_lut);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB32F, FIRE_LUT_TEXELS, 1, 0, GL_RGB, GL_FLOAT, texel);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glBindTexture(GL_TEXTURE_2D, 0);
}

/* pbr_fire.glsl's table, on unit. */
static void fire_uniforms(struct hdr_program *p, int unit)
{
	glActiveTexture(GL_TEXTURE0 + unit);
	glBindTexture(GL_TEXTURE_2D, fire_lut);
	glUniform1i(hdr_uniform(p, "u_FireLuminance"), unit);
	glActiveTexture(GL_TEXTURE0);
	glUniform3f(hdr_uniform(p, "u_FireRange"), FIRE_LUT_MIN_K, FIRE_LUT_MAX_K,
			1.0f / (FIRE_LUT_MAX_K - FIRE_LUT_MIN_K));
	glUniform1f(hdr_uniform(p, "u_FireHeat"), settings->fire_heat);
}

/* A blackbody's colour by temperature, scaled to 1 at its brightest channel, for the ship death
 * shaders, as graph_dev makes it for them.  Their brightness is fire_lut's. */
static GLuint blackbody_lut;

#define BLACKBODY_LUT_TEXELS 256
#define BLACKBODY_LUT_MIN_K 1900.0f
#define BLACKBODY_LUT_MAX_K 40000.0f

static void bake_blackbody_lut(void)
{
	unsigned char texel[BLACKBODY_LUT_TEXELS * 3];
	int i;

	for (i = 0; i < BLACKBODY_LUT_TEXELS; i++) {
		float kelvin = BLACKBODY_LUT_MIN_K + (BLACKBODY_LUT_MAX_K - BLACKBODY_LUT_MIN_K) *
				((float) i / (float) (BLACKBODY_LUT_TEXELS - 1));
		float r, g, b;

		star_light_blackbody_color(kelvin, &r, &g, &b);
		texel[i * 3 + 0] = (unsigned char) (r * 255.0f + 0.5f);
		texel[i * 3 + 1] = (unsigned char) (g * 255.0f + 0.5f);
		texel[i * 3 + 2] = (unsigned char) (b * 255.0f + 0.5f);
	}

	glGenTextures(1, &blackbody_lut);
	glBindTexture(GL_TEXTURE_2D, blackbody_lut);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, BLACKBODY_LUT_TEXELS, 1, 0, GL_RGB,
			GL_UNSIGNED_BYTE, texel);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glBindTexture(GL_TEXTURE_2D, 0);
}

static void death_light_uniforms(struct hdr_program *p)
{
	float k = 1.0f / ((float) M_PI * FIRE_UNIT_NITS);
	float sky = (float) M_PI * sky_mean * sky_light;

	glUniform3f(hdr_uniform(p, "u_LightPos"), light_pos.v.x, light_pos.v.y, light_pos.v.z);
	glUniform3f(hdr_uniform(p, "u_StarTint"), sun_illuminance[0] * k, sun_illuminance[1] * k,
			sun_illuminance[2] * k);
	glUniform1f(hdr_uniform(p, "u_Ambient"), sky * k);
	glUniform1f(hdr_uniform(p, "u_Nits"), FIRE_UNIT_NITS);
	glUniform1f(hdr_uniform(p, "u_Exposure"), exposure);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, blackbody_lut);
	glUniform1i(hdr_uniform(p, "u_Blackbody"), 0);
	fire_uniforms(p, 5);
}

static void draw_death_mesh(struct hdr_program *p, const struct gl_mesh *g)
{
	glBindVertexArray(shared_vao);
	bind_attributes(p, g);
	glDrawArrays(GL_TRIANGLES, 0, g->nvertices);
	glBindVertexArray(0);
}

/* A shard, or an ember off a burning piece: opaque and depth written, like any hull. */
static void draw_shrapnel(const struct gl_mesh *g, const struct material *m,
				const struct mat44 *mvp, const struct mat44 *model)
{
	struct hdr_program *p = &shrapnel_program;

	glUseProgram(p->id);
	glUniformMatrix4fv(hdr_uniform(p, "u_MVPMatrix"), 1, GL_FALSE, &mvp->m[0][0]);
	glUniformMatrix4fv(hdr_uniform(p, "u_ModelMatrix"), 1, GL_FALSE, &model->m[0][0]);
	death_light_uniforms(p);
	glUniform1f(hdr_uniform(p, "u_Temperature"), m->shrapnel.temperature);
	glUniform1f(hdr_uniform(p, "u_Brightness"), m->shrapnel.brightness);
	glUniform1f(hdr_uniform(p, "u_Albedo"), m->shrapnel.albedo);
	draw_death_mesh(p, g);
}

/* The smoke, flame and sparks off the burning wreckage, one batch: premultiplied, testing depth
 * but not writing it, both faces. */
static void draw_particles(const struct gl_mesh *g, const struct material *m,
				const struct mat44 *mvp)
{
	struct hdr_program *p = &particles_program;

	glUseProgram(p->id);
	glUniformMatrix4fv(hdr_uniform(p, "u_MVPMatrix"), 1, GL_FALSE, &mvp->m[0][0]);
	glUniform3f(hdr_uniform(p, "u_CamRight"), view_matrix.m[0][0], view_matrix.m[1][0],
			view_matrix.m[2][0]);
	glUniform3f(hdr_uniform(p, "u_CamUp"), view_matrix.m[0][1], view_matrix.m[1][1],
			view_matrix.m[2][1]);
	glUniform3f(hdr_uniform(p, "u_CamBack"), view_matrix.m[0][2], view_matrix.m[1][2],
			view_matrix.m[2][2]);
	death_light_uniforms(p);
	glUniform1f(hdr_uniform(p, "u_Albedo"), m->particles.albedo);
	glUniform1f(hdr_uniform(p, "u_Time"), m->particles.time);
	glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	glDisable(GL_CULL_FACE);
	draw_death_mesh(p, g);
	glEnable(GL_CULL_FACE);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

/* The opaque scene's depth, for the fireball's march to stop at what is inside it: copied out of
 * the frame's depth buffer, which is a renderbuffer, between the opaque and the translucent
 * passes.  See graph_dev_capture_scene_depth(). */
static GLuint scene_depth_fbo, scene_depth_texture;
static int scene_depth_w, scene_depth_h;

static void capture_scene_depth(void)
{
	if (!scene_depth_fbo || scene_depth_w != screen_w || scene_depth_h != screen_h) {
		if (scene_depth_fbo) {
			glDeleteFramebuffers(1, &scene_depth_fbo);
			glDeleteTextures(1, &scene_depth_texture);
		}
		glGenTextures(1, &scene_depth_texture);
		glBindTexture(GL_TEXTURE_2D, scene_depth_texture);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, screen_w, screen_h, 0,
				GL_DEPTH_COMPONENT, GL_FLOAT, NULL);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glGenFramebuffers(1, &scene_depth_fbo);
		glBindFramebuffer(GL_FRAMEBUFFER, scene_depth_fbo);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D,
					scene_depth_texture, 0);
		scene_depth_w = screen_w;
		scene_depth_h = screen_h;
	}
	glBindFramebuffer(GL_READ_FRAMEBUFFER, hdr_fbo);
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, scene_depth_fbo);
	glBlitFramebuffer(0, 0, screen_w, screen_h, 0, 0, screen_w, screen_h,
				GL_DEPTH_BUFFER_BIT, GL_NEAREST);
	glBindFramebuffer(GL_FRAMEBUFFER, hdr_fbo);
}

/* The water behind a round vessel's glass, which the pane's own shader puts in: see
 * pbr_lit.shader.  Returns whether the camera is in it.  Unit 22 is past units 0 to 21 used by
 * the non-planet lit programs (and WRECK, which also uses 22, is mutually exclusive). */
#define WATER_DEPTH_UNIT 22
static int water_uniforms(struct hdr_program *p, const struct hdr_material *w, const struct mat44 *model,
				float scale)
{
	union vec3 at = { { 0.0f, 0.0f, 0.0f } }, off;
	int i;

	glUniform1f(hdr_uniform(p, "u_VesselRadius"), w ? w->water_radius * scale : 0.0f);
	glUniform1i(hdr_uniform(p, "u_SceneDepth"), WATER_DEPTH_UNIT);
	if (!w)
		return 0;
	for (i = 0; i < 3; i++)
		at.vec[i] = model->m[0][i] * w->water_at.v.x + model->m[1][i] * w->water_at.v.y +
				model->m[2][i] * w->water_at.v.z + model->m[3][i];
	glUniform3fv(hdr_uniform(p, "u_VesselAt"), 1, at.vec);
	glUniform3fv(hdr_uniform(p, "u_VesselDepth"), 1, w->water_depth);
	glUniform3fv(hdr_uniform(p, "u_VesselNits"), 1, w->water_nits);
	glUniform2f(hdr_uniform(p, "u_VesselRipple"), w->water_ripple, w->water_time);
	glUniform2f(hdr_uniform(p, "u_Viewport"), (float) screen_w, (float) screen_h);
	glUniform2f(hdr_uniform(p, "u_NearFar"), pass_near, pass_far);
	glUniform3f(hdr_uniform(p, "u_CameraForward"), -view_matrix.m[0][2], -view_matrix.m[1][2],
			-view_matrix.m[2][2]);
	glActiveTexture(GL_TEXTURE0 + WATER_DEPTH_UNIT);
	glBindTexture(GL_TEXTURE_2D, scene_depth_texture);
	glActiveTexture(GL_TEXTURE0);
	vec3_sub(&off, &eye_pos, &at);
	return vec3_magnitude(&off) < w->water_radius * scale;
}

/* The fireball and its smoke, raymarched inside a camera-facing billboard: premultiplied, and
 * not depth tested -- the march stops at the scene's depth itself, and the billboard's own would
 * cut the ball in half where it passes through a hull. */
static void draw_explosion(const struct gl_mesh *g, const struct material *m,
				const struct mat44 *mvp, const struct mat44 *model)
{
	struct hdr_program *p = &explosion_program;
	const struct material_explosion *mt = &m->explosion;

	glUseProgram(p->id);
	glUniformMatrix4fv(hdr_uniform(p, "u_MVPMatrix"), 1, GL_FALSE, &mvp->m[0][0]);
	glUniformMatrix4fv(hdr_uniform(p, "u_ModelMatrix"), 1, GL_FALSE, &model->m[0][0]);
	glUniform3f(hdr_uniform(p, "u_EyePos"), eye_pos.v.x, eye_pos.v.y, eye_pos.v.z);
	death_light_uniforms(p);
	glUniform1f(hdr_uniform(p, "u_Age"), mt->age);
	glUniform1f(hdr_uniform(p, "u_Seed"), mt->seed);
	glUniform1f(hdr_uniform(p, "u_PeakTemp"), mt->peak_temp);
	glUniform1f(hdr_uniform(p, "u_Cooling"), mt->cooling);
	glUniform1f(hdr_uniform(p, "u_Brightness"), mt->brightness);
	glUniform1f(hdr_uniform(p, "u_Radiance"), mt->radiance);
	glUniform1f(hdr_uniform(p, "u_Density"), mt->density);
	glUniform1f(hdr_uniform(p, "u_Edge"), mt->edge);
	glUniform1f(hdr_uniform(p, "u_Lumpiness"), mt->lumpiness);
	glUniform1f(hdr_uniform(p, "u_Frequency"), mt->frequency);
	glUniform1f(hdr_uniform(p, "u_Roll"), mt->roll);
	glUniform1f(hdr_uniform(p, "u_SmokeStart"), mt->smoke_start);
	glUniform1f(hdr_uniform(p, "u_SmokeAlbedo"), mt->smoke_albedo);
	glUniform1f(hdr_uniform(p, "u_Dilution"), mt->dilution);
	glUniform1f(hdr_uniform(p, "u_Shred"), mt->shred);
	glUniform1i(hdr_uniform(p, "u_Steps"), mt->steps);
	glActiveTexture(GL_TEXTURE2);
	glBindTexture(GL_TEXTURE_2D, scene_depth_texture);
	glUniform1i(hdr_uniform(p, "u_SceneDepth"), 2);
	glActiveTexture(GL_TEXTURE0);
	glUniform2f(hdr_uniform(p, "u_Viewport"), (float) screen_w, (float) screen_h);
	glUniform2f(hdr_uniform(p, "u_NearFar"), pass_near, pass_far);
	/* The camera's forward: the view matrix's third row, negated. */
	glUniform3f(hdr_uniform(p, "u_CameraForward"), -view_matrix.m[0][2], -view_matrix.m[1][2],
			-view_matrix.m[2][2]);
	glDisable(GL_DEPTH_TEST);
	glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	glDisable(GL_CULL_FACE);
	draw_death_mesh(p, g);
	glEnable(GL_CULL_FACE);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glEnable(GL_DEPTH_TEST);
}

/* A race's tractor beam, a volume inside a box: see pbr_tractor.shader.  The box's far faces are
 * drawn, so that it is there from within too, and it stops at the scene's depth itself. */
static void draw_tractor(const struct hdr_drawable *d)
{
	const struct hdr_tractor *b = d->tractor;
	struct hdr_program *p = &tractor_program;
	const struct gl_mesh *g = mesh_gl(jet_box);
	struct mat44 model, mv, mvp;

	if (!g)
		return;
	hdr_mat44_from_quat_pos(&model, &d->orientation, &d->pos, 1.0f);
	mat44_product(&view_matrix, &model, &mv);
	mat44_product(&proj_matrix, &mv, &mvp);
	glUseProgram(p->id);
	glUniformMatrix4fv(hdr_uniform(p, "u_MVP"), 1, GL_FALSE, &mvp.m[0][0]);
	glUniformMatrix4fv(hdr_uniform(p, "u_MV"), 1, GL_FALSE, &mv.m[0][0]);
	glUniform1i(hdr_uniform(p, "u_Kind"), b->kind);
	glUniform3fv(hdr_uniform(p, "u_Color"), 1, b->color);
	glUniform1f(hdr_uniform(p, "u_Length"), b->length);
	glUniform1f(hdr_uniform(p, "u_Root"), b->root);
	glUniform1f(hdr_uniform(p, "u_Radius"), b->radius);
	glUniform1f(hdr_uniform(p, "u_Time"), b->time);
	glUniform1f(hdr_uniform(p, "u_Seed"), b->seed);
	glUniform1f(hdr_uniform(p, "u_Nits"), settings->weapon_nits);
	glUniform1f(hdr_uniform(p, "u_Exposure"), exposure);
	glUniform1f(hdr_uniform(p, "u_Pixel"), 2.0f / (proj_matrix.m[1][1] * (float) screen_h));
	glUniform2f(hdr_uniform(p, "u_Viewport"), (float) screen_w, (float) screen_h);
	glUniform2f(hdr_uniform(p, "u_NearFar"), pass_near, pass_far);
	/* Its row of the view is the camera's forward negated, turned into the beam's space. */
	glUniform3f(hdr_uniform(p, "u_Forward"), -mv.m[0][2], -mv.m[1][2], -mv.m[2][2]);
	glUniform1i(hdr_uniform(p, "u_SceneDepth"), 2);
	glActiveTexture(GL_TEXTURE2);
	glBindTexture(GL_TEXTURE_2D, scene_depth_texture);
	glActiveTexture(GL_TEXTURE0);
	glDisable(GL_DEPTH_TEST);
	glBlendFunc(GL_ONE, GL_ONE);
	glCullFace(GL_FRONT);
	glBindVertexArray(shared_vao);
	bind_attributes(p, g);
	glDrawArrays(GL_TRIANGLES, 0, g->nvertices);
	glBindVertexArray(0);
	glCullFace(GL_BACK);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glEnable(GL_DEPTH_TEST);
}

/* A broken piece's own terms, for pbr_fire.glsl's WRECK part: the tear's, from its material, and the fire's
 * light on it, from the drawable.  Drawn two-sided, as the game draws it: a back face is the
 * inside of the hull. */
static void wreck_uniforms(struct hdr_program *p, const struct hdr_drawable *d)
{
	const struct material_wreck *w = &d->material->wreck;

	glUniform1f(hdr_uniform(p, "u_Scorch"), w->scorch);
	glUniform1f(hdr_uniform(p, "u_EdgeWidth"), w->edge_width);
	glUniform1f(hdr_uniform(p, "u_EdgeTemp"), w->edge_temp);
	glUniform1f(hdr_uniform(p, "u_HullRadius"), w->hull_radius);
	glUniform1f(hdr_uniform(p, "u_Dissolve"), w->dissolve);
	glUniform1f(hdr_uniform(p, "u_BurnGlow"), w->burn_glow);
	glUniform1f(hdr_uniform(p, "u_Preheat"), w->preheat);
	glUniform1f(hdr_uniform(p, "u_Time"), w->time);
	glUniform1f(hdr_uniform(p, "u_FireNits"), FIRE_UNIT_NITS);
	glUniform3f(hdr_uniform(p, "u_AuxLightPos"), d->aux_light_pos.v.x, d->aux_light_pos.v.y,
			d->aux_light_pos.v.z);
	glUniform3fv(hdr_uniform(p, "u_AuxLightColor"), 1, d->aux_light_color);
	glUniform1f(hdr_uniform(p, "u_AuxLightWrap"), d->aux_light_wrap);
	/* Unit 22: past units 0 to 21 used by the non-planet lit programs; GLASS (which also uses
	 * 22 for scene depth) is mutually exclusive. */
#define WRECK_FIRE_UNIT 22
	fire_uniforms(p, WRECK_FIRE_UNIT);
	glDisable(GL_CULL_FACE);
}

/* ------------------------------------------------------------- today's weapons and shields
 *
 * As the game draws them, as light: see pbr_weapon.shader.  A sprite is turned to the camera as
 * entity.c turns it -- whole, about its centre (spherical), or about its own x axis (axis, a
 * beam's strip) -- stretched by the drawable's scale per axis, and, as the game's sprites that
 * ask for it, turned at random about the view, a new turn each of the game's frames. */
static void sprite_model(const struct hdr_drawable *d, struct mat44 *model)
{
	union vec3 s, u = { { 1.0f, 0.0f, 0.0f } }, look, right, l2;
	int i;

	if (d->nscale.v.x != 0.0f || d->nscale.v.y != 0.0f || d->nscale.v.z != 0.0f)
		vec3_mul(&s, &d->nscale, d->scale);
	else
		vec3_init(&s, d->scale, d->scale, d->scale);
	if (d->material->billboard_type == MATERIAL_BILLBOARD_TYPE_AXIS) {
		quat_rot_vec_self(&u, &d->orientation);
		vec3_sub(&look, &eye_pos, &d->pos);
		vec3_normalize_self(&look);
		vec3_cross(&right, &u, &look);
		vec3_normalize_self(&right);
		vec3_cross(&l2, &right, &u);
		hdr_mat44_identity(model);
		for (i = 0; i < 3; i++) {
			model->m[0][i] = u.vec[i] * s.v.x;
			model->m[1][i] = right.vec[i] * s.v.y;
			model->m[2][i] = l2.vec[i] * s.v.z;
		}
		model->m[3][0] = d->pos.v.x;
		model->m[3][1] = d->pos.v.y;
		model->m[3][2] = d->pos.v.z;
		return;
	}
	display_model(d, model);
	if (d->material->billboard_type == MATERIAL_BILLBOARD_TYPE_SPHERICAL &&
			d->material->rotate_randomly) {
		uint32_t h = (uint32_t) (long long) ((frame_scene ? frame_scene->time : 0.0) * 30.0) *
				0x9e3779b1u ^ (uint32_t) (uintptr_t) d * 0x85ebca6bu;
		float a, c, sn, x[3], y[3];

		h ^= h >> 15;
		h *= 0x846ca68bu;
		h ^= h >> 16;
		a = (float) (h % 360u) * (float) M_PI / 180.0f;
		c = cosf(a);
		sn = sinf(a);
		for (i = 0; i < 3; i++) {
			x[i] = model->m[0][i];
			y[i] = model->m[1][i];
		}
		for (i = 0; i < 3; i++) {
			model->m[0][i] = c * x[i] + sn * y[i];
			model->m[1][i] = -sn * x[i] + c * y[i];
		}
	}
}

static void effect_draw(struct hdr_program *p, const struct gl_mesh *g)
{
	glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	glDisable(GL_CULL_FACE);
	glBindVertexArray(shared_vao);
	bind_attributes(p, g);
	glDrawArrays(GL_TRIANGLES, 0, g->nvertices);
	glBindVertexArray(0);
	glEnable(GL_CULL_FACE);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

static void effect_matrices(struct hdr_program *p, const struct mat44 *model)
{
	struct mat44 mv, mvp;

	mat44_product(&view_matrix, model, &mv);
	mat44_product(&proj_matrix, &mv, &mvp);
	glUseProgram(p->id);
	glUniformMatrix4fv(hdr_uniform(p, "u_MVP"), 1, GL_FALSE, &mvp.m[0][0]);
	glUniformMatrix4fv(hdr_uniform(p, "u_Model"), 1, GL_FALSE, &model->m[0][0]);
	glUniform1f(hdr_uniform(p, "u_Exposure"), exposure);
	glUniform1i(hdr_uniform(p, "u_Premultiply"), 0);
}

static void effect_texture(struct hdr_program *p, GLenum target, unsigned int texture,
				const char *name, int unit)
{
	glActiveTexture(GL_TEXTURE0 + unit);
	glBindTexture(target, (GLuint) texture);
	glUniform1i(hdr_uniform(p, name), unit);
	glActiveTexture(GL_TEXTURE0);
}

/* A nebula, as graph_dev_draw_nebula() draws it: one textured plane for each of its
 * orientations, each faded by how squarely it faces the camera, by the nebula's tint and alpha. */
static void draw_nebula(const struct hdr_drawable *d, const struct gl_mesh *g)
{
	const struct material_nebula *mt = &d->material->nebula;
	struct mat44 base, rot, model;
	struct mat44d md;
	union vec3 to_eye, n;
	int i;

	model_matrix_d(d, &base, &md);
	vec3_sub(&to_eye, &eye_pos, &d->pos);
	vec3_normalize_self(&to_eye);
	for (i = 0; i < MATERIAL_NEBULA_NPLANES; i++) {
		union vec3 zero = { { 0.0f, 0.0f, 0.0f } };

		hdr_mat44_from_quat_pos(&rot, &mt->orientation[i], &zero, 1.0f);
		mat44_product(&base, &rot, &model);
		vec3_init(&n, 0.0f, 0.0f, 1.0f);
		quat_rot_vec_self(&n, &mt->orientation[i]);
		quat_rot_vec_self(&n, &d->orientation);
		effect_matrices(&sprite_program, &model);
		effect_texture(&sprite_program, GL_TEXTURE_2D, mt->texture_id[i], "u_Texture", 0);
		glUniform3f(hdr_uniform(&sprite_program, "u_Tint"), mt->tint.red, mt->tint.green,
				mt->tint.blue);
		glUniform1f(hdr_uniform(&sprite_program, "u_Alpha"),
				fabsf(vec3_dot(&n, &to_eye)) * mt->alpha);
		glUniform1f(hdr_uniform(&sprite_program, "u_Nits"), settings->effect_nits);
		effect_draw(&sprite_program, g);
	}
}

/* A strip of a laser's light. */
static void draw_streak(const struct hdr_drawable *d)
{
	const struct hdr_streak *s = d->streak;
	struct hdr_program *p = &streak_program;
	struct mat44 model;
	struct mat44d md;

	model_matrix_d(d, &model, &md);
	effect_matrices(p, &model);
	glUniform3fv(hdr_uniform(p, "u_Tint"), 1, s->color);
	glUniform4f(hdr_uniform(p, "u_Profile"), s->core, s->glow, s->sharpness, s->falloff);
	glUniform1f(hdr_uniform(p, "u_EdgeFade"), s->edge_fade);
	glUniform1f(hdr_uniform(p, "u_Nits"), settings->weapon_nits);
	effect_draw(p, mesh_gl(d->m));
}

/* One of the game's effects, as light; see pbr_effect.shader. */
static void draw_game_effect(const struct hdr_drawable *d, const struct gl_mesh *g)
{
	const struct material *m = d->material;
	struct hdr_program *p;
	struct mat44 model;
	struct mat44d md;

	switch (m->type) {
	case MATERIAL_NEBULA:
		draw_nebula(d, g);
		return;
	case MATERIAL_TEXTURE_MAPPED_UNLIT: {
		const struct material_texture_mapped_unlit *u = &m->texture_mapped_unlit;

		p = &sprite_program;
		sprite_model(d, &model);
		effect_matrices(p, &model);
		effect_texture(p, GL_TEXTURE_2D, u->texture_id, "u_Texture", 0);
		glUniform3f(hdr_uniform(p, "u_Tint"), u->tint.red, u->tint.green, u->tint.blue);
		glUniform1f(hdr_uniform(p, "u_Alpha"), u->alpha);
		/* The weapons' sprites are at weapon_nits; the rest of today's effects at
		 * effect_nits.  Which is which, the drawable says. */
		glUniform1f(hdr_uniform(p, "u_Nits"), d->game_effect == HDR_EFFECT_WEAPON ?
				settings->weapon_nits : settings->effect_nits);
		break;
	}
	case MATERIAL_TEXTURED_SHIELD:
		p = &shield_program;
		model_matrix_d(d, &model, &md);
		effect_matrices(p, &model);
		effect_texture(p, GL_TEXTURE_CUBE_MAP, m->textured_shield.texture_id, "u_Texture", 0);
		glUniform3f(hdr_uniform(p, "u_Tint"), 1.0f, 1.0f, 1.0f);
		glUniform1f(hdr_uniform(p, "u_Alpha"), d->alpha);
		glUniform1f(hdr_uniform(p, "u_Nits"), settings->shield_nits);
		break;
	case MATERIAL_PLANETARY_LIGHTNING: {
		const struct material_planetary_lightning *l = &m->planetary_lightning;

		p = &lightning_program;
		model_matrix_d(d, &model, &md);
		effect_matrices(p, &model);
		effect_texture(p, GL_TEXTURE_2D, l->texture_id, "u_Texture", 0);
		glUniform3f(hdr_uniform(p, "u_Tint"), 1.0f, 1.0f, 1.0f);
		glUniform1f(hdr_uniform(p, "u_Alpha"), 1.0f);
		glUniform2f(hdr_uniform(p, "u_U1V1"), l->u1, l->v1);
		glUniform1f(hdr_uniform(p, "u_Width"), l->width);
		glUniform1f(hdr_uniform(p, "u_Nits"), settings->effect_nits);
		break;
	}
	case MATERIAL_ALPHA_BY_NORMAL: {
		const struct material_alpha_by_normal *a = &m->alpha_by_normal;

		p = &by_normal_program;
		model_matrix_d(d, &model, &md);
		effect_matrices(p, &model);
		glUniform3f(hdr_uniform(p, "u_EyePos"), eye_pos.v.x, eye_pos.v.y, eye_pos.v.z);
		glUniform3f(hdr_uniform(p, "u_Tint"), a->tint.red, a->tint.green, a->tint.blue);
		glUniform1f(hdr_uniform(p, "u_Alpha"), a->alpha);
		glUniform1i(hdr_uniform(p, "u_Invert"), a->invert);
		glUniform1f(hdr_uniform(p, "u_Nits"), settings->effect_nits);
		break;
	}
	case MATERIAL_WARP_GATE_EFFECT: {
		const struct material_warp_gate_effect *w = &m->warp_gate_effect;

		p = &warpgate_program;
		model_matrix_d(d, &model, &md);
		effect_matrices(p, &model);
		effect_texture(p, GL_TEXTURE_2D, w->texture_id, "u_Texture", 0);
		glUniform3f(hdr_uniform(p, "u_Tint"), 1.0f, 1.0f, 1.0f);
		glUniform1f(hdr_uniform(p, "u_Alpha"), 1.0f);
		glUniform2f(hdr_uniform(p, "u_U1V1"), w->u1, w->u2);
		glUniform1f(hdr_uniform(p, "u_Nits"), settings->effect_nits);
		break;
	}
	case MATERIAL_CITY: {
		const struct material_city *c = &m->city;

		p = &city_program;
		model_matrix_d(d, &model, &md);
		effect_matrices(p, &model);
		effect_texture(p, GL_TEXTURE_2D, c->texture_id, "u_Texture", 0);
		effect_texture(p, GL_TEXTURE_2D, c->emit_texture_id, "u_EmitTexture", 1);
		glUniform3f(hdr_uniform(p, "u_Tint"), 1.0f, 1.0f, 1.0f);
		glUniform1f(hdr_uniform(p, "u_Alpha"), d->alpha);
		glUniform3f(hdr_uniform(p, "u_LightPos"), light_pos.v.x, light_pos.v.y,
				light_pos.v.z);
		glUniform3fv(hdr_uniform(p, "u_SunIlluminance"), 1, sun_illuminance);
		glUniform1f(hdr_uniform(p, "u_InShade"), d->in_shade);
		glUniform1f(hdr_uniform(p, "u_Nits"), settings->effect_nits);
		break;
	}
	default: {
		/* A shield effect's rim: an atmosphere material, lit as the game lights it. */
		const struct material_atmosphere *a = &m->atmosphere;

		p = &rim_program;
		model_matrix_d(d, &model, &md);
		effect_matrices(p, &model);
		glUniform3f(hdr_uniform(p, "u_EyePos"), eye_pos.v.x, eye_pos.v.y, eye_pos.v.z);
		glUniform3f(hdr_uniform(p, "u_LightPos"), light_pos.v.x, light_pos.v.y,
				light_pos.v.z);
		glUniform3fv(hdr_uniform(p, "u_SunIlluminance"), 1, sun_illuminance);
		glUniform1f(hdr_uniform(p, "u_SkyIlluminance"),
				(float) M_PI * sky_mean * sky_light);
		glUniform3f(hdr_uniform(p, "u_RimColor"), a->r, a->g, a->b);
		glUniform1f(hdr_uniform(p, "u_RimBrightness"), a->brightness ? *a->brightness : 0.5f);
		glUniform1f(hdr_uniform(p, "u_Alpha"), d->alpha);
		break;
	}
	}
	effect_draw(p, g);
}

/* The dust in a planet's rings, near the camera: the game's shader, its colour taken as the share
 * of the sun's light the dust sends back. */
static void draw_ring_dust(const struct hdr_drawable *d)
{
	const struct material_planetary_ring_dust *m = &d->material->planetary_ring_dust;
	struct hdr_program *p = &dust_program;
	struct mat44 model, mv, mvp;
	struct mat44d md;

	model_matrix_d(d, &model, &md);
	mat44_product(&view_matrix, &model, &mv);
	mat44_product(&proj_matrix, &mv, &mvp);
	glUseProgram(p->id);
	glUniformMatrix4fv(hdr_uniform(p, "u_MVPMatrix"), 1, GL_FALSE, &mvp.m[0][0]);
	effect_texture(p, GL_TEXTURE_2D, m->texture_id, "u_AlbedoTex", 0);
	glUniform4f(hdr_uniform(p, "u_TintColor"), m->tint.red, m->tint.green, m->tint.blue,
			m->alpha * d->alpha);
	glUniform1f(hdr_uniform(p, "u_ring_texture_v"), m->texture_v);
	glUniform1f(hdr_uniform(p, "u_ring_inner_radius"), m->inner_radius);
	glUniform1f(hdr_uniform(p, "u_ring_outer_radius"), m->outer_radius);
	glUniform3fv(hdr_uniform(p, "u_CamRingPos"), 1, m->cam_ring_pos);
	glUniform3fv(hdr_uniform(p, "u_LightRingPos"), 1, m->light_ring_pos);
	glUniform4f(hdr_uniform(p, "u_DustParams"), m->planet_radius, m->half_h, m->opacity, m->cam_mode);
	glUniform4f(hdr_uniform(p, "u_DustDist"), m->fade_dist, m->draw_dist, 0.0f, 0.0f);
	glUniform1f(hdr_uniform(p, "u_Nits"), (0.2126f * sun_illuminance[0] +
			0.7152f * sun_illuminance[1] + 0.0722f * sun_illuminance[2]) / (float) M_PI);
	glUniform1f(hdr_uniform(p, "u_Exposure"), exposure);
	glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	draw_death_mesh(p, mesh_gl(d->m));
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

/* A mesh of lines or points, in its one colour: the space dust, mostly.  As light, a tenth as
 * bright as white paint in the sun here. */
static void draw_lines(const struct hdr_drawable *d)
{
	struct hdr_program *p = &line_program;
	const struct gl_mesh *g = mesh_gl(d->m);
	struct sng_color c = sng_get_color(d->color);
	float k = 0.1f / (float) M_PI * exposure, rgb[3] = { c.red, c.green, c.blue };
	struct mat44 model, mv, mvp;
	struct mat44d md;
	GLint at;

	model_matrix_d(d, &model, &md);
	mat44_product(&view_matrix, &model, &mv);
	mat44_product(&proj_matrix, &mv, &mvp);
	srgb_to_linear3(rgb);
	glUseProgram(p->id);
	glUniformMatrix4fv(hdr_uniform(p, "u_MVP"), 1, GL_FALSE, &mvp.m[0][0]);
	glUniform4f(hdr_uniform(p, "u_Color"), rgb[0] * k * sun_illuminance[0],
			rgb[1] * k * sun_illuminance[1], rgb[2] * k * sun_illuminance[2], d->alpha);
	glBindVertexArray(shared_vao);
	reset_shared_attribs();
	glBindBuffer(GL_ARRAY_BUFFER, g->vbo);
	at = glGetAttribLocation(p->id, "a_Position");
	if (at >= 0) {
		enable_shared_attrib(at);
		glVertexAttribPointer((GLuint) at, 3, GL_FLOAT, GL_FALSE, 0, NULL);
		glDrawArrays(d->m->geometry_mode == MESH_GEOMETRY_POINTS ? GL_POINTS : GL_LINES, 0,
				g->nvertices);
	}
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	glBindVertexArray(0);
}

/* A shield's shell; see pbr_shield.shader. */
static void draw_shell(const struct hdr_drawable *d)
{
	static struct shield_ubo ubo;
	const struct hdr_shield *s = d->shield;
	struct hdr_program *p = &shell_program;
	struct mat44 model;
	struct mat44d md;
	int npanels = s->npanels, nmoved = s->nmoved, nhits = s->nhits;

	if (npanels < 0)
		npanels = 0;
	if (npanels > HDR_SHIELD_MAX_PANELS)
		npanels = HDR_SHIELD_MAX_PANELS;
	if (nmoved < 0)
		nmoved = 0;
	if (nmoved > HDR_SHIELD_MAX_MOVED)
		nmoved = HDR_SHIELD_MAX_MOVED;
	if (nhits < 0)
		nhits = 0;
	if (nhits > HDR_SHIELD_MAX_HITS)
		nhits = HDR_SHIELD_MAX_HITS;
	if (npanels > 0) {
		memcpy(ubo.idle, s->idle, (size_t) npanels * sizeof(ubo.idle[0]));
		memcpy(ubo.panel, s->panel, (size_t) npanels * sizeof(ubo.panel[0]));
	}
	if (nmoved > 0)
		memcpy(ubo.move, s->move, (size_t) nmoved * sizeof(ubo.move[0]));
	if (!shield_ubo)
		glGenBuffers(1, &shield_ubo);

	model_matrix_d(d, &model, &md);
	effect_matrices(p, &model);
	glUniform3f(hdr_uniform(p, "u_EyePos"), eye_pos.v.x, eye_pos.v.y, eye_pos.v.z);
	glUniform3f(hdr_uniform(p, "u_LightPos"), light_pos.v.x, light_pos.v.y, light_pos.v.z);
	glUniform3fv(hdr_uniform(p, "u_SunIlluminance"), 1, sun_illuminance);
	glUniform1f(hdr_uniform(p, "u_SkyScale"), sky_light);
	effect_texture(p, GL_TEXTURE_CUBE_MAP, prefiltered, "u_Sky", 0);
	glUniform1i(hdr_uniform(p, "u_HasSky"), ibl_source != 0 && settings->ibl);
	glUniform1i(hdr_uniform(p, "u_Style"), s->style);
	glUniform1f(hdr_uniform(p, "u_Strength"), s->strength);
	glUniform1f(hdr_uniform(p, "u_Rest"), s->rest);
	glUniform1f(hdr_uniform(p, "u_Time"), s->time);
	glUniform3fv(hdr_uniform(p, "u_Color"), 1, s->color);
	glUniform3fv(hdr_uniform(p, "u_HitColor"), 1, s->hit_color);
	glUniform1f(hdr_uniform(p, "u_PaneNits"), s->pane_nits);
	glUniform1f(hdr_uniform(p, "u_EdgeNits"), s->edge_nits);
	glUniform1f(hdr_uniform(p, "u_HitNits"), s->hit_nits);
	glUniform1f(hdr_uniform(p, "u_Size"), s->size);
	glUniform3fv(hdr_uniform(p, "u_Center"), 1, s->center);
	glUniform1i(hdr_uniform(p, "u_NHits"), nhits);
	if (nhits) {
		glUniform4fv(hdr_uniform(p, "u_Hit"), nhits, &s->hit[0][0]);
		glUniform1fv(hdr_uniform(p, "u_Power"), nhits, s->power);
		glUniform1fv(hdr_uniform(p, "u_Attended"), nhits, s->attended);
	}
	glBindBuffer(GL_UNIFORM_BUFFER, shield_ubo);
	glBufferData(GL_UNIFORM_BUFFER, sizeof(ubo), &ubo, GL_STREAM_DRAW);
	glBindBufferBase(GL_UNIFORM_BUFFER, SHIELD_UBO_BINDING, shield_ubo);
	effect_draw(p, mesh_gl(d->m));
	glBindBufferBase(GL_UNIFORM_BUFFER, SHIELD_UBO_BINDING, 0);
	glBindBuffer(GL_UNIFORM_BUFFER, 0);
}

/* What a warp gate holds in its ring; see pbr_gate.shader. */
static void draw_gate(const struct hdr_drawable *d)
{
	struct hdr_program *p = &gate_program;
	struct mat44 model;
	struct mat44d md;

	model_matrix_d(d, &model, &md);
	effect_matrices(p, &model);
	glUniform3f(hdr_uniform(p, "u_EyePos"), eye_pos.v.x, eye_pos.v.y, eye_pos.v.z);
	effect_texture(p, GL_TEXTURE_CUBE_MAP, seen_sky, "u_Sky", 0);
	glUniform1i(hdr_uniform(p, "u_IsSrgb"), 0);
	glUniform1f(hdr_uniform(p, "u_SkyScale"), sky_light);
	glUniform1i(hdr_uniform(p, "u_Kind"), d->gate->kind);
	glUniform1f(hdr_uniform(p, "u_Time"), d->gate->time);
	glUniform1f(hdr_uniform(p, "u_Open"), d->gate->open);
	glUniform1f(hdr_uniform(p, "u_Nits"), d->gate->nits);
	effect_draw(p, mesh_gl(d->m));
}

static void draw_one(const struct hdr_drawable *d)
{
	struct hdr_bent_level *bent = NULL;
	struct hdr_program *p = &lit_program;
	struct mat44 model, mv, mvp;
	struct mat44d md;
	struct gl_mesh *g;
	struct surface sf;
	float cube_scale = 1.0f;
	int timed;

	if (d->tractor) {
		draw_tractor(d);
		return;
	}
	if (!d->m || !drawn_here(d))
		return;
	if (d->m->geometry_mode == MESH_GEOMETRY_LINES || d->m->geometry_mode == MESH_GEOMETRY_POINTS) {
		draw_lines(d);
		return;
	}
	if (d->shield) {
		draw_shell(d);
		return;
	}
	if (d->material && d->material->type == MATERIAL_PLANETARY_RING_DUST) {
		draw_ring_dust(d);
		return;
	}
	if (d->gate) {
		draw_gate(d);
		return;
	}
	if (d->jet) {
		draw_jet(d);
		return;
	}
	if (d->streak) {
		draw_streak(d);
		return;
	}
	if (d->material && d->material->type == MATERIAL_TEXTURED_PARTICLE) {
		model_matrix_d(d, &model, &md);
		mat44_product(&view_matrix, &model, &mv);
		mat44_product(&proj_matrix, &mv, &mvp);
		draw_particle_animation(d, &mvp, &mv);
		return;
	}
	if (d->material && (d->material->type == MATERIAL_TEXTURE_MAPPED_UNLIT ||
			d->material->type == MATERIAL_TEXTURED_SHIELD ||
			d->material->type == MATERIAL_PLANETARY_LIGHTNING ||
			d->material->type == MATERIAL_WARP_GATE_EFFECT ||
			d->material->type == MATERIAL_ALPHA_BY_NORMAL ||
			d->material->type == MATERIAL_NEBULA ||
			d->material->type == MATERIAL_CITY ||
			(d->material->type == MATERIAL_ATMOSPHERE && d->game_effect))) {
		draw_game_effect(d, mesh_gl(d->m));
		return;
	}
	g = slide_level || d->bend ? NULL : mesh_gl(d->m);
	if (d->material && d->material->type == MATERIAL_EXHAUST_PLUME) {
		model_matrix_d(d, &model, &md);
		mat44_product(&view_matrix, &model, &mv);
		mat44_product(&proj_matrix, &mv, &mvp);
		draw_plume(g, d->material, &mvp, &mv);
		return;
	}
	if (d->material && (d->material->type == MATERIAL_SHRAPNEL ||
			d->material->type == MATERIAL_PARTICLES ||
			d->material->type == MATERIAL_EXPLOSION)) {
		display_model(d, &model);
		mat44_product(&view_matrix, &model, &mv);
		mat44_product(&proj_matrix, &mv, &mvp);
		if (d->material->type == MATERIAL_SHRAPNEL)
			draw_shrapnel(g, d->material, &mvp, &model);
		else if (d->material->type == MATERIAL_PARTICLES)
			draw_particles(g, d->material, &mvp);
		else
			draw_explosion(g, d->material, &mvp, &model);
		return;
	}
	surface_of(d, &sf);
	model_matrix_d(d, &model, &md);
	mat44_product(&view_matrix, &model, &mv);
	mat44_product(&proj_matrix, &mv, &mvp);
	if (d->material && d->material->type == MATERIAL_ATMOSPHERE) {
		draw_atmosphere(d, &model, &mvp);
		return;
	}
	if (is_ring(d)) {
		draw_ring(d, &model, &mvp);
		return;
	}
	if (d->material && d->material->type == MATERIAL_BLACK_HOLE) {
		draw_black_hole(d, g);
		return;
	}
	if (d->material && d->material->type == MATERIAL_WRECK)
		p = &wreck_program;
	else if (sf.transmission[1] > 0.0f)
		p = &glass_program;
	else if (is_planet(d) || sf.albedo_cube)
		p = &planet_program;
	else if (d->bend)
		p = &bent_program;
	else if (slide_level)
		p = &slide_program;
	else if (lod_fade != 0.0f)
		p = &fade_program;

	glUseProgram(p->id);
	if (p == &fade_program)
		glUniform1f(hdr_uniform(p, "u_LodFade"), lod_fade);
	if (p == &slide_program)
		glUniform1f(hdr_uniform(p, "u_Slide"), slide_share);
	shadow_uniforms(p, &md, d->scale);
	ring_shadow_uniforms(p);
	sun_transmittance_uniforms(p, is_planet(d) ? d : NULL);
	/* A planet is shadowed by planets, analytically, and the cascades are fitted to ships;
	 * the game keeps planets out of them both ways. */
	if (sf.unshadowed)
		glUniform1i(hdr_uniform(p, "u_ShadowMapEnabled"), 0);
	glUniformMatrix4fv(hdr_uniform(p, "u_MVP"), 1, GL_FALSE, &mvp.m[0][0]);
	glUniformMatrix4fv(hdr_uniform(p, "u_Model"), 1, GL_FALSE, &model.m[0][0]);
	glUniform3f(hdr_uniform(p, "u_EyePos"), eye_pos.v.x, eye_pos.v.y, eye_pos.v.z);
	glUniform3f(hdr_uniform(p, "u_LightPos"), light_pos.v.x, light_pos.v.y, light_pos.v.z);
	glUniform3fv(hdr_uniform(p, "u_SunIlluminance"), 1, sun_illuminance);
	/* A broken piece's own second light, the fire's, is in wreck_uniforms(). */
	if (p != &wreck_program) {
		glUniform3f(hdr_uniform(p, "u_AuxLightPos"), d->aux_light_pos.v.x,
				d->aux_light_pos.v.y, d->aux_light_pos.v.z);
		glUniform3f(hdr_uniform(p, "u_AuxLightColor"),
				d->aux_light_color[0] * settings->weapon_nits,
				d->aux_light_color[1] * settings->weapon_nits,
				d->aux_light_color[2] * settings->weapon_nits);
		glUniform3f(hdr_uniform(p, "u_AuxLightAt"), d->pos.v.x, d->pos.v.y, d->pos.v.z);
		glUniform1f(hdr_uniform(p, "u_AuxLightWrap"), d->aux_light_wrap);
	}
	glUniform1f(hdr_uniform(p, "u_SunAngularRadius"), sun_angular_radius);
	glUniform1f(hdr_uniform(p, "u_SkyScale"),
			is_planet(d) ? planet_sky_scale() : sky_light);
	glUniform1i(hdr_uniform(p, "u_HasIbl"), ibl_source != 0 && settings->ibl);
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_CUBE_MAP, prefiltered);
	glUniform1i(hdr_uniform(p, "u_Prefiltered"), 1);
	glUniform1f(hdr_uniform(p, "u_PrefilteredLevels"), (float) PREFILTER_LEVELS);
	glActiveTexture(GL_TEXTURE2);
	glBindTexture(GL_TEXTURE_CUBE_MAP, irradiance);
	glUniform1i(hdr_uniform(p, "u_Irradiance"), 2);
	glActiveTexture(GL_TEXTURE3);
	glBindTexture(GL_TEXTURE_2D, brdf_lut);
	glUniform1i(hdr_uniform(p, "u_BrdfLut"), 3);
	glUniform1i(hdr_uniform(p, "u_UseOcclusion"), settings->occlusion);
	glUniform1i(hdr_uniform(p, "u_AoSun"), settings->ao_sun);
	glUniform1f(hdr_uniform(p, "u_AoStrength"), settings->ao_strength);
	glUniform1i(hdr_uniform(p, "u_UseSurfaceMaps"), settings->surface_maps);
	glUniform1f(hdr_uniform(p, "u_Clearcoat"), sf.clearcoat);
	glUniform1f(hdr_uniform(p, "u_ClearcoatRoughness"), sf.clearcoat_roughness);
	glUniform1f(hdr_uniform(p, "u_Iridescence"), sf.iridescence);
	glUniform1f(hdr_uniform(p, "u_FilmThickness"), sf.film_thickness);
	glUniform1f(hdr_uniform(p, "u_Alpha"), d->alpha);
	glUniform1i(hdr_uniform(p, "u_Regolith"), sf.regolith);
	set_skew(p, d->skew);
	glUniform1f(hdr_uniform(p, "u_Minnaert"), sf.minnaert);
	if (p == &planet_program) {
		/* Planet and cubemap asteroid units: 1..15 (14 FS samplers + 1 VS sampler).
		 * Unit 0 is left unused so no non-2D sampler can collide with OpenGL's default. */
		glActiveTexture(GL_TEXTURE4);
		glBindTexture(GL_TEXTURE_CUBE_MAP, sf.albedo_cube);
		glUniform1i(hdr_uniform(p, "u_AlbedoCube"), 4);
		glUniform1i(hdr_uniform(p, "u_HasAlbedoCube"), sf.albedo_cube != 0);
		/* A planet's texture, calibrated to the planet's albedo; see hdr_material.h. */
		{
			float scale = 1.0f, mean[3];

			/* A planet's own maps are physical albedo already, material by material, and its
			 * Bond albedo comes out of them and its clouds; see make_planet_maps.py. */
			if (sf.game_cube && !sf.orm_cube) {
				planet_albedo(sf.game_cube, mean);
				scale = sf.bond_albedo / fmaxf(0.2126f * mean[0] +
						0.7152f * mean[1] + 0.0722f * mean[2], 1e-3f);
			}
			glUniform1f(hdr_uniform(p, "u_AlbedoCubeScale"), scale);
			cube_scale = scale;
		}
		glActiveTexture(GL_TEXTURE5);
		glBindTexture(GL_TEXTURE_CUBE_MAP, settings->normal_maps ? sf.normal_cube : 0);
		glUniform1i(hdr_uniform(p, "u_NormalCube"), 5);
		glUniform1i(hdr_uniform(p, "u_HasNormalCube"), settings->normal_maps && sf.normal_cube);
		glActiveTexture(GL_TEXTURE6);
		glBindTexture(GL_TEXTURE_CUBE_MAP, sf.orm_cube);
		glUniform1i(hdr_uniform(p, "u_OrmCube"), 6);
		glUniform1i(hdr_uniform(p, "u_HasOrmCube"), sf.orm_cube != 0);
		glActiveTexture(GL_TEXTURE8);
		glBindTexture(GL_TEXTURE_CUBE_MAP, sf.cloud_cube);
		glUniform1i(hdr_uniform(p, "u_CloudCube"), 8);
		glUniform1i(hdr_uniform(p, "u_HasClouds"), sf.cloud_cube != 0);
		glUniform1f(hdr_uniform(p, "u_CloudHeight"), sf.cloud_height);
		glActiveTexture(GL_TEXTURE9);
		glBindTexture(GL_TEXTURE_CUBE_MAP, sf.emission_cube);
		glUniform1i(hdr_uniform(p, "u_EmissionCube"), 9);
		glUniform1i(hdr_uniform(p, "u_HasEmissionCube"), sf.emission_cube != 0);
		glActiveTexture(GL_TEXTURE10);
		glBindTexture(GL_TEXTURE_CUBE_MAP, sf.pdetail_mask_cube);
		glUniform1i(hdr_uniform(p, "u_PDetailMask"), 10);
		glActiveTexture(GL_TEXTURE11);
		glBindTexture(GL_TEXTURE_2D_ARRAY, sf.pdetail_albedo);
		glUniform1i(hdr_uniform(p, "u_PDetailAlbedo"), 11);
		glActiveTexture(GL_TEXTURE12);
		glBindTexture(GL_TEXTURE_2D_ARRAY, sf.pdetail_normal);
		glUniform1i(hdr_uniform(p, "u_PDetailNormal"), 12);
		glActiveTexture(GL_TEXTURE13);
		glBindTexture(GL_TEXTURE_CUBE_MAP, sf.pdetail_mask2_cube);
		glUniform1i(hdr_uniform(p, "u_PDetailMask2"), 13);
		glUniform1i(hdr_uniform(p, "u_HasPDetail"), sf.pdetail_mask_cube && sf.pdetail_albedo &&
			sf.pdetail_normal && settings->planet_detail > 0.0f);
		glUniform1i(hdr_uniform(p, "u_HasPDetail2"), sf.pdetail_mask2_cube != 0);
		glUniform1f(hdr_uniform(p, "u_PDetailScale"), sf.pdetail_scale);
		glUniform1f(hdr_uniform(p, "u_PDetailStrength"), settings->planet_detail);
		glActiveTexture(GL_TEXTURE14);
		glBindTexture(GL_TEXTURE_CUBE_MAP, sf.height_cube);
		glUniform1i(hdr_uniform(p, "u_HeightCube"), 14);
		glUniform1i(hdr_uniform(p, "u_HasHeightCube"), sf.height_cube != 0);
		glUniform1f(hdr_uniform(p, "u_HeightMin"), sf.height_min * settings->height_scale);
		glUniform1f(hdr_uniform(p, "u_HeightMax"), sf.height_max * settings->height_scale);
		glUniform1i(hdr_uniform(p, "u_Water"), sf.water);
		glUniform3fv(hdr_uniform(p, "u_WaterColor"), 1, sf.water_color);
	} else {
		/* Non-planet 2D map units: 0..21 (7 is shadow map, 15 is ring shadow);
		 * unit 22 is reserved for WRECK fire LUT or GLASS scene depth. */
		bind_map(p, 0, "u_AlbedoMap", "u_HasAlbedoMap", sf.albedo_map);
		bind_map(p, 4, "u_NormalMap", "u_HasNormalMap", settings->normal_maps ? sf.normal_map : 0);
		bind_map(p, 5, "u_OrmMap", "u_HasOrmMap", sf.orm_map);
		bind_map(p, 6, "u_EmissionMap", "u_HasEmissionMap", sf.emission_map);
		bind_map(p, 8, "u_ExtMap", "u_HasExtMap", sf.ext_map);
		bind_map(p, 9, "u_GameEmit", "u_HasGameEmit", sf.emission_map ? 0 : sf.game_emit);
		glUniform1f(hdr_uniform(p, "u_GameEmitIntensity"), sf.game_emit_intensity);
		bind_map(p, 10, "u_DetailMask", "u_HasDetail", sf.detail_mask);
		bind_map(p, 11, "u_DetailAlbedo0", "u_HasDetailAlbedo0", sf.detail_albedo[0]);
		bind_map(p, 12, "u_DetailAlbedo1", "u_HasDetailAlbedo1", sf.detail_albedo[1]);
		bind_map(p, 13, "u_DetailNormal0", "u_HasDetailNormal0", sf.detail_normal[0]);
		bind_map(p, 14, "u_DetailNormal1", "u_HasDetailNormal1", sf.detail_normal[1]);
		bind_map(p, 16, "u_DetailAlbedo2", "u_HasDetailAlbedo2", sf.detail_albedo[2]);
		bind_map(p, 17, "u_DetailNormal2", "u_HasDetailNormal2", sf.detail_normal[2]);
		bind_map(p, 18, "u_DetailBrush", "u_HasDetailBrush", sf.detail_brush);
		/* Parallax occlusion, where the model has recesses and the march is on; the depth scaled
		 * as the model is drawn. */
		bind_map(p, 19, "u_HeightMap", "u_HasHeightMap",
			sf.parallax_steps > 0 && sf.height_depth > 0.0f ? sf.height_map : 0);
		glUniform1i(hdr_uniform(p, "u_ParallaxSteps"), sf.parallax_steps);
		glUniform1i(hdr_uniform(p, "u_ParallaxShadows"), sf.parallax_shadows);
		glUniform1f(hdr_uniform(p, "u_ParallaxDepth"), sf.height_depth * d->scale);
		bind_map(p, 20, "u_DetailAlbedo3", "u_HasDetailAlbedo3", sf.detail_albedo[3]);
		bind_map(p, 21, "u_DetailNormal3", "u_HasDetailNormal3", sf.detail_normal[3]);
		glUniform1f(hdr_uniform(p, "u_DetailScale"), sf.detail_scale);
		glUniform1f(hdr_uniform(p, "u_DetailBrushScale"), sf.detail_brush_scale);
		glUniform1i(hdr_uniform(p, "u_DetailRough"), sf.detail_rough);
	}
	glActiveTexture(GL_TEXTURE0);
	glUniform3fv(hdr_uniform(p, "u_Albedo"), 1, sf.albedo);
	glUniform1f(hdr_uniform(p, "u_Roughness"), sf.roughness);
	glUniform1f(hdr_uniform(p, "u_Metalness"), sf.metalness);
	if (p == &glass_program) {
		glUniform3fv(hdr_uniform(p, "u_Transmission"), 1, sf.transmission);
		if (water_uniforms(p, sf.vessel, &model, d->scale)) {
			/* In the water: its far side is drawn, over all that is nearer, for the
			 * shader reads how deep each pixel is and stops there. */
			glCullFace(GL_FRONT);
			glDisable(GL_DEPTH_TEST);
		}
	}
	glUniform1f(hdr_uniform(p, "u_Emission"), sf.emission);
	glUniform4f(hdr_uniform(p, "u_Lights"), d->alert, d->power_lost,
			d->compartment > 0.0f ? 1.0f / d->compartment : 0.0f, d->lights_time);
	set_heat(p, &sf);
	glUniform1f(hdr_uniform(p, "u_InShade"), sf.unshadowed ? d->in_shade : in_shade(d));
	/* Planetshine, onto everything but planets.  See pbr_lit.shader. */
	{
		const struct hdr_drawable *planet = sf.unshadowed || !settings->planetshine ? NULL :
							shining_planet();
		float albedo[3] = { 0.0f, 0.0f, 0.0f };
		float bond = planet && planet->pbr && planet->pbr->bond_albedo > 0.0f ?
				planet->pbr->bond_albedo : settings->planet_albedo;

		if (planet && planet->material->textured_planet.texture_id) {
			float lum, k;

			/* Calibrated as the planet's surface is, so the two agree. */
			planet_albedo((unsigned int) planet->material->textured_planet.texture_id,
					albedo);
			lum = 0.2126f * albedo[0] + 0.7152f * albedo[1] + 0.0722f * albedo[2];
			k = bond / fmaxf(lum, 1e-3f);
			albedo[0] *= k;
			albedo[1] *= k;
			albedo[2] *= k;
		} else if (planet) {
			albedo[0] = albedo[1] = albedo[2] = bond;
		}
		glUniform1i(hdr_uniform(p, "u_HasPlanet"), planet != NULL);
		if (planet) {
			glUniform3f(hdr_uniform(p, "u_PlanetPos"), planet->pos.v.x, planet->pos.v.y,
					planet->pos.v.z);
			glUniform1f(hdr_uniform(p, "u_PlanetRadius"), planet->scale);
			glUniform3fv(hdr_uniform(p, "u_PlanetAlbedo"), 1, albedo);
		}
	}
	glUniform1f(hdr_uniform(p, "u_Exposure"), exposure);
	if (p == &wreck_program)
		wreck_uniforms(p, d);
	glBindVertexArray(shared_vao);
	if (p == &bent_program)
		bind_bent(p, d->bend, bent = hdr_bent_mesh_pick(d->bend->mesh, lod_allowed(d) / d->scale));
	else if (p == &slide_program)
		bind_slide(p, slide_level);
	else
		bind_attributes(p, g);
	timed = ship_timed(d);
	/* Glass adds what it reflects to what it lets through, whatever share that is. */
	if (p == &glass_program)
		glBlendFunc(GL_ONE, GL_SRC1_COLOR);
	if (p == &slide_program) {
		if (settings->wireframe)
			glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
		glDrawElements(GL_TRIANGLES, slide_level->nindices, GL_UNSIGNED_INT, NULL);
		glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
	} else if (p == &bent_program) {
		glDrawElements(GL_TRIANGLES, bent->nindices, GL_UNSIGNED_INT, NULL);
	} else {
		glDrawArrays(GL_TRIANGLES, 0, g->nvertices);
	}
	if (p == &glass_program) {
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		glCullFace(GL_BACK);
		glEnable(GL_DEPTH_TEST);
	}
	if (timed)
		ship_time_end(&readout->ship_lit_ms, &readout->ship_lit_draws);
	glBindVertexArray(0);
	if (p == &wreck_program)
		glEnable(GL_CULL_FACE);
	if (sf.cloud_cube)
		draw_clouds(d, g, &model, &sf, cube_scale);
}

static int is_translucent(const struct hdr_drawable *d)
{
	return d->alpha < 1.0f || d->shield || d->gate || d->streak || d->tractor ||
		(d->material && (d->material->type == MATERIAL_ATMOSPHERE ||
		d->material->type == MATERIAL_BLACK_HOLE ||
		d->material->type == MATERIAL_TEXTURED_PARTICLE ||
		d->material->type == MATERIAL_TEXTURED_SHIELD ||
		d->material->type == MATERIAL_PLANETARY_LIGHTNING ||
		d->material->type == MATERIAL_WARP_GATE_EFFECT ||
		d->material->type == MATERIAL_ALPHA_BY_NORMAL ||
		d->material->type == MATERIAL_PLANETARY_RING_DUST ||
		d->material->type == MATERIAL_NEBULA ||
		d->material->type == MATERIAL_CITY ||
		(d->material->type == MATERIAL_TEXTURE_MAPPED_UNLIT &&
			d->material->texture_mapped_unlit.do_blend) ||
		d->material->type == MATERIAL_EXHAUST_PLUME ||
		d->material->type == MATERIAL_PARTICLES ||
		d->material->type == MATERIAL_EXPLOSION)) || is_ring(d);
}

struct depth_key {
	float dist;
	int index;
};

/* Room for n of them, kept from frame to frame. */
static struct depth_key *depth_keys(int n)
{
	static struct depth_key *key;
	static int room;

	if (n > room) {
		room = 2 * n;
		free(key);
		key = malloc(room * sizeof(*key));
	}
	return key;
}

/* Is any of d's bounding sphere in the part of the range being drawn? */
static int in_pass(const struct hdr_drawable *d)
{
	union vec3 rel;
	float r, z;

	if (!d->m || d->m->radius <= 0.0f)
		return 1;
	r = 1.5f * d->m->radius * largest_scale(d);	/* a billboard's corners reach past it */
	vec3_sub(&rel, &d->pos, &eye_pos);
	z = vec3_dot(&rel, &camera_fwd);
	return z + r >= pass_near && z - r <= pass_far;
}

static int nearer(const void *a, const void *b)
{
	const struct depth_key *x = a, *y = b;

	return x->dist < y->dist ? -1 : x->dist > y->dist;
}

/* How far D has turned into its coarser mesh M, 0 to 1: it starts to at the distance where M's
 * error is what is allowed, and has altogether by LOD_FADE_RANGE farther. */
#define LOD_FADE_RANGE 0.3f
static float lod_share(const struct hdr_drawable *d, const struct mesh *m)
{
	int i;

	for (i = 0; i < d->lods->n; i++)
		if (d->lods->level[i].m == m)
			return fminf((lod_allowed(d) / (d->lods->level[i].error * d->scale) - 1.0f) /
					LOD_FADE_RANGE, 1.0f);
	return 1.0f;
}

/* The next mesh finer than D's coarser mesh M, and its surface if it has one of its own. */
static struct mesh *lod_finer(const struct hdr_drawable *d, const struct mesh *m,
				const struct hdr_material **pbr)
{
	int i;

	for (i = d->lods->n - 1; i > 0; i--) {
		if (d->lods->level[i].m != m || !d->lods->level[i - 1].m)
			continue;
		if (d->lods->level[i - 1].pbr)
			*pbr = d->lods->level[i - 1].pbr;
		return d->lods->level[i - 1].m;
	}
	return d->m;
}

static void draw_counted(const struct hdr_drawable *d)
{
	if (d->m) {
		cost.scene_tris += slide_level ? slide_level->nindices / 3 : d->m->ntriangles;
		cost.scene_draws++;
	}
	draw_one(d);
}

/* The solid things in the view, in the order they came, or nearest surface first. */
static void draw_opaque(const struct hdr_scene *s)
{
	struct depth_key *key = depth_keys(s->ndrawables);
	int i, n = 0;

	for (i = 0; i < s->ndrawables; i++) {
		const struct hdr_drawable *d = &s->drawable[i];
		union vec3 rel;

		if (d->shadow_only || is_translucent(d) || !in_view(d) || !in_pass(d))
			continue;
		vec3_sub(&rel, &d->pos, &eye_pos);
		key[n].dist = vec3_magnitude(&rel) - (d->m ? d->m->radius * d->scale : 0.0f);
		key[n++].index = i;
	}
	if (settings->front_to_back)
		qsort(key, n, sizeof(key[0]), nearer);
	for (i = 0; i < n; i++) {
		const struct hdr_drawable *d = &s->drawable[key[i].index];
		struct hdr_drawable level = *d;
		float share;

		slide_level = slide_for(d, lod_allowed(d));
		if (slide_level) {
			draw_counted(d);
			slide_level = NULL;
			continue;
		}
		if (!d->lods || settings->lod_pixels <= 0.0f) {
			draw_counted(d);
			continue;
		}
		level.m = lod_mesh(d, lod_allowed(d), &level.pbr);
		share = lod_share(d, level.m);
		if (share >= 1.0f) {
			draw_counted(&level);
			continue;
		}
		/* Part way: SHARE of the pixels from this mesh, the rest from the next finer. */
		lod_fade = fmaxf(share, 1e-3f);
		draw_counted(&level);
		lod_fade = -lod_fade;
		level.pbr = d->pbr;
		level.m = lod_finer(d, level.m, &level.pbr);
		draw_counted(&level);
		lod_fade = 0.0f;
	}
}

/* What is blended, farthest first, as each is drawn over what is behind it.  Where two are as far
 * -- a planet's air and its rings are both centred on it -- in the order they came. */
static int farther(const void *a, const void *b)
{
	const struct depth_key *x = a, *y = b;

	return x->dist > y->dist ? -1 : x->dist < y->dist ? 1 : x->index - y->index;
}

static void draw_blended(const struct hdr_scene *s)
{
	struct depth_key *key = depth_keys(s->ndrawables);
	int i, n = 0, capture = 0;

	for (i = 0; i < s->ndrawables; i++) {
		const struct hdr_drawable *d = &s->drawable[i];
		union vec3 rel;

		if (d->shadow_only || !is_translucent(d) || !in_pass(d))
			continue;
		vec3_sub(&rel, &d->pos, &eye_pos);
		key[n].dist = vec3_magnitude(&rel);
		key[n++].index = i;
		if ((d->material && d->material->type == MATERIAL_EXPLOSION) ||
				(d->pbr && d->pbr->water_radius > 0.0f) || d->tractor)
			capture = 1;
	}
	if (capture)
		capture_scene_depth();
	qsort(key, n, sizeof(key[0]), farther);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glDepthMask(GL_FALSE);
	for (i = 0; i < n; i++)
		draw_one(&s->drawable[key[i].index]);
	glDepthMask(GL_TRUE);
	glDisable(GL_BLEND);
}

static void draw_pass(const struct hdr_scene *s, float near, float far)
{
	pass_near = near;
	pass_far = far;
	hdr_mat44_perspective(&proj_matrix, s->fov, (float) screen_w / (float) screen_h, near, far);
	draw_opaque(s);
	if (far >= s->far_plane) {
		/* At the far plane, so only where nothing has been drawn. */
		glDepthRange(1.0, 1.0);
		glDepthFunc(GL_LEQUAL);
		draw_sky(s);
		glDepthFunc(GL_LESS);
		glDepthRange(0.0, 1.0);
	}
	draw_blended(s);
}

static void draw_scene(const struct hdr_scene *s)
{
	cost_stamp(0);
	render_shadow_map(s);
	cost_stamp(1);
	if (s->pass_boundary > s->near_plane && s->pass_boundary < s->far_plane) {
		draw_pass(s, s->pass_boundary, s->far_plane);
		glClear(GL_DEPTH_BUFFER_BIT);
		/* A little farther than the boundary, to cover the seam. */
		draw_pass(s, s->near_plane, s->pass_boundary * 1.001f);
	} else {
		draw_pass(s, s->near_plane, s->far_plane);
	}
	glUseProgram(0);
	cost_stamp(2);
}

/* A spherical billboard's model matrix, from the camera's basis. */
static void display_model(const struct hdr_drawable *d, struct mat44 *model)
{
	if (d->material && d->material->billboard_type == MATERIAL_BILLBOARD_TYPE_SPHERICAL) {
		hdr_mat44_identity(model);
		model->m[0][0] = view_matrix.m[0][0] * d->scale;
		model->m[0][1] = view_matrix.m[1][0] * d->scale;
		model->m[0][2] = view_matrix.m[2][0] * d->scale;
		model->m[1][0] = view_matrix.m[0][1] * d->scale;
		model->m[1][1] = view_matrix.m[1][1] * d->scale;
		model->m[1][2] = view_matrix.m[2][1] * d->scale;
		model->m[2][0] = view_matrix.m[0][2] * d->scale;
		model->m[2][1] = view_matrix.m[1][2] * d->scale;
		model->m[2][2] = view_matrix.m[2][2] * d->scale;
		model->m[3][0] = d->pos.v.x;
		model->m[3][1] = d->pos.v.y;
		model->m[3][2] = d->pos.v.z;
	} else {
		hdr_mat44_from_quat_pos(model, &d->orientation, &d->pos, d->scale);
		hdr_mat44_stretch(model, &d->nscale);
	}
}

#define EV_MIN (-16.0f)		/* a starlit sky with no sun meters about -13 */
#define EV_MAX 24.0f		/* the sunburn radius meters about 20 */

static float clamp_ev(float ev)
{
	return ev < EV_MIN ? EV_MIN : ev > EV_MAX ? EV_MAX : ev;
}

/* A meter makes whatever it reads a mid tone, so a starlit sky, metered, comes out as bright
 * as a sunlit hull: the sky is the light, and brighter than anything it lights, so it burns
 * nearly white.  The eye does not see it so.  Night looks dark, because the key -- the tone
 * the scene's adapting luminance is shown at -- falls with that luminance.  Krawczyk,
 * Myszkowski and Seidel (2005) fitted it as
 *
 *	key(L) = 1.03 - 2 / (2 + log10(L + 1)),	L in nits,
 *
 * near 0.73 in sunlight and 0.03 by starlight.  The meters here are calibrated for sunlight,
 * so this is the stops by which a dimmer key takes the exposure down from theirs: none in
 * full sun, about four and a half under the stars alone. */
static float night_stops(float adapting_nits)
{
	float sun = 127000.0f / (float) M_PI;
	float key_sun = 1.03f - 2.0f / (2.0f + log10f(sun + 1.0f));
	float key = 1.03f - 2.0f / (2.0f + log10f(fmaxf(adapting_nits, 0.0f) + 1.0f));

	if (!settings->night_key || adapting_nits >= sun)
		return 0.0f;
	return log2f(key_sun / fmaxf(key, 1e-3f));
}

static void set_metered(float ev, float adapting_nits)
{
	float night = night_stops(adapting_nits);

	metered_ev100 = clamp_ev(ev + night);
	if (readout) {
		readout->metered_ev100 = metered_ev100;
		readout->night_stops = night;
	}
}

/* The incident meter: expose for the light falling on the scene, whatever the frame
 * happens to show, by the incident light meter's equation EV100 = log2(E S / C), with ISO
 * S = 100 and the flat receptor's C = 250.  In full sun that is EV 15.6, the sunny 16
 * rule; sunlit things come out as they would in a photograph, and the stars, as in every
 * photograph taken in sunlight, do not show.  Out of the sun only the sky is left, pi times
 * its mean luminance, and the camera opens up until it does show.
 *
 * The sun is taken as it is where the camera is, so the camera opens up in a planet's
 * shadow.
 *
 * And the camera follows only part of any change: of the stops between the light here and
 * the light at the reference distance in full sun, it takes up settings->adaptation.  The
 * rest shows, as an eye's incomplete adaptation does (Stevens): further out the scene dims
 * and the sky, whose luminance does not change, comes up; near the star the hulls burn; in
 * a planet's shadow it is darker, as well as exposed for.  This is the game's distance
 * falloff -- the inverse square through an adaptation of 0.77 is its 1/d^0.46 -- moved from
 * the light, where it bent the contrast between lit and shaded, into the camera. */
static void meter_incident(float sun_lux, float reference_lux)
{
	float sky = (float) M_PI * sky_mean * sky_light;
	float e = sun_lux + sky;
	float ev_here = log2f(fmaxf(e, 1e-6f) * 100.0f / 250.0f);
	float ev_ref = log2f(fmaxf(reference_lux + sky, 1e-6f) * 100.0f / 250.0f);

	/* A white diffuser under that light has luminance E / pi, which is what adapts. */
	set_metered(ev_ref + settings->adaptation * (ev_here - ev_ref), e / (float) M_PI);
}

/* The frame meter, as a camera's would be, but a centre weighted average is no good here: a
 * sunlit ship against black space is a small bright thing in a frame that is nearly all
 * darkness, and an average exposes for the darkness and burns the ship out.  So this takes
 * the brightest part of the frame, the 90th to the 99th percentile of luminance -- the 99th
 * to leave out the sun's disc and the stars -- and exposes so that it comes out a light
 * grey.  A ship smaller than a tenth of the frame is still lost in it; that is what the
 * incident meter is for.
 *
 * The frame is read back to the CPU and sorted.  That stalls the GPU, which a game could
 * not afford; it is for setting the incident meter by. */
#define METER_LOW 0.90f
#define METER_HIGH 0.99f
#define METER_KEY 0.35f		/* what the metered luminance is exposed to */

static int compare_float(const void *a, const void *b)
{
	float x = *(const float *) a, y = *(const float *) b;

	return (x > y) - (x < y);
}

static void meter(void)
{
	int lo = (int) (METER_LOW * METER_W * METER_H);
	int hi = (int) (METER_HIGH * METER_W * METER_H);
	float sum = 0.0f, lum;
	int i;

	glBindFramebuffer(GL_FRAMEBUFFER, meter_fbo);
	glViewport(0, 0, METER_W, METER_H);
	glUseProgram(meter_program.id);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, hdr_color);
	glUniform1i(hdr_uniform(&meter_program, "u_Hdr"), 0);
	glUniform1f(hdr_uniform(&meter_program, "u_Exposure"), exposure);
	hdr_draw_fullscreen_triangle();
	glReadPixels(0, 0, METER_W, METER_H, GL_RED, GL_FLOAT, meter_log);
	qsort(meter_log, METER_W * METER_H, sizeof(meter_log[0]), compare_float);
	for (i = lo; i < hi; i++)
		sum += meter_log[i];
	lum = exp2f(sum / (float) (hi - lo));
	/* exposure = key / lum, and exposure = 1 / (1.2 * 2^EV). */
	set_metered(log2f(lum / (1.2f * METER_KEY)), lum);
}

/* Toward what was metered, exponentially, in stops, as games do (Unreal's eye adaptation,
 * after Pattanaik et al. 2000): never straight to the meter, which would pump as bright
 * things crossed the frame.  Far faster into the light than out of it, as the eye is -- though
 * the eye takes many minutes to adapt fully to the dark, and a game cannot.
 *
 * An exponential alone takes as long over ten stops as over one, so going from full sun into
 * a planet's shadow the stars came up as if switched on.  The eye's sensitivity in the dark
 * climbs at about so many stops a minute instead, so into the dark there is a limit on the
 * rate, settings->dark_adaptation: a little dimming is soon followed, and a great deal takes
 * long, and may well be over before the camera gets there.  Into the light there is one too,
 * settings->light_adaptation, ten times as fast: coming out of the shadow dazzles for a
 * moment.  The first frame goes straight there. */
#define ADAPT_TO_LIGHT 0.4f	/* seconds, time constant, as EV rises, within the limit */
#define ADAPT_TO_DARK 2.0f	/* as it falls, within the limit */
static void adapt(float dt)
{
	float tau, change;

	if (!adapted || dt <= 0.0f) {
		adapted_ev100 = metered_ev100;
		adapted = 1;
		return;
	}
	tau = metered_ev100 > adapted_ev100 ? ADAPT_TO_LIGHT : ADAPT_TO_DARK;
	change = (metered_ev100 - adapted_ev100) * (1.0f - expf(-dt / tau));
	adapted_ev100 += fminf(fmaxf(change, -settings->dark_adaptation * dt),
				settings->light_adaptation * dt);
}

/* From uv in the bloom's first level to uv in the frame. */
static void bloom_to_frame(float scale[2], float offset[2])
{
	scale[0] = 2.0f * bloom_w[0] / screen_w;
	scale[1] = 2.0f * bloom_h[0] / screen_h;
	offset[0] = -2.0f * bloom_margin_x / screen_w;
	offset[1] = -2.0f * bloom_margin_y / screen_h;
}

/* The sun, when it is out of the frame but in the bloom's margin, fading to nothing across it.
 * What stands before it there is not drawn, so only a planet's shadow on the camera hides it. */
static void bloom_sun(const float scale[2], const float offset[2])
{
	struct hdr_program *p = &bloom_sun_program;
	float ty = tanf(0.5f * camera_fov), tx = ty * screen_w / screen_h, light[3];
	float ahead = vec3_dot(&sun_dir, &camera_fwd), out, k;
	union vec3 right, up;
	int i;

	if (ahead <= 0.0f)
		return;
	vec3_cross(&right, &camera_fwd, &camera_up);
	vec3_normalize_self(&right);
	vec3_cross(&up, &right, &camera_fwd);
	/* How far out of the frame it is, 1 at the margin's edge.  Its disc has a width, so it may
	 * be partly out already just inside the frame. */
	out = (fmaxf(fabsf(vec3_dot(&sun_dir, &right)) / tx, fabsf(vec3_dot(&sun_dir, &up)) / ty) /
		ahead - 1.0f) / (2.0f * BLOOM_MARGIN);
	if (out >= 1.0f)
		return;
	out = fmaxf(out, 0.0f);
	k = (1.0f - out * out * (3.0f - 2.0f * out)) * (1.0f - (float) shade_at(&eye_pos, NULL));
	for (i = 0; i < 3; i++)		/* no more than pbr_sky lets it be */
		light[i] = k * fminf(sun_luminance[i] * exposure, 60000.0f);
	vec3_mul_self(&right, tx);
	vec3_mul_self(&up, ty);
	glUseProgram(p->id);
	glUniform2fv(hdr_uniform(p, "u_Scale"), 1, scale);
	glUniform2fv(hdr_uniform(p, "u_Offset"), 1, offset);
	glUniform3fv(hdr_uniform(p, "u_Forward"), 1, &camera_fwd.vec[0]);
	glUniform3fv(hdr_uniform(p, "u_Right"), 1, &right.vec[0]);
	glUniform3fv(hdr_uniform(p, "u_Up"), 1, &up.vec[0]);
	glUniform3fv(hdr_uniform(p, "u_SunDir"), 1, &sun_dir.vec[0]);
	glUniform1f(hdr_uniform(p, "u_SunRadius"), sun_angular_radius);
	glUniform3fv(hdr_uniform(p, "u_SunLight"), 1, light);
	glEnable(GL_BLEND);
	glBlendFunc(GL_ONE, GL_ONE);
	hdr_draw_fullscreen_triangle();
	glDisable(GL_BLEND);
}

/* Down the chain from the frame, then back up it, each level added onto the one above. */
static void bloom(void)
{
	static const float one[2] = { 1.0f, 1.0f }, zero[2] = { 0.0f, 0.0f };
	float scale[2], offset[2];
	int i;

	bloom_to_frame(scale, offset);

	glUseProgram(downsample_program.id);
	glUniform1i(hdr_uniform(&downsample_program, "u_Source"), 0);
	glActiveTexture(GL_TEXTURE0);
	for (i = 0; i < BLOOM_LEVELS; i++) {
		int sw = i ? bloom_w[i - 1] : screen_w, sh = i ? bloom_h[i - 1] : screen_h;

		glBindFramebuffer(GL_FRAMEBUFFER, bloom_fbo[i]);
		glViewport(0, 0, bloom_w[i], bloom_h[i]);
		glBindTexture(GL_TEXTURE_2D, i ? bloom_tex[i - 1] : hdr_color);
		glUseProgram(downsample_program.id);
		glUniform2f(hdr_uniform(&downsample_program, "u_Texel"), 1.0f / sw, 1.0f / sh);
		glUniform2fv(hdr_uniform(&downsample_program, "u_Scale"), 1, i ? one : scale);
		glUniform2fv(hdr_uniform(&downsample_program, "u_Offset"), 1, i ? zero : offset);
		hdr_draw_fullscreen_triangle();
		if (i == 0)
			bloom_sun(scale, offset);
	}
	glUseProgram(upsample_program.id);
	glUniform1i(hdr_uniform(&upsample_program, "u_Source"), 0);
	glUniform1f(hdr_uniform(&upsample_program, "u_Weight"), BLOOM_OCTAVE_WEIGHT);
	glUniform2fv(hdr_uniform(&upsample_program, "u_Scale"), 1, one);
	glUniform2fv(hdr_uniform(&upsample_program, "u_Offset"), 1, zero);
	glEnable(GL_BLEND);
	glBlendFunc(GL_ONE, GL_ONE);
	for (i = BLOOM_LEVELS - 2; i >= 0; i--) {
		glBindFramebuffer(GL_FRAMEBUFFER, bloom_fbo[i]);
		glViewport(0, 0, bloom_w[i], bloom_h[i]);
		glBindTexture(GL_TEXTURE_2D, bloom_tex[i + 1]);
		glUniform2f(hdr_uniform(&upsample_program, "u_Texel"), 1.0f / bloom_w[i + 1],
				1.0f / bloom_h[i + 1]);
		hdr_draw_fullscreen_triangle();
	}
	glDisable(GL_BLEND);
}

/* From nits to the screen, into the default framebuffer, where the HUD then draws. */
static void end_frame(const struct hdr_target *target)
{
	static int frames_checked;

	glDisable(GL_DEPTH_TEST);
	glDisable(GL_BLEND);
	if (settings->auto_exposure == HDR_EXPOSURE_FRAME)
		meter();
	if (settings->bloom > 0.0f)
		bloom();
	if (settings->smaa) {
		glBindFramebuffer(GL_FRAMEBUFFER, ldr_fbo);
		glViewport(0, 0, screen_w, screen_h);
	} else {
		glBindFramebuffer(GL_FRAMEBUFFER, target->fbo);
		glViewport(target->x, target->y, screen_w, screen_h);
	}
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_BLEND);
	glUseProgram(resolve_program.id);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, hdr_color);
	glUniform1i(hdr_uniform(&resolve_program, "u_Hdr"), 0);
	glUniform1f(hdr_uniform(&resolve_program, "u_Exposure"), 1.0f);
	{
		float wb[3] = { 1.0f, 1.0f, 1.0f }, sol[3], none[3] = { 0.0f, 0.0f, 0.0f }, lum;
		int i;

		/* Balanced to the Sun's light: its colour divided out, keeping luminance. */
		if (settings->white_balance) {
			sun_color(5778.0f, none, sol);
			for (i = 0; i < 3; i++)
				wb[i] = 1.0f / fmaxf(sol[i], 1e-3f);
			lum = 0.2126f * wb[0] + 0.7152f * wb[1] + 0.0722f * wb[2];
			for (i = 0; i < 3; i++)
				wb[i] /= lum;
		}
		glUniform3fv(hdr_uniform(&resolve_program, "u_WhiteBalance"), 1, wb);
	}
	/* The top of the chain is BLOOM_LEVELS blurs, weighted 1, w, w^2 ..., so it holds
	 * the sum of those weights in frames' worth of light. */
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, bloom_tex[0]);
	glUniform1i(hdr_uniform(&resolve_program, "u_Bloom"), 1);
	{
		float weights = 0.0f, w = 1.0f, scale[2], offset[2];
		int i;

		bloom_to_frame(scale, offset);
		glUniform2f(hdr_uniform(&resolve_program, "u_BloomScale"), 1.0f / scale[0],
				1.0f / scale[1]);
		glUniform2f(hdr_uniform(&resolve_program, "u_BloomOffset"), -offset[0] / scale[0],
				-offset[1] / scale[1]);

		for (i = 0; i < BLOOM_LEVELS; i++, w *= BLOOM_OCTAVE_WEIGHT)
			weights += w;
		glUniform1f(hdr_uniform(&resolve_program, "u_BloomStrength"),
				settings->bloom / weights);
	}
	glActiveTexture(GL_TEXTURE0);
	hdr_draw_fullscreen_triangle();
	glUseProgram(0);
	if (settings->smaa) {
		smaa_pass(&smaa_edge_program, smaa_edge_fbo, 0, 0, "u_AlbedoTex", ldr_color,
				NULL, 0, NULL, 0);
		smaa_pass(&smaa_blend_program, smaa_blend_fbo, 0, 0, "u_EdgeTex", smaa_edge_tex,
				"u_AreaTex", smaa_area_tex, "u_SearchTex", smaa_search_tex);
		smaa_pass(&smaa_neighbour_program, target->fbo, target->x, target->y, "u_AlbedoTex",
				ldr_color, "u_BlendTex", smaa_blend_tex, NULL, 0);
		glUseProgram(0);
	}
	cost_stamp(3);
	if (frames_checked < 3) {
		frames_checked++;
		hdr_check_gl_errors("hdr_renderer frame");
	}
}

static int renderer_state;	/* 0 not tried, 1 ready, -1 cannot */

void hdr_renderer_reload_shaders(void)
{
	if (renderer_state <= 0)
		return;
	hdr_program_reload(&lit_program);
	hdr_program_reload(&planet_program);
	hdr_program_reload(&wreck_program);
	hdr_program_reload(&fade_program);
	hdr_program_reload(&slide_program);
	hdr_program_reload(&slide_depth_program);
	hdr_program_reload(&bent_program);
	hdr_program_reload(&bent_depth_program);
	hdr_program_reload(&sky_program);
	hdr_program_reload(&resolve_program);
	hdr_program_reload(&prefilter_program);
	hdr_program_reload(&irradiance_program);
	hdr_program_reload(&brdf_program);
	hdr_program_reload(&meter_program);
	hdr_program_reload(&downsample_program);
	hdr_program_reload(&upsample_program);
	hdr_program_reload(&bloom_sun_program);
	hdr_program_reload(&depth_program);
	if (hdr_program_reload(&atmosphere_program) == 0)
		bind_transmittance_output(&atmosphere_program);
	if (hdr_program_reload(&glass_program) == 0)
		bind_transmittance_output(&glass_program);
	hdr_program_reload(&ring_program);
	hdr_program_reload(&black_hole_program);
	hdr_program_reload(&clouds_program);
	hdr_program_reload(&jet_program);
	hdr_program_reload(&tractor_program);
	if (hdr_program_reload(&shell_program) == 0)
		bind_shield_ubo(&shell_program);
	hdr_program_reload(&gate_program);
	hdr_program_reload(&particle_program);
	hdr_program_reload(&sprite_program);
	hdr_program_reload(&streak_program);
	hdr_program_reload(&shield_program);
	hdr_program_reload(&rim_program);
	hdr_program_reload(&lightning_program);
	hdr_program_reload(&warpgate_program);
	hdr_program_reload(&city_program);
	hdr_program_reload(&by_normal_program);
	hdr_program_reload(&line_program);
	hdr_program_reload(&dust_program);
	hdr_program_reload(&plume_program);
	hdr_program_reload(&shrapnel_program);
	hdr_program_reload(&particles_program);
	hdr_program_reload(&explosion_program);
	{
		struct hdr_program *p[3] = { &smaa_edge_program, &smaa_blend_program,
						&smaa_neighbour_program };
		int i;

		for (i = 0; i < 3; i++) {
			if (hdr_program_reload(p[i]) != 0)
				continue;
			glBindAttribLocation(p[i]->id, 0, "a_Position");
			glBindAttribLocation(p[i]->id, 1, "a_TexCoord");
			glLinkProgram(p[i]->id);
		}
	}
	/* Bake again, with whatever changed. */
	ibl_source = 0;
	if (brdf_lut)
		glDeleteTextures(1, &brdf_lut);
	brdf_lut = 0;
}

void hdr_renderer_sky_changed(void)
{
	ibl_source = 0;
}

/* Everything of GL's this renderer changes that graph_dev, which shares the context, may have been
 * counting on. */
struct gl_state {
	GLboolean depth_test, cull_face, blend, polygon_offset, multisample, framebuffer_srgb;
	GLboolean depth_mask;
	GLint viewport[4], fbo, program, vao, array_buffer, active_texture, depth_func, cull;
	GLint blend_src_rgb, blend_dst_rgb, blend_src_alpha, blend_dst_alpha;
	GLfloat clear_color[4];
};

static void save_state(struct gl_state *s)
{
	s->depth_test = glIsEnabled(GL_DEPTH_TEST);
	s->cull_face = glIsEnabled(GL_CULL_FACE);
	s->blend = glIsEnabled(GL_BLEND);
	s->polygon_offset = glIsEnabled(GL_POLYGON_OFFSET_FILL);
	s->multisample = glIsEnabled(GL_MULTISAMPLE);
	s->framebuffer_srgb = glIsEnabled(GL_FRAMEBUFFER_SRGB);
	glGetBooleanv(GL_DEPTH_WRITEMASK, &s->depth_mask);
	glGetIntegerv(GL_VIEWPORT, s->viewport);
	glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &s->fbo);
	glGetIntegerv(GL_CURRENT_PROGRAM, &s->program);
	glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &s->vao);
	glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &s->array_buffer);
	glGetIntegerv(GL_ACTIVE_TEXTURE, &s->active_texture);
	glGetIntegerv(GL_DEPTH_FUNC, &s->depth_func);
	glGetIntegerv(GL_CULL_FACE_MODE, &s->cull);
	glGetIntegerv(GL_BLEND_SRC_RGB, &s->blend_src_rgb);
	glGetIntegerv(GL_BLEND_DST_RGB, &s->blend_dst_rgb);
	glGetIntegerv(GL_BLEND_SRC_ALPHA, &s->blend_src_alpha);
	glGetIntegerv(GL_BLEND_DST_ALPHA, &s->blend_dst_alpha);
	glGetFloatv(GL_COLOR_CLEAR_VALUE, s->clear_color);
}

static void set_enabled(GLenum cap, GLboolean on)
{
	if (on)
		glEnable(cap);
	else
		glDisable(cap);
}

static void restore_state(const struct gl_state *s)
{
	set_enabled(GL_DEPTH_TEST, s->depth_test);
	set_enabled(GL_CULL_FACE, s->cull_face);
	set_enabled(GL_BLEND, s->blend);
	set_enabled(GL_POLYGON_OFFSET_FILL, s->polygon_offset);
	set_enabled(GL_MULTISAMPLE, s->multisample);
	set_enabled(GL_FRAMEBUFFER_SRGB, s->framebuffer_srgb);
	glDepthMask(s->depth_mask);
	glViewport(s->viewport[0], s->viewport[1], s->viewport[2], s->viewport[3]);
	glBindFramebuffer(GL_FRAMEBUFFER, s->fbo);
	glUseProgram(s->program);
	glBindVertexArray(s->vao);
	glBindBuffer(GL_ARRAY_BUFFER, s->array_buffer);
	glActiveTexture(s->active_texture);
	glDepthFunc(s->depth_func);
	glCullFace(s->cull);
	glBlendFuncSeparate(s->blend_src_rgb, s->blend_dst_rgb, s->blend_src_alpha, s->blend_dst_alpha);
	glClearColor(s->clear_color[0], s->clear_color[1], s->clear_color[2], s->clear_color[3]);
}

/* A mesh's buffers go when it does; see graph_dev/mesh_cache.h. */
static void free_mesh(void *mesh)
{
	struct gl_mesh *g = mesh;

	glDeleteBuffers(1, &g->vbo);
	if (g->ibo)
		glDeleteBuffers(1, &g->ibo);
	free(g);
}

/* Compile the shaders and work out the tables, the first time.  Returns whether it can draw. */
static int get_ready(void)
{
	if (renderer_state == 0) {
		renderer_state = -1;
		mesh_gl_info_free_hdr = free_mesh;
		if (!glBindFragDataLocationIndexed || !glQueryCounter ||
				!glGetUniformBlockIndex || !glUniformBlockBinding || !glBindBufferBase)
			fprintf(stderr, "hdr: this needs OpenGL 3.3\n");
		else if (load_programs() == 0)
			renderer_state = 1;
	}
	return renderer_state > 0;
}

int hdr_renderer_prepare(void)
{
	struct gl_state saved;

	if (renderer_state != 0)
		return renderer_state > 0 ? 0 : -1;
	save_state(&saved);
	get_ready();
	restore_state(&saved);
	return renderer_state > 0 ? 0 : -1;
}

int hdr_renderer_draw(const struct hdr_scene *s, const struct hdr_target *target)
{
	struct gl_state saved;
	int rc = -1;

	if (renderer_state < 0 || target->width < 1 || target->height < 1)
		return -1;
	save_state(&saved);
	glDisable(GL_FRAMEBUFFER_SRGB);
	glDisable(GL_MULTISAMPLE);
	if (get_ready()) {
		if (resize(target->width, target->height) == 0) {
			begin_frame(s);
			draw_scene(s);
			end_frame(target);
			rc = 0;
		} else {
			renderer_state = -1;
		}
	}
	restore_state(&saved);
	return rc;
}
