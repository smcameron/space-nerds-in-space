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

/* the HDR renderer's drawing of the game's effects as they are today -- weapons, shield hits, sparks,
 * warps, wormholes, nebulae, cities and lightning -- as light.  Each mode follows the game's own
 * shader's formula, and turns what it would have shown on the display into luminance.
 *
 * By default, a blended unlit sprite -- a beam's strip, its flash, a torpedo, a spark, a wormhole,
 * one of a nebula's planes: the game's textured shader draws its texture, premultiplied, by its
 * tint and alpha; here the texture is light, u_Nits where it is full, by the frame's exposure.
 *
 * SHIELD: today's shield effect's sphere -- textured-cubemap-shield-per-pixel.shader, its cubemap
 * looked up by the point on the sphere, premultiplied, by the effect's fading alpha -- as light,
 * likewise.
 *
 * RIM: the shield effect's cyan shell, which the game draws with its atmosphere material: a limb
 * glow LIT by the star, not one of its own.  atmosphere.frag's formula, as the share of the
 * light the shell sends back, lit by the sun's and the sky's illuminance as a diffuser is: so it
 * comes out at its physical luminance, not as an atmosphere the size of a ship would scatter.
 * Its colour is not by the alpha, as the game's is not: the effect fading only lets more of what
 * is behind it through.
 *
 * LIGHTNING: planetary-lightning.shader's patch of the lightning texture, faded out from its
 * middle, as light.
 *
 * WARPGATE: warp-gate-effect.shader's warp tunnel texture scrolled across the gate's disc, and
 * its rippling bands, as light.
 *
 * BEAM: energy_beam.shader's strip, one arc of an energy beam: a hard bright core in a wide glow
 * across it, by the arc's brightness there, which is in the texture coordinate along it.  Without
 * the game's clamp: the core is far brighter than white, and the bloom makes its glare of that.
 *
 * BY_NORMAL: alpha_by_normal.shader's shell, clearer or fuller by how far it faces the camera, as
 * light.
 *
 * CITY: city.shader's two parts: by day the city's texture lit by the sun, as a diffuser is; by
 * night, as the light falls away, its emission texture's lights, as light. */

#define PI 3.14159265

#if defined(INCLUDE_VS)

uniform mat4 u_MVP;
uniform mat4 u_Model;

in vec3 a_Position;
in vec3 a_Normal;
in vec2 a_TexCoord;

out vec2 v_TexCoord;
out vec3 v_ObjectPos;
out vec3 v_WorldPos;
out vec3 v_WorldNormal;

void main()
{
	v_TexCoord = a_TexCoord;
	v_ObjectPos = a_Position;
	v_WorldPos = (u_Model * vec4(a_Position, 1.0)).xyz;
	v_WorldNormal = normalize(mat3(u_Model) * a_Normal);
	gl_Position = u_MVP * vec4(a_Position, 1.0);
}

#endif

#if defined(INCLUDE_FS)

uniform float u_Alpha;
uniform float u_Nits;		/* luminance where the texture is full */
uniform float u_Exposure;
uniform vec3 u_Tint;
uniform int u_Premultiply;	/* the texture came through a loader that does not premultiply */

#if defined(SHIELD)
uniform samplerCube u_Texture;
#elif defined(CITY)
uniform sampler2D u_Texture;
uniform sampler2D u_EmitTexture;
uniform vec3 u_LightPos;
uniform vec3 u_SunIlluminance;	/* lux, coloured */
uniform float u_InShade;
#elif defined(BY_NORMAL)
uniform vec3 u_EyePos;
uniform int u_Invert;		/* brightest facing the camera, not edge on */
#elif defined(RIM)
uniform vec3 u_EyePos;
uniform vec3 u_LightPos;
uniform vec3 u_SunIlluminance;	/* lux, coloured */
uniform float u_SkyIlluminance;	/* lux, grey */
uniform vec3 u_RimColor;
uniform float u_RimBrightness;	/* the game's atmosphere brightness */
#else
uniform sampler2D u_Texture;
#endif
#if defined(BEAM)
uniform vec4 u_Profile;		/* the core's brightness, the glow's; the core's sharpness, the glow's falloff */
uniform float u_EdgeFade;	/* where across the strip it starts to close to nothing */
#endif
#if defined(LIGHTNING) || defined(WARPGATE)
uniform vec2 u_U1V1;		/* lightning: the patch's corner; warp gate: the scroll, u1 and u2 */
uniform float u_Width;		/* lightning: the patch's width */
#endif

in vec2 v_TexCoord;
in vec3 v_ObjectPos;
in vec3 v_WorldPos;
in vec3 v_WorldNormal;

out vec4 f_FragColor;

/* A texture's colour as light.  graph_dev's are sRGB textures, which the hardware has decoded
 * already. */
vec3 srgb_to_linear(vec3 c)
{
#if defined(TEXTURES_ARE_LINEAR)
	return c;
#endif
	return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(0.04045, c));
}

void main()
{
#if defined(RIM)
	vec3 n = normalize(v_WorldNormal);
	vec3 v = normalize(v_WorldPos - u_EyePos);
	vec3 l = normalize(u_LightPos - v_WorldPos);
	float eyedot = max(0.0, 1.0 - abs(dot(n, v)));
	float eyedot2 = eyedot * eyedot;
	float lightdot = dot(n, l);
	float path_length = 1.0 / max(abs(lightdot), 0.05);
	vec3 extinction = exp(-vec3(1.0, 2.4, 5.5) * (path_length - 1.0) * 0.05);
	float attenuation = min(1.0 - eyedot, 0.25);
	float share;

	attenuation = 15.0 * attenuation * attenuation;
	share = attenuation * u_RimBrightness * eyedot2 * 0.7;
	vec3 lit = u_RimColor * (1.25 * share * lightdot * extinction * u_SunIlluminance +
				share * u_SkyIlluminance) / PI;

	f_FragColor = vec4(min(max(lit, vec3(0.0)) * u_Exposure, vec3(60000.0)),
				clamp(1.25 * share * lightdot * u_Alpha, 0.0, 1.0));
#elif defined(BY_NORMAL)
	float facing = max(dot(normalize(v_WorldNormal), normalize(u_EyePos - v_WorldPos)), 0.0);
	float f = facing * facing * facing;
	float a = u_Alpha * (u_Invert != 0 ? f : 1.0 - f);

	f_FragColor = vec4(min(u_Tint * a * u_Nits * u_Exposure, vec3(60000.0)), a);
#elif defined(BEAM)
	float d2 = v_TexCoord.y * v_TexCoord.y;
	float across = u_Profile.x * exp(-d2 * u_Profile.z) + u_Profile.y / (1.0 + d2 * u_Profile.w);

	across *= 1.0 - smoothstep(u_EdgeFade, 1.0, abs(v_TexCoord.y));
	f_FragColor = vec4(min(max(u_Tint * v_TexCoord.x * across, vec3(0.0)) * u_Nits * u_Exposure,
				vec3(60000.0)), 0.0);
#elif defined(CITY)
	vec3 n = normalize(v_WorldNormal);
	float light_dot = dot(n, normalize(u_LightPos - v_WorldPos));
	float direct = clamp(light_dot, 0.0, 1.0);
	float shadow = 1.0 - u_InShade;
	float emit_fade = clamp((0.1 - light_dot) / 0.1, 0.0, 1.0);
	vec4 albedo = texture(u_Texture, v_TexCoord);
	vec4 emit = texture(u_EmitTexture, v_TexCoord);
	vec3 diff_color = srgb_to_linear(albedo.rgb) * u_SunIlluminance / PI * direct * shadow;
	float diff_alpha = albedo.a * direct * shadow;
	vec3 emit_color = srgb_to_linear(emit.rgb) * u_Nits * emit_fade;
	float emit_alpha = emit.a * emit_fade;
	vec3 color = (diff_color * diff_alpha + emit_color * emit_alpha) * u_Tint * u_Alpha;

	f_FragColor = vec4(min(color * u_Exposure, vec3(60000.0)),
				clamp(diff_alpha + emit_alpha, 0.0, 1.0) * u_Alpha);
#else
#if defined(SHIELD)
	vec4 t = texture(u_Texture, v_ObjectPos);
#elif defined(WARPGATE)
	vec4 t = texture(u_Texture, vec2(mix(u_U1V1.x, u_U1V1.y, v_TexCoord.x), v_TexCoord.y));
#else
	vec4 t = texture(u_Texture, v_TexCoord);
#endif
	/* Premultiplied, as every texture is loaded: the colour's luminance, out to its fringe. */
	vec3 c = srgb_to_linear(t.rgb) * u_Tint;
	float a = t.a;

	if (u_Premultiply != 0)
		c *= a;

#if defined(LIGHTNING)
	{
		vec2 middle = u_U1V1 + vec2(0.5 * u_Width);
		float d = max((0.5 * u_Width - length(v_TexCoord - middle)) / (0.5 * u_Width), 0.0);

		c *= 0.5 * d;
		a *= 0.3 * d;
	}
#elif defined(WARPGATE)
	{
		float bands = 0.25 * (1.0 + sin(10.0 * PI * (abs(u_U1V1.x - 0.5) + 0.5) * v_TexCoord.x)) +
				0.25 * (1.0 + cos(5.0 * u_U1V1.y * 0.1 * v_TexCoord.y));

		c *= bands;
		a *= bands;
	}
#endif
	/* The game chose its alphas, and how they fade, by adding the texture's colour to a picture
	 * already encoded for the display.  The same fade in light is that one decoded. */
	f_FragColor = vec4(min(c * u_Nits * u_Exposure * pow(u_Alpha, 2.2), vec3(60000.0)),
				a * u_Alpha);
#endif
}

#endif
