/*
	Copyright (C) 2010 Stephen M. Cameron
	Author: Stephen M. Cameron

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
#ifndef ENTITY_PRIVATE_H__
#define ENTITY_PRIVATE_H__

struct entity {
	struct mesh *m;
	struct mesh *low_poly;
	struct mesh *high_poly;
	int visible;
	float x, y, z; /* world coords */
	float cx, cy, cz; /* camera coords */
	float sx, sy; /* screen coords */
	union vec3 scale;
	float dist3dsqrd;
	float emit_intensity; /* Range 0.0 - 1.0. Multiplied with material emit intensity. */
	int color;
	int shadecolor;
	float alpha;
	int render_style;
	void *user_data;
	union quat orientation;

	struct material *material_ptr;

	union vec3 e_pos;
	union vec3 e_scale;
	union quat e_orientation;
	struct entity *parent;
	int entity_child_index; /* Index into cx->entity_child_list[] */
	float in_shade;
	int e_visible;
	float lights_power; /* for the HDR renderer: how much of the power that its lights need it has, 0 to 1 */
	int red_alert; /* likewise: whether they are red */
	unsigned int variant; /* tells apart, for the HDR renderer, entities that share a mesh; 0 is none */
	int no_cast_shadow; /* if set, this entity is not rendered into the shadow map */
	unsigned char onscreen; /* if screen coords are valid */
	int being_removed;
#define CHECK_ENTITY_CHILD_LIST_FOR_CYCLES 1
#if CHECK_ENTITY_CHILD_LIST_FOR_CYCLES
	int visited;
#endif
};

struct entity_child {
	int child_entity_index;		/* Index into cx->entity_list[] */
	int next_entity_child_index;	/* Index into cx->entity_child_list[] */
#if CHECK_ENTITY_CHILD_LIST_FOR_CYCLES
	int visited;
#endif
};

struct frustum {
	float near, far;
	float top, bottom, left, right;
	struct mat44d v_matrix;
	struct mat44d vp_matrix;
	struct mat44d p_matrix;
	struct mat44 vp_matrix_no_translate;
	float planes[6][4];
};

struct camera_info {
	float x, y, z;		/* position of camera */
	float lx, ly, lz;	/* where camera is looking */
	float ux, uy, uz;	/* up vector */
	float near, far;
	float angle_of_view;
	int xvpixels, yvpixels;
	struct frustum frustum;
	int renderer;
};

struct entity_context {
	int (*scene_renderer)(struct entity_context *cx); /* see entity_context_set_scene_renderer() */
	int skybox_deferred;
	struct snis_object_pool *entity_pool;
	struct entity *entity_list; /* array, [maxobjs] */
	int maxobjs;
	int maxchildren;
	struct snis_object_pool *entity_child_pool;
	struct entity_child *entity_child_list; /* array, [maxchildren] */
	int nfar_to_near_entity_depth;
	int nnear_to_far_entity_depth;
	int *far_to_near_entity_depth; /* array [maxobjs] */
	int *near_to_far_entity_depth; /* array [maxobjs] */
	struct camera_info camera;
#if SPACEDUST
	struct entity *space_dust;
	struct mesh *space_dust_mesh;
	int ndust_motes; /* = 0; */
	float space_dust_radius;
#endif

#if MOVING_STARFIELD
	/* The star field is a separate cloud from the space dust above, and the two are
	 * independent: either, both or neither may be up.  They only look alike.  The dust
	 * fills a sphere the camera sits inside and is meant to streak past; the star field
	 * is held at arm's length so that it cannot. */
	struct entity *star_field;
	struct mesh *star_field_mesh;
	int nstar_field; /* = 0; */
	float star_field_radius;
	union vec3 star_field_last_camera;
	int star_field_have_last_camera;
#endif

	struct mat41 light;
	float window_offset_x, window_offset_y;
	float ambient;

	/* Star-coloured lighting: the star's colour (0..1 rgb) and two strengths, from
	 * which the lit shaders' star-tinted light colour and complementary ambient
	 * colour are derived per frame (see star_light.c / set_star_light_tint()).  The
	 * defaults -- white star, strengths 0 -- reproduce the untinted look exactly:
	 * the light colour stays white and the ambient colour stays vec3(ambient). */
	float star_color[3];
	float star_light_tint;
	float star_dark_tint;
	float star_shadow_darkening;

	/* Screen size of model at which we switch between lo/hi poly models, if available */
	/* Possibly this threshold should be per mesh, rather than per entity context. */
	float hi_lo_poly_pixel_threshold;

#ifdef WITH_ILDA_SUPPORT
	int framenumber;
	FILE *f;
#endif
};

struct entity_transform {
	struct mat44d m_no_scale;
	struct mat44d m;
	struct mat44 mvp;
	struct mat44 mv;
	struct mat44d *vp;
	struct mat44d *v;
	struct mat33 normal;
};

#endif

