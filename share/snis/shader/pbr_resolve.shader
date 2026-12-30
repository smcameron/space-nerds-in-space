/* The HDR renderer's last pass: from luminance in nits to the screen.
 *
 * Exposure first, as a camera's: EV100 to a scale (Lagarde and de Rousiers 2014, with the
 * 1.2 lens and sensor constant), so that a scene exposed at EV 15 shows a sunlit grey card
 * mid grey.  Then the bloom, mixed in rather than added, so that it moves light around and
 * makes none.  Then a filmic curve, ACES as fitted by Narkowicz (2015), then sRGB encoding and
 * a little dither to keep dark gradients from banding.
 */
#if defined(INCLUDE_VS)

out vec2 v_Uv;

void main()
{
	vec2 corner[3] = vec2[3](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));

	v_Uv = corner[gl_VertexID] * 0.5 + 0.5;
	gl_Position = vec4(corner[gl_VertexID], 0.0, 1.0);
}

#endif

#if defined(INCLUDE_FS)

uniform sampler2D u_Hdr;
uniform float u_Exposure;	/* any exposure not already applied; 1 normally */
uniform sampler2D u_Bloom;
uniform float u_BloomStrength;	/* 0 none */
uniform vec2 u_BloomScale, u_BloomOffset;	/* the frame's place in it, which is wider */
uniform vec3 u_WhiteBalance;	/* the camera's white, as a gain per channel; see hdr/hdr_material.h */

in vec2 v_Uv;

out vec4 f_FragColor;

vec3 aces_fitted(vec3 x)
{
	return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

vec3 linear_to_srgb(vec3 c)
{
	return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
}

float dither(vec2 p)
{
	return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453) - 0.5;
}

void main()
{
	vec3 c = texture(u_Hdr, v_Uv).rgb;

	c = mix(c, texture(u_Bloom, v_Uv * u_BloomScale + u_BloomOffset).rgb, u_BloomStrength) * u_Exposure * u_WhiteBalance;

	c = linear_to_srgb(aces_fitted(c));
	f_FragColor = vec4(c + dither(gl_FragCoord.xy) / 255.0, 1.0);
}

#endif
