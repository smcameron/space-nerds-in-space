/* A planetary ring's shadow, for the HDR renderer's lit surfaces and atmosphere.
 *
 * The game's annulus shadow (graph_dev's planet and atmosphere shaders "with annulus shadow"):
 * the ray from a point toward the sun is met with the ring's plane, and where it crosses the
 * ring the sunlight is cut by the ring's cover there -- its texture's alpha, read as the ring
 * itself reads it, through the layer at the ray's slant, (1 - cover)^(1 / |cos|).  Not tinted:
 * particles stop light, they do not filter it.  Prepended to the
 * shaders that use it; the fragment stage only.
 */
#if defined(INCLUDE_FS)

uniform int u_HasRing;
uniform vec3 u_RingCenter;
uniform vec3 u_RingNormal;
uniform float u_RingPlanetRadius;
uniform float u_RingInner;	/* in planet radii, between 1 and 4 */
uniform float u_RingOuter;
uniform float u_RingV;
uniform int u_RingPolar;	/* see pbr_ring.shader */
uniform vec3 u_RingX;		/* the planet's x and y axes, in the ring's plane */
uniform vec3 u_RingY;
uniform float u_RingAlpha;
uniform sampler2D u_RingShadowTex;

float ring_transmittance(vec3 p, vec3 l)
{
	float denom, t, r, inner, outer, u, v;
	vec3 q;

	if (u_HasRing == 0)
		return 1.0;
	denom = dot(u_RingNormal, l);
	if (abs(denom) < 1e-5)
		return 1.0;
	t = dot(u_RingNormal, u_RingCenter - p) / denom;
	if (t <= 0.0)
		return 1.0;
	q = p + l * t;
	r = length(q - u_RingCenter) / u_RingPlanetRadius;
	if (r < u_RingInner || r > u_RingOuter)
		return 1.0;
	inner = (u_RingInner - 1.0) / 3.0;
	outer = (u_RingOuter - 1.0) / 3.0;
	u = clamp(((r - 1.0) / 3.0 - inner) / max(outer - inner, 1e-4), 0.0, 1.0);
	q -= u_RingCenter;
	v = u_RingPolar != 0 ? atan(dot(q, u_RingY), dot(q, u_RingX)) / (2.0 * 3.14159265358979) + 0.5 : u_RingV;
	return pow(1.0 - texture(u_RingShadowTex, vec2(u, v)).a * u_RingAlpha,
			1.0 / max(abs(denom), 0.02));
}

#endif
