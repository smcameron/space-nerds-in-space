/* The HDR renderer's image based lighting, baked from the sky whenever the sky changes.
 *
 * Three products, one per define, each drawn as a full screen triangle into its target:
 *
 *	PREFILTER	the sky blurred as a GGX lobe of one roughness blurs it, one roughness
 *			per mip of a cubemap; a surface's reflection is a lookup in it.
 *	IRRADIANCE	the sky as a Lambertian surface facing each way sees it, divided by
 *			pi, so that diffuse light is albedo times a lookup.
 *	BRDF_LUT	the rest of the split sum: how much of that prefiltered light a
 *			surface returns, as a scale and a bias on f0, by n.v and roughness.
 *
 * This is the split sum approximation of Karis (2013), with his sampling: Hammersley points,
 * importance sampled, each sample read from a sky mip as blurred as the solid angle it stands
 * for, which is what keeps a few hundred samples free of fireflies from single bright stars.
 * Everything is in the sky's own units; the luminance a unit stands for is applied when a
 * surface is lit, so that changing it needs no bake.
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

#define PI 3.14159265358979

uniform samplerCube u_Sky;
uniform int u_IsSrgb;
uniform float u_SkySize;	/* pixels across a face of the sky's first mip */
uniform int u_Face;
uniform float u_Roughness;
uniform int u_Samples;

in vec2 v_Uv;

out vec4 f_FragColor;

vec3 srgb_to_linear(vec3 c)
{
	return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(0.04045, c));
}

vec3 sky(vec3 d, float lod)
{
	vec3 c = textureLod(u_Sky, d, lod).rgb;

	return u_IsSrgb != 0 ? srgb_to_linear(c) : c;
}

/* The direction a texel of face u_Face stands for, by the table in the GL specification
 * (major axis, then sc and tc), with t running from the face's first row. */
vec3 face_direction(vec2 uv)
{
	float s = uv.x * 2.0 - 1.0;
	float t = uv.y * 2.0 - 1.0;

	if (u_Face == 0)
		return normalize(vec3(1.0, -t, -s));
	if (u_Face == 1)
		return normalize(vec3(-1.0, -t, s));
	if (u_Face == 2)
		return normalize(vec3(s, 1.0, t));
	if (u_Face == 3)
		return normalize(vec3(s, -1.0, -t));
	if (u_Face == 4)
		return normalize(vec3(s, -t, 1.0));
	return normalize(vec3(-s, -t, -1.0));
}

float radical_inverse(uint bits)
{
	bits = (bits << 16u) | (bits >> 16u);
	bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
	bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
	bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
	bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
	return float(bits) * 2.3283064365386963e-10;
}

vec2 hammersley(int i, int n)
{
	return vec2(float(i) / float(n), radical_inverse(uint(i)));
}

/* A frame round n, to turn tangent space samples into world directions. */
void basis(vec3 n, out vec3 tx, out vec3 ty)
{
	vec3 up = abs(n.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);

	tx = normalize(cross(up, n));
	ty = cross(n, tx);
}

/* A half vector drawn in proportion to GGX's D times n.h. */
vec3 sample_ggx(vec2 xi, vec3 n, float a)
{
	float phi = 2.0 * PI * xi.x;
	float cos_t = sqrt((1.0 - xi.y) / (1.0 + (a * a - 1.0) * xi.y));
	float sin_t = sqrt(1.0 - cos_t * cos_t);
	vec3 tx, ty;

	basis(n, tx, ty);
	return normalize(tx * (sin_t * cos(phi)) + ty * (sin_t * sin(phi)) + n * cos_t);
}

float d_ggx(float nh, float a)
{
	float a2 = a * a;
	float d = nh * nh * (a2 - 1.0) + 1.0;

	return a2 / (PI * d * d);
}

float v_smith_ggx(float nl, float nv, float a)
{
	float a2 = a * a;
	float gv = nl * sqrt(nv * nv * (1.0 - a2) + a2);
	float gl = nv * sqrt(nl * nl * (1.0 - a2) + a2);

	return 0.5 / max(gv + gl, 1e-6);
}

/* Which sky mip a sample should read: the one whose texels are about the solid angle the
 * sample stands for, one over n times its probability density. */
float sample_lod(float pdf, int n)
{
	float sa_texel = 4.0 * PI / (6.0 * u_SkySize * u_SkySize);
	float sa_sample = 1.0 / (float(n) * pdf + 1e-6);

	return max(0.5 * log2(sa_sample / sa_texel) + 1.0, 0.0);
}

#if defined(PREFILTER)
void main()
{
	vec3 n = face_direction(v_Uv);
	float a = max(u_Roughness * u_Roughness, 1e-4);
	vec3 sum = vec3(0.0);
	float weight = 0.0;
	int i;

	if (u_Roughness == 0.0) {
		f_FragColor = vec4(sky(n, 0.0), 1.0);
		return;
	}
	/* n = v = r, as the split sum assumes: the lobe is the one seen face on. */
	for (i = 0; i < u_Samples; i++) {
		vec3 h = sample_ggx(hammersley(i, u_Samples), n, a);
		vec3 l = 2.0 * dot(n, h) * h - n;
		float nl = dot(n, l);
		float nh = max(dot(n, h), 0.0);

		if (nl > 0.0) {
			/* With v = n the density of l is D n.h / (4 v.h) = D / 4. */
			float pdf = d_ggx(nh, a) * 0.25;

			sum += sky(l, sample_lod(pdf, u_Samples)) * nl;
			weight += nl;
		}
	}
	f_FragColor = vec4(sum / max(weight, 1e-6), 1.0);
}
#endif

#if defined(IRRADIANCE)
void main()
{
	vec3 n = face_direction(v_Uv);
	vec3 tx, ty, sum = vec3(0.0);
	int i;

	basis(n, tx, ty);
	/* Cosine weighted: the density is n.l / pi, so the plain mean of the samples is the
	 * irradiance over pi. */
	for (i = 0; i < u_Samples; i++) {
		vec2 xi = hammersley(i, u_Samples);
		float phi = 2.0 * PI * xi.x;
		float cos_t = sqrt(1.0 - xi.y);
		float sin_t = sqrt(xi.y);
		vec3 l = tx * (sin_t * cos(phi)) + ty * (sin_t * sin(phi)) + n * cos_t;

		sum += sky(l, sample_lod(cos_t / PI, u_Samples));
	}
	f_FragColor = vec4(sum / float(u_Samples), 1.0);
}
#endif

#if defined(BRDF_LUT)
/* x is n.v, y roughness.  Out comes A and B with the specular reflectance f0 A + B, for
 * light that is the same from every direction of the lobe, which is what the prefiltered
 * map pretends. */
void main()
{
	float nv = max(v_Uv.x, 1e-3);
	float a = max(v_Uv.y * v_Uv.y, 1e-4);
	vec3 n = vec3(0.0, 0.0, 1.0);
	vec3 v = vec3(sqrt(1.0 - nv * nv), 0.0, nv);
	float sum_a = 0.0, sum_b = 0.0;
	int i;

	for (i = 0; i < u_Samples; i++) {
		vec3 h = sample_ggx(hammersley(i, u_Samples), n, a);
		vec3 l = 2.0 * dot(v, h) * h - v;
		float nl = max(l.z, 0.0);
		float nh = max(h.z, 0.0);
		float vh = max(dot(v, h), 0.0);

		if (nl > 0.0) {
			/* The BRDF times n.l over the sample's density, with F taken out. */
			float g_vis = v_smith_ggx(nl, nv, a) * 4.0 * nl * vh / max(nh, 1e-6);
			float fc = pow(1.0 - vh, 5.0);

			sum_a += (1.0 - fc) * g_vis;
			sum_b += fc * g_vis;
		}
	}
	f_FragColor = vec4(sum_a / float(u_Samples), sum_b / float(u_Samples), 0.0, 1.0);
}
#endif

#endif
