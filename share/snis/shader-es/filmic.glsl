uniform float u_FilmicTonemapping;
uniform float u_TonemappingGain;

vec4 filmic_tonemap(vec4 color) {
     float dont_tonemap = 1.0 - u_FilmicTonemapping;
     vec3 x = max(vec3(0.0), color.rgb - 0.004);
     x = u_TonemappingGain * (x * (6.2 * x + 0.5)) / (x * (6.2 * x + 1.7) + 0.06);
     return dont_tonemap * color + vec4(u_FilmicTonemapping * x, color.a);
}

/* Two calls for a shader that draws something glowing, so that a renderer working in light rather
 * than display colour can put its own in their place. */

/* Emission, plus any light it gives back, to the colour to show. */
vec3 filmic_display(vec3 color)
{
	return clamp(filmic_tonemap(vec4(color, 1.0)).rgb, 0.0, 1.0);
}

/* What something at KELVIN gives out: GLOW, as the shader worked it out for the display.
 * COVERAGE is how much of what is drawn there is glowing. */
vec3 fire_glow(vec3 glow, float kelvin, float coverage)
{
	return glow;
}
