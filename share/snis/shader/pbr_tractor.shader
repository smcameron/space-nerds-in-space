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

/* The races' tractor beams, for the HDR renderer: a volume of light inside a box, in the game's units,
 * narrow at the ship that pulls, x = 0, and as wide at the far end as what it holds.  enum
 * hdr_tractor_kind has the kinds:
 *
 *   smooth  a cone of haze, with rings of light in it that run back to the ship
 *   prism   three straight beams with sheets of light between them: a long tetrahedron
 *   arcs    a cone of haze that lightning crawls over
 *   wound   strands wound round a cone, about a soft core
 *   grains  a whirl of bright grains drawn back to the ship, and hardly any haze
 *
 * The haze is marched through.  What lies on a surface is worked out where the ray goes in through it
 * and where it comes out, so that it is sharp, and both its near and its far side are seen.  The beam
 * has no end to be seen: it is gone by a distance from the ship, all round, and stops at any hull. */

#define SMOOTH 0
#define PRISM 1
#define ARCS 2
#define WOUND 3
#define GRAINS 4

uniform mat4 u_MVP;
uniform float u_Length;
uniform float u_Radius;		/* at the far end */

#define REACH 1.12		/* of its length, by where it is altogether gone */

#if defined(INCLUDE_VS)
uniform mat4 u_MV;
in vec4 a_Position;
out vec3 v_At;
flat out vec3 v_Eye;

void main()
{
	v_At = vec3(a_Position.x > 0.0 ? REACH * u_Length : 0.0, sign(a_Position.yz) * 1.25 * REACH * u_Radius);
	v_Eye = (inverse(u_MV) * vec4(0.0, 0.0, 0.0, 1.0)).xyz;
	gl_Position = u_MVP * vec4(v_At, 1.0);
}
#endif

#if defined(INCLUDE_FS)
uniform int u_Kind;
uniform vec3 u_Color;
uniform float u_Root;		/* the radius at the ship */
uniform float u_Time;
uniform float u_Seed;
uniform float u_Nits;
uniform float u_Exposure;
uniform float u_Pixel;		/* how wide one is, at a distance of 1 */
/* The opaque scene's depth, and what it takes to turn it into distance along a ray. */
uniform sampler2D u_SceneDepth;
uniform vec2 u_Viewport;
uniform vec2 u_NearFar;
uniform vec3 u_Forward;		/* the camera's, in the beam's space */
in vec3 v_At;
flat in vec3 v_Eye;
out vec4 f_FragColor;

#define TAU 6.2831853
#define STEPS 20
#define MOST 5.0		/* where the ray goes a long way through it, it is no brighter than this */
#define WITHIN 0.07		/* and to an eye inside it, so much of that: or it hides what it holds */

float hash31(vec3 p)
{
	p = fract(p * vec3(0.1031, 0.1030, 0.0973));
	p += dot(p, p.yxz + 33.33);
	return fract((p.x + p.y) * p.z);
}

float noise(vec3 p)
{
	vec3 i = floor(p), f = fract(p);
	vec2 e = vec2(0.0, 1.0);

	f = f * f * (3.0 - 2.0 * f);
	return mix(mix(mix(hash31(i), hash31(i + e.yxx), f.x),
			mix(hash31(i + e.xyx), hash31(i + e.yyx), f.x), f.y),
		mix(mix(hash31(i + e.xxy), hash31(i + e.yxy), f.x),
			mix(hash31(i + e.xyy), hash31(i + e.yyy), f.x), f.y), f.z);
}

float widens()
{
	return (u_Radius - u_Root) / u_Length;
}

float radius_at(float x)
{
	return u_Root + widens() * x;
}

/* How much of the beam is left at p: it thins as it spreads, and is gone by its reach. */
float left_at(vec3 p)
{
	return (1.0 - smoothstep(0.80, REACH, length(p) / u_Length)) * smoothstep(0.0, 4.0, p.x) *
		pow(u_Root / radius_at(max(p.x, 0.0)), 0.35);
}

/* A line w wide, d away; one finer than a pixel is as much dimmer. */
float line(float d, float w, float pixel)
{
	float wide = sqrt(w * w + pixel * pixel);

	return exp(-d * d / (wide * wide)) * w / wide;
}

/* Where the ray is inside a cone so much of the beam's width; x > y if nowhere. */
vec2 inside(vec3 o, vec3 d, float share)
{
	float k = share * widens(), r = share * radius_at(o.x);
	float a = dot(d.yz, d.yz) - k * k * d.x * d.x;
	float b = dot(o.yz, d.yz) - k * d.x * r;
	float c = dot(o.yz, o.yz) - r * r, s = b * b - a * c;
	vec2 t;

	a = abs(a) < 1e-6 ? 1e-6 : a;
	if (s < 0.0)
		return a > 0.0 ? vec2(1.0, -1.0) : vec2(-1e6, 1e6);
	s = sqrt(s);
	t = vec2(-b - s, -b + s) / a;
	if (a > 0.0)	/* or it is the cone's other half, behind the ship */
		return radius_at(o.x + 0.5 * (t.x + t.y) * d.x) > 0.0 ? t : vec2(1.0, -1.0);
	return d.x > 0.0 ? vec2(max(t.x, t.y), 1e6) : vec2(-1e6, min(t.x, t.y));
}

float haze(vec3 p)
{
	float r = radius_at(p.x), y = length(p.yz) / r, d = max(1.0 - y * y, 0.0) / r;

	if (u_Kind == WOUND) {
		float a = 0.03 * p.x + 1.6 * u_Time;	/* it turns with the strands */
		vec2 q = mat2(cos(a), -sin(a), sin(a), cos(a)) * p.yz / r;

		d = exp(-4.5 * y * y) * max(1.0 - y * y, 0.0) / r;
		d *= 0.35 + 1.9 * noise(vec3(0.05 * p.x + 1.1 * u_Time, 1.8 * q + u_Seed));
		return 1.1 * d;
	}
	if (u_Kind == ARCS)
		return 0.40 * d * (0.5 + noise(vec3(0.06 * p.x + 1.5 * u_Time, 1.2 * p.yz / r + u_Seed)));
	return (u_Kind == GRAINS ? 0.16 : u_Kind == PRISM ? 0.0 : 0.62) * d;
}

/* One bolt of lightning, from the ship to the far end over a cone r across at p, wandering round it as
 * it goes.  It holds still, dying down, then jumps. */
float arc(float x, float round_it, float r, float pixel, float which)
{
	float t = (4.0 + 1.3 * which) * u_Time + 0.37 * which, strike = floor(t);
	float at = TAU * hash31(vec3(strike, which, u_Seed)), own = 31.0 * which + 7.0 * mod(strike, 64.0), d;

	at += 2.6 * (noise(vec3(0.022 * x, own, 1.0)) - 0.5) + 1.1 * (noise(vec3(0.075 * x, own, 2.0)) - 0.5) +
		(5.0 * (noise(vec3(0.25 * x, own, 3.0)) - 0.5) + 2.2 * (noise(vec3(0.8 * x, own, 4.0)) - 0.5)) /
			(4.0 + r);
	d = (fract((round_it - at) / TAU + 0.5) - 0.5) * TAU * r;
	return (line(0.8 * d, 0.24, 0.6 * pixel) + 0.10 * exp(-d * d / 5.0)) * (1.0 - 0.7 * fract(t));
}

/* What is on the surface of a cone so much of the beam's width, at p. */
float surface(vec3 p, float share, float pixel, float slant)
{
	float r = share * radius_at(p.x), round_it = atan(p.z, p.y), away = length(p), x, a, h;
	vec2 cell, at;

	if (u_Kind == SMOOTH) {
		x = fract((away + 34.0 * u_Time) / 30.0);
		/* A ring is sharp ahead, toward the ship, and trails off behind. */
		return 0.05 * slant + 0.9 * line(30.0 * (x - 0.12), 0.7, pixel * slant) +
			0.22 * smoothstep(0.12, 0.16, x) * exp(-7.0 * (x - 0.12));
	}
	if (u_Kind == ARCS) {
		x = 0.03 * slant;
		for (int i = 0; i < 6; i++)
			x += 2.4 * arc(p.x, round_it, r, pixel, float(i));
		return x;
	}
	if (u_Kind == WOUND) {
		x = (fract((round_it + 0.03 * p.x + 1.6 * u_Time) * 4.0 / TAU) - 0.5) * TAU * r / 4.0;
		x /= sqrt(1.0 + 0.0009 * r * r);	/* across the strand, not round the cone */
		return 0.03 * slant + 1.5 * line(x, 0.42, 0.7 * pixel) + 0.16 * exp(-x * x / 9.0);
	}
	/* Grains, each in a cell of a net that is wound round and drawn back. */
	h = floor(5.0 + 16.0 * share);
	a = round_it + 0.022 * p.x + (1.5 + 0.5 * share) * u_Time;
	at = vec2(a / TAU * h, (p.x + (46.0 - 14.0 * share) * u_Time) / 11.0);
	cell = floor(at);
	cell.x = mod(cell.x, h);
	x = hash31(vec3(cell, 7.0 * share + u_Seed));
	if (x < 0.45)
		return 0.0;
	at = fract(at) - 0.25 - 0.5 * vec2(fract(x * 57.0), fract(x * 311.0));
	at *= vec2(TAU * r / h, 11.0);
	pixel = sqrt(0.09 + pixel * pixel);
	return 3.4 * exp(-at.x * at.x / (pixel * pixel) - at.y * at.y / (1.4 * 1.4 + pixel * pixel)) *
		0.3 / pixel * (0.4 + 0.6 * fract(x * 91.0));
}

/* The two sides of a cone, near and far. */
float shell(vec3 d, float share, float stop)
{
	vec2 t = inside(v_Eye, d, share);
	float light = 0.0, k = share * widens(), at, slant;
	vec3 p, n;
	int i;

	if (t.x > t.y)
		return 0.0;
	for (i = 0; i < 2; i++) {
		at = i == 0 ? t.x : t.y;
		p = v_Eye + d * at;
		if (at <= 0.0 || at > stop || p.x < 0.0 || p.x > REACH * u_Length)
			continue;
		n = normalize(vec3(-k * length(p.yz), p.yz));
		slant = 1.0 / max(abs(dot(n, d)), 0.16);	/* there is more of it, edge on */
		light += surface(p, share, at * u_Pixel, slant) * left_at(p) * (i == 0 ? 1.0 : 0.7) *
			smoothstep(2.0, 14.0, at);
	}
	return light;
}

/* Three straight beams from the ship, and the sheets of light between them. */
float prism(vec3 d, float stop)
{
	float light = 0.0, k = widens();
	int i;

	for (i = 0; i < 3; i++) {
		float a = 0.45 + TAU * float(i) / 3.0, half_way = a + TAU / 6.0, t, along, s, x, r, near;
		vec3 start = vec3(0.0, u_Root * vec2(cos(a), sin(a)));
		vec3 edge = normalize(vec3(1.0, k * vec2(cos(a), sin(a))));
		vec3 n = vec3(-0.5 * k, cos(half_way), sin(half_way)), p, w = v_Eye - start;
		float de = dot(d, edge), low = max(1.0 - de * de, 1e-4);

		/* The nearest the ray comes to the beam. */
		t = (de * dot(w, edge) - dot(w, d)) / low;
		p = start + edge * dot(v_Eye + d * t - start, edge);
		if (t > 0.0 && t < stop && p.x > 0.0) {
			near = length(v_Eye + d * t - p);
			light += (1.9 * line(near, 0.42, 0.7 * t * u_Pixel) + 0.22 * exp(-near * near / 6.0)) *
				left_at(p) * smoothstep(2.0, 14.0, t);
		}
		/* The sheet from this one to the next. */
		s = dot(n, d);
		t = (0.5 * u_Root - dot(n, v_Eye)) / (abs(s) < 1e-5 ? 1e-5 : s);
		p = v_Eye + d * t;
		if (t <= 0.0 || t > stop || p.x <= 0.0)
			continue;
		r = radius_at(p.x);
		along = dot(p.yz, vec2(-sin(half_way), cos(half_way))) / (0.866 * r);
		if (abs(along) > 1.0)
			continue;
		x = fract((p.x + 40.0 * u_Time) / 24.0);
		light += (0.07 + 0.30 * smoothstep(0.0, 0.04, x) * exp(-6.0 * x)) * (0.55 + 0.45 * along * along) *
			left_at(p) / max(abs(s) / length(n), 0.35) * smoothstep(2.0, 14.0, t);
	}
	return light;
}

void main()
{
	vec3 dir = normalize(v_At - v_Eye), inv = 1.0 / dir, p;
	vec3 half_box = vec3(0.0, vec2(1.25 * REACH * u_Radius));
	vec3 a = (-half_box - v_Eye) * inv;
	vec3 b = (half_box + vec3(REACH * u_Length, 0.0, 0.0) - v_Eye) * inv, lo = min(a, b), hi = max(a, b);
	float near = max(max(max(lo.x, lo.y), lo.z), 0.0), far = min(min(hi.x, hi.y), hi.z);
	float deep = texture(u_SceneDepth, gl_FragCoord.xy / u_Viewport).r, light = 0.0, step_length, t;
	vec2 in_it;
	int i;

	if (deep < 1.0)
		far = min(far, 2.0 * u_NearFar.x * u_NearFar.y / (u_NearFar.y + u_NearFar.x -
			(2.0 * deep - 1.0) * (u_NearFar.y - u_NearFar.x)) / max(dot(dir, u_Forward), 0.001));
	if (far <= near)
		discard;
	if (u_Kind == PRISM) {
		light = prism(dir, far);
	} else if (u_Kind == GRAINS) {
		light = shell(dir, 0.3, far) + shell(dir, 0.55, far) + shell(dir, 0.8, far) + shell(dir, 1.0, far);
	} else {
		light = shell(dir, 1.0, far);
	}
	in_it = inside(v_Eye, dir, 1.0);
	near = max(near, in_it.x);
	far = min(far, in_it.y);
	if (far > near && u_Kind != PRISM) {
		step_length = (far - near) / float(STEPS);
		t = near + step_length * fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
		for (i = 0; i < STEPS; i++, t += step_length) {
			p = v_Eye + dir * t;
			light += haze(p) * left_at(p) * step_length * smoothstep(2.0, 14.0, t);
		}
	}
	if (light < 1e-4)
		discard;
	light = MOST * (1.0 - exp(-light / MOST));
	light *= mix(WITHIN, 1.0, clamp(smoothstep(0.0, 14.0, length(v_Eye.yz) - max(radius_at(v_Eye.x), 0.0)) +
			smoothstep(0.0, 14.0, -v_Eye.x) + smoothstep(1.0, 1.2, v_Eye.x / u_Length), 0.0, 1.0));
	f_FragColor = vec4(min(u_Color * light * u_Nits * u_Exposure, vec3(60000.0)), 0.0);
}
#endif
