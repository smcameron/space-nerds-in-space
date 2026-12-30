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
#ifndef HDR_ENTITIES_H__
#define HDR_ENTITIES_H__

struct entity_context;

/* Draws an entity context with the HDR renderer: give it to entity_context_set_scene_renderer(). */
int hdr_render_entities(struct entity_context *cx);

/* How far from the star a scene is exposed for, the light falling off as the inverse square from
 * there; 0 for light that does not fall off.  240000 unless set. */
void hdr_set_star_reference_distance(float distance);

#endif
