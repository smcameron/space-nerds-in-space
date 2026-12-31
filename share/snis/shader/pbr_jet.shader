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

/* What the races' engines give out, for the HDR renderer: light and steam marched through inside a box
 * behind the outlet, in units of half the outlet's height; +x is the way the ship flies and s how
 * far astern.  enum hdr_jet_kind has the kinds; the game's own plume is not one of these.
 *
 *   flame  loose fire: it swells, tears into licks and burns out red
 *   blade  a sheet as wide as its slot, crossed by the lattice of shocks a flat outlet makes,
 *          white-yellow at the root through orange to red
 *   pulse  water boiled and thrown out a beat at a time: puffs that widen and thin to ice
 *   veil   the same from all round a rim: a hollow fluted skirt that draws in behind the ship
 *   glow   no flame: a soft gold light that lies behind the outlet, never ahead of it; it is always
 *          about as long, densest at the outlet, and thrust makes it denser and brighter
 *   rings  the same light let go in rings, each wider and fainter as it falls astern
 *   embers a drift of slow sparks, in a little of that light
 *   stream a steady blue stream drawn out in threads, each thinning away to nothing at its own length
 *   torch  a stream drawn to a cone: a hard hot core crossed by standing shocks, threads racing down
 *          it, its end leaping and dropping, and still no point where it stops
 *   lance  a torch pinched soon after the outlet to a long needle
 *
 * More thrust throws it out faster and hotter: it is somewhat longer, brighter, and gone sooner.  So
 * everything here goes by u, its age as a share of its life, and a piece of the pattern is known by
 * when it left, u - u_Gone, where u_Gone is how many lives have gone by since the start.  By distance
 * instead, a flame that grew longer would only uncover more of a pattern that was already there.
 */

#define FLAME 1
#define BLADE 2
#define PULSE 3
#define VEIL 4
#define GLOW 5
#define RINGS 6
#define EMBERS 7
#define STREAM 8
#define TORCH 9
#define LANCE 10

uniform mat4 u_MVP;
uniform int u_Kind;
uniform float u_Length;
uniform float u_Wide;
uniform float u_Power;		/* 0 idle to 1 full: how bright */

#if defined(INCLUDE_VS)
uniform mat4 u_MV;
in vec4 a_Position;
out vec3 v_At;
flat out vec3 v_Eye;
flat out vec2 v_Half;		/* the box's half height and half width */

void main()
{
	vec2 spread = u_Kind == FLAME ? vec2(2.7) : u_Kind == PULSE ? vec2(2.9) :
			u_Kind == VEIL ? vec2(1.35) : u_Kind == GLOW ? vec2(2.9) :
			u_Kind >= TORCH ? vec2(1.35) : u_Kind >= RINGS ? vec2(2.1) : vec2(1.45, 1.15);

	v_Half = spread * vec2(1.0, u_Kind == FLAME || u_Kind == PULSE ? 1.0 : u_Wide);
	v_At = vec3(a_Position.x > 0.0 ? 0.0 : -u_Length, sign(a_Position.yz) * v_Half);
	v_Eye = (inverse(u_MV) * vec4(0.0, 0.0, 0.0, 1.0)).xyz;
	gl_Position = u_MVP * vec4(v_At, 1.0);
}
#endif

#if defined(INCLUDE_FS)
uniform float u_Nits;		/* luminance at an emission of 1 */
uniform float u_Exposure;
uniform float u_Time;
uniform float u_Gone;	/* lives gone by; they get shorter as it runs harder */
uniform float u_Seed;
in vec3 v_At;
flat in vec3 v_Eye;
flat in vec2 v_Half;
out vec4 f_FragColor;

#define STEPS (u_Kind == EMBERS ? 96 : u_Kind >= TORCH ? 56 : 36)		/* a spark is small: more, or it flickers */
#define TAU 6.2831853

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

float fbm(vec3 p)
{
	return 0.57 * noise(p) + 0.29 * noise(p * 2.03 + 11.3) + 0.14 * noise(p * 4.1 + 5.7);
}

/* Each gives the light sent out over a unit of the way in rgb, and how much it hides in a. */

/* Fire by its heat, 0 to 1: deep red, orange, yellow, white, and blue where it is hottest. */
vec3 fire_colour(float heat)
{
	vec3 c = mix(vec3(0.50, 0.010, 0.002), vec3(1.0, 0.13, 0.010), smoothstep(0.08, 0.38, heat));

	c = mix(c, vec3(1.0, 0.50, 0.045), smoothstep(0.38, 0.62, heat));
	c = mix(c, vec3(1.0, 0.86, 0.60), smoothstep(0.70, 0.86, heat));
	/* No brighter than that white, or it would clip to white too. */
	return mix(c, vec3(0.035, 0.115, 0.55), smoothstep(0.87, 0.98, heat));
}

vec4 flame(float s, float u, vec2 q)
{
	float tear = smoothstep(0.30, 0.85, u), left = u - 1.6 * u_Gone, hard = 0.6 + 0.4 * u_Power, lick, swell, surge, jet, spark, d, heat, dens, core;
	vec3 c;

	q += 2.2 * u * hard * (vec2(noise(vec3(left * 3.4, u_Seed, 1.0)),
			noise(vec3(left * 3.4, u_Seed, 9.0))) - 0.5);
	core = length(q);
	/* It rolls: each part is carried round by eddies that ride along with it and grow. */
	q += (0.25 + 1.0 * u + 3.4 * tear) * hard * (vec2(noise(vec3(left * 4.0 + 7.0, q * 0.9 + u_Seed)),
			noise(vec3(left * 4.0 + 31.0, q * 0.9 + u_Seed))) - 0.5);
	/* It burns as it goes, so the licks change a little on their way. */
	lick = fbm(vec3(left * 3.4, q * 1.5 + u_Seed + 0.9 * u_Time));
	/* What drives it: the pressure behind it surges, a dozen times a second at full. */
	surge = noise(vec3(u_Gone * 6.0, u_Seed, 21.0));
	/* Billows: it leaves in gusts, and each swells as it goes. */
	swell = 0.80 + 0.95 * sqrt(u) * (1.0 - 0.45 * u) +
			1.3 * hard * sqrt(u) * (1.0 - 0.5 * u) * (noise(vec3(left * 2.7, u_Seed, 4.0)) - 0.5);
	d = 1.0 - length(q) / swell + (lick - 0.5) * (0.7 + 2.2 * u + 4.2 * tear) - (1.05 - 0.55 * hard * surge) * u * u - 0.12 * u + 0.35 * tear;
	dens = smoothstep(0.0, 0.45, d) * smoothstep(1.0, 0.75, u);
	/* Hottest where it has just left and down its middle, cooling as it goes and as it is torn. */
	heat = 1.0 - 0.42 * u - 0.62 * u * u - 0.30 * core * core / (swell * swell) + 0.55 * (lick - 0.5) * smoothstep(0.0, 0.3, u) +
			0.10 * (u_Power - 0.5);
	heat = clamp(min(heat, 0.35 + 1.5 * d), 0.0, 1.0);
	/* The hard jet down its middle: white hot, narrow, its light in quick beats that run astern. */
	jet = exp(-core * core * (9.0 + 26.0 * u)) * smoothstep(0.60 + 0.40 * hard * surge, 0.10, u) * u_Power;
	jet *= 0.55 + 0.9 * smoothstep(0.35, 0.75, noise(vec3(left * 11.0, u_Seed, 2.0)));
	c = fire_colour(heat) * (0.8 + 0.5 * hard * surge);
	c += (vec3(1.0, 0.80, 0.48) * 3.2 + vec3(0.1, 0.25, 0.9) * exp(-9.0 * u)) * jet;
	dens = max(dens, jet);
	spark = noise(vec3((u - 1.5 * u_Gone) * 11.0, q * 6.5 + u_Seed)) * noise(vec3((u - 1.9 * u_Gone) * 17.0, q * 9.0 + u_Seed));
	spark = 0.7 * smoothstep(0.66, 0.84, spark) * smoothstep(0.08, 0.3, u) * smoothstep(1.0, 0.8, u) * smoothstep(2.0, 1.2, core) * u_Power;
	return vec4(vec3(1.0, 0.42, 0.09) * 12.0 * spark + c * dens * (0.20 + 0.9 * heat + 1.7 * heat * heat * heat), dens * 0.30);
}

vec4 blade(float s, float u, vec2 q)
{
	float w = u_Wide * (1.0 - 0.42 * u * u), h = 0.80 * (1.0 - 0.55 * u);
	float x = q.y / w, left = u - u_Gone, hard = 0.35 + 0.65 * u_Power;
	float y, streak, reach, body, k, hot, v, flap;
	vec3 c;

	/* It flutters as a taut flag does, in small quick waves that start at the slot and grow a little as
	 * they run astern, not together from one end of it to the other; harder run, quicker and tauter. */
	flap = noise(vec3(left * 6.0, q.y * 0.8 + u_Seed, 3.0)) - 0.5 +
			0.7 * (noise(vec3(left * 12.0, q.y * 1.6 + u_Seed, 8.0)) - 0.5);
	y = abs(q.x + 0.85 * sqrt(u) * (0.5 + 0.5 * u) * hard * flap) / h;
	/* Fine bright threads tear along it. */
	streak = 0.55 * noise(vec3(q.y * 3.2 + u_Seed, u_Time * 2.0, left * 5.0)) +
			0.45 * noise(vec3(q.y * 8.0 + u_Seed, u_Time * 3.0, left * 9.0));
	streak = mix(0.5, streak, 1.0 + 0.9 * u_Power);
	/* Tongues along its end, small and many, that leap and drop faster the harder it runs. */
	reach = u / (0.86 + 0.18 * hard * (noise(vec3(q.y * 1.7, u_Seed, u_Gone * 4.0)) - 0.5) +
			0.26 * hard * (noise(vec3(q.y * 5.0, u_Seed, u_Gone * 6.0)) - 0.5));
	body = smoothstep(1.0, 0.35, y) * smoothstep(1.0, 0.86, abs(x)) * smoothstep(1.0, 0.55, reach);
	/* The shocks run slantwise from either end of the slot and cross. */
	k = s / (1.9 * u_Wide) + 0.12 * hard * (noise(vec3(u_Gone * 4.0, u_Seed, 5.0)) - 0.5);
	hot = max(1.0 - 9.0 * abs(fract(k + 0.5 * x) - 0.5), 0.0) +
		max(1.0 - 9.0 * abs(fract(k - 0.5 * x) - 0.5), 0.0);
	hot *= (1.0 - u) * smoothstep(0.9, 0.0, y);
	v = clamp(reach + 0.18 * (streak - 0.5), 0.0, 1.0);
	c = mix(vec3(1.0, 0.66, 0.24), vec3(1.0, 0.26, 0.022), smoothstep(0.02, 0.38, v));
	c = mix(c, vec3(0.80, 0.022, 0.006), smoothstep(0.36, 0.85, v));
	c = mix(c, vec3(1.0, 0.74, 0.38), clamp(0.55 * hot, 0.0, 0.8));
	return vec4(c * body * (max(0.25 + 0.9 * streak, 0.05) + 1.5 * hot + 1.3 * exp(-7.0 * u)), body * 0.22);
}

vec3 steam_colour(float u)
{
	return mix(vec3(0.045, 0.62, 0.56), vec3(0.50, 0.80, 0.84), smoothstep(0.0, 0.7, u));
}

/* Ice: points that catch the light as they turn. */
float glitter(vec3 p)
{
	vec3 cell = floor(p * 3.2);
	float h = hash31(cell + u_Seed);

	return step(0.965, h) * smoothstep(0.32, 0.0, length(fract(p * 3.2) - 0.5)) *
		pow(0.5 + 0.5 * sin(u_Time * 9.0 + h * 900.0), 4.0);
}

vec4 pulse(float s, float u, vec2 q)
{
	float left = u - u_Gone, r, wisp, d, wide, x, crowd, core;
	vec2 bend = 0.9 * u * (vec2(noise(vec3(left * 5.0, u_Seed, 2.0)),
			noise(vec3(left * 5.0, u_Seed, 7.0))) - 0.5);

	/* A beat is a puff with its front rolled up, not a ring by itself: dense ahead, trailing off. */
	q += bend;
	r = length(q);
	wisp = fbm(vec3(q * 1.3, left * 8.5) + u_Seed);
	x = fract(left * 2.6);		/* 1 at its front, which is the farther astern */
	crowd = mix(0.75, 0.15 + 0.85 * x * x * smoothstep(1.0, 0.86, x), smoothstep(0.0, 0.12, u));
	wide = 0.55 + 1.25 * sqrt(u) * (0.55 + 0.45 * x);
	d = smoothstep(wide, wide * 0.35, r + 1.1 * (wisp - 0.45) * (0.35 + u));
	d *= mix(1.0, smoothstep(0.0, wide * 0.75, r) + 0.25, smoothstep(0.05, 0.3, u));
	d *= crowd * smoothstep(0.20, 0.60, wisp) * (1.0 - 0.45 * u) * smoothstep(1.0, 0.5, u);
	core = exp(-r * r * 7.0) * exp(-5.0 * u);
	return vec4(steam_colour(u) * (d * (0.60 + 1.1 * exp(-6.0 * u)) + 2.0 * core) +
		vec3(0.8, 0.95, 1.0) * 9.0 * glitter(vec3(left * 13.0, q)) * d *
		smoothstep(0.25, 0.7, u), d * 0.40);
}

vec4 veil(float s, float u, vec2 q)
{
	vec2 e = vec2(q.x, q.y / u_Wide);
	float round = atan(e.x, e.y), r = length(e), left = u - u_Gone, beat = left * 2.5;
	float wave = 0.5 + 0.5 * sin(TAU * beat), flute = cos(9.0 * round + 0.8 * sin(u_Time * 2.0));
	float at = mix(1.0, 0.24, smoothstep(0.0, 1.0, u)) * (1.0 + 0.10 * u * wave + 0.05 * flute);
	float thick = 0.035 + 0.16 * u, wisp, d, reach;

	wisp = fbm(vec3(e * 5.0, left * 6.5) + u_Seed);
	reach = u * (1.12 + 0.12 * flute);
	d = exp(-pow((r - at) / thick, 2.0)) * (0.30 + 0.85 * wave) * smoothstep(0.18, 0.62, wisp);
	d *= smoothstep(1.0, 0.35, reach) * (1.0 + 0.45 * flute);
	return vec4(steam_colour(u) * d * (2.4 + 3.4 * exp(-7.0 * u)) + vec3(0.8, 0.95, 1.0) *
		16.0 * glitter(vec3(left * 4.0, q) * 2.0) * d * smoothstep(0.3, 0.7, u), d * 1.3);
}

/* The light of a kiln, pale gold where it is strong and deeper where it is weak: never a fire's red. */
vec3 kiln_colour(float weak)
{
	return mix(vec3(1.0, 0.70, 0.30), vec3(0.95, 0.42, 0.10), smoothstep(0.0, 1.0, weak));
}

/* How much light there is behind an outlet of radius 1.  It is no wider than that where it leaves, and
 * softens outward as it goes: were it wide at once, it would end in a flat edge there. */
float behind_outlet(float s, float u, float r)
{
	float soft = mix(9.0, 2.4, smoothstep(0.0, 2.2, s));

	return exp(-soft * max(r - mix(0.92, 0.80, smoothstep(0.0, 2.2, s)), 0.0)) * smoothstep(2.9, 1.8, r) *
		exp(-2.6 * u) * smoothstep(1.0, 0.15, u);
}

vec4 glow(float s, float u, vec2 q)
{
	float r = length(q);
	/* It stirs where it is: nothing is thrown out astern, so nothing in it runs that way. */
	float drift = 0.55 + 0.9 * fbm(vec3(u * 3.0, q * 0.9 + u_Seed) + 0.12 * u_Time * vec3(0.0, 0.6, 0.8));
	float breath = 0.90 + 0.10 * sin(TAU * 0.35 * u_Time + u_Seed);
	float d = behind_outlet(s, u, r) * drift * breath * mix(0.16, 1.0, u_Power);

	/* It hides a little of what is behind it, so that it is a body of light and not a tint. */
	return vec4(kiln_colour(max(u, 0.0) + 0.5 * max(r - 1.0, 0.0)) * d * 0.55, d * 0.30);
}

vec4 rings(float s, float u, vec2 q)
{
	float n = 5.0, r = length(q), x = (fract((u - u_Gone) * n) - 0.5) * u_Length / n;
	float at = 0.80 + 0.60 * u, thick = 0.10 + 0.10 * u;
	float d = exp(-(x * x + (r - at) * (r - at)) / (thick * thick));

	d *= smoothstep(1.0, 0.35, u) * smoothstep(0.0, 0.06, u);
	d *= 0.80 + 0.20 * cos(12.0 * atan(q.x, q.y));		/* the grate's mouths, still to be told */
	return vec4(kiln_colour(u) * (2.6 * d + 0.35 * exp(-2.0 * r) * exp(-4.0 * u)), 0.0);
}

vec4 embers(float s, float u, vec2 q)
{
	vec3 p = vec3((u - u_Gone) * u_Length, q * (1.0 - 0.30 * u)) * 2.6, cell = floor(p);
	float h = hash31(cell + u_Seed), r = length(q), spark;
	vec3 at = 0.3 + 0.4 * vec3(h, fract(h * 57.0), fract(h * 311.0));

	spark = step(0.86, h) * smoothstep(0.15, 0.0, length(p - cell - at));
	spark *= 0.55 + 0.45 * sin(u_Time * 3.0 + h * 900.0);
	spark *= smoothstep(1.35, 0.9, r * (1.0 - 0.30 * u)) * smoothstep(1.0, 0.45, u) * smoothstep(0.0, 0.05, u);
	return vec4(kiln_colour(u) * (34.0 * spark + 0.30 * exp(-1.6 * r * r) * exp(-3.5 * u)), 0.0);
}

vec4 stream(float s, float u, vec2 q)
{
	float left = u - u_Gone, r, wide, thread, fine, reach, d, core;
	vec3 c;

	/* Hardly any play in it: it leaves fast and straight. */
	q += 0.35 * u * (vec2(noise(vec3(left * 2.0, u_Seed, 1.0)), noise(vec3(left * 2.0, u_Seed, 9.0))) - 0.5);
	r = length(q);
	wide = 0.86 + 0.30 * u;
	/* Threads along it, long and fine, that slide astern. */
	thread = noise(vec3(left * 1.3, q * 2.6 + u_Seed));
	fine = noise(vec3(left * 2.9, q * 6.5 + u_Seed + 3.0));
	/* Each thread gives out at its own length, and none has an end: it thins until it cannot be seen. */
	reach = u * (1.75 - 1.1 * thread);
	d = exp(-3.4 * reach) * smoothstep(1.0, 0.2, u) * smoothstep(1.25, 0.25, r / wide);
	d *= smoothstep(0.0, 0.5, s);		/* no flat face where it starts */
	d *= mix(1.0, 0.08 + 1.9 * thread * (0.30 + 1.4 * fine), smoothstep(-0.05, 0.15, u));
	core = exp(-r * r * (3.5 + 6.0 * u)) * exp(-6.5 * u) * smoothstep(0.0, 0.9, s);
	c = mix(vec3(0.32, 0.60, 1.0), vec3(0.07, 0.27, 0.80), smoothstep(0.0, 0.55, u + 0.25 * r));
	c = c * d * 1.35 + vec3(0.72, 0.86, 1.0) * 1.0 * core * (0.6 + 0.8 * fine);
	/* The air in the outlet's mouth is still warm. */
	c += vec3(1.0, 0.42, 0.22) * 0.55 * exp(-15.0 * u) * smoothstep(1.1, 0.5, r);
	return vec4(c, 0.10 * d);
}

vec4 torch(float s, float u, vec2 q, float pinch)
{
	float left = u - u_Gone, hard = 0.45 + 0.55 * u_Power, r, w, x, reach, thread, beat, d, core, k, tri, shock, fade;
	vec3 c;

	/* How far it gets leaps and drops many times a second, by a third of its length at most. */
	reach = u / (0.88 + 0.34 * hard * (noise(vec3(u_Gone * 4.0, u_Seed, 5.0)) - 0.5) +
			0.28 * hard * (noise(vec3(u_Gone * 9.0, u_Seed, 6.0)) - 0.5));
	/* A cone, straight and tight; its edge ripples in quick small waves that run astern. */
	w = mix(1.08, 0.30, pow(clamp(reach, 0.0, 1.0), 1.1));	/* as much room as the game's cone takes */
	w *= mix(1.0, 0.52 + 0.48 * exp(-9.0 * u), pinch);
	w *= 1.0 + (0.12 + 0.55 * u) * hard * (noise(vec3(left * 5.0, normalize(q + 1e-4) * 1.4 + u_Seed)) - 0.5);
	r = length(q);
	x = r / w;
	/* Threads racing down it, and the pressure behind it, which comes in beats. */
	thread = 0.6 * noise(vec3(left * 2.6, q * 4.5 + u_Seed)) + 0.4 * noise(vec3(left * 4.4, q * 10.0 + u_Seed));
	beat = 0.45 + 1.15 * hard * smoothstep(0.25, 0.75, noise(vec3(left * 4.0, u_Seed, 2.0)));
	/* No end to be seen: it is gone before the cone closes. */
	fade = exp(-1.15 * reach) * smoothstep(1.0, 0.55, reach) * smoothstep(0.0, 0.35, s);
	d = smoothstep(1.05, 0.55, x) * fade * (0.30 + 1.5 * thread * thread * 1.6) * beat;
	core = exp(-x * x * 7.0) * fade * exp(-1.2 * reach) * (0.7 + 0.6 * thread) * beat;
	/* Shocks stand where they are, crossing on the axis, nearer together and fainter as they go. */
	k = 0.40 * s * (1.0 + 0.012 * s) + 0.05 * hard * (noise(vec3(u_Gone * 5.0, u_Seed, 12.0)) - 0.5);
	tri = abs(fract(k) - 0.5) * 2.0;
	shock = exp(-pow((x - tri) / 0.18, 2.0)) * smoothstep(1.0, 0.7, x) + 1.6 * exp(-tri * tri * 40.0 - x * x * 9.0);
	shock *= exp(-4.2 * reach) * smoothstep(0.4, 1.2, s) * hard;
	c = mix(vec3(0.30, 0.58, 1.0), vec3(0.05, 0.22, 0.85), smoothstep(0.05, 0.7, 0.8 * reach + 0.45 * x));
	c = c * d * 1.7 + vec3(0.70, 0.86, 1.0) * 0.95 * core + mix(vec3(0.72, 0.87, 1.0), vec3(0.18, 0.42, 1.0), smoothstep(0.0, 0.45, reach)) * 1.7 * shock;
	c += vec3(1.0, 0.42, 0.22) * 0.45 * exp(-15.0 * u) * smoothstep(1.1, 0.5, r);	/* the outlet's mouth, still warm */
	return vec4(c * mix(1.0, 1.35, pinch), 0.10 * d);
}

void main()
{
	vec3 dir = normalize(v_At - v_Eye), inv = 1.0 / dir, p;
	vec3 a = (vec3(-u_Length, -v_Half) - v_Eye) * inv, b = (vec3(0.0, v_Half) - v_Eye) * inv;
	vec3 lo = min(a, b);
	float near = max(max(max(lo.x, lo.y), lo.z), 0.0), far = length(v_At - v_Eye);
	float step_length = (far - near) / float(STEPS), through = 1.0, t, s, depth = 0.0, seen = 0.0;
	vec3 light = vec3(0.0);
	vec4 g, clip;
	int i;

	/* Starting each ray a part of a step in, so that the steps are not seen as slices. */
	t = near + step_length * fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
	for (i = 0; i < STEPS && through > 0.02; i++, t += step_length) {
		p = v_Eye + dir * t;
		s = -p.x;
		if (u_Kind == FLAME)
			g = flame(s, s / u_Length, p.yz);
		else if (u_Kind == BLADE)
			g = blade(s, s / u_Length, p.yz);
		else if (u_Kind == PULSE)
			g = pulse(s, s / u_Length, p.yz);
		else if (u_Kind == VEIL)
			g = veil(s, s / u_Length, p.yz);
		else if (u_Kind == GLOW)
			g = glow(s, s / u_Length, p.yz);
		else if (u_Kind == RINGS)
			g = rings(s, s / u_Length, p.yz);
		else if (u_Kind == EMBERS)
			g = embers(s, s / u_Length, p.yz);
		else if (u_Kind == STREAM)
			g = stream(s, s / u_Length, p.yz);
		else
			g = torch(s, s / u_Length, p.yz, u_Kind == LANCE ? 1.0 : 0.0);
		light += through * g.rgb * step_length;
		depth += t * dot(g, vec4(1.0));
		seen += dot(g, vec4(1.0));
		through *= exp(-g.a * step_length);
	}
	if (seen < 1e-4)
		discard;
	/* As far off as the middle of what is seen: a hull before that hides it. */
	clip = u_MVP * vec4(v_Eye + dir * depth / seen, 1.0);
	gl_FragDepth = clamp(0.5 + 0.5 * clip.z / clip.w, 0.0, 1.0);
	light *= mix(0.65, 1.35, u_Power);
	f_FragColor = vec4(min(light * u_Nits * u_Exposure, vec3(60000.0)), 1.0 - through);
}
#endif
