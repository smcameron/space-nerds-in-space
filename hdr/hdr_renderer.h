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
#ifndef HDR_RENDERER_H__
#define HDR_RENDERER_H__

/* The HDR renderer: a second way to draw the 3D view, physically based and in high dynamic range,
 * beside graph_dev's.  It draws a struct hdr_scene (hdr_scene.h) into a framebuffer already tone
 * mapped, for the 2D to go over as usual.  hdr_entities.h is the game's way in.
 *
 * Desktop OpenGL 3.3 only: there is no GLES version. */

struct hdr_scene;
struct mesh;

/* Where the picture goes. */
struct hdr_target {
	unsigned int fbo;
	int x, y, width, height;
};

/* Loads the shaders, which takes some seconds: better done while the game is starting.
 * Returns 0 if ready, or -1 if this machine cannot run the HDR renderer. */
int hdr_renderer_prepare(void);

/* Draws the scene, having loaded the shaders if nothing has yet.  Returns 0, or -1,
 * having said why once, if this machine cannot do it, with nothing drawn.  The GL state is left
 * as it was, but for what is bound to the texture units. */
int hdr_renderer_draw(const struct hdr_scene *s, const struct hdr_target *target);

/* The sky's texture has been loaded or changed: light the scene by it anew. */
void hdr_renderer_sky_changed(void);
void hdr_renderer_reload_shaders(void);

/* What of a loaded sky, in its own linear units, to take as its ordinary brightness when setting
 * how bright it is: its median, or a fixed level for an 8 bit one. */
float hdr_sky_level(unsigned int cubemap);

#endif
