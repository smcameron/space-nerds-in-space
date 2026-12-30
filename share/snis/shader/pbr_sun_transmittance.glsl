/* The sunlight that reaches a point on or above a planet through its atmosphere: the
 * extinction along the ray toward the sun, out to the atmosphere's edge, per channel.
 * Molecules take blue most, so light that has come a long, low way is reddened and dimmed:
 * the band along the terminator, and the low sun on cloud tops.  O'Neil's ground-from-space
 * shading (GPU Gems 2, chapter 16) does the same; the atmosphere's own shader marches the same
 * ray for its samples.  Prepended to the HDR renderer's lit and cloud shaders; the fragment stage
 * only.  u_AtmHas is 0 for anything without an atmosphere, which passes all the light.
 */
#if defined(INCLUDE_FS)

uniform int u_AtmHas;
uniform vec3 u_AtmCenter;
uniform float u_AtmRPlanet;
uniform float u_AtmR;
uniform vec3 u_AtmBetaR;	/* molecules' scattering at the surface, per unit length */
uniform float u_AtmBetaM;	/* haze's */
uniform float u_AtmHR;		/* scale heights */
uniform float u_AtmHM;
uniform vec3 u_AtmBetaO;	/* ozone's absorption at its peak; see pbr_atmosphere.shader */
uniform float u_AtmOzoneCenter;
uniform float u_AtmOzoneWidth;

vec3 sun_transmittance(vec3 p, vec3 l)
{
	vec3 oc = p - u_AtmCenter;
	float b, c, h, t1, ds, r;
	vec3 depth = vec3(0.0);
	int i;

	if (u_AtmHas == 0)
		return vec3(1.0);
	/* The mesh's flat triangles sag below the sphere between vertices, by more than a
	 * thin haze's scale height (Venus's upper haze); the ray starts on the sphere, or the
	 * light would follow the triangles in a grid. */
	r = length(oc);
	if (r < u_AtmRPlanet) {
		oc *= u_AtmRPlanet / max(r, 1e-6);
		p = u_AtmCenter + oc;
	}
	b = dot(oc, l);
	c = dot(oc, oc) - u_AtmR * u_AtmR;
	h = b * b - c;
	if (h < 0.0)
		return vec3(1.0);
	t1 = -b + sqrt(h);
	if (t1 <= 0.0)
		return vec3(1.0);
	/* Samples crowd toward the start, where the air is densest: t = t1 u^2. */
	for (i = 0; i < 12; i++) {
		float u = (float(i) + 0.5) / 12.0;
		vec3 q = p + l * (t1 * u * u);

		ds = t1 * 2.0 * u / 12.0;
		float hh = max(length(q - u_AtmCenter) - u_AtmRPlanet, 0.0);
		float o = u_AtmOzoneWidth > 0.0 ?
			max(1.0 - abs(hh - u_AtmOzoneCenter) / u_AtmOzoneWidth, 0.0) : 0.0;

		depth += vec3(exp(-hh / u_AtmHR), exp(-hh / u_AtmHM), o) * ds;
	}
	return exp(-(u_AtmBetaR * depth.x + u_AtmBetaM * 1.1 * depth.y + u_AtmBetaO * depth.z));
}

#endif
