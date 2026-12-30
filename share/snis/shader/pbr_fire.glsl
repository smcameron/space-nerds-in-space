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

/* What something hot looks like, for the HDR renderer: a blackbody's luminance and colour by its
 * temperature, from Planck's law and the CIE 1931 observer -- see bake_fire_luminance() in
 * hdr/hdr_renderer.c -- in nits, linear RGB.
 *
 * Luminance climbs about as the tenth power of the temperature where fires burn: a 1500 K glow
 * is a quarter of sunlit white paint, 2000 K fourteen times it, 3000 K nine hundred times.  That
 * is what a brightness chosen for the display cannot follow, and why a fireball's white heart
 * and its dull red edge are so far apart.
 *
 * u_FireHeat scales every temperature looked up: a dial for how hot the fires burn, 1 as
 * the game sets them.
 *
 * With WRECK, for pbr_lit.shader drawing a broken ship's piece, the terms along its tear as well:
 * see below.  In one file with the luminance, which they use, because the game's shader loader
 * takes a program in at most five files. */

/* Not in a vertex stage: in a .shader's fragment stage, or in either of a .vert/.frag pair's,
 * which are built with neither INCLUDE_ defined. */
#if !defined(INCLUDE_VS)

uniform sampler2D u_FireLuminance;	/* nits, linear RGB; a 2D texture one texel high */
uniform vec3 u_FireRange;	/* its lowest kelvin, its highest, and 1 / (highest - lowest) */
uniform float u_FireHeat;

vec3 fire_luminance(float kelvin)
{
	float k = kelvin * u_FireHeat;

	if (k <= u_FireRange.x)
		return vec3(0.0);
	return texture(u_FireLuminance,
			vec2(clamp((k - u_FireRange.x) * u_FireRange.z, 0.0, 1.0), 0.5)).rgb;
}

#endif

/* A broken ship's piece, for pbr_lit.shader built with WRECK: what the game's wreck.shader does
 * along the tear, as functions pbr_lit lays over its own surface.
 *
 * The noise, the soot band's shape, the glowing edge and the burning front are wreck.shader's,
 * line for line, so that the piece breaks, sooted and burns where and when the game's does.
 * What is new here is what they do to the surface: the soot is a material -- carbon black,
 * dielectric and matte, filling in the fine relief -- rather than a darkening, and the glow is
 * light, a blackbody's luminance at the temperature wreck.shader gives it, as the rest of a ship's
 * death is (fire_luminance(), above).  See pbr_lit.shader.
 *
 * In the piece's own coordinates, as wreck.shader has them: v_ObjectPos is its v_Model. */

#if defined(WRECK) && defined(INCLUDE_FS)

/* Soot: carbon black.  About 4% reflectance, as the game's own darkening takes it to; matte; and
 * it fills in the plates and grooves the normal map stands for, most of the way. */
#define SOOT_ALBEDO 0.04
#define SOOT_ROUGHNESS 0.875
#define SOOT_FLATTEN 0.7

/* The inside of the hull: bare structure, never painted, metal.  Darker than polished steel's
 * reflectance of about 0.56, being grimy, and rough. */
#define INTERIOR_F0 0.45
#define INTERIOR_ROUGHNESS 0.6

uniform float u_Scorch;		/* width of the sooted band, hull radii */
uniform float u_EdgeWidth;	/* width of the glowing edge, hull radii */
uniform float u_EdgeTemp;	/* kelvin */
uniform float u_HullRadius;	/* world units, to put the noise in hull radii */
uniform float u_Dissolve;	/* how far in from the torn edge the piece is eaten, hull radii */
uniform float u_BurnGlow;	/* how hot the burning front runs, 0 to 1 */
uniform float u_Preheat;	/* width of the dull red zone ahead of the front, hull radii */
uniform float u_Time;		/* seconds, for the front's flicker */
/* The fire's own light on the piece, in the game's units, and their luminance at 1. */
uniform float u_FireNits;
uniform vec3 u_AuxLightPos;
uniform vec3 u_AuxLightColor;
uniform float u_AuxLightWrap;

/* Dave Hoskins' hash without sine, as in explosion.shader. */
float wreck_hash13(vec3 p)
{
	p = fract(p * 0.1031);
	p += dot(p, p.zyx + 31.32);
	return fract((p.x + p.y) * p.z);
}

float wreck_noise(vec3 p)
{
	vec3 i = floor(p);
	vec3 f = fract(p);
	vec3 u = f * f * (3.0 - 2.0 * f);

	return mix(mix(mix(wreck_hash13(i), wreck_hash13(i + vec3(1.0, 0.0, 0.0)), u.x),
			mix(wreck_hash13(i + vec3(0.0, 1.0, 0.0)),
				wreck_hash13(i + vec3(1.0, 1.0, 0.0)), u.x),
			u.y),
		mix(mix(wreck_hash13(i + vec3(0.0, 0.0, 1.0)),
				wreck_hash13(i + vec3(1.0, 0.0, 1.0)), u.x),
			mix(wreck_hash13(i + vec3(0.0, 1.0, 1.0)),
				wreck_hash13(i + vec3(1.0, 1.0, 1.0)), u.x),
			u.y),
		u.z);
}

/* The point, in hull radii, that the noise is a function of. */
vec3 wreck_q(vec3 model_pos)
{
	return model_pos / max(u_HullRadius, 0.001);
}

/* How far the burning front is ahead of this point, hull radii: below 0, it is gone. */
float wreck_front(float edge, vec3 q)
{
	return edge + (wreck_noise(q * 14.0) - 0.5) * 0.6 * u_Dissolve - u_Dissolve;
}

float wreck_ragged(vec3 q)
{
	return 0.45 + 0.9 * wreck_noise(q * 9.0) * (0.6 + 0.4 * wreck_noise(q * 31.0));
}

/* How sooted, 0 to 1: fully at the edge, out to a ragged band's width. */
float wreck_soot(float edge, vec3 q)
{
	return 1.0 - smoothstep(0.0, max(u_Scorch * wreck_ragged(q), 0.0001), edge);
}

/* The torn metal's glow as it cools, and the burning front's, in nits: wreck.shader's bands and
 * temperatures, each glowing as a blackbody at its temperature over the band it covers. */
vec3 wreck_glow(float edge, float front, vec3 q)
{
	float glow_edge = 1.0 - smoothstep(0.0, max(u_EdgeWidth * (0.5 + wreck_ragged(q)), 0.0001),
						edge);
	vec3 color = fire_luminance(u_EdgeTemp) * glow_edge;

	if (u_Dissolve > 0.0) {
		float flicker = wreck_noise(q * 22.0 + vec3(0.0, 0.0, u_Time * 2.3));
		float burning, hot, preheat;

		flicker = 0.25 + 1.5 * flicker * flicker *
				(0.6 + 0.4 * wreck_noise(q * 7.0 - vec3(u_Time * 0.9)));
		burning = 1.0 - smoothstep(0.0, max(u_EdgeWidth * 1.5, 0.0001), front);
		hot = mix(1100.0, 1800.0, u_BurnGlow) + 250.0 * (flicker - 1.0);
		color += fire_luminance(hot) * burning;
		preheat = 1.0 - smoothstep(0.0, max(u_Preheat, 0.0001), front);
		color += fire_luminance(1050.0) * preheat * preheat * (1.0 - burning);
	}
	return color;
}

#endif
