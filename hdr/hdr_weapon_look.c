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
#include <math.h>
#include <stdint.h>

#include "quat.h"
#include "energy_beam.h"
#include "hdr_scene.h"
#include "hdr_weapon_look.h"

/* What a beam's strands' brightness by their width comes to, in core radii. */
#define BEAM_LIGHT 3.2f

const struct weapon_look weapon_looks[WEAPON_LOOKS] = {
	[WEAPON_LOOK_ANY] = {
		.name = "any",
		.bolt_color = { 0.10f, 1.0f, 0.22f }, .beam_color = { 1.0f, 0.09f, 0.03f },
		.bolt = { { .length = 26.0f, .radius = 0.5f, .core = 14.0f, .glow = 0.9f, .taper = 0.4f } },
	},
	[WEAPON_LOOK_WALLUNNI] = {
		.name = "wallunni",
		.bolt_color = { 0.10f, 1.0f, 0.22f }, .beam_color = { 0.10f, 1.0f, 0.22f },
		.bolt = { { .length = 26.0f, .radius = 0.5f, .core = 14.0f, .glow = 0.9f, .taper = 0.4f } },
		.beam = { .strands = 1, .width = { 1.6f }, .brightness = { 1.0f }, .sharpness = { 14.0f } },
		.tractor_color = { 0.25f, 0.60f, 1.0f },
		.tractor = HDR_TRACTOR_SMOOTH,
	},
	[WEAPON_LOOK_ZARKON] = {
		.name = "zarkon",
		.bolt_color = { 1.0f, 0.045f, 0.02f }, .beam_color = { 1.0f, 0.045f, 0.02f },
		.bolt = {
			{ .length = 7.0f, .radius = 0.5f, .core = 17.0f, .glow = 0.9f, .taper = 0.08f },
			{ .behind = 11.0f, .length = 7.0f, .radius = 0.5f, .core = 17.0f, .glow = 0.9f,
				.taper = 0.08f },
			{ .behind = 22.0f, .length = 7.0f, .radius = 0.5f, .core = 17.0f, .glow = 0.9f,
				.taper = 0.08f },
		},
		.beam = { .strands = 3, .width = { 0.8f, 0.8f }, .brightness = { 1.0f, 1.0f },
			.sharpness = { 30.0f, 30.0f }, .apart = 0.95f },
		.tractor_color = { 0.22f, 0.25f, 1.0f },
		.tractor = HDR_TRACTOR_PRISM,
	},
	[WEAPON_LOOK_SCHAAZBAUT] = {
		.name = "schaazbaut",
		.bolt_color = { 1.0f, 0.22f, 0.02f }, .beam_color = { 1.0f, 0.22f, 0.02f },
		.bolt = {
			{ .length = 24.0f, .radius = 0.5f, .core = 9.0f, .glow = 0.9f, .taper = 0.3f,
				.wander = 0.5f, .restrike = 0.04f },
			{ .behind = 1.0f, .length = 25.0f, .radius = 0.2f, .core = 7.5f, .glow = 0.5f,
				.taper = 0.3f, .wander = 1.8f, .restrike = 0.03f },
			{ .behind = 3.0f, .length = 25.0f, .radius = 0.2f, .core = 7.5f, .glow = 0.5f,
				.taper = 0.3f, .wander = 2.4f, .restrike = 0.03f },
		},
		.beam = { .strands = 6, .width = { 1.3f, 2.6f }, .brightness = { 0.8f, 0.5f },
			.sharpness = { 12.0f, 200.0f }, .wander = { 0.7f, 3.0f }, .apart = 0.8f,
			.restrike = 0.05f, .flow = 20.0f, .swell = 0.7f, .swell_length = 40.0f },
		.tractor_color = { 0.45f, 0.65f, 1.0f },
		.tractor = HDR_TRACTOR_ARCS,
	},
	[WEAPON_LOOK_VEKKAZI] = {
		.name = "vekkazi",
		.bolt_color = { 0.04f, 0.85f, 0.70f }, .beam_color = { 0.04f, 0.85f, 0.70f },
		.bolt = {
			{ .length = 26.0f, .radius = 0.32f, .core = 11.0f, .glow = 0.8f, .taper = 0.4f,
				.apart = 0.7f, .turn = 0.45f, .spin = 22.0f },
			{ .length = 26.0f, .radius = 0.32f, .core = 11.0f, .glow = 0.8f, .taper = 0.4f,
				.apart = 0.7f, .phase = M_PI, .turn = 0.45f, .spin = 22.0f },
		},
		.beam = { .strands = 3, .width = { 0.5f, 1.0f }, .brightness = { 0.25f, 1.0f },
			.sharpness = { 12.0f, 25.0f }, .apart = 1.5f, .turn = 0.1f, .spin = -14.0f },
		.tractor_color = { 0.50f, 0.35f, 1.0f },
		.tractor = HDR_TRACTOR_WOUND,
	},
	[WEAPON_LOOK_TOVARI] = {
		.name = "tovari",
		.bolt_color = { 1.0f, 0.50f, 0.13f }, .beam_color = { 1.0f, 0.50f, 0.13f },
		.bolt = {
			{ .length = 6.0f, .radius = 1.1f, .core = 14.0f, .glow = 1.0f, .taper = 0.5f },
			{ .behind = 3.0f, .length = 36.0f, .radius = 0.5f, .core = 5.0f, .glow = 0.6f,
				.taper = 0.5f },
		},
		.beam = { .strands = 1, .width = { 2.0f }, .brightness = { 1.0f }, .sharpness = { 9.0f },
			.flow = 60.0f, .swell = 1.5f, .swell_length = 30.0f },
		.tractor_color = { 0.60f, 0.75f, 1.0f },
		.tractor = HDR_TRACTOR_GRAINS,
	},
};

void weapon_look_beam(struct energy_beam *beam, const struct beam_look *b, float length)
{
	float light = 0.0f;
	int i;

	beam->narcs = b->strands;
	beam->meander_amplitude = 0.0f;
	beam->spiral_pitch = b->turn * length;
	beam->spin = b->spin;
	beam->emitter_scale = 1.0f;
	beam->impact_scale = 1.0f;
	for (i = 0; i < b->strands; i++) {
		struct energy_beam_arc *a = &beam->arc[i];
		int other = i > 0;

		a->amplitude = b->wander[other] * beam->core_radius;
		a->frequency = other ? 0.12f : 0.05f;
		a->speed = 1.0f;
		a->drift = b->flow;
		a->restrike = b->restrike;
		a->offset_radius = other ? b->apart * beam->core_radius : 0.0f;
		/* Aslant, so that they are apart from the side and from above. */
		a->offset_phase = other ? 0.75f * M_PI + 2.0f * M_PI * (i - 1) / (b->strands - 1) : 0.0f;
		a->half_width = b->width[other] * beam->core_radius;
		a->flicker = b->swell;
		a->flicker_frequency = b->swell_length > 0.0f ? 1.0f / b->swell_length : 0.0f;
		a->brightness = b->brightness[other];
		a->tint[0] = a->tint[1] = a->tint[2] = 1.0f;
		light += b->brightness[other] * b->width[other] / sqrtf(b->sharpness[other] / 12.0f);
	}
	for (i = 0; i < b->strands; i++)
		beam->arc[i].brightness *= BEAM_LIGHT / light;
}
