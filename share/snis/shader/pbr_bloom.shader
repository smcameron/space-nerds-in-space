/* The HDR renderer's bloom: the frame blurred very wide, as a lens and the eye blur it, added in
 * a little.  Nothing is thresholded, so nothing decides what blooms: everything does, by its
 * share of the light, and only what is thousands of times brighter than its surroundings --
 * the sun -- shows it.
 *
 * The chain is Jimenez's (Call of Duty: Advanced Warfare, 2014).  DOWNSAMPLE halves the
 * frame again and again with a thirteen tap filter that does not shimmer as things move;
 * UPSAMPLE then climbs back with a three by three tent, each level added onto the one above
 * at u_Weight, so that the result is a sum of blurs of every width, each octave wider
 * carrying u_Weight as much light as the one inside it.
 *
 * The chain covers more than the frame, black but for the sun, which SUN draws there: just out
 * of the picture, it still glows into it.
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

uniform sampler2D u_Source;
uniform vec2 u_Texel;		/* one texel of the source, in uv */
uniform float u_Weight;		/* UPSAMPLE: what the wider level is added at */
uniform vec2 u_Scale, u_Offset;	/* from this target's uv to the source's */

in vec2 v_Uv;

out vec4 f_FragColor;

vec3 tap(float x, float y)
{
	return texture(u_Source, v_Uv * u_Scale + u_Offset + vec2(x, y) * u_Texel).rgb;
}

#if defined(DOWNSAMPLE)
void main()
{
	vec3 c = tap(0.0, 0.0) * 0.125;

	c += (tap(-2.0, 2.0) + tap(2.0, 2.0) + tap(-2.0, -2.0) + tap(2.0, -2.0)) * 0.03125;
	c += (tap(0.0, 2.0) + tap(-2.0, 0.0) + tap(2.0, 0.0) + tap(0.0, -2.0)) * 0.0625;
	c += (tap(-1.0, 1.0) + tap(1.0, 1.0) + tap(-1.0, -1.0) + tap(1.0, -1.0)) * 0.125;
	f_FragColor = vec4(c, 1.0);
}
#endif

#if defined(UPSAMPLE)
void main()
{
	vec3 c = tap(0.0, 0.0) * 4.0;

	c += (tap(0.0, 1.0) + tap(-1.0, 0.0) + tap(1.0, 0.0) + tap(0.0, -1.0)) * 2.0;
	c += tap(-1.0, 1.0) + tap(1.0, 1.0) + tap(-1.0, -1.0) + tap(1.0, -1.0);
	f_FragColor = vec4(c / 16.0 * u_Weight, 1.0);
}
#endif

#if defined(SUN)
uniform vec3 u_Forward, u_Right, u_Up;	/* right and up as long as half the frame, at 1 ahead */
uniform vec3 u_SunDir;
uniform float u_SunRadius;		/* radians */
uniform vec3 u_SunLight;

void main()
{
	vec2 p = (v_Uv * u_Scale + u_Offset) * 2.0 - 1.0;
	float off, r, soft, mu;

	if (all(lessThan(abs(p), vec2(1.0))))
		discard;	/* in the frame, where the sky drew it, if nothing hides it */
	off = length(cross(normalize(u_Forward + p.x * u_Right + p.y * u_Up), u_SunDir));
	soft = max(fwidth(off), 1e-6);
	r = off / u_SunRadius;
	mu = sqrt(max(1.0 - r * r, 0.0));	/* the limb darkens, as in pbr_sky */
	f_FragColor = vec4(u_SunLight * (1.0 - 0.6 * (1.0 - mu)) *
			clamp((u_SunRadius - off) / soft + 0.5, 0.0, 1.0), 1.0);
}
#endif

#endif
