/* The HDR renderer's cloud layer: a shell just above a planet's ground, in nits.
 *
 * The cover is a cube map's alpha and the clouds' colour its rgb, from make_planet_maps.py,
 * which lifts them out of the game's texture.  Clouds are thick scatterers, lit here as a
 * Lambertian layer by the sun -- wrapped by the sun's own angular size, as the ground is --
 * and by the sky, and dark on the night side.  Their albedo is calibrated as the planet's
 * ground is (u_AlbedoScale).  The shadows they cast fall on the ground in pbr_lit.shader.
 *
 * They have relief: thick cloud stands taller -- the cover is a reflectance, from which the
 * optical depth follows, and the height goes as its log, u_CloudRelief planet radii at the
 * thickest (Earth's storm tops, about 12 km: 0.002) -- and the cloud's normal is the slope of
 * that height, found from the cover at four nearby directions.  No map, so nothing to keep in
 * step and no seam at a cube's edges.  It shows most where the sun is low across the clouds,
 * toward the terminator.
 * Out comes premultiplied radiance, already exposed, for a blend of ONE, ONE_MINUS_SRC_ALPHA.
 */
#if defined(INCLUDE_VS)

uniform mat4 u_MVP;
uniform mat4 u_Model;

in vec3 a_Position;

out vec3 v_ObjectPos;
out vec3 v_WorldPos;

void main()
{
	v_ObjectPos = a_Position;
	v_WorldPos = (u_Model * vec4(a_Position, 1.0)).xyz;
	gl_Position = u_MVP * vec4(a_Position, 1.0);
}

#endif

#if defined(INCLUDE_FS)

#define PI 3.14159265358979

uniform samplerCube u_CloudCube;
uniform float u_AlbedoScale;
uniform vec3 u_Center;
uniform vec3 u_LightPos;
uniform vec3 u_SunIlluminance;
uniform float u_SunAngularRadius;
uniform float u_InShade;
uniform samplerCube u_Irradiance;
uniform int u_HasIbl;
uniform float u_SkyScale;
uniform float u_Exposure;
uniform float u_CloudRelief;	/* planet radii at the thickest; 0 for none */
uniform mat4 u_Model;
/* The cloud tile (layer 4 of the planet's detail arrays; see pbr_lit's planet_detail): a
 * density that erodes the cover's thin parts into cells and wisps close up, leaving thick
 * cloud whole, and bulges its tops. */
uniform sampler2DArray u_PDetailAlbedo, u_PDetailNormal;
uniform int u_HasPDetail;
uniform float u_PDetailScale, u_PDetailStrength;

in vec3 v_ObjectPos;
in vec3 v_WorldPos;

out vec4 f_FragColor;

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

/* A cloud's height, in planet radii, from its cover: the cover is the reflectance
 * (1 - g) tau / (2 + (1 - g) tau), g 0.85, so tau = 2 R / ((1 - g)(1 - R)). */
float cloud_height(vec3 d)
{
	float r = min(texture(u_CloudCube, d).a, 0.98);
	float tau = 2.0 * r / (0.15 * (1.0 - r));

	return u_CloudRelief * log(1.0 + tau) / log(61.0);
}

/* Erodes cover by the cloud tile at four octaves; bend gets the tops' slope (object space). */
float cloud_detail(vec3 d, float cover, out vec3 bend)
{
	vec3 tw = pow(abs(d), vec3(8.0));
	float tiles = float(textureSize(u_PDetailAlbedo, 0).x);

	tw /= dot(tw, vec3(1.0));
	bend = vec3(0.0);
	/* The layers of pbr_lit's planet_detail: repeats a face edge that share no period. */
	const float reps[15] = float[](2.0, 3.0, 4.0, 6.0, 9.0, 13.0, 19.0, 28.0, 41.0, 60.0, 88.0,
					129.0, 190.0, 279.0, 410.0);
	float min_reps = 2.0 * float(textureSize(u_CloudCube, 0).x) / tiles;
	float foot = max(length(dFdx(d)), length(dFdy(d)));
	float g[15], gsum = 0.0;
	for (int i = 0; i < 15; i++) {
		float lt = log2(max(foot * reps[i] * 0.5 * tiles, 1e-6));
		g[i] = reps[i] < min_reps ? 0.0 : exp(-lt * lt / (1.3 * 1.3));
		if (i == 14 && lt < 0.0)
			g[i] = 1.0;
		gsum += g[i];
	}
	for (int k = 0; k < 15; k++) {
		float a = g[k] / max(gsum, 1.0) * min(u_PDetailStrength, 1.5);
		if (a < 0.03)
			continue;
		vec3 P = d * reps[k] * 0.5;
		vec3 dx = dFdx(P), dy = dFdy(P);
		float ang = 1.1 + 2.399 * float(k);
		mat2 R = mat2(cos(ang), sin(ang), -sin(ang), cos(ang));
		vec2 off = vec2(0.37, 0.71) * float(k + 1);
		vec2 ux = R * P.yz + off, uy = R * P.xz + off, uz = R * P.xy + off;
		vec2 gxx = R * dx.yz, gxy = R * dy.yz, gyx = R * dx.xz, gyy = R * dy.xz;
		vec2 gzx = R * dx.xy, gzy = R * dy.xy;
		float cl = float(textureSize(u_PDetailAlbedo, 0).z - 1);
		float s = textureGrad(u_PDetailAlbedo, vec3(ux, cl), gxx, gxy).r * tw.x +
			textureGrad(u_PDetailAlbedo, vec3(uy, cl), gyx, gyy).r * tw.y +
			textureGrad(u_PDetailAlbedo, vec3(uz, cl), gzx, gzy).r * tw.z;
		vec2 nx = transpose(R) * (textureGrad(u_PDetailNormal, vec3(ux, cl), gxx, gxy).xy * 2.0 - 1.0);
		vec2 ny = transpose(R) * (textureGrad(u_PDetailNormal, vec3(uy, cl), gyx, gyy).xy * 2.0 - 1.0);
		vec2 nz = transpose(R) * (textureGrad(u_PDetailNormal, vec3(uz, cl), gzx, gzy).xy * 2.0 - 1.0);
		/* s is the density's half (0.5 its mean).  Thin cover breaks into cells and wisps
		 * (holes where s is low), thick cover is mottled but stays (at least 1 - 0.3 a),
		 * the tops bulge with the cells. */
		float e = a * 1.4 * (0.5 - s);
		cover = clamp(cover - e * (1.0 - 0.75 * cover), 0.0, 1.0);
		bend += 2.0 * a * (vec3(0.0, nx.x, nx.y) * tw.x + vec3(ny.x, 0.0, ny.y) * tw.y +
				vec3(nz.x, nz.y, 0.0) * tw.z);
	}
	bend -= d * dot(bend, d);
	return cover;
}

void main()
{
	vec3 d = normalize(v_ObjectPos);
	vec4 t = texture(u_CloudCube, d);
	float cover = t.a;
	vec3 bend = vec3(0.0);
	float cover0 = cover;

	if (u_HasPDetail != 0 && cover > 1.0 / 255.0)
		cover = cloud_detail(d, cover, bend);
	vec3 n = normalize(v_WorldPos - u_Center);

	if (u_CloudRelief > 0.0) {
		vec3 ta = normalize(cross(d, abs(d.z) < 0.9 ? vec3(0.0, 0.0, 1.0) :
						vec3(1.0, 0.0, 0.0)));
		vec3 bi = cross(d, ta);
		float e = 0.0015;	/* about a texel of a 1024 face */
		float dt = (cloud_height(normalize(d + ta * e)) -
				cloud_height(normalize(d - ta * e))) / (2.0 * e);
		float db = (cloud_height(normalize(d + bi * e)) -
				cloud_height(normalize(d - bi * e))) / (2.0 * e);

		n = normalize(mat3(u_Model) * normalize(d - ta * dt - bi * db));
	}
	n = normalize(n + mat3(u_Model) * bend / max(length(u_Model[0].xyz), 1e-6));
	vec3 l = normalize(u_LightPos - v_WorldPos);
	float wrap = sin(u_SunAngularRadius);
	float nl = max((dot(n, l) + wrap) / (1.0 + wrap), 0.0);
	vec3 albedo, radiance;

	if (cover < 1.0 / 255.0)
		discard;
	/* Cube maps are loaded premultiplied; the cover is this map's
	 * point, so the colour is divided back out, or every thin cloud and every cloud's edge
	 * would be dimmed by its own cover twice over: a grey fringe round each. */
	albedo = min(unpremultiplied(vec4(t.rgb, cover0)) * u_AlbedoScale, vec3(0.95));
	/* A tilted top can face a sun that has set: the sphere has the last word, as on the
	 * ground, or the night side sparkles. */
	nl *= step(-wrap, dot(normalize(v_WorldPos - u_Center), l));
	radiance = albedo / PI * u_SunIlluminance * sun_transmittance(v_WorldPos, l) * nl *
			(1.0 - u_InShade);
	if (u_HasIbl != 0)
		radiance += albedo * texture(u_Irradiance, n).rgb * u_SkyScale;
	f_FragColor = vec4(min(radiance * u_Exposure, vec3(60000.0)) * cover, cover);
}

#endif
