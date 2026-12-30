/* The HDR renderer's black hole: its shadow, and nothing else.
 *
 * The game's black_hole.frag draws the horizon as an opaque disc, procedurally so its edge
 * lands at exactly the angle the skybox's lensing is floored at, and paints two glows on it:
 * a photon ring at the rim and a halo at the Einstein radius.  A bare black hole emits
 * nothing; the bright rings round one are the sky behind it, lensed, which pbr_sky already
 * draws.  So this keeps the disc, at the same radius and with the same antialiased edge, and
 * leaves the painted light out.  Coverage in alpha, for a blend of SRC_ALPHA,
 * ONE_MINUS_SRC_ALPHA over the sky.
 */
#if defined(INCLUDE_VS)

uniform mat4 u_MVP;

in vec3 a_Position;
in vec2 a_TexCoord;

out vec2 v_TexCoord;

void main()
{
	v_TexCoord = a_TexCoord;
	gl_Position = u_MVP * vec4(a_Position, 1.0);
}

#endif

#if defined(INCLUDE_FS)

uniform float u_DiscRadius;	/* the horizon's radius in UV, 0 to 0.5 */
uniform float u_EdgeSoftness;	/* the rim's ramp, as a fraction of that radius */

in vec2 v_TexCoord;

out vec4 f_FragColor;

void main()
{
	float r = length(v_TexCoord - vec2(0.5));
	float edge = max(u_EdgeSoftness * u_DiscRadius, 0.0008);

	f_FragColor = vec4(0.0, 0.0, 0.0,
			1.0 - smoothstep(u_DiscRadius - edge, u_DiscRadius + edge, r));
}

#endif
