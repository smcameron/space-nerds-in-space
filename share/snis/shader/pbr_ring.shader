/* The HDR renderer's planetary ring: a thin layer of particles, in nits.
 *
 * The game's ring texture gives, along one row, the ring's cross section: in alpha the share of
 * the sky the particles cover, which is how much light the layer stops, and in colour their
 * albedo (the texture arrives premultiplied, as the game loads it, so it is divided back out).
 * The mesh is the game's, 1 to 4 planet radii in the planet's xy plane, and the material's inner
 * and outer radii pick the band of the row that is drawn, exactly as the game's shader does.
 *
 * Lit as a layer of particles, which scatter by Lommel-Seeliger, mu0 / (mu0 + mu), as regolith
 * does (Saturn's rings are modelled so), and not as a Lambertian surface: a ring stays bright
 * with the sun low across it, as Saturn's do.  The face away from the sun is lit only by the
 * light the layer lets through, so a dense band is dark seen from behind and
 * a thin one nearly as bright as its front.  The planet's shadow falls across it with a true
 * penumbra, from the angular sizes of the planet and the star.  The sky lights it from both
 * sides.  Out comes premultiplied radiance, already exposed, for a blend of ONE,
 * ONE_MINUS_SRC_ALPHA: the layer covers what lies behind it by its own share.
 *
 * With u_Polar the texture holds one ring, not a row per ring: across is the band of radii as
 * before, and down is azimuth round the ring, for what a cross section cannot hold, such as
 * arcs and spokes.  The game's shader has no such mode.
 *
 * The texture's cover is the layer's seen face on.  A line crossing it at a slant goes through
 * more of it -- optical depth over the cosine -- so it lets through (1 - cover)^(1 / |cos|):
 * nearly edge on, a ring hides what is behind it, and the sun low across it lights less of its
 * far face.
 */
#if defined(INCLUDE_VS)

uniform mat4 u_MVP;
uniform mat4 u_Model;

in vec3 a_Position;
in vec3 a_Normal;

out vec3 v_WorldPos;
out vec3 v_Local;
out vec3 v_Normal;

void main()
{
	v_WorldPos = (u_Model * vec4(a_Position, 1.0)).xyz;
	v_Local = a_Position;
	v_Normal = normalize((u_Model * vec4(0.0, 0.0, 1.0, 0.0)).xyz);
	gl_Position = u_MVP * vec4(a_Position, 1.0);
}

#endif

#if defined(INCLUDE_FS)

#define PI 3.14159265358979

uniform sampler2D u_RingTex;
uniform float u_V;		/* the texture row that is this ring's cross section */
uniform int u_Polar;
uniform float u_Inner;		/* in planet radii, between 1 and 4 */
uniform float u_Outer;
uniform float u_Alpha;		/* the material's */
uniform vec3 u_Tint;
uniform float u_AlbedoScale;	/* see hdr/hdr_material.h's ring_albedo */
uniform vec3 u_EyePos;
uniform vec3 u_LightPos;
uniform vec3 u_SunIlluminance;
uniform float u_SunAngularRadius;
uniform vec3 u_PlanetCenter;
uniform float u_PlanetRadius;
uniform samplerCube u_Irradiance;
uniform int u_HasIbl;
uniform float u_SkyScale;
uniform float u_Exposure;

in vec3 v_WorldPos;
in vec3 v_Local;
in vec3 v_Normal;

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

/* A premultiplied texel's own colour, as light.  A texture is premultiplied before it is encoded,
 * so where the hardware decodes it, that has to be undone to divide by its cover. */
vec3 unpremultiplied(vec4 t)
{
	vec3 c = t.rgb;

#if defined(TEXTURES_ARE_LINEAR)
	c = mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
#endif
	c = clamp(c / max(t.a, 1e-3), 0.0, 1.0);
	return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(0.04045, c));
}

/* How much of the star the planet hides from p: none outside the penumbra, all inside the
 * umbra, linear between -- a simplification of the two discs' overlap that keeps its ends. */
float planet_shade(vec3 p, vec3 l)
{
	vec3 dp = u_PlanetCenter - p;
	float d = length(dp);
	float a_planet = asin(clamp(u_PlanetRadius / d, 0.0, 1.0));
	float theta = acos(clamp(dot(dp / d, l), -1.0, 1.0));
	float a_sun = max(u_SunAngularRadius, 1e-4);

	return clamp((a_planet + a_sun - theta) / (2.0 * a_sun), 0.0, 1.0);
}

void main()
{
	float r = length(v_Local.xy);
	float inner = (u_Inner - 1.0) / 3.0, outer = (u_Outer - 1.0) / 3.0;
	float u = clamp(((r - 1.0) / 3.0 - inner) / max(outer - inner, 1e-4), 0.0, 1.0);
	vec4 t = texture(u_RingTex, vec2(u, u_Polar != 0 ?
			atan(v_Local.y, v_Local.x) / (2.0 * PI) + 0.5 : u_V));
	float cover0 = t.a * u_Alpha;
	vec3 n = normalize(v_Normal);
	vec3 l = normalize(u_LightPos - v_WorldPos);
	vec3 v = normalize(u_EyePos - v_WorldPos);
	float nl = dot(n, l), nv = dot(n, v);
	vec3 albedo, e, radiance;
	/* Through the layer along the view, and along the sun's ray to its far face. */
	float cover = 1.0 - pow(1.0 - cover0, 1.0 / max(abs(nv), 0.02));
	float through_sun = pow(1.0 - cover0, 1.0 / max(abs(nl), 0.02));

	if (cover < 1.0 / 255.0)
		discard;
	albedo = min(unpremultiplied(t) * u_AlbedoScale,
			vec3(0.95)) * u_Tint;
	e = u_SunIlluminance * abs(nl) * (1.0 - planet_shade(v_WorldPos, l));
	/* The face the sun is on reflects; the far face has only what came through. */
	{
		float mu0 = abs(nl), mu = abs(nv);

		/* e carries mu0 already; Lommel-Seeliger is the 2 / (mu0 + mu) of it, one at
		 * normal incidence and view, as Lambert is. */
		radiance = albedo / PI * e * 2.0 / max(mu0 + mu, 1e-3) *
				(nl * nv > 0.0 ? 1.0 : through_sun);
	}
	if (u_HasIbl != 0)
		radiance += albedo * 0.5 * (texture(u_Irradiance, n).rgb +
				texture(u_Irradiance, -n).rgb) * u_SkyScale;
	f_FragColor = vec4(min(radiance * u_Exposure, vec3(60000.0)) * cover, cover);
}

#endif
