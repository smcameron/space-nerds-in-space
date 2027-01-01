/* The HDR renderer's surface: metal/roughness, Cook-Torrance, in physical units.
 *
 * The output is radiance, as luminance in nits, into a floating point framebuffer; nothing
 * here clamps or tonemaps, which is the resolve pass's job; it is exposed, though, before it
 * is written, for the reason given in hdr/hdr_renderer.c.  The sun arrives as an
 * illuminance in lux, coloured by its temperature, and the sky as image based lighting baked from it
 * (see pbr_ibl.shader), in the sky's units times u_SkyScale nits.
 *
 * The BRDF is the usual real time one: GGX for the distribution, Smith-GGX (height
 * correlated, Heitz 2014) for masking, Schlick for Fresnel, and Lambert for the diffuse
 * part, with roughness squared as alpha (Burley 2012).
 *
 * The maps are glTF's: albedo (sRGB), a tangent space normal map (MikkTSpace, +y up),
 * occlusion, roughness and metalness in r, g and b -- but emission is this renderer's own: each
 * light's colour and painted falloff in rgb (sRGB, brightest channel 1 at the light's
 * peak) and the peak's luminance in alpha, log10(nits) / 8, since one ship's lights differ
 * by orders of magnitude (see make_ship_maps.py).  u_Emission scales it, 1 as made.  A
 * model without maps has its own lights texture, the game's map_Ke, taken as windows.
 *
 * No light is dimmer than the hull would be, lit: its luminance is at least that of white
 * paint facing the sun, plus what the sky gives it.  That is the game's rule -- its textured
 * shader takes the larger of the two -- and it is what makes a light read as one in
 * daylight, on whichever side of the ship it is.  In a planet's shadow, or with no sun, the
 * light is left to its own luminance.  A planet or an asteroid has instead an albedo cubemap, looked up by
 * direction from its centre.  Occlusion darkens only the sky's light, which is the light it was baked from;
 * the sun's is the shadow map's.  The shadows are the game's cascaded shadow maps: csm.shader
 * is prepended, as graph_dev does, and the shadow takes the sun's diffuse and specular light.
 */
#if defined(INCLUDE_VS)

uniform mat4 u_MVP;
uniform mat4 u_Model;
uniform vec3 u_LightPos;
#ifdef PLANET
uniform samplerCube u_HeightCube;
uniform int u_HasHeightCube;
uniform float u_HeightMin;
uniform float u_HeightMax;
#endif

#ifndef BENT
in vec3 a_Position;
#endif
in vec3 a_Normal;
in vec2 a_TexCoord;
in vec4 a_Tangent;
#ifdef SLIDE
/* A mesh losing detail: where each vertex slides to, and how far along all of them are; see
 * mesh_slide.h. */
uniform float u_Slide;
in vec3 a_Position2;
in vec3 a_Normal2;
in vec2 a_TexCoord2;
in vec4 a_Tangent2;
#endif
#ifdef BENT
in vec3 a_Normal2, a_Normal3;
in vec4 a_Tangent2, a_Tangent3;
#endif
#ifdef WRECK
in float a_Edge;		/* distance to the torn edge, hull radii; see mesh_fracture.h */
out float v_Edge;
#endif

out vec3 v_WorldPos;
out vec3 v_Normal;
out vec2 v_TexCoord;
out vec4 v_Tangent;
out vec3 v_ObjectPos;

void main()
{
#ifdef SLIDE
	vec3 pos = mix(a_Position, a_Position2, u_Slide);
	/* Never quite nothing, were the two opposed. */
	vec3 normal = normalize(mix(a_Normal, a_Normal2, u_Slide) + 1e-6);
	vec2 uv = mix(a_TexCoord, a_TexCoord2, u_Slide);
	vec4 tangent = vec4(mix(a_Tangent.xyz, a_Tangent2.xyz, u_Slide), a_Tangent.w);
#elif defined(BENT)
	mat3 frame;
	vec3 straight;
	vec3 pos = bend(frame, straight);
	vec3 normal = normalize(frame * (u_Shape.x * a_Normal + u_Shape.y * a_Normal2 + u_Shape.z * a_Normal3) + 1e-6);
	vec2 uv = a_TexCoord;
	vec4 tangent = vec4(frame * (u_Shape.x * a_Tangent.xyz + u_Shape.y * a_Tangent2.xyz +
				u_Shape.z * a_Tangent3.xyz), a_Tangent.w);
#else
	vec3 pos = a_Position;
	vec3 normal = a_Normal;
	vec2 uv = a_TexCoord;
	vec4 tangent = a_Tangent;
#endif
#ifdef PLANET
	if (u_HasHeightCube != 0) {
		float h = textureLod(u_HeightCube, normalize(a_Position), 0.0).r;
		float disp = mix(u_HeightMin, u_HeightMax, h);
		pos += normalize(a_Position) * disp;
	}
#endif
	v_WorldPos = (u_Model * vec4(pos, 1.0)).xyz;
	v_Normal = normalize((u_Model * vec4(normal, 0.0)).xyz);
	v_TexCoord = uv;
#ifdef SLIDE
	v_ObjectPos = pos;
#elif defined(BENT)
	v_ObjectPos = straight;
#else
	v_ObjectPos = a_Position;
#endif
#ifdef WRECK
	v_Edge = a_Edge;
#endif
	v_Tangent = vec4(normalize((u_Model * vec4(tangent.xyz, 0.0)).xyz + 1e-9), tangent.w);
#ifdef USE_CSM
	csm_set_shadow_coords(vec4(pos, 1.0), normalize(normal),
				csm_grazing(v_Normal, u_LightPos - v_WorldPos));
#endif
	gl_Position = u_MVP * vec4(pos, 1.0);
}

#endif

#if defined(INCLUDE_FS)

#define PI 3.14159265358979
#ifdef GLASS
#define DIELECTRIC_F0 0.08	/* a coated pane reflects about twice what bare glass does */
#else
#define DIELECTRIC_F0 0.04
#endif
#define WINDOW_NITS 100.0
#define CLOUD_SHADOW 0.5		/* the most a cloud's shadow darkens; pbr-planet-maps-1 */		/* a lit room through glass; see make_ship_maps.py */
#define HULL_PAINT 0.65			/* the white paint a light's floor is measured on */

uniform vec3 u_EyePos;
#ifndef WRECK
uniform vec3 u_AuxLightPos, u_AuxLightColor;
uniform vec3 u_AuxLightAt;	/* where it is that strong: the middle of what is drawn */
uniform float u_AuxLightWrap;	/* 0 a point's hard terminator, 1 lit all round */
#endif
uniform vec3 u_CameraForward;
uniform vec3 u_LightPos;
uniform vec3 u_SunIlluminance;	/* lux, face on, coloured */
uniform float u_SunAngularRadius;	/* radians, as seen from here */
uniform float u_SkyScale;	/* nits for one unit of the sky */
uniform int u_HasIbl;
uniform samplerCube u_Prefiltered;	/* the sky blurred by roughness, one roughness a mip */
uniform float u_PrefilteredLevels;
uniform samplerCube u_Irradiance;	/* the sky's irradiance over pi, by normal */
uniform sampler2D u_BrdfLut;		/* the split sum's scale and bias on f0 */

#ifndef PLANET
uniform sampler2D u_AlbedoMap;
uniform int u_HasAlbedoMap;
uniform sampler2D u_NormalMap;
uniform int u_HasNormalMap;
uniform sampler2D u_OrmMap;
uniform int u_HasOrmMap;
#endif
uniform int u_UseOcclusion;
uniform int u_AoSun;	/* 0 sky only, 1 micro-shadowing, 2 all light, 3 cavity; see hdr/hdr_material.h */
uniform float u_AoStrength;
uniform int u_UseSurfaceMaps;
#ifndef PLANET
uniform sampler2D u_EmissionMap;
uniform int u_HasEmissionMap;
#endif
uniform float u_Emission;
/* A ship's own lights: how far to red alert, how much power it has lost, compartments to a unit
 * along the mesh's x, and the time in seconds; see hdr/hdr_scene.h. */
uniform vec4 u_Lights;
/* A hot thing's light in nits where it is hottest and where it is coolest, black if it is cold,
 * and the way from one to the other in the mesh's space, over its length squared. */
uniform vec3 u_HeatNear, u_HeatFar, u_HeatFrom, u_HeatAlong;
#ifndef PLANET
uniform sampler2D u_GameEmit;
uniform int u_HasGameEmit;
uniform float u_GameEmitIntensity;
#endif
uniform float u_Alpha;
#ifndef PLANET
uniform sampler2D u_DetailMask;
uniform int u_HasDetail;
uniform sampler2D u_DetailAlbedo0, u_DetailAlbedo1, u_DetailNormal0, u_DetailNormal1;
uniform sampler2D u_DetailAlbedo2, u_DetailNormal2;	/* a ship's bare metal, if it has it */
uniform int u_HasDetailAlbedo2, u_HasDetailNormal2;
/* Brushed metal's grain along its u, and which way it runs on the layout: in red and green cos
 * and sin of twice its angle from u, halved into 0.5; in blue where there is grain. */
uniform sampler2D u_DetailBrush, u_DetailAlbedo3, u_DetailNormal3;
uniform int u_HasDetailBrush, u_HasDetailAlbedo3, u_HasDetailNormal3;
uniform float u_DetailBrushScale;	/* its repeats, times the other tiles' */
uniform float u_DetailScale;
uniform int u_DetailRough;	/* the albedo tiles' alpha scales roughness, 0.5 none */
#endif
uniform mat3 u_Skew;	/* this one's own colour, from its maps': hue, saturation, value */
uniform int u_Regolith;
/* A clear coat over the surface -- a wet film, a lacquer -- and thin-film iridescence, as glTF's
 * KHR_materials_clearcoat and _iridescence describe them: strength, the coat's roughness, the
 * iridescence's strength and the film's thickness, each a factor on its channel of the extension
 * map (r, g, b, a), white where there is none.  All 0, the surface is as it was. */
#ifndef PLANET
uniform sampler2D u_ExtMap;
uniform int u_HasExtMap;
#endif
uniform float u_Clearcoat, u_ClearcoatRoughness, u_Iridescence, u_FilmThickness;
uniform float u_Minnaert;	/* a giant's limb darkening exponent; 0 for Lambert */
uniform int u_HasPlanet;
uniform vec3 u_PlanetPos;
uniform float u_PlanetRadius;
uniform vec3 u_PlanetAlbedo;	/* linear, the mean of its surface */
#ifdef PLANET
uniform samplerCube u_AlbedoCube;
uniform int u_HasAlbedoCube;
uniform float u_AlbedoCubeScale;	/* a planet's texture to its albedo; 1 for an asteroid */
uniform int u_Water;
uniform vec3 u_WaterColor;
uniform samplerCube u_NormalCube;	/* a planet's normal map, by direction, as the game's */
uniform int u_HasNormalCube;
/* A planet's own maps (make_planet_maps.py): occlusion, roughness and metalness by direction,
 * and the cover of its cloud layer, u_CloudHeight planet radii up, whose shadow falls here. */
uniform samplerCube u_OrmCube;
uniform int u_HasOrmCube;
uniform samplerCube u_CloudCube;
uniform int u_HasClouds;
uniform float u_CloudHeight;
uniform samplerCube u_EmissionCube;
/* A planet's detail tiles (Ecumene's --snis, DESIGN.md §8 there): a mask cube of rock, soil, ice
 * and plants, and a tile of each in a texture array, albedo as a modulation (0.5 none, alpha the
 * roughness's) and normal in the tile's frame, laid on the sphere three ways (triplanar) in
 * layers of 2 to 410 repeats a face edge; see planet_detail. */
uniform samplerCube u_PDetailMask, u_PDetailMask2;
uniform sampler2DArray u_PDetailAlbedo, u_PDetailNormal;
uniform int u_HasPDetail, u_HasPDetail2;
uniform float u_PDetailScale, u_PDetailStrength;	/* a planet's own light, as u_EmissionMap holds it */
uniform int u_HasEmissionCube;
#endif
uniform mat4 u_Model;		/* the vertex stage's, for the sun's direction in the planet's frame */
uniform vec3 u_Albedo;
uniform float u_Roughness;
uniform float u_Metalness;
#ifdef GLASS
uniform vec3 u_Transmission;	/* how much a pane lets through, by colour */
uniform vec3 u_VesselAt, u_VesselDepth, u_VesselNits;	/* water behind it, in a ball: see hdr/hdr_material.h */
uniform float u_VesselRadius;	/* 0 for none */
uniform vec2 u_VesselRipple;	/* how strong, and the time */
uniform sampler2D u_SceneDepth;
uniform vec2 u_Viewport, u_NearFar;
#endif
uniform float u_InShade;
uniform float u_Exposure;	/* this frame's, applied before writing; see hdr/hdr_renderer.c */

in vec3 v_WorldPos;
in vec3 v_Normal;
in vec2 v_TexCoord;
in vec4 v_Tangent;
in vec3 v_ObjectPos;
#ifdef WRECK
in float v_Edge;
#endif

out vec4 f_FragColor;
#ifdef GLASS
out vec4 f_Transmittance;	/* blended with: what is behind is multiplied by it */
#endif

#ifdef GLASS
/* Light that has come through moving water, on what is in it: bright lines where it is gathered,
 * wandering and joining, 0 to 1 and about a fifth on the whole.  Two sets of bent waves; a line
 * is where the two cancel. */
float water_light(vec2 p, float t)
{
	vec2 q = p + 0.55 * vec2(sin(1.7 * p.y + 0.9 * t), sin(1.9 * p.x - 0.7 * t));
	vec2 r = p.yx * 1.31 + 0.5 * vec2(sin(2.3 * p.x + 0.6 * t), sin(1.6 * p.y - 1.1 * t));
	float a = sin(2.1 * q.x + 0.5 * t) + sin(2.4 * q.y - 0.4 * t);
	float b = sin(2.2 * r.x - 0.6 * t) + sin(1.9 * r.y + 0.3 * t);

	return pow(max(1.0 - 0.5 * abs(a + b), 0.0), 3.0);
}

/* The water between this pane and what is seen through it: what it lets through, times the light
 * that ripples there, in through; what it gives out itself, returned, in nits. */
vec3 vessel_water(vec3 dir, out vec3 through)
{
	float d = texture(u_SceneDepth, gl_FragCoord.xy / u_Viewport).r * 2.0 - 1.0;
	float z = 2.0 * u_NearFar.x * u_NearFar.y / (u_NearFar.x + u_NearFar.y - d * (u_NearFar.y - u_NearFar.x));
	float seen = z / max(dot(dir, u_CameraForward), 1e-3);
	vec3 c = u_VesselAt - u_EyePos;
	float at = length(c) < u_VesselRadius ? 0.0 : length(v_WorldPos - u_EyePos);
	float along = dot(c, dir);
	float half_chord = sqrt(max(u_VesselRadius * u_VesselRadius - dot(c, c) + along * along, 0.0));
	float leave = along + half_chord;
	float far = min(seen, leave);

	through = exp(-u_VesselDepth * max(far - at, 0.0) / (2.0 * u_VesselRadius));
	vec3 own = u_VesselNits * (1.0 - through);
	if (seen < leave) {
		vec3 p = transpose(mat3(u_Model)) * (u_EyePos + dir * seen - u_VesselAt);

		/* Down from above, bent a little so that an upright wall is not all streaks. */
		p *= 11.0 / (u_VesselRadius * length(u_Model[0].xyz));
		through *= 1.0 + u_VesselRipple.x * (6.0 * water_light(p.xy + 0.45 * p.zz, u_VesselRipple.y) - 1.0);
	}
	return own;
}
#endif

/* Parallax occlusion mapping, for a model's recesses.  u_HeightMap's red is the depth below the surface,
 * 0 to 1, of u_ParallaxDepth world units at 1; u_ParallaxSteps the march's layers.
 *
 * How far across the texture a step into the surface goes is found from the screen-space
 * derivatives of the position and the texture coordinates -- the gradients of u and v on the
 * surface (Schueler's cotangent frame) -- not from the mesh's tangents and a guess at the
 * texel's size: so it is right whichever way an island of the layout lies, and in true depth.
 * The march reads the height with the gradients taken outside its loop, whose texture reads
 * would otherwise have no defined level of detail. */
#ifdef LOD_FADE
/* One mesh turning into another, pixel by pixel: above nought, the share of the pixels this one
 * has; below, the share the other has, this one the rest.  Both take a pixel's place in the
 * order from the same noise, so that between them they cover each once. */
uniform float u_LodFade;
#endif
#ifndef PLANET
uniform sampler2D u_HeightMap;
uniform int u_HasHeightMap;
uniform int u_ParallaxSteps;
uniform float u_ParallaxDepth;
uniform int u_ParallaxShadows;
vec2 uv_;
float wall_ = 0.0;	/* how surely the ray struck a recess's wall, not its floor */
float sunk_ = 0.0;	/* how deep, of the full depth, the surface the ray struck is */
vec3 grad_u_ = vec3(0.0), grad_v_ = vec3(0.0);	/* u's and v's gradients on the surface */
vec2 duv1_ = vec2(0.0), duv2_ = vec2(0.0);	/* the coordinates' own derivatives */

vec2 parallax(vec2 uv, vec3 n, vec3 v)
{
	vec3 dp1 = dFdx(v_WorldPos), dp2 = dFdy(v_WorldPos);
	vec2 duv1 = dFdx(uv), duv2 = dFdy(uv);
	vec3 dp2perp = cross(dp2, n), dp1perp = cross(n, dp1);
	float det = dot(dp1, dp2perp);

	if (abs(det) < 1e-20)
		return uv;
	vec3 grad_u = (dp2perp * duv1.x + dp1perp * duv2.x) / det;
	vec3 grad_v = (dp2perp * duv1.y + dp1perp * duv2.y) / det;
	grad_u_ = grad_u;
	grad_v_ = grad_v;
	duv1_ = duv1;
	duv2_ = duv2;
	/* A ray down to the full depth goes across the surface as far as the view is slanted. */
	float vn = max(dot(v, n), 0.1);
	vec3 across = -(v - n * dot(v, n)) / vn * u_ParallaxDepth;
	vec2 full = vec2(dot(grad_u, across), dot(grad_v, across));
	/* More layers the more slanted the view, so a steep wall does not show them as steps. */
	int steps = int(float(u_ParallaxSteps) * mix(2.0, 1.0, vn));
	float layer = 1.0 / float(steps);
	vec2 step_uv = full * layer;
	float depth = 0.0;
	vec2 cur = uv;
	float d = textureGrad(u_HeightMap, cur, duv1, duv2).r;
	int i;

	/* No recess here: nothing to march into, and nothing more to read. */
	if (d <= 0.0)
		return uv;

	for (i = 0; i < steps && depth < d; i++) {
		cur += step_uv;
		depth += layer;
		d = textureGrad(u_HeightMap, cur, duv1, duv2).r;
	}
	/* Between the last two layers, where the ray crossed the surface: found by halving,
	 * which neighbouring pixels agree on far better than a straight line between the two. */
	vec2 lo = cur - step_uv, hi = cur;
	float lo_depth = depth - layer, hi_depth = depth;
	for (i = 0; i < 6; i++) {
		vec2 mid = 0.5 * (lo + hi);
		float mid_depth = 0.5 * (lo_depth + hi_depth);

		if (mid_depth < textureGrad(u_HeightMap, mid, duv1, duv2).r) {
			lo = mid;
			lo_depth = mid_depth;
		} else {
			hi = mid;
			hi_depth = mid_depth;
		}
	}
	vec2 hit = hi;
	float hit_depth = hi_depth;
	/* A wall: where the ray ends, the texel it lands on -- read as it is, not blended with
	 * its neighbours, so that a recess's rim is the step it is and not a ramp a texel wide --
	 * is shallower than the ray has gone: the ray went in under the rim.  Or the map is steep
	 * there.  Either way what the other maps hold at that place is the hull beside the recess,
	 * stretched, not the wall; the wall is dark, in the recess's shade. */
	ivec2 size_ = textureSize(u_HeightMap, 0);
	ivec2 at_ = clamp(ivec2(hit * vec2(size_)), ivec2(0), size_ - 1);
	float under = hit_depth - texelFetch(u_HeightMap, at_, 0).r;
	vec2 tx = 1.0 / vec2(size_);
	float gx = textureGrad(u_HeightMap, hit + vec2(tx.x, 0.0), duv1, duv2).r -
		textureGrad(u_HeightMap, hit - vec2(tx.x, 0.0), duv1, duv2).r;
	float gy = textureGrad(u_HeightMap, hit + vec2(0.0, tx.y), duv1, duv2).r -
		textureGrad(u_HeightMap, hit - vec2(0.0, tx.y), duv1, duv2).r;
	wall_ = max(smoothstep(0.02, 0.08, under),
		    smoothstep(0.08, 0.25, 0.5 * length(vec2(gx, gy))));
	sunk_ = hit_depth;
	return hit;
}

/* How much of the sun reaches where parallax() ended, at uv: the march again, from there up out
 * of the recess toward the sun, l.  What stands higher than the ray hides the sun, the more surely
 * the more it does, which gives the shadow a soft edge for no more reads. */
float parallax_sun(vec2 uv, vec3 n, vec3 l)
{
	float nl = dot(n, l);

	if (sunk_ <= 0.0 || nl <= 0.0)
		return 1.0;
	int steps = u_ParallaxSteps / 2 + 1;
	vec3 across = (l - n * nl) / max(nl, 0.05) * u_ParallaxDepth * sunk_;
	vec2 step_uv = vec2(dot(grad_u_, across), dot(grad_v_, across)) / float(steps);
	float layer = sunk_ / float(steps);
	float hid = 0.0;

	for (int i = 1; i < steps; i++) {
		float ray = sunk_ - layer * float(i);

		hid = max(hid, ray - textureGrad(u_HeightMap, uv + step_uv * float(i), duv1_, duv2_).r);
	}
	return 1.0 - smoothstep(0.01, 0.06, hid);
}
#endif

/* A texture's colour as light.  graph_dev's are sRGB textures, which the hardware has decoded
 * already. */
vec3 srgb_to_linear(vec3 c)
{
#if defined(TEXTURES_ARE_LINEAR)
	return c;
#endif
	return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(0.04045, c));
}

float d_ggx(float nh, float a)
{
	float a2 = a * a;
	float d = nh * nh * (a2 - 1.0) + 1.0;

	return a2 / (PI * d * d);
}

/* The visibility term, which is G / (4 n.l n.v), height correlated. */
float v_smith_ggx(float nl, float nv, float a)
{
	float a2 = a * a;
	float gv = nl * sqrt(nv * nv * (1.0 - a2) + a2);
	float gl = nv * sqrt(nl * nl * (1.0 - a2) + a2);

	return 0.5 / max(gv + gl, 1e-6);
}

vec3 f_schlick(float vh, vec3 f0)
{
	return f0 + (1.0 - f0) * pow(1.0 - vh, 5.0);
}

/* A thin film's reflectance at red, green and blue, by two-beam interference: a film of index
 * 1.5, thick 0 to 1 its thickness from 100 to 1000 nm, seen at cos_i to its normal -- the
 * colours shifting as the angle does, soap's and oil's and a beetle's.  A cheap stand-in for
 * Belcour and Barla (2017), which glTF's iridescence uses; at a ship's distance the hues, and
 * their turning with the view, are what show. */
vec3 thin_film(float cos_i, float thick)
{
	float d = mix(100.0, 1000.0, thick);
	float cos_t = sqrt(max(1.0 - (1.0 - cos_i * cos_i) / 2.25, 0.0));
	float path = 2.0 * 1.5 * d * cos_t;

	return 0.5 - 0.5 * cos(2.0 * PI * path / vec3(650.0, 532.0, 450.0));
}

#ifndef PLANET
/* The close-up detail, the asteroid generator's way: two tiles at u_DetailScale times the
 * base UVs, sharing its tangent frame, blended by the mask, and faded out as the tiles' own
 * texels shrink below a pixel -- by mip level, so the repetition never shows from afar.  The
 * tiles are 1024 across. */
/* Which tile, by the mask: red the second (rock, worn metal), and on a ship with a third, its
 * green that one (bare metal) under the second.  Where its alpha is below one, none, as much:
 * a surface with no finer detail than its maps', polished stone, say. */
vec2 detail_mask()
{
	vec2 m = texture(u_DetailMask, uv_).rg;

	return vec2(m.x, u_HasDetailAlbedo2 != 0 ? m.y : 0.0);
}

/* Where there is brushed grain, the way it runs on the layout as a unit vector, and how much;
 * a way has no sign, so its angle is kept doubled, and halved here. */
vec3 detail_brush()
{
	vec3 b;
	vec2 c;

	if (u_HasDetailBrush == 0)
		return vec3(1.0, 0.0, 0.0);
	b = texture(u_DetailBrush, uv_).rgb;
	c = b.rg * 2.0 - 1.0;
	if (dot(c, c) < 1e-4)
		return vec3(1.0, 0.0, 0.0);
	return vec3(cos(0.5 * atan(c.y, c.x)), sin(0.5 * atan(c.y, c.x)), b.b);
}

/* The brushed tile's coordinates: the layout's, turned so its u runs along the grain, and
 * repeated finer than the other tiles' if the ship says: brushing's grain is far finer than
 * paint's. */
vec2 brushed_uv(vec2 duv, vec2 way)
{
	duv *= u_DetailBrushScale;
	return vec2(dot(duv, way), dot(duv, vec2(-way.y, way.x)));
}

float detail_fade(vec2 uv)
{
	vec2 texels = fwidth(uv) * 1024.0;
	float lod = log2(max(max(texels.x, texels.y), 1e-6));

	return u_HasDetail != 0 ? clamp(1.0 - lod / 3.0, 0.0, 1.0) * texture(u_DetailMask, uv_).a :
		0.0;
}
#endif

/* A compressed normal map holds x and y alone, and its z reads as 0, which no other normal map's
 * does: they face out of the surface. */
vec3 unpack_normal(vec3 s)
{
	vec3 m = s * 2.0 - 1.0;

	if (s.z == 0.0)
		m.z = sqrt(max(1.0 - dot(m.xy, m.xy), 0.0));
	return m;
}

#ifdef PLANET
/* A planet's normal map is a cube, read by direction like its colour, in the frame the game's
 * planet shader uses: the spherified cube's tangents, from mesh.c. */
vec3 cube_normal_sample()
{
	return u_HasNormalCube != 0 ?
		normalize(unpack_normal(texture(u_NormalCube, normalize(v_ObjectPos)).xyz)) :
		vec3(0.0, 0.0, 1.0);
}

vec3 surface_normal(vec3 n)
{
	vec3 t, b;

	if (u_HasNormalCube == 0)
		return n;
	t = normalize(v_Tangent.xyz - n * dot(n, v_Tangent.xyz));
	b = cross(n, t) * v_Tangent.w;
	return normalize(mat3(t, b, n) * cube_normal_sample());
}

/* Bends n (world) and modulates base and rough by the planet's detail tiles. */
void planet_detail(inout vec3 base, inout vec3 n, inout float rough)
{
	vec3 p = normalize(v_ObjectPos);
	/* Mask 1 is premultiplied (rgb rock, soil, ice; alpha - r - g - b is grass or legacy
	 * plants).  Optional mask 2 is unpremultiplied RGB (r forest, g water, b clearcoat). */
	vec4 m1 = texture(u_PDetailMask, p);
	vec3 m2 = u_HasPDetail2 != 0 ? texture(u_PDetailMask2, p).rgb : vec3(0.0);
	float w[6];
	w[0] = m1.r;
	w[1] = m1.g;
	w[2] = m1.b;
	w[3] = max(m1.a - m1.r - m1.g - m1.b, 0.0);
	w[4] = m2.r;
	w[5] = m2.g;
	int nmat = u_HasPDetail2 != 0 ? 6 : 4;
	float land = w[0] + w[1] + w[2] + w[3] + w[4] + w[5];
	if (land < 0.004)
		return;
	vec3 tw = pow(abs(p), vec3(8.0));
	/* A plane that gives next to nothing is left out, and its six samples a layer with it. */
	tw = max(tw / dot(tw, vec3(1.0)) - 0.02, vec3(0.0));
	tw /= dot(tw, vec3(1.0));
	vec3 bend = vec3(0.0);
	/* Layers of the tile at repeat counts per face edge that share no period, crossfaded
	 * by how near their texels are to the pixel: two or three at once, so no one repeat
	 * shows.  The coarsest layers stop at a quarter of a base texel; above it the base map holds. */
	const float reps[15] = float[](2.0, 3.0, 4.0, 6.0, 9.0, 13.0, 19.0, 28.0, 41.0, 60.0, 88.0,
					129.0, 190.0, 279.0, 410.0);
	float tiles = float(textureSize(u_PDetailAlbedo, 0).x);
	float min_reps = 4.0 * float(textureSize(u_AlbedoCube, 0).x) / tiles;
	float foot = max(length(dFdx(p)), length(dFdy(p)));
	float g[15], gsum = 0.0;
	for (int i = 0; i < 15; i++) {
		float tp = foot * reps[i] * 0.5 * tiles;	/* tile texels a pixel */
		float lt = log2(max(tp, 1e-6));
		g[i] = reps[i] < min_reps ? 0.0 : exp(-lt * lt / (1.3 * 1.3));
		if (i == 14 && lt < 0.0)
			g[i] = 1.0;	/* the finest goes on, magnified, closer in */
		gsum += g[i];
	}
	for (int i = 0; i < 15; i++) {
		float a = g[i] / max(gsum, 1.0) * u_PDetailStrength;
		if (a < 0.03)
			continue;
		vec3 P = p * reps[i] * 0.5;
		vec3 dx = dFdx(P), dy = dFdy(P);
		float ang = 1.1 + 2.399 * float(i);
		mat2 R = mat2(cos(ang), sin(ang), -sin(ang), cos(ang));
		vec2 off = vec2(0.37, 0.71) * float(i + 1);
		vec2 ux = R * P.yz + off, uy = R * P.xz + off, uz = R * P.xy + off;
		vec2 gxx = R * dx.yz, gxy = R * dy.yz, gyx = R * dx.xz, gyy = R * dy.xz;
		vec2 gzx = R * dx.xy, gzy = R * dy.xy;
		vec4 da = vec4(0.0);
		vec3 dn = vec3(0.0);
		for (int m = 0; m < nmat; m++) {
			if (w[m] < 0.004)
				continue;
			/* the three planes: x looks along yz, y along xz, z along xy */
			if (tw.x > 0.0) {
				vec2 nx = transpose(R) * (textureGrad(u_PDetailNormal, vec3(ux, float(m)), gxx, gxy).xy * 2.0 - 1.0);
				da += w[m] * tw.x * textureGrad(u_PDetailAlbedo, vec3(ux, float(m)), gxx, gxy);
				dn += w[m] * tw.x * vec3(0.0, nx.x, nx.y);
			}
			if (tw.y > 0.0) {
				vec2 ny = transpose(R) * (textureGrad(u_PDetailNormal, vec3(uy, float(m)), gyx, gyy).xy * 2.0 - 1.0);
				da += w[m] * tw.y * textureGrad(u_PDetailAlbedo, vec3(uy, float(m)), gyx, gyy);
				dn += w[m] * tw.y * vec3(ny.x, 0.0, ny.y);
			}
			if (tw.z > 0.0) {
				vec2 nz = transpose(R) * (textureGrad(u_PDetailNormal, vec3(uz, float(m)), gzx, gzy).xy * 2.0 - 1.0);
				da += w[m] * tw.z * textureGrad(u_PDetailAlbedo, vec3(uz, float(m)), gzx, gzy);
				dn += w[m] * tw.z * vec3(nz.x, nz.y, 0.0);
			}
		}
		da += (1.0 - min(land, 1.0)) * vec4(0.5);
		base *= mix(vec3(1.0), 2.0 * da.rgb, a);
		rough = clamp(rough * mix(1.0, 2.0 * da.a, a), 0.02, 1.0);
		bend += a * dn;
	}
	bend -= p * dot(bend, p);	/* along the ground */
	vec3 wb = mat3(u_Model) * bend / max(length(u_Model[0].xyz), 1e-6);
	n = normalize(n + wb);
}
#else
vec3 surface_normal(vec3 n, float fade)
{
	vec3 t, b, m;

	if (u_HasNormalMap == 0)
		return n;
	t = normalize(v_Tangent.xyz - n * dot(n, v_Tangent.xyz));
	b = cross(n, t) * v_Tangent.w;
	m = unpack_normal(texture(u_NormalMap, uv_).xyz);
	if (fade > 0.0) {
		vec2 duv = uv_ * u_DetailScale;
		vec2 mask = detail_mask();
		vec3 dn = texture(u_DetailNormal0, duv).xyz;

		vec3 brush = detail_brush();

		if (u_HasDetailNormal2 != 0)
			dn = mix(dn, texture(u_DetailNormal2, duv).xyz, mask.y);
		if (u_HasDetailBrush != 0) {
			/* The grain's tilt turned back from the tile's frame to the layout's. */
			vec3 bn = texture(u_DetailNormal3, brushed_uv(duv, brush.xy)).xyz * 2.0 - 1.0;

			bn.xy = brush.xy * bn.x + vec2(-brush.y, brush.x) * bn.y;
			dn = mix(dn, bn * 0.5 + 0.5, brush.z);
		}
		dn = mix(dn, texture(u_DetailNormal1, duv).xyz, mask.x) * 2.0 - 1.0;

		m = vec3(m.xy + dn.xy * fade, m.z);	/* UDN blend */
	}
	return normalize(t * m.x + b * m.y + n * m.z);
}
#endif

#define FAILING 0.14	/* of the power's loss, the part each compartment flickers through */
#define BULKHEAD 0.03	/* how sharply one compartment's light gives way to the next's */

float compartment_power(float which)
{
	float h = fract(sin(which * 12.9898 + 4.1) * 43758.5453);
	/* 1 while it has power still to lose, 0 when it is dark. */
	float left = clamp((h * (1.0 - FAILING) + FAILING - u_Lights.y) / FAILING, 0.0, 1.0);
	float now = fract(sin(which * 78.233 + floor(u_Lights.w * 16.0) * 37.719) * 24634.6345);

	return left >= 1.0 ? 1.0 : left <= 0.0 ? 0.0 : now < left ? 0.35 + 0.65 * left : 0.04;
}

/* How much of its light a ship has at x, in compartments. */
float power_at(float x)
{
	float into = fract(x), which = floor(x);

	return mix(mix(compartment_power(which - 1.0), compartment_power(which),
				smoothstep(-BULKHEAD, BULKHEAD, into)),
			compartment_power(which + 1.0),
			smoothstep(1.0 - BULKHEAD, 1.0 + BULKHEAD, into));
}

void main()
{
#ifdef LOD_FADE
	/* Jimenez's interleaved gradient noise: even over any few pixels together. */
	float order = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));

	if (u_LodFade > 0.0 ? order >= u_LodFade : order < -u_LodFade)
		discard;
#endif
	vec3 geo_n = normalize(v_Normal);	/* the face's own, without the normal map */
#ifndef PLANET
	uv_ = v_TexCoord;
	if (u_HasHeightMap != 0 && u_ParallaxSteps > 0)
		uv_ = parallax(v_TexCoord, geo_n, normalize(u_EyePos - v_WorldPos));
	float fade = detail_fade(uv_ * u_DetailScale);
#endif
#ifdef WRECK
	/* A broken ship's piece: an open shell of hull drawn two-sided.  A back face is the inside
	 * of the hull, seen through the tear, its normal turned to face the viewer.  Everything
	 * nearer the torn edge than the burning front is gone.  See pbr_fire.glsl. */
	vec3 wreck_at = wreck_q(v_ObjectPos);
	float wreck_ahead = wreck_front(v_Edge, wreck_at);

	if (u_Dissolve > 0.0 && wreck_ahead < 0.0)
		discard;
	if (!gl_FrontFacing)
		geo_n = -geo_n;
#endif
#ifdef PLANET
	vec3 n = surface_normal(geo_n);
#else
	vec3 n = surface_normal(geo_n, fade);
#endif
	vec3 v = normalize(u_EyePos - v_WorldPos);
	vec3 l = normalize(u_LightPos - v_WorldPos);
	vec3 h = normalize(l + v);
	vec3 base = u_Albedo;
#ifdef PLANET
	/* A planet's occlusion also serves as its cavity term: it is only the deep fissures'. */
	vec4 orm4 = u_HasOrmCube != 0 ? texture(u_OrmCube, normalize(v_ObjectPos)).rgbr : vec4(1.0);
	vec3 orm = orm4.rgb;
	float cavity = u_UseOcclusion != 0 ? orm4.a : 1.0;	/* fine detail's occlusion */
	float ao = u_UseOcclusion != 0 ? orm.r : 1.0;
	float rough = u_Roughness * orm.g;
	float metal = u_Metalness * orm.b;
	float coat = u_Clearcoat;
	float coat_rough = clamp(u_ClearcoatRoughness, 0.02, 1.0);
	float iris = u_Iridescence;
	float film = u_FilmThickness;
#else
	vec4 orm4 = u_HasOrmMap != 0 ? texture(u_OrmMap, uv_) : vec4(1.0);
	vec3 orm = orm4.rgb;
	float cavity = u_UseOcclusion != 0 ? orm4.a : 1.0;	/* fine detail's occlusion */
	/* Either may be turned off, to judge what it is worth: the occlusion, and the roughness
	 * and metalness maps, which then give way to plain satin paint. */
	float ao = u_UseOcclusion != 0 ? orm.r : 1.0;
	float rough = u_UseSurfaceMaps != 0 || u_HasOrmMap == 0 ? u_Roughness * orm.g : 0.5;
	float metal = u_UseSurfaceMaps != 0 || u_HasOrmMap == 0 ? u_Metalness * orm.b : 0.0;
	vec4 ext = u_HasExtMap != 0 ? texture(u_ExtMap, uv_) : vec4(1.0);
	/* A coat of 1/255 or so is a map's rounding, not a coat: smooth, it still glints in the sun. */
	ext.r *= smoothstep(0.008, 0.016, ext.r);
	float coat = u_Clearcoat * ext.r;
	float coat_rough = clamp(u_ClearcoatRoughness * ext.g, 0.02, 1.0);
	float iris = u_Iridescence * ext.b;
	float film = u_FilmThickness * ext.a;
#endif
	vec3 emitted = vec3(0.0);

#ifndef PLANET
	if (u_HasAlbedoMap != 0)
		base *= srgb_to_linear(texture(u_AlbedoMap, uv_).rgb);
#endif
	base = max(u_Skew * base, vec3(0.0));
#ifndef PLANET
	/* A recess's wall, struck by the parallax march: a plain dark, matte finish of its own,
	 * unbent -- what the maps hold there is the hull beside it, stretched -- and in shade. */
	base = mix(base, vec3(0.015), wall_);
	rough = mix(rough, 1.0, wall_);
	metal *= 1.0 - wall_;
	n = normalize(mix(n, geo_n, wall_));
	ao *= (1.0 - 0.6 * wall_) * (1.0 - 0.8 * sunk_);
	if (fade > 0.0) {
		vec2 duv = uv_ * u_DetailScale;
		vec2 mask = detail_mask();
		vec4 da = texture(u_DetailAlbedo0, duv);

		vec3 brush = detail_brush();

		if (u_HasDetailAlbedo2 != 0)
			da = mix(da, texture(u_DetailAlbedo2, duv), mask.y);
		if (u_HasDetailBrush != 0)
			da = mix(da, texture(u_DetailAlbedo3, brushed_uv(duv, brush.xy)), brush.z);
		da = mix(da, texture(u_DetailAlbedo1, duv), mask.x);

		base *= mix(vec3(1.0), 2.0 * da.rgb, fade);
		if (u_DetailRough != 0)
			rough = clamp(rough * mix(1.0, 2.0 * da.a, fade), 0.02, 1.0);
	}
#else
	if (u_HasAlbedoCube != 0) {
		vec3 c = texture(u_AlbedoCube, normalize(v_ObjectPos)).rgb;

		/* The game's test, on the sRGB texel: water where the colour is near enough
		 * the water's, and, with a normal map, where the ground is flat -- the game's
		 * maps are flat over sea and cloud and nowhere else.  Water is a smooth
		 * dielectric; its Fresnel does the rest. */
		if (u_Water != 0 && dot(u_WaterColor, u_WaterColor) > 0.0)
			rough = mix(rough, 0.08, smoothstep(0.75, 0.8,
					dot(normalize(u_WaterColor), normalize(c + 1e-6))) *
					step(0.98, cube_normal_sample().z));
		base *= min(srgb_to_linear(c) * u_AlbedoCubeScale, vec3(0.95));
		if (u_HasPDetail != 0)
			planet_detail(base, n, rough);
		/* The coat is read from the detail mask, so it goes with the detail tiles
		 * (planet-detail 0 shows the planet without either). */
		if (u_HasPDetail != 0 && u_HasPDetail2 != 0) {
			float pcoat = texture(u_PDetailMask2, normalize(v_ObjectPos)).b;
			if (pcoat > 0.004) {
				coat = max(coat, pcoat);
				coat_rough = 0.14;
			}
		}
	}
#endif
#ifdef WRECK
	/* The inside of the hull: bare metal, with none of the hull's maps on it.  Then the soot,
	 * as a material over whatever is there. */
	float wreck_sooted = wreck_soot(v_Edge, wreck_at);

	if (!gl_FrontFacing) {
		base = vec3(INTERIOR_F0);
		metal = 1.0;
		rough = INTERIOR_ROUGHNESS;
		ao = 1.0;
		cavity = 1.0;
		n = geo_n;
	}
	base = mix(base, vec3(SOOT_ALBEDO), wreck_sooted);
	metal = mix(metal, 0.0, wreck_sooted);
	rough = mix(rough, SOOT_ROUGHNESS, wreck_sooted);
	n = normalize(mix(n, geo_n, SOOT_FLATTEN * wreck_sooted));
#endif
	/* The light here, as colour and falloff (lc) and its peak's luminance (nits). */
	vec3 lc = vec3(0.0);
	float nits = 0.0;
	float shown = 0.0;	/* the light's falloff as the texture shows it, encoded */

#ifdef PLANET
	if (u_HasEmissionCube != 0) {
		/* Ground that glows: no floor, so shown stays 0. */
		vec4 e = texture(u_EmissionCube, normalize(v_ObjectPos));

		lc = srgb_to_linear(e.rgb);
		nits = e.a > 0.002 ? pow(10.0, e.a * 8.0) * u_Emission : 0.0;
	}
#else
	if (u_HasEmissionMap != 0) {
		vec4 e = texture(u_EmissionMap, uv_);

		lc = srgb_to_linear(e.rgb);
		shown = max(max(e.r, e.g), e.b);
		nits = e.a > 0.002 ? pow(10.0, e.a * 8.0) * u_Emission : 0.0;
	} else if (u_HasGameEmit != 0) {
		vec3 e = texture(u_GameEmit, uv_).rgb * u_GameEmitIntensity;

		lc = srgb_to_linear(e);
		shown = max(max(e.r, e.g), e.b);
		nits = WINDOW_NITS * u_Emission;
	}
#endif

	/* A perfectly smooth surface would reflect the sun as a point.  The sun is a disc, so no
	 * highlight can be sharper than its own angular size: widening alpha by it is the usual
	 * cheap stand-in for integrating over the disc (Karis 2013). */
	float a = max(rough * rough, 0.002);
	float a_sun = clamp(a + u_SunAngularRadius * 0.5, 0.0, 1.0);
	float nl = max(dot(n, l), 0.0);
	/* Clamped above as well: where the sun is straight behind the camera, v and h are one
	 * and their dot product can round past 1, and pow(1 - vh, 5) of a negative is NaN -- one
	 * pixel, which the bloom spread into a bright dot on every planet. */
	float nv = clamp(dot(n, v), 1e-4, 1.0);
	float nh = clamp(dot(n, h), 0.0, 1.0);
	float vh = clamp(dot(v, h), 0.0, 1.0);
	vec3 f0 = mix(vec3(DIELECTRIC_F0), base, metal);
	vec3 f = mix(f_schlick(vh, f0), thin_film(vh, film), iris);
	vec3 specular = d_ggx(nh, a_sun) * v_smith_ggx(nl, nv, a_sun) * f;
	vec3 diffuse = (1.0 - f) * (1.0 - metal) * base / PI;
	/* The star is a disc, so a surface is lit while any of it is above the surface's horizon,
	 * a little past ninety degrees, and the terminator fades over a band as wide as the star:
	 * the game's wrapped Lambert (star_light.h), whose support is exact.  For the diffuse
	 * term; the specular one already has the disc's width. */
	float wrap = sin(u_SunAngularRadius);
	float nl_disc = max((dot(n, l) + wrap) / (1.0 + wrap), 0.0);
	/* A normal map can tilt a texel toward the sun on a face that is turned away from it;
	 * the geometric normal has the last word, or the night side sparkles. */
	float lit = step(-wrap, dot(geo_n, l));

	/* Regolith -- the dust and rubble on an asteroid -- does not scatter like a Lambertian
	 * surface: an asteroid's disc barely darkens toward its limb, and brightens sharply when
	 * the sun is behind the viewer, as the shadows its grains cast hide behind the grains
	 * (the opposition surge).  Lommel-Seeliger, mu0 / (mu0 + mu), is the law asteroid light
	 * curves are modelled with; blended with Lambert, and the surge below about ten degrees
	 * of phase, as the asteroid generator's maps are made to be lit (its README). */
	if (u_Regolith != 0) {
		float mu0 = nl_disc, mu = max(dot(n, v), 0.0);
		float phase = acos(clamp(dot(l, v), -1.0, 1.0));
		float surge = 1.0 + 0.4 * exp(-phase / radians(4.0));

		nl_disc = mix(mu0, 2.0 * mu0 / max(mu0 + mu, 1e-4), 0.6) * surge;
	}
	/* A giant's cloud deck darkens toward its limb more than a Lambertian surface does --
	 * the photographs of Jupiter, Saturn and Neptune show it -- by Minnaert's law (1941),
	 * mu0^k mu^(k - 1), k a little over 1 in visible light. */
	if (u_Minnaert > 0.0)
		nl_disc = pow(max(nl_disc, 0.0), u_Minnaert) *
			pow(max(dot(n, v), 1e-3), u_Minnaert - 1.0);
	float shadow = 1.0;
	int cascade = -1;
#ifdef USE_CSM
	shadow = csm_shadow_factor(cascade, dot(v_WorldPos - u_EyePos, u_CameraForward));
#endif
	shadow *= ring_transmittance(v_WorldPos, l);	/* a planetary ring's; see pbr_ring_shadow */
#ifdef PLANET
	/* A cloud's shadow: the cover where the ray toward the sun crosses the cloud layer, found
	 * in the planet's own frame, averaged over a few texels, since a cloud's edge is diffuse
	 * and the sun a disc.  A cloud passes on much of the light it scatters forward, so its
	 * shadow is a darkening, not black: at most CLOUD_SHADOW. */
	if (u_HasClouds != 0) {
		vec3 lo = normalize(transpose(mat3(u_Model)) * l);
		vec3 d0 = normalize(v_ObjectPos);
		float mu = max(dot(d0, lo), 0.05);
		vec3 c = normalize(d0 + lo * (u_CloudHeight / mu));
		vec3 t = normalize(cross(c, abs(c.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0)));
		vec3 b = cross(c, t);
		float r = 0.004, cover = 0.0;

		cover += texture(u_CloudCube, c).a;
		cover += texture(u_CloudCube, normalize(c + t * r)).a;
		cover += texture(u_CloudCube, normalize(c - t * r)).a;
		cover += texture(u_CloudCube, normalize(c + b * r)).a;
		cover += texture(u_CloudCube, normalize(c - b * r)).a;
		shadow *= 1.0 - CLOUD_SHADOW * cover / 5.0;
	}
#else
	if (u_HasHeightMap != 0 && u_ParallaxSteps > 0 && u_ParallaxShadows != 0)
		shadow *= parallax_sun(uv_, geo_n, l);
#endif
	/* Micro-shadowing (Chan 2016): geometry too small for the shadow map -- the grooves and
	 * plates the normal map stands for -- still hides some of the sun from a crevice, most
	 * with the sun low across it, and the occlusion map says how deep the crevice is.  Or,
	 * as the game's painted textures have it, occlusion on all the light alike.  Or only
	 * the cavity term: big structures are the shadow map's to shade, and darkening their sun
	 * by the long range occlusion as well counts them twice (pbr-occlusion-1's necks and
	 * beams).  u_AoStrength scales any of them. */
	float micro = 1.0;

	if (u_AoSun == 1)
		micro = clamp(abs(dot(n, l)) + 2.0 * ao * ao - 1.0, 0.0, 1.0);
	else if (u_AoSun == 2)
		micro = ao;
	else if (u_AoSun == 3)
		micro = cavity;
	micro = mix(1.0, micro, u_AoStrength);
	vec3 sun_e = u_SunIlluminance * sun_transmittance(v_WorldPos, l) * lit * shadow *
			(1.0 - u_InShade);
	vec3 sun = (diffuse * nl_disc + specular * nl) * sun_e * micro;

	/* The clear coat: a second, sharper reflection off a smooth film over the surface -- on the
	 * face's own normal, not the normal map's, as a wet film lies smooth over what is under
	 * it -- and what it reflects is light the surface under it does not get. */
	if (coat > 0.0) {
		float ca = clamp(max(coat_rough * coat_rough, 0.002) + u_SunAngularRadius * 0.5,
				 0.0, 1.0);
		float cnl = max(dot(geo_n, l), 0.0);
		float cnv = clamp(dot(geo_n, v), 1e-4, 1.0);
		float cnh = clamp(dot(geo_n, h), 0.0, 1.0);
		float cf = coat * f_schlick(vh, vec3(0.04)).x;

		sun = sun * (1.0 - cf) + d_ggx(cnh, ca) * v_smith_ggx(cnl, cnv, ca) * cf * cnl * sun_e;
	}

	/* Planetshine: sunlight off the planet, onto the side of a ship the sun does not reach --
	 * earthshine on the Moon.  For a planet that reflects diffusely, what reaches a point at
	 * distance d from its centre is (2/3) A E (R/d)^2 Phi(alpha), alpha being the phase angle
	 * at the planet between the sun and the point, and Phi the Lambert sphere's phase
	 * function, (sin a + (pi - a) cos a) / pi: all of the disc lit at full phase, none of it
	 * from the night side.  The surface takes it through a wrapped Lambert as wide as the
	 * planet looks, and the occlusion map, since nothing casts it a shadow. */
	vec3 shine = vec3(0.0);

	if (u_HasPlanet != 0) {
		vec3 to_planet = u_PlanetPos - v_WorldPos;
		float d = length(to_planet);
		vec3 from_planet = -to_planet / max(d, 1e-3);
		vec3 sun_from_planet = normalize(u_LightPos - u_PlanetPos);
		float alpha = acos(clamp(dot(from_planet, sun_from_planet), -1.0, 1.0));
		float phase = (sin(alpha) + (PI - alpha) * cos(alpha)) / PI;
		float sin_r = clamp(u_PlanetRadius / max(d, u_PlanetRadius), 0.0, 1.0);
		vec3 e_shine = (2.0 / 3.0) * u_PlanetAlbedo * u_SunIlluminance * sin_r * sin_r *
				max(phase, 0.0);
		float facing = max((dot(n, -from_planet) + sin_r) / (1.0 + sin_r), 0.0);

		shine = (1.0 - metal) * base / PI * e_shine * facing * ao;
	}

	/* The sky, by the split sum (Karis 2013).  The Fresnel that decides how much is
	 * reflected rather than diffused is the rough-aware one of Fdez-Aguera (2019), since no
	 * single half vector stands for the whole lobe.  Occlusion takes the diffuse part as it
	 * is and the specular part by Lagarde's (2014) fit, which lets a glancing reflection
	 * out of a crevice that a face-on one would not.  With no sky there is none of it. */
	vec3 sky = vec3(0.0);

	if (u_HasIbl != 0) {
		vec3 refl = reflect(-v, n);
		vec2 ab = texture(u_BrdfLut, vec2(nv, rough)).rg;
		vec3 fr = f0 + (max(vec3(1.0 - rough), f0) - f0) * pow(1.0 - nv, 5.0);

		/* Iridescence turns the reflection's colour with the view, the sky's as the sun's. */
		f0 = mix(f0, thin_film(nv, film), iris);
		fr = mix(fr, thin_film(nv, film), iris);
		float spec_ao = clamp(pow(nv + ao, exp2(-16.0 * rough - 1.0)) - 1.0 + ao, 0.0, 1.0);
		vec3 spec = textureLod(u_Prefiltered, refl, rough * (u_PrefilteredLevels - 1.0)).rgb *
				(f0 * ab.x + ab.y) * spec_ao;
		vec3 diff = (1.0 - fr) * (1.0 - metal) * base * texture(u_Irradiance, n).rgb * ao;

		sky = (diff + spec) * u_SkyScale;
		if (coat > 0.0) {
			float cnv = clamp(dot(geo_n, v), 1e-4, 1.0);
			vec2 cab = texture(u_BrdfLut, vec2(cnv, coat_rough)).rg;
			float cfr = coat * (0.04 + (max(1.0 - coat_rough, 0.04) - 0.04) *
					    pow(1.0 - cnv, 5.0));
			vec3 cspec = textureLod(u_Prefiltered, reflect(-v, geo_n),
						coat_rough * (u_PrefilteredLevels - 1.0)).rgb *
					(0.04 * cab.x + cab.y) * coat;

			sky = sky * (1.0 - cfr) + cspec * u_SkyScale;
		}
	}

	/* The light, no dimmer than white paint in the sun would be, and the sky.  lc's
	 * luminance is made one so that nits is the light's.  Its own luminance follows the
	 * painted falloff as light (its brightest channel, linear); the floor, being the game's
	 * rule, follows it as the game shows it, encoded -- the game takes the larger of the lit
	 * surface and the texture as displayed, so a glow's fringe keeps the share of the
	 * light that it has on screen there. */
	float falloff = max(max(lc.r, lc.g), lc.b);

	if (falloff > 0.0 && nits > 0.0) {
		float lum_sun = dot(u_SunIlluminance, vec3(0.2126, 0.7152, 0.0722));
		float sky_e = u_HasIbl != 0 ? dot(texture(u_Irradiance, n).rgb,
				vec3(0.2126, 0.7152, 0.0722)) * u_SkyScale * ao : 0.0;
		float floor_nits = HULL_PAINT * (lum_sun * (1.0 - u_InShade) / PI + sky_e);
		vec3 chroma = lc / max(dot(lc, vec3(0.2126, 0.7152, 0.0722)), 1e-6);

		emitted = chroma * max(nits * falloff, floor_nits * shown);
	}

	if (u_Lights.y > 0.0)
		emitted *= power_at(v_ObjectPos.x * u_Lights.z);
	if (u_Lights.x > 0.0)
		emitted = mix(emitted, dot(emitted, vec3(0.3, 0.5, 0.2)) * vec3(2.2, 0.1, 0.04), u_Lights.x);
	if (u_HeatNear.r > 0.0) {
		float cooled = clamp(dot(v_ObjectPos - u_HeatFrom, u_HeatAlong), 0.0, 1.0);

		emitted += exp(mix(log(max(u_HeatNear, vec3(1e-4))), log(max(u_HeatFar, vec3(1e-4))),
					cooled));
	}

#ifdef WRECK
	/* The fire's light on the piece, in the game's units as wreck.shader takes it, u_FireNits
	 * at 1, and the torn metal's own glow, in nits already. */
	{
		vec3 to_aux = normalize(u_AuxLightPos - v_WorldPos);
		float aux_wrap = max((dot(n, to_aux) + u_AuxLightWrap) / (1.0 + u_AuxLightWrap), 0.0);

		shine += (1.0 - metal) * base * u_AuxLightColor * aux_wrap * u_FireNits;
		emitted += wreck_glow(v_Edge, wreck_ahead, wreck_at);
	}
#else
	/* A second light, a weapon's beam passing near: what it lights white paint to, in nits. */
	if (u_AuxLightColor != vec3(0.0)) {
		vec3 to_aux = u_AuxLightPos - v_WorldPos;
		float aux = dot(n, normalize(to_aux));
		/* Its strength is that at the whole thing's middle.  A beam is a line, so it falls
		 * off as the distance: brighter on the side it passes, dimmer on the far one. */
		float nearer = min(length(u_AuxLightPos - u_AuxLightAt) / max(length(to_aux), 1e-3), 3.0);

		shine += (1.0 - metal) * base * u_AuxLightColor * nearer *
				max((aux + u_AuxLightWrap) / (1.0 + u_AuxLightWrap), 0.0);
	}
#endif
	f_FragColor = vec4(min((sun + shine + sky + emitted) * u_Exposure, vec3(60000.0)), u_Alpha);	/* see pbr_sky */
#ifdef GLASS
	/* A pane of glass.  What it lets through is already in the frame, and is dimmed by the
	 * blend (one, f_Transmittance) by the glass and by what its two faces turn back; that,
	 * reflected to and fro between them, is 2F / (1 + F) of the light for F off one face.
	 * u_Albedo is the film of dust and scratches on it, which is what shows a window is there
	 * when it has only black space to reflect; and the planet, which the sky's cube has not
	 * got, is found by the reflected ray. */
	{
		float one = f_schlick(nv, vec3(DIELECTRIC_F0)).x;

		if (u_HasPlanet != 0) {
			vec3 r = reflect(-v, n);
			vec3 c = u_PlanetPos - v_WorldPos;
			float along = dot(c, r);
			float inside = u_PlanetRadius * u_PlanetRadius - dot(c, c) + along * along;

			if (along > 0.0 && inside > 0.0) {
				vec3 at = v_WorldPos + r * (along - sqrt(inside));
				float day = max(dot(normalize(at - u_PlanetPos),
							normalize(u_LightPos - at)), 0.0);

				f_FragColor.rgb += one * u_PlanetAlbedo * u_SunIlluminance * day / PI *
							u_Exposure;
			}
		}
		f_FragColor.rgb *= 2.0 / (1.0 + one);
		f_Transmittance = vec4(u_Transmission * (1.0 - one) / (1.0 + one), 1.0);
		if (u_VesselRadius > 0.0) {
			vec3 through;
			vec3 own = vessel_water(-v, through);

			if (length(u_VesselAt - u_EyePos) < u_VesselRadius) {
				/* From in the water, where the far side's faces are drawn to put it in. */
				f_FragColor.rgb = own * u_Exposure;
				f_Transmittance.rgb = through;
			} else {
				f_FragColor.rgb += own * f_Transmittance.rgb * u_Exposure;
				f_Transmittance.rgb *= through;
			}
		}
	}
#endif
#ifdef USE_CSM
	f_FragColor = csm_debug_color(f_FragColor, cascade, shadow);
#endif
}

#endif
