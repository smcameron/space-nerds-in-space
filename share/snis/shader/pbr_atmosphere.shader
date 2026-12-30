/* The HDR renderer's atmosphere: single scattering through a shell, in nits.
 *
 * Each pixel of the shell marches along its view ray, through the atmosphere and no further
 * than the planet, adding up the sunlight scattered toward the eye.  Two kinds of scatterer,
 * each thinning exponentially with height: molecules (Rayleigh, which scatters blue most --
 * here, the atmosphere's own colour -- and evenly fore and aft) and haze (Mie, grey and
 * strongly forward).  Sunlight is dimmed on its way down to each sample, and nothing reaches
 * a sample in the planet's shadow; the scattered light is dimmed again on its way out.  So
 * the limb glows, the sky reddens where the light grazes, and the night side is dark.  This is
 * the model of Nishita et al. (1993), as games use it (O'Neil 2005, Hillaire 2020), without
 * multiple scattering.
 *
 * What comes out is the light scattered toward the eye, already exposed, and, as a second
 * output, the view ray's transmittance per channel, for dual-source blending -- ONE,
 * SRC1_COLOR: what lies behind the atmosphere is seen through it, dimmed more in blue than
 * in red, as O'Neil's ground shading has it.  (A grey alpha lost the colour.)
 */
#if defined(INCLUDE_VS)

uniform mat4 u_MVP;
uniform mat4 u_Model;

in vec3 a_Position;

out vec3 v_WorldPos;

void main()
{
	v_WorldPos = (u_Model * vec4(a_Position, 1.0)).xyz;
	gl_Position = u_MVP * vec4(a_Position, 1.0);
}

#endif

#if defined(INCLUDE_FS)

#define PI 3.14159265358979
#define VIEW_STEPS 16

uniform vec3 u_EyePos;
uniform vec3 u_Center;
uniform float u_RPlanet;
uniform float u_RAtmosphere;
uniform vec3 u_LightPos;
uniform vec3 u_SunIlluminance;	/* lux, coloured */
uniform vec3 u_BetaR;		/* molecules' scattering at the surface, per unit length */
uniform float u_BetaM;		/* haze's, likewise */
uniform vec3 u_HazeTint;	/* the haze's colour (dust), 1,1,1 neutral */
uniform float u_HR;		/* scale heights, in the same units */
uniform float u_HM;
uniform float u_G;		/* haze's asymmetry, Henyey-Greenstein */
/* Ozone, which absorbs and does not scatter: a layer peaking u_OzoneCenter up, falling off
 * linearly over u_OzoneWidth either side (Hillaire 2020); u_BetaO its absorption at the peak.
 * A width of 0 is none. */
uniform vec3 u_BetaO;
uniform float u_OzoneCenter;
uniform float u_OzoneWidth;
uniform float u_Exposure;
uniform sampler2D u_MsLut;	/* multiple scattering by sun angle and altitude; hdr/hdr_renderer.c */
uniform int u_HasMs;
uniform sampler2D u_DepthLut;	/* the air toward the sun, by its angle and altitude; likewise */

in vec3 v_WorldPos;

out vec4 f_FragColor;
out vec4 f_Transmittance;	/* bound to the blend's second source; see hdr/hdr_renderer.c */

/* Where a ray from o along unit d enters and leaves a sphere, or false. */
bool sphere(vec3 o, vec3 d, float r, out float t0, out float t1)
{
	vec3 oc = o - u_Center;
	float b = dot(oc, d);
	float c = dot(oc, oc) - r * r;
	float h = b * b - c;

	if (h < 0.0)
		return false;
	h = sqrt(h);
	t0 = -b - h;
	t1 = -b + h;
	return true;
}

/* The two scatterers' densities at a point, relative to the surface's, and ozone's, relative
 * to its peak. */
vec3 density(vec3 p)
{
	float h = max(length(p - u_Center) - u_RPlanet, 0.0);
	float o = u_OzoneWidth > 0.0 ?
		max(1.0 - abs(h - u_OzoneCenter) / u_OzoneWidth, 0.0) : 0.0;

	return vec3(exp(-h / u_HR), exp(-h / u_HM), o);
}

/* Optical depth (as density times length, per scatterer) from p toward the sun, out of the
 * atmosphere; a negative x means the planet is in the way. */
vec3 sun_depth(vec3 p, vec3 l)
{
	const vec2 size = vec2(64.0, 32.0);	/* the table's; its outer texels are the ends */
	float t0, t1, r, sine, horizon;
	vec2 at;

	if (sphere(p, l, u_RPlanet, t0, t1) && t0 > 0.0)
		return vec3(-1.0);
	r = max(length(p - u_Center), u_RPlanet);
	sine = u_RPlanet / r;
	horizon = -sqrt(max(1.0 - sine * sine, 0.0));
	at = vec2((dot(p - u_Center, l) / r - horizon) / (1.0 - horizon),
			(r - u_RPlanet) / (u_RAtmosphere - u_RPlanet));
	at = sqrt(clamp(at, 0.0, 1.0));
	return texture(u_DepthLut, (at * (size - 1.0) + 0.5) / size).rgb * u_RPlanet;
}

void main()
{
	vec3 d = normalize(v_WorldPos - u_EyePos);
	vec3 l;
	float t0, t1, tp0, tp1, ds, mu, phase_r, phase_m, g2;
	vec3 view_depth = vec3(0.0);
	vec3 sum_r = vec3(0.0), sum_m = vec3(0.0), sum_ms = vec3(0.0), extinction, t_view;
	int i;

	if (!sphere(u_EyePos, d, u_RAtmosphere, t0, t1))
		discard;
	t0 = max(t0, 0.0);
	if (sphere(u_EyePos, d, u_RPlanet, tp0, tp1) && tp0 > 0.0)
		t1 = min(t1, tp0);
	if (t1 <= t0)
		discard;
	l = normalize(u_LightPos - u_Center);
	ds = (t1 - t0) / float(VIEW_STEPS);
	for (i = 0; i < VIEW_STEPS; i++) {
		vec3 p = u_EyePos + d * (t0 + (float(i) + 0.5) * ds);
		vec3 rho = density(p) * ds;
		vec3 sd;

		view_depth += rho;
		/* Light scattered more than once, from the table: what the scatterers here take
		 * from it, dimmed on its way to the eye.  In the planet's shadow too: the air
		 * there is lit by the air round it. */
		if (u_HasMs != 0) {
			vec3 up = normalize(p - u_Center);
			float hh = clamp((length(p - u_Center) - u_RPlanet) /
					(u_RAtmosphere - u_RPlanet), 0.0, 1.0);
			vec3 psi = texture(u_MsLut, vec2(dot(up, l) * 0.5 + 0.5, hh)).rgb;

			sum_ms += (u_BetaR * rho.x + vec3(u_BetaM * rho.y)) * psi *
				exp(-(u_BetaR * view_depth.x + u_BetaM * 1.1 * view_depth.y +
					u_BetaO * view_depth.z));
		}
		sd = sun_depth(p, l);
		if (sd.x < 0.0)
			continue;
		/* Molecules and haze both dim the light, haze a little more than it scatters. */
		extinction = exp(-(u_BetaR * (view_depth.x + sd.x) +
					u_BetaM * 1.1 * (view_depth.y + sd.y) +
					u_BetaO * (view_depth.z + sd.z)));
		/* And a planetary ring, where the sun's ray to this sample crosses one. */
		extinction *= ring_transmittance(p, l);
		sum_r += rho.x * extinction;
		sum_m += rho.y * extinction;
	}
	mu = dot(d, l);
	phase_r = 3.0 / (16.0 * PI) * (1.0 + mu * mu);
	g2 = u_G * u_G;
	phase_m = 3.0 / (8.0 * PI) * ((1.0 - g2) * (1.0 + mu * mu)) /
			((2.0 + g2) * pow(1.0 + g2 - 2.0 * u_G * mu, 1.5));
	t_view = exp(-(u_BetaR * view_depth.x + u_BetaM * 1.1 * view_depth.y +
			u_BetaO * view_depth.z));
	f_FragColor = vec4(min((sum_r * u_BetaR * phase_r + sum_m * u_BetaM * u_HazeTint * phase_m + sum_ms) *
				u_SunIlluminance * u_Exposure, vec3(60000.0)),
			dot(t_view, vec3(1.0 / 3.0)));
	f_Transmittance = vec4(t_view, 1.0);
}

#endif
