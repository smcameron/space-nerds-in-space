/*
	Copyright (C) 2026 ChalkWalk

	This file is part of Spacenerds In Space.

	Spacenerds in Space is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 2 of the License, or
	(at your option) any later version.

	Spacenerds in Space is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Spacenerds in Space; if not, write to the Free Software
	Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
*/

/* The way through a warp gate, for the HDR renderer, in nits: a disc across its ring, square to the
 * mesh's z.  All of it is worked out along the eye's own ray, so that it has depth as the eye moves:
 *
 *   sky      a hole with another system's sky in it, drawn out at the rim as by a lens
 *   pool     a skin of light, stirred, running in from the rim, a pale heart deep under it
 *   throat   a passage that narrows away behind the ring, its walls running, a light at its end
 *   through  the three in one: the pool forms, then clears from its middle on a ringed passage,
 *            with the other system's sky at the end of it
 *
 * The same from either side.  u_Open: it opens from the rim inwards. */

#define SKY 0
#define POOL 1
#define THROAT 2
#define THROUGH 3

#if defined(INCLUDE_VS)

uniform mat4 u_MVP;
uniform mat4 u_Model;
uniform vec3 u_EyePos;

in vec3 a_Position;

out vec3 v_Place;	/* on the disc, its radius 1 */
out vec3 v_FromEye;	/* in the mesh's space */
out vec3 v_WorldFromEye;

void main()
{
	vec3 world = (u_Model * vec4(a_Position, 1.0)).xyz;

	v_Place = a_Position;
	v_WorldFromEye = world - u_EyePos;
	v_FromEye = inverse(mat3(u_Model)) * v_WorldFromEye;
	gl_Position = u_MVP * vec4(a_Position, 1.0);
}

#endif

#if defined(INCLUDE_FS)

uniform int u_Kind;
uniform float u_Time;
uniform float u_Open;
uniform float u_Nits;
uniform float u_Exposure;
uniform samplerCube u_Sky;
uniform float u_SkyScale;
uniform int u_IsSrgb;
uniform mat4 u_Model;

in vec3 v_Place;
in vec3 v_FromEye;
in vec3 v_WorldFromEye;

out vec4 f_FragColor;

const vec3 violet = vec3(0.36, 0.20, 1.0);
const vec3 lilac = vec3(0.78, 0.70, 1.0);

float hash(vec3 p)
{
	p = fract(p * 0.1031);
	p += dot(p, p.zyx + 31.32);
	return fract((p.x + p.y) * p.z);
}

float noise(vec3 p)
{
	vec3 i = floor(p), f = fract(p);

	f = f * f * (3.0 - 2.0 * f);
	return mix(mix(mix(hash(i), hash(i + vec3(1, 0, 0)), f.x),
			mix(hash(i + vec3(0, 1, 0)), hash(i + vec3(1, 1, 0)), f.x), f.y),
		mix(mix(hash(i + vec3(0, 0, 1)), hash(i + vec3(1, 0, 1)), f.x),
			mix(hash(i + vec3(0, 1, 1)), hash(i + vec3(1, 1, 1)), f.x), f.y), f.z);
}

float fbm(vec3 p)
{
	float a = 0.5, s = 0.0;
	int i;

	for (i = 0; i < 5; i++) {
		s += a * noise(p);
		p = p * 2.03 + 7.1;
		a *= 0.5;
	}
	return s;
}

/* The sky of the system beyond: for want of its own, this one's turned round and in other colours, and as
 * though through a lens that gathers more light. */
vec3 beyond(vec3 dir)
{
	vec3 d = normalize(mat3(u_Model) * dir);
	vec3 c;

	d = normalize(vec3(-d.z, 0.8 * d.y + 0.6 * d.x, 0.8 * d.x - 0.6 * d.y));
	c = texture(u_Sky, d).rgb;
	if (u_IsSrgb != 0)
		c = pow(c, vec3(2.2));
	/* its haze taken off, so that its nebula and stars stand on black; in other colours */
	c = max(c - 0.85 * textureLod(u_Sky, d, 6.0).rgb, 0.0) + 0.10 * c;
	return mix(c.gbr * vec3(0.55, 0.85, 1.7), c.brg * vec3(1.9, 0.8, 0.5),
			smoothstep(-0.5, 0.6, d.x + 0.4 * d.y)) * u_SkyScale;
}

/* Light that runs along with the walls or the skin: threads, by angle and by how far in. */
float threads(float angle, float along, float fine)
{
	vec2 round_it = vec2(cos(angle), sin(angle));

	return pow(fbm(vec3(round_it * fine, along)), 3.0) * 3.0;
}

vec3 sky(vec3 way, float r, vec2 out_dir)
{
	float rim = 1.0 - r;
	float shake = fbm(vec3(out_dir * 2.0, u_Time * 0.25)) - 0.5;
	float bend = 0.10 * r * r / (rim + 0.05 + 0.03 * shake);
	vec3 d = normalize(way + vec3(out_dir * bend, 0.0));
	vec3 c = 11.0 * beyond(d);
	/* its own sun, off to a side of the way through, the same from both sides */
	float ahead = dot(normalize(vec3(d.xy, abs(d.z))), normalize(vec3(-0.30, 0.16, 1.0)));
	float ring = exp(-rim * 22.0) + 0.16 * exp(-rim * 5.0);

	c += u_Nits * vec3(1.0, 0.72, 0.42) * (0.09 * pow(max(ahead, 0.0), 60.0) + 1.6 * pow(max(ahead, 0.0), 1500.0) +
		60.0 * smoothstep(0.99975, 0.99985, ahead));
	c += u_Nits * ring * mix(violet, lilac, exp(-rim * 30.0)) *
		(0.65 + 0.9 * threads(atan(out_dir.y, out_dir.x), rim * 5.0 + u_Time * 0.3, 3.0));
	return c;
}

vec3 pool(vec3 way, vec3 at, float r, vec2 out_dir)
{
	float angle = atan(out_dir.y, out_dir.x) + 0.9 * (1.0 - r) + 0.05 * u_Time;
	vec2 turned = vec2(cos(angle), sin(angle));
	vec3 q = vec3(turned * r * 2.6, 0.12 * u_Time);
	vec2 stir = vec2(fbm(q + vec3(1.7, 9.2, 0.0)), fbm(q + vec3(8.3, 2.8, 0.0))) - 0.5;
	float f = fbm(q + vec3(2.6 * stir, 0.0) + vec3(turned * u_Time * 0.10, 0.0));
	float vein = pow(1.0 - abs(2.0 * f - 1.0), 9.0);
	float deep = smoothstep(0.15, 1.0, r);
	/* a paler heart, deep down, that stays under the middle as the eye moves */
	vec2 under = at.xy + 0.9 * way.xy / max(abs(way.z), 0.25) + 0.5 * stir;
	vec3 c = u_Nits * lilac * 0.35 * exp(-dot(under, under) * 7.0);

	c += u_Nits * violet * (0.05 + 0.40 * deep * deep) * (0.35 + 1.3 * f);
	c += u_Nits * lilac * vein * (0.22 + 0.95 * deep);
	c += u_Nits * lilac * 1.2 * exp(-(1.0 - r) * 26.0);
	return c;
}

/* The passage's radius, so far behind the ring. */
float narrowed(float z)
{
	return 0.16 + 0.84 * exp(-0.85 * z);
}

vec3 throat(vec3 way, vec3 at)
{
	vec3 c = vec3(0.0), p = at;
	float z = 0.0, step_on;
	int i;

	way.z = abs(way.z) + 1e-4;
	for (i = 0; i < 56; i++) {
		float room = narrowed(p.z) - length(p.xy);

		if (room < 0.004 || p.z > 7.0)
			break;
		step_on = max(room * 0.55, 0.012);
		/* a thin glow in the passage itself, more of it farther in */
		c += u_Nits * violet * step_on * 0.035 * (1.0 + p.z);
		p += way * step_on;
	}
	z = p.z;
	if (z > 7.0)
		return c + u_Nits * lilac * 6.0;
	{
		float angle = atan(p.y, p.x) + 0.55 * z;
		float run = threads(angle, z * 0.9 - u_Time * 0.8, 3.2);
		float fine = threads(angle, z * 1.8 - u_Time * 1.7, 9.0);
		float far = 1.0 - exp(-0.55 * z);
		float lip = exp(-z * 45.0);

		c += u_Nits * mix(violet, lilac, far) * (0.10 + 1.0 * run + 0.6 * fine) * (0.25 + 1.5 * far + 5.0 * pow(far, 5.0));
		c += u_Nits * lilac * 0.7 * lip;
	}
	return c;
}

#define PASSAGE_LENGTH 3.4
#define RING_STEP 0.62
#define PLANET_AT vec2(0.03, -0.17)

float passage_radius(float z)
{
	return 0.97 - 0.10 * z;
}

/* The world on the other side, far off: a banded ball with the light on one side of it, its haze
 * outside its edge.  -> its colour, and how much of the sky it hides */
vec4 planet_beyond(vec3 d)
{
	const float size = 0.075;
	vec3 to = normalize(vec3(PLANET_AT, 1.0)), sun = normalize(vec3(-0.75, 0.45, -0.45));
	vec3 x = normalize(cross(vec3(0.0, 1.0, 0.0), to)), y = cross(to, x), n;
	vec2 q = vec2(dot(d, x), dot(d, y)) / size;
	float rr = dot(q, q), day, bands, air;
	vec3 c;

	n = vec3(q, -sqrt(max(1.0 - rr, 0.0)));
	air = exp(-max(sqrt(rr) - 1.0, 0.0) * 22.0) * smoothstep(-0.35, 0.7, dot(normalize(vec3(q, -0.3)), sun));
	bands = fbm(vec3(n.x * 1.2 + n.y * 0.5, n.y * 7.0 - n.x * 2.0, n.z * 1.2) + 4.0);
	day = smoothstep(-0.08, 0.35, dot(n, sun)) * max(dot(n, sun), 0.05);
	c = mix(vec3(0.75, 0.36, 0.20), vec3(1.0, 0.80, 0.55), smoothstep(0.3, 0.65, bands));
	c = u_Nits * 0.85 * c * day + u_Nits * vec3(1.0, 0.62, 0.40) * 0.35 * air * smoothstep(0.7, 1.0, sqrt(rr));
	return vec4(c, max(1.0 - smoothstep(0.98, 1.0, sqrt(rr)), 0.8 * air));
}

/* A straight passage, so that its rings, all of a size and evenly apart, show how deep it goes. */
vec3 passage(vec3 way, vec3 at)
{
	float shrink = 0.10, start = passage_radius(0.0), side = way.z < 0.0 ? -1.0 : 1.0;
	vec3 w = vec3(way.xy, abs(way.z) + 1e-4), p, c;
	/* where the ray meets the cone |xy| = start - shrink * z */
	float a = dot(w.xy, w.xy) - shrink * shrink * w.z * w.z;
	float b = dot(at.xy, w.xy) + start * shrink * w.z;
	float k = dot(at.xy, at.xy) - start * start;
	float root = sqrt(max(b * b - a * k, 0.0));
	float t = abs(a) < 1e-5 ? -k / (2.0 * b) : (root - b) / a;
	float to_end = PASSAGE_LENGTH / w.z;
	float z, haze;

	if (t < 0.0)
		t = to_end;
	z = min(t, to_end) * w.z;
	haze = 1.0 - exp(-0.10 * min(t, to_end));
	if (t >= to_end) {	/* out at the far end */
		float e = min(length(at.xy + w.xy * to_end) / passage_radius(PASSAGE_LENGTH), 1.0);
		vec3 d = normalize(way);
		vec4 there = planet_beyond(normalize(vec3(d.xy, abs(d.z))));

		c = mix(5.0 * beyond(d), there.rgb, there.a) + u_Nits * violet * 0.03;
		c += u_Nits * lilac * (2.2 * exp(-(1.0 - e) * 30.0) + 0.10 * exp(-(1.0 - e) * 5.0));
		return c + u_Nits * violet * 0.10 * haze;
	}
	p = at + w * t;
	{
		float angle = side * atan(p.y, p.x) + 0.25 * z;
		float run = threads(angle, z * 0.7 - u_Time * 0.55, 3.0);
		float fine = threads(angle, z * 1.5 - u_Time * 1.2, 8.0);
		float nearest = abs(z / RING_STEP - floor(z / RING_STEP + 0.5)) * RING_STEP;
		float soft = max(fwidth(z), 1e-4);
		float line = z < 0.5 * RING_STEP ? 0.0 : 1.0 - smoothstep(0.018, 0.018 + soft, nearest);
		float glow = z < 0.5 * RING_STEP ? 0.0 : exp(-nearest * 14.0);
		/* a light runs down the rings, one after another */
		float pulse = pow(0.5 + 0.5 * cos(6.2832 * (z / PASSAGE_LENGTH - u_Time * 0.45)), 6.0);

		c = u_Nits * violet * (0.035 + 0.40 * run + 0.22 * fine);
		c += u_Nits * mix(violet, lilac, 0.6) * glow * (0.10 + 0.35 * pulse);
		c += u_Nits * lilac * line * (0.8 + 2.2 * pulse);
	}
	return c + u_Nits * violet * 0.10 * haze;
}

/* OPEN: over its first half the pool forms, over the second it clears from the middle outwards. */
vec3 through(vec3 way, vec3 at, float r, vec2 out_dir)
{
	float clear = 1.25 * clamp(u_Open * 2.0 - 1.0, 0.0, 1.0);
	float ragged = clear - r + 0.22 * (fbm(vec3(out_dir * 2.0 + at.xy, u_Time * 0.4)) - 0.5);
	float seen = clear <= 0.0 ? 0.0 : clear >= 1.25 ? 1.0 : smoothstep(-0.10, 0.10, ragged);
	vec3 skin_ = pool(way, at, r, out_dir);
	float rim = 1.0 - r;

	return mix(skin_, passage(way, vec3(0.965 * at.xy, 0.0)) + 0.6 * skin_ * exp(-rim * 14.0), seen) +
		u_Nits * lilac * 1.2 * exp(-abs(ragged) * 18.0) * step(0.001, clear) * (1.0 - clear / 1.25);
}

void main()
{
	float r = length(v_Place.xy);
	vec2 out_dir = v_Place.xy / max(r, 1e-4);
	vec3 way = normalize(v_FromEye), c;
	float edge = max(fwidth(r), 1e-4);
	float here = 1.0 - smoothstep(1.0 - edge, 1.0, r);
	float opening = u_Kind == THROUGH ? min(u_Open * 2.0, 1.0) : u_Open;
	float shut = 1.0 - opening;	/* the radius it is still closed within */
	float torn = shut * (1.0 + 0.25 * (fbm(vec3(out_dir * 2.5, u_Time * 0.6)) - 0.5));

	if (here <= 0.0)
		discard;
	if (u_Kind == SKY)
		c = sky(way, r, out_dir);
	else if (u_Kind == POOL)
		c = pool(way, v_Place, r, out_dir);
	else if (u_Kind == THROUGH)
		c = through(way, v_Place, r, out_dir);
	else
		c = throat(way, vec3(v_Place.xy, 0.0));
	if (opening < 1.0) {
		float lit = exp(-abs(r - torn) * 40.0);

		here *= smoothstep(torn - 0.01, torn + 0.01, r);
		c += u_Nits * lilac * 2.0 * lit;
	}
	f_FragColor = vec4(min(c * u_Exposure, vec3(60000.0)) * here, here);
}

#endif
