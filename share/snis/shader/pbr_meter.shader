/* The HDR renderer's light meter: the frame's luminance, as its log, into a small target that the
 * CPU reads back and meters.  The frame is pre-exposed, so u_Exposure, the exposure it was
 * drawn with, is divided back out to give nits.  A floor keeps black from being minus
 * infinity: a ten thousandth of a nit is darker than any sky yet drawn.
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
uniform float u_Exposure;

in vec2 v_Uv;

out vec4 f_FragColor;

void main()
{
	vec3 c = texture(u_Hdr, v_Uv).rgb / u_Exposure;
	float lum = dot(c, vec3(0.2126, 0.7152, 0.0722));

	f_FragColor = vec4(log2(max(lum, 1e-4)), 0.0, 0.0, 1.0);
}

#endif
