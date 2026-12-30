/* The HDR renderer's sky: a cubemap, as luminance, and the sun's disc.
 *
 * A linear HDR sky's values are multiplied by u_Scale to give nits; an 8 bit sky is decoded
 * from sRGB first.  Drawn on a cube round the camera with depth writes off, behind
 * everything; exposed, like everything else here, but not tonemapped.
 *
 * The sun is a disc of uniform luminance but for limb darkening, at whatever luminance makes
 * it deliver the illuminance the surfaces are lit by: E / omega, omega being the solid angle
 * it fills.  So the disc and the light it casts cannot disagree, however large the game draws
 * its star.  No glow is painted round it; any there is comes from the bloom pass.
 *
 * Black holes bend it, as the game's skybox.frag does: each lens pulls a direction toward
 * itself by the thin lens equation, nearest hole first, and the sun's disc is looked up along
 * the bent direction too, so a hole can lens the star as well as the stars.  The holes' shadows
 * are drawn over this; see pbr_black_hole.shader.
 */
#if defined(INCLUDE_VS)

uniform mat4 u_MVP;

in vec3 a_Position;

out vec3 v_Dir;

void main()
{
	v_Dir = a_Position;
	gl_Position = u_MVP * vec4(a_Position, 1.0);
}

#endif

#if defined(INCLUDE_FS)

uniform samplerCube u_Sky;
uniform float u_Scale;		/* nits per unit */
uniform int u_IsSrgb;
uniform vec3 u_SunDir;		/* from the eye, unit */
uniform float u_SunCosRadius;	/* cosine of its angular radius */
uniform vec3 u_SunLuminance;	/* nits at the centre of the disc */
uniform float u_Exposure;	/* this frame's, applied before writing; see hdr/hdr_renderer.c */
/* Per lens: the direction toward it from the camera; and the angular Einstein radius, the
 * angular radius of its shadow, and its swirl.  An Einstein radius of 0 is an empty slot. */
uniform vec3 u_LensDir[MAX_GRAVITATIONAL_LENSES];
uniform vec3 u_LensParams[MAX_GRAVITATIONAL_LENSES];

in vec3 v_Dir;

out vec4 f_FragColor;

vec3 srgb_to_linear(vec3 c)
{
	return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(0.04045, c));
}

/* skybox.frag's lensing, unchanged; its comments there say why each step is as it is. */
vec3 lensed(vec3 dir)
{
	int i;

	if (u_LensParams[0].x <= 0.0)
		return dir;
	for (i = 0; i < MAX_GRAVITATIONAL_LENSES; i++) {
		vec3 b = u_LensDir[i];
		float esq = u_LensParams[i].x * u_LensParams[i].x;
		vec3 p = dir - b * dot(dir, b);
		float theta = max(length(p), max(u_LensParams[i].y, 0.0001));
		vec3 phat = p / theta;
		vec3 axis = phat + cross(b, phat) * (u_LensParams[i].z * esq / (theta * theta));

		dir = normalize(dir - axis * (esq / (theta * max(length(axis), 0.0001))));
	}
	return dir;
}

void main()
{
	vec3 d = lensed(normalize(v_Dir));
	vec3 c = texture(u_Sky, d).rgb;
	float cd;

	if (u_IsSrgb != 0)
		c = srgb_to_linear(c);
	c *= u_Scale;
	cd = dot(d, u_SunDir);
	if (cd > u_SunCosRadius) {
		/* mu, the cosine of the angle from the disc's centre as seen on the star's surface,
		 * from how far across the disc this direction is; limb darkening is the usual
		 * linear law, 1 - u (1 - mu), with u = 0.6 for the sun. */
		float sin_r = sqrt(max(1.0 - u_SunCosRadius * u_SunCosRadius, 1e-12));
		float sin_t = sqrt(max(1.0 - cd * cd, 0.0));
		float rho = clamp(sin_t / sin_r, 0.0, 1.0);
		float mu = sqrt(1.0 - rho * rho);

		c = u_SunLuminance * (1.0 - 0.6 * (1.0 - mu));
	}
	/* Short of half float's 65504: exposed for a starlit sky, the sun would overflow it, and
	 * an infinity would spread through the bloom. */
	f_FragColor = vec4(min(c * u_Exposure, vec3(60000.0)), 1.0);
}

#endif
