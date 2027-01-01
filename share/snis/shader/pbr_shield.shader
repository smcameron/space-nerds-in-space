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

/* A shield, for the HDR renderer, in nits: a skin that shows by the sky and the sun it reflects, most at
 * a glancing angle, by a faint glow of its own, and by the light of what strikes it.  In several
 * styles, as shield_form.h has them:
 *
 *   glass    panes with thin glowing edges; a hit lights the panels it reaches
 *   rounded  one smooth glowing skin; a hit's light runs out over it like a drop's ring on water
 *   facets   a net of even triangles; each lights all alike
 *   cubes    a grid of squares, edge to edge, a cube's all lit alike
 *   bubble   a soap film, coloured by how thick it is; a hit dents it, it rings and settles, and the
 *            film's thickness ripples with it
 *   panels   large thick plates that a hit moves, and a hard one breaks: see shield_motion.h
 *   cells    the smooth skin again; a hit opens spots in it, the nearest widest, and they slowly close
 *   net      and again, with threads wound round it both ways, nose to stern; a hit's light runs out
 *            along the threads it struck, round the ship and all
 *
 * A hit's light runs as far over each: see pool().  The harder the hit the farther its light goes.  A strong shield's is clean and its own colour; a
 * weak one's is torn and red.  See doc/shields-and-weapons-design.txt section 1.4. */

#define GLASS 0
#define ROUNDED 1
#define FACETS 2
#define CUBES 3
#define BUBBLE 4
#define PANELS 5
#define CELLS 6
#define NET 7

/* What a triangle is of, in the last of those: enum shield_kind, in shield_form.h. */
#define PANE 0
#define WALL 1

uniform int u_Style;
uniform float u_Time;
uniform float u_Size;		/* the shell's radius, in the mesh's units */
uniform vec3 u_Center;		/* and its middle */
uniform int u_NHits;
uniform vec4 u_Hit[MAX_HITS];	/* where, in the mesh's space, and how long ago */
uniform float u_Power[MAX_HITS];	/* how hard, 0 to 1 */
uniform float u_Attended[MAX_HITS];	/* how much of its light newer ones leave it */

#define BUBBLE_LIFE 3.0		/* seconds until it is still again */
#define HIT_LIFE 6.0		/* and until a hit's light is gone: HDR_SHIELD_HIT_LIFE */
#define DENT 0.13		/* of its radius, at the hardest */
#define RING_SPEED 1.9		/* radians round it a second */

/* How far out of round a bubble is, of its radius, this way from its middle; in yzw which way that
 * rises, along it.  Each hit is a dent that springs back, a ring that runs out from it to the far
 * side, and the whole of it swinging between long and flat. */
vec4 bubble_wave(vec3 way)
{
	vec4 sum = vec4(0.0);
	int i;

	for (i = 0; i < u_NHits; i++) {
		vec3 at = normalize(u_Hit[i].xyz - u_Center);
		float age = u_Hit[i].w, power = 0.25 + 0.75 * u_Power[i];
		float c = clamp(dot(way, at), -1.0, 1.0);
		float angle = acos(c), sine = sqrt(max(1.0 - c * c, 1e-6));
		float still = 1.0 - smoothstep(0.55 * BUBBLE_LIFE, BUBBLE_LIFE, age);
		float dent = -exp(-angle * angle / 0.09) * cos(9.0 * age) * exp(-age / 0.45) *
				smoothstep(0.0, 0.05, age);
		float x = angle - RING_SPEED * age;
		float shape = exp(-x * x / 0.05), ring = 0.42 * exp(-age / 0.8) * smoothstep(0.0, 0.15, age);
		float swing = -0.3 * sin(6.5 * age) * exp(-age / 1.0);
		float high = dent + ring * shape * cos(16.0 * x) + swing * (1.5 * c * c - 0.5);
		/* The same, by the angle. */
		float slope = dent * -2.0 * angle / 0.09 +
				ring * shape * (-2.0 * x / 0.05 * cos(16.0 * x) - 16.0 * sin(16.0 * x)) -
				swing * 3.0 * c * sine;

		sum += DENT * power * still * vec4(high, slope * (way * c - at) / sine);
	}
	return sum;
}

#if defined(INCLUDE_VS)

uniform mat4 u_MVP;
uniform mat4 u_Model;
layout(std140) uniform ShieldPanels {
	vec4 u_Idle[MAX_PANELS / 4];	/* each panel's strength, 0 to 1, four to a vector */
	vec4 u_Panel[MAX_PANELS / 4];	/* and how much it is lit by hits, 1 the one just hit */
	vec4 u_Move[3 * MAX_MOVED];	/* where each part is: three rows of a matrix */
};

in vec3 a_Position;
in vec3 a_Normal;
in vec3 a_Tangent;	/* the distances to three of the panel's sides, in the mesh's units */
in float a_Edge;	/* which panel, and 1024 times which kind */

out vec3 v_Edge;
out vec3 v_ObjectPos;
out vec3 v_WorldPos;
out vec3 v_WorldNormal;
flat out float v_Idle;
flat out float v_Lit;
flat out int v_Kind;

void main()
{
	int number = int(a_Edge + 0.5), panel = number % 1024;
	vec3 at = a_Position, normal = a_Normal;

	v_Edge = a_Tangent;
	v_Idle = u_Idle[panel / 4][panel % 4];
	v_Lit = u_Panel[panel / 4][panel % 4];
	v_ObjectPos = a_Position;
	if (u_Style == BUBBLE)		/* its normal is made again for each pixel */
		at += a_Normal * u_Size * bubble_wave(a_Normal).x;
	if (u_Style == PANELS) {
		mat3x4 move = mat3x4(u_Move[3 * panel], u_Move[3 * panel + 1], u_Move[3 * panel + 2]);

		at = vec4(at, 1.0) * move;
		normal = vec4(normal, 0.0) * move;
		v_ObjectPos = at;
	}
	v_Kind = number / 1024;
	v_WorldPos = (u_Model * vec4(at, 1.0)).xyz;
	v_WorldNormal = mat3(u_Model) * normal;
	gl_Position = u_MVP * vec4(at, 1.0);
}

#endif

#if defined(INCLUDE_FS)

uniform mat4 u_Model;
uniform vec3 u_EyePos;
uniform vec3 u_LightPos;
uniform vec3 u_SunIlluminance;	/* lux, coloured */
uniform float u_SkyScale;
uniform float u_Exposure;
uniform samplerCube u_Sky;	/* the sky blurred by roughness, sharpest first */
uniform int u_HasSky;
uniform vec3 u_Color;
uniform vec3 u_HitColor;
uniform float u_PaneNits;
uniform float u_EdgeNits;
uniform float u_HitNits;
uniform float u_Strength;
uniform float u_Rest;		/* how much of it shows where nothing hits it, 0 to 1 */

in vec3 v_Edge;
in vec3 v_ObjectPos;
in vec3 v_WorldPos;
in vec3 v_WorldNormal;
flat in float v_Idle;
flat in float v_Lit;
flat in int v_Kind;

out vec4 f_FragColor;

#define F0 0.08		/* coated, as the ships' own windows are */
#define SUN_GLOSS 4000.0	/* a pane is a little uneven: its glint is a degree or two across */
/* The brightest its glint may be, to white paint in the sun.  A flat pane is a mirror, and the sun
 * in it would be a white patch with the pane's own hard edge, hiding the ship behind. */
#define SUN_GLINT 0.25
#define EDGE_WIDTH 0.0018	/* of the shell's radius */
#define FRAME_WIDTH 0.0024	/* a facet's */
#define SQUARE_WIDTH 0.003	/* a cube's side's, and its neighbour's as much again */
#define GLOW_WIDTH 0.03
#define RIPPLE_SPEED 1.5	/* shell's radii a second */
#define RIPPLE_WIDTH 0.022
#define RIPPLE_FADE 0.3		/* seconds */
#define CRACKLE_REACH 0.16
#define CRACKLE_FADE 0.12

float hash(vec3 p)
{
	return fract(sin(dot(p, vec3(127.1, 311.7, 74.7))) * 43758.5453);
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

/* How much of a line so wide is here: never thinner than a pixel, but then no brighter than its
 * share of one, so that far away the lattice fades rather than thickening. */
float line_at(float edge, float width, float pixel)
{
	return clamp((width - edge) / pixel + 0.5, 0.0, 1.0) * min(1.0, 2.0 * width / pixel);
}

/* The splash of a hit where it lands: the crackle, and the ripple running out from it, the farther
 * the harder it was. */
float splash(int i)
{
	float away = distance(v_ObjectPos, u_Hit[i].xyz) / u_Size;
	float age = u_Hit[i].w, power = u_Power[i];
	float ring = (away - RIPPLE_SPEED * age) / RIPPLE_WIDTH;
	float crackle = noise(vec3(v_ObjectPos / u_Size * 40.0) + 37.0 * floor(age * 30.0));
	float reach = 0.06 + 0.5 * power;
	float near;

	/* Sharp ahead and trailing off behind. */
	near = exp(ring > 0.0 ? -ring * ring : ring * 0.45) * exp(-age / RIPPLE_FADE) *
			exp(-away * away / (reach * reach)) * (0.12 + 0.3 * power);
	near += exp(-away / CRACKLE_REACH * 4.0) * exp(-age / CRACKLE_FADE) *
			(0.4 + 6.0 * smoothstep(0.06, 0.0, abs(crackle - 0.5)));
	return near;
}

/* A hit on the rounded skin: a pool of light that swells, with a brighter rim, and sinks. */
float pool(int i)
{
	float away = distance(v_ObjectPos, u_Hit[i].xyz) / u_Size;
	float age = u_Hit[i].w, power = u_Power[i];
	float reach = (0.1 + 0.62 * power) * (1.0 - 0.75 * exp(-age * 7.0));
	float x = away / reach;
	float rim = (x - 0.92) / 0.13;

	/* All at once, and then slow to settle. */
	float settling = 0.45 * exp(-age / 0.35) + 0.55 * exp(-age / 1.5);

	return (0.42 * exp(-2.2 * x * x) * settling + 0.3 * exp(-rim * rim) * exp(-age / 0.4) +
			1.2 * exp(-away * away / 0.0016) * exp(-age / 0.2)) * clamp(HIT_LIFE - age, 0.0, 1.0);
}

/* How excited a hit so long ago leaves what it reached. */
float settling(float age)
{
	return (0.45 * exp(-age / 0.35) + 0.55 * exp(-age / 1.5)) * clamp(HIT_LIFE - age, 0.0, 1.0);
}

/* The nearest of a scatter of points: how far off it is, and in yzw where. */
vec4 scatter(vec3 p)
{
	vec3 cell = floor(p);
	vec4 best = vec4(9.0);
	int i, j, k;

	for (i = -1; i <= 1; i++)
		for (j = -1; j <= 1; j++)
			for (k = -1; k <= 1; k++) {
				vec3 c = cell + vec3(i, j, k);
				vec3 at = c + 0.15 + 0.7 * vec3(hash(c), hash(c + 17.0), hash(c + 41.0));
				float d = distance(p, at);

				best = d < best.x ? vec4(d, at) : best;
			}
	return best;
}

#define CELLS_ACROSS 27.0	/* the shell's radius */

/* Spots in the skin, each as wide open as the hits near its middle have left it. */
float cells(vec3 p)
{
	vec4 spot = scatter(p * CELLS_ACROSS);
	float open = 0.0, wide, soft = max(fwidth(spot.x), 0.05);
	int i;

	for (i = 0; i < u_NHits; i++) {
		float away = distance(spot.yzw / CELLS_ACROSS, u_Hit[i].xyz / u_Size);
		float reach = 0.1 + 0.62 * u_Power[i];
		float age = u_Hit[i].w - away / RIPPLE_SPEED * 0.6;

		if (age > 0.0)
			open += u_Attended[i] * exp(-2.2 * away * away / (reach * reach)) * settling(age) *
				smoothstep(0.0, 0.08, age);
	}
	open = 1.0 - exp(-1.6 * open);
	wide = 0.7 * sqrt(open) * (0.45 + 0.55 * hash(spot.yzw));	/* some never open far */
	/* Darker in the middle, as a spot is that has been drawn open. */
	return open * smoothstep(wide + soft, wide - soft, spot.x) * (0.25 + 0.6 * smoothstep(0.0, wide, spot.x));
}

#define THREADS 26.0		/* wound each way round the ship */
#define THREAD_TURNS 0.42	/* how far round one goes in the shell's radius */
#define THREAD_WIDTH 0.0032	/* of the shell's radius */
#define THREAD_SPEED 1.3	/* shell's radii a second, along a thread */

/* The threads wound one way, 1.0, or the other, -1.0: how much of one is here, and in y how brightly the
 * hits on it have left it lit.  p is from the shell's middle, in its radii; the ship lies along x. */
vec2 threads(vec3 p, float hand, float pixel)
{
	float off = max(length(p.yz), 0.02);
	float turn = THREADS * (atan(p.y, p.z) / 6.2831853 + hand * THREAD_TURNS * p.x);
	/* How many threads one crosses in a radius, straight across them. */
	float close = THREADS * length(vec2(1.0 / (6.2831853 * off), THREAD_TURNS));
	float mine = floor(turn + 0.5), lit = 0.0;
	/* Where they crowd together at nose and stern they give way to an even haze. */
	float line = line_at(abs(turn - mine) / close, THREAD_WIDTH, pixel) * smoothstep(0.012, 0.03, 1.0 / close);
	int i;

	for (i = 0; i < u_NHits; i++) {
		vec3 at = (u_Hit[i].xyz - u_Center) / u_Size;
		float struck = THREADS * (atan(at.y, at.z) / 6.2831853 + hand * THREAD_TURNS * at.x);
		float power = u_Power[i], age = u_Hit[i].w;
		float apart = abs(mod(mine - struck + 0.5 * THREADS, THREADS) - 0.5 * THREADS);
		float width = 0.7 + 2.6 * power;	/* threads it takes in */

		if (apart > 3.0 * width)	/* a ten thousandth of it at most */
			continue;
		/* Along the thread: how far on it is, and how far round. */
		float along = abs(p.x - at.x) * length(vec2(1.0, 6.2831853 * THREAD_TURNS * off));
		float ahead = (along - THREAD_SPEED * age) / 0.07;
		float reach = 0.25 + 1.1 * power;
		float run = exp(ahead > 0.0 ? -4.0 * ahead * ahead : ahead * 0.35) * exp(-age / 0.9);

		lit += u_Attended[i] * exp(-apart * apart / (width * width)) * exp(-along / reach) *
			(0.75 * run + settling(age) * smoothstep(0.6, -0.6, ahead));
	}
	return vec2(line, 1.0 - exp(-1.5 * lit));
}

/* A weak shield's light is dim, with bright tears running through it, not the same from one moment to
 * the next. */
float shreds(float weak)
{
	vec3 p = v_ObjectPos / u_Size;
	float n = noise(p * 11.0 + 5.0 * floor(u_Time * 14.0)) * 0.65 + noise(p * 33.0 - u_Time * 3.0) * 0.35;

	return mix(1.0, 0.3 + 0.4 * smoothstep(0.4, 0.6, n) + 2.6 * smoothstep(0.035, 0.0, abs(n - 0.5)), weak);
}

/* What a soap film so many nanometres thick reflects at red, green and blue, 0 to 1, seen at this
 * cosine to it: the light off its two faces, out of step by the way through it and back, and half a
 * wave more.  Thinner than any colour's wave it reflects none, and is black. */
vec3 soap(float cos_i, float thick)
{
	float cos_t = sqrt(1.0 - (1.0 - cos_i * cos_i) / (1.33 * 1.33));

	return 0.5 - 0.5 * cos(4.0 * 3.14159265 * 1.33 * thick * cos_t / vec3(650.0, 532.0, 450.0));
}

/* How thick a bubble's film is: always drifting in slow streams, thinner the weaker the shield, and
 * thinner too where a hit has stretched it and thicker where that has bunched it up. */
float film(vec3 way, float high)
{
	vec3 p = way * 1.7;
	vec3 stream = vec3(noise(p + vec3(0.0, 0.11 * u_Time, 0.0)), noise(p + vec3(19.0, 0.0, 0.09 * u_Time)),
				noise(p + vec3(0.1 * u_Time, 37.0, 0.0)));
	float n = noise(p * 1.3 + 2.6 * stream) * 0.7 + noise(p * 3.7 + 4.0 * stream) * 0.3;

	return mix(60.0, 330.0 + 330.0 * n, smoothstep(0.0, 0.75, u_Strength)) * (1.0 - 5.0 * high);
}

/* How much of the whole shield is lit, 1 at rest.  Each hit makes a weak one surge and then go dark, the
 * weaker it is the longer, before it struggles back.  Only the newest hit counts, so that under steady
 * fire it still has its chances to come back. */
float stutter(float weak)
{
	float age, hard, back, dark;
	int i, last = 0;

	if (u_NHits == 0)
		return 1.0;
	for (i = 1; i < u_NHits; i++)
		last = u_Hit[i].w < u_Hit[last].w ? i : last;
	age = u_Hit[last].w;
	hard = weak * (0.4 + 0.6 * u_Power[last]);
	back = 0.3 + 2.4 * hard;
	dark = smoothstep(0.1, 0.16, age) * (1.0 - smoothstep(0.7 * back, back, age));
	/* It tries to come back, more and more often, before it does. */
	dark *= step(0.15 + 0.6 * age / back, fract(sin(floor(age * 16.0) * 12.9898 + u_Hit[last].x) * 43758.5453));
	return (1.0 - min(1.0, 2.0 * hard) * dark) *
		(1.0 + 4.0 * hard * (exp(-age / 0.12) + 0.4 * (1.0 - smoothstep(0.5 * back, back, age))));
}

void main()
{
	vec3 v = normalize(u_EyePos - v_WorldPos);
	vec3 way = normalize(v_ObjectPos - u_Center);
	vec4 wave = u_Style == BUBBLE ? bubble_wave(way) : vec4(0.0);
	vec3 outward = normalize(u_Style == BUBBLE ? mat3(u_Model) * (way - wave.yzw) : v_WorldNormal);
	vec3 n = dot(outward, v) < 0.0 ? -outward : outward;
	vec3 l = normalize(u_LightPos - v_WorldPos);
	vec3 r = reflect(-v, n);
	float facing = max(abs(dot(n, v)), 0.0);
	float fresnel = F0 + (1.0 - F0) * pow(1.0 - facing, 5.0);
	float edge = min(v_Edge.x, min(v_Edge.y, v_Edge.z)) / u_Size;
	float pixel = max(fwidth(edge), 1e-6);
	float weak = 1.0 - smoothstep(0.15, 0.8, u_Strength);
	float torn = shreds(weak);
	vec3 tint = vec3(1.0), skin = vec3(1.0);
	float here, fill, on = stutter(weak);
	float glint, clear = 1.0, at_rest = 0.0, struck = 0.0, white = 0.0;
	vec3 light;
	int i;

	for (i = 0; i < u_NHits; i++)
		if (u_Style == ROUNDED || u_Style == BUBBLE)
			struck += pool(i);
		else if (u_Style == GLASS)
			white += splash(i);
	if (u_Style == CELLS && u_NHits > 0)
		struck = cells(v_ObjectPos / u_Size);

	if (u_Style == ROUNDED || u_Style == BUBBLE)	/* more hits excite it further, but not without end */
		struck = 0.8 * (1.0 - exp(-struck / 0.8));

	/* A face fills with light only while a hit on it is fresh: the glow that stays is in the frames, so
	 * that a ship under fire can still be seen through its shield. */
	fill = 0.035 * v_Lit * v_Lit;

	/* At rest a pane glows more the more of it one looks along, as a film does, so that the
	 * shell shows round its rim and hardly at all in front of the ship. */
	if (u_Style == ROUNDED) {
		float rim = pow(1.0 - facing, 3.0);
		float slow = noise(v_ObjectPos / u_Size * 3.0 + vec3(0.0, 0.0, u_Time * 0.25));

		at_rest = u_PaneNits * (0.6 + 30.0 * rim * (0.6 + 0.8 * slow));
		/* Mostly round its outline, and in front of the ship only while it is fresh. */
		struck *= 0.16 * struck + 0.05 + 1.4 * pow(1.0 - facing, 1.8);
	} else if (u_Style == CELLS) {
		float rim = pow(1.0 - facing, 3.0);
		float slow = noise(v_ObjectPos / u_Size * 3.0 + vec3(0.0, 0.0, u_Time * 0.25));

		at_rest = u_PaneNits * (0.6 + 30.0 * rim * (0.6 + 0.8 * slow));
		struck = 0.8 * (1.0 - exp(-struck / 0.8));
		/* As ROUNDED: in front of the ship, mostly while it is fresh. */
		struck *= 0.12 * struck + 0.03 + 0.5 * pow(1.0 - facing, 1.6);
	} else if (u_Style == NET) {
		vec3 p = (v_ObjectPos - u_Center) / u_Size;
		float wide = max(length(fwidth(p)) * 0.6, 1e-6), rim = pow(1.0 - facing, 3.0);
		vec2 one = threads(p, 1.0, wide), other = threads(p, -1.0, wide);
		float knot = one.x * other.x;

		at_rest = u_PaneNits * (0.4 + 22.0 * rim) + u_EdgeNits * 0.35 * max(one.x, other.x);
		/* The thread itself, brightest where two lit ones cross, and a breath of light between. */
		struck = 0.5 * (one.x * one.y + other.x * other.y) + 0.8 * knot * one.y * other.y +
				0.035 * one.y * other.y + 0.06 * rim * max(one.y, other.y);
	} else if (u_Style == BUBBLE) {
		float rim = pow(1.0 - facing, 2.5);

		/* Both its reflection and its own glow are the film's colours. */
		skin = soap(facing, film(way, wave.x));
		tint = mix(vec3(1.0), 2.0 * skin, 0.72);
		at_rest = u_PaneNits * (2.0 + 26.0 * rim + 260.0 * abs(wave.x));
		struck *= 0.45 + 0.8 * rim;
		clear = 2.0;
	} else if (u_Style == FACETS) {
		float frame = line_at(edge, FRAME_WIDTH, pixel);
		float core = line_at(edge, FRAME_WIDTH * 0.35, pixel);

		at_rest = u_PaneNits * 0.4 / max(facing, 0.12) +
				u_EdgeNits * (0.5 * frame + 1.3 * core + 0.08 * exp(-edge / GLOW_WIDTH));
		/* The face as a whole, brightest toward its frame, as light trapped in a slab is. */
		struck = 1.5 * fill + v_Lit * (0.02 + 0.05 * exp(-edge / 0.06) + 0.08 * frame + 0.2 * core);
		clear = 1.0 + 1.5 * frame;
	} else if (u_Style == CUBES) {
		/* Each square's edge is its neighbour's too: one line between them, and no gap. */
		float line = line_at(edge, SQUARE_WIDTH, pixel);
		float glow = exp(-edge / 0.02);

		at_rest = u_PaneNits * 0.35 / max(facing, 0.12) + u_EdgeNits * (0.7 * line + 0.06 * glow);
		struck = fill + v_Lit * (0.1 * glow + 0.7 * line);
	} else if (u_Style == PANELS) {
		float frame = line_at(edge, 0.005, pixel);
		float glow = exp(-edge / 0.02);

		if (v_Kind == WALL) {		/* a plate's thickness */
			at_rest = u_EdgeNits * 0.2;
			struck = v_Lit * 0.3;
		} else {
			at_rest = u_PaneNits * 0.6 / max(facing, 0.15) + u_EdgeNits * (0.3 * frame + 0.06 * glow);
			struck = fill + v_Lit * (0.1 * glow + 0.5 * frame);
		}
	} else {
		float line = line_at(edge, EDGE_WIDTH, pixel);
		float glow = exp(-edge / GLOW_WIDTH);

		at_rest = u_PaneNits / max(facing, 0.12) + u_EdgeNits * (line + 0.12 * glow);
		struck = v_Lit * (line + 0.12 * glow + 0.07);
	}
	/* The weaker it is, the less there is of its light even under fire. */
	struck *= on * pow(u_Strength, 0.7);
	white *= on * pow(u_Strength, 0.7);
	/* Next to nothing, until it is struck, and then only where it is: a shield is there to be seen by
	 * what it stops, and not to hide the ship. */
	here = on * v_Idle * mix(u_Rest, 1.0, clamp(struck + white, 0.0, 1.0));
	light = (u_Style == BUBBLE ? tint : u_Color) * here * at_rest;
	light += (u_HitColor * mix(vec3(1.0), tint, 0.7) * struck + mix(u_HitColor, vec3(1.0), 0.2 * (1.0 - weak)) * white) *
			torn * u_HitNits;

	/* What it reflects, by how much shield there is to reflect it. */
	fresnel *= clear;
	if (u_HasSky != 0)
		light += here * fresnel * skin * textureLod(u_Sky, r, 0.0).rgb * u_SkyScale;
	glint = fresnel * (SUN_GLOSS + 2.0) / 8.0 * pow(max(dot(n, normalize(l + v)), 0.0), SUN_GLOSS) *
			max(dot(n, l), 0.0);
	light += here * skin * mix(u_Color, vec3(1.0), u_Style == BUBBLE ? 1.0 : 0.5) * u_SunIlluminance / 3.14159265 *
			glint / (1.0 + glint / SUN_GLINT);
	f_FragColor = vec4(min(light * u_Exposure, vec3(60000.0)), min(here * fresnel, 1.0));
}

#endif
