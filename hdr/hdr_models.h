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
#ifndef HDR_MODELS_H__
#define HDR_MODELS_H__

struct mesh;
struct hdr_drawable;
union quat;

/* Detailed models with physically based maps, which the HDR renderer draws in place of the game's.
 *
 * hdr_models.txt, in the asset directory, lists them, a line each: the name of one of the game's
 * model files, and the start of the names of the files that take its place, in the asset
 * directory:
 *
 *	destroyer.stl pbr/destroyer/destroyer
 *
 * That is pbr/destroyer/destroyer.slide, the mesh, which make_slide_mesh makes, in the same place
 * and at the same size as the game's; and its maps, all optional, as the labs' compress_maps
 * makes them: destroyer-albedo.ktx2, -normal, -orm (occlusion, roughness, metalness), -emission,
 * -ext (clear coat and iridescence), and -detail_mask with the tiles it chooses between and
 * -detail.txt with their scale.
 *
 * One is loaded once it is first to be drawn, a file a frame, and until then the game's own is
 * drawn. */

/* Read the list; no file is no list.  Call it before the models are read. */
void hdr_models_read_list(const char *asset_dir);

/* The game has read model file FILE as M.  And has turned or scaled M since. */
void hdr_model_attach(const struct mesh *m, const char *file);
void hdr_model_rotate(const struct mesh *m, const union quat *q);
void hdr_model_scale(const struct mesh *m, float scale);

/* Of the thread that draws: load a little of what is wanted, once a frame; and put a drawable's
 * detailed model in the place of its mesh, if it has one and it is ready. */
void hdr_models_load_some(void);
void hdr_model_dress(struct hdr_drawable *d);

#endif
