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

/* the HDR renderer's stand-in for the game's filmic.glsl, for a game effect shader drawn as light.
 *
 * The game's effect shaders end by tone mapping their own emission into display colour, with
 * filmic_tonemap() or filmic_display(); in place of filmic.glsl these hand it back as radiance
 * instead -- u_Nits at an emission of 1, by the frame's exposure -- so the game's shader is used
 * verbatim and its output lands in the HDR frame, to be exposed and bloomed with everything
 * else.  Unclamped: the frame is half float.  Alpha passes through: the shader premultiplies by
 * it after the call, as the game's blend expects.
 *
 * A shader that also lights things by the star adds that light to its emission before the call,
 * so the caller gives it the star and ambient in the same units -- illuminance over pi u_Nits --
 * and what it lights comes out at its physical luminance too.
 *
 * A hot thing's glow is not the effect's own, which is a brightness chosen for the display, but
 * worked out from its temperature (pbr_fire.glsl, which this needs in front of it), times how much
 * of what is drawn there is glowing: so u_Nits is only the unit everything is carried in.  Capped
 * where pbr_lit caps its own, so that a fireball's white heart cannot overflow the half float
 * frame. */

uniform float u_Nits;		/* luminance at an emission of 1 */
uniform float u_Exposure;

vec4 filmic_tonemap(vec4 color)
{
	return vec4(color.rgb * u_Nits * u_Exposure, color.a);
}

vec3 filmic_display(vec3 color)
{
	return min(color * u_Nits * u_Exposure, vec3(60000.0));
}

#if !defined(INCLUDE_VS) && !defined(NO_FIRE)
vec3 fire_glow(vec3 glow, float kelvin, float coverage)
{
	return fire_luminance(kelvin) * coverage / u_Nits;
}
#endif
