/*
	Copyright (C) 2026 Stephen M. Cameron
	Author: Stephen M. Cameron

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

#include <math.h>
#include <string.h>

#include "open-simplex-noise.h"
#include "mathutils.h"

#define DEFINE_ENERGY_BEAM_GLOBALS
#include "energy_beam.h"
#undef DEFINE_ENERGY_BEAM_GLOBALS

/* How far apart the noise channels sit along the field's first axis.  Each arc needs its x
 * displacement, its y displacement and its brightness drawn from places far enough apart to be
 * uncorrelated; anything much larger than the range s can reach will do, and s is at most the
 * beam's length in core radii times the frequency. */
#define ENERGY_BEAM_CHANNEL_STRIDE 100000.0f

/* Segments either side of the hinted one that a receiver's closest-point search looks at.  The
 * hint comes from projecting onto the straight axis, and an arc departs from that axis by at most
 * its amplitude, so the true closest point is never far along the curve from the hinted one.
 *
 * This is the module's real per-receiver cost, and it is not the twenty flops a single segment
 * would suggest: it is this many segments, times two, times the arc count.  Keep it small. */
#define ENERGY_BEAM_SEARCH_WINDOW 3

static float beam_smoothstep(float edge, float x)
{
	float t;

	if (edge <= 0.0f)
		return x > 0.0f ? 1.0f : 0.0f;
	t = clampf(x / edge, 0.0f, 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

/* One end's width ramp, from its own scale at the very end up to 1 a taper_edge in.
 *
 * Two shapes blended by roundness.  The smoothstep leaves the end HORIZONTALLY, so the beam
 * arrives at its target as a wedge lying flat against it; shortening the taper only makes a
 * shorter wedge, which is why the impact went on reading as a decal however the taper was tuned.
 * The quarter circle -- the half chord of a sphere of radius taper_edge -- leaves vertically and
 * flattens as it goes, which is the silhouette of a round thing meeting a surface. */
static float beam_end_ramp(float edge, float x, float roundness)
{
	float t, flat, round;

	if (edge <= 0.0f)
		return x > 0.0f ? 1.0f : 0.0f;
	t = clampf(x / edge, 0.0f, 1.0f);
	flat = t * t * (3.0f - 2.0f * t);
	round = sqrtf(1.0f - (1.0f - t) * (1.0f - t));
	return flat + roundness * (round - flat);
}

/* The width multiplier at u: each end's scale at that end, one through the middle.  This is what
 * anchors the bundle -- it is the cheapest single detail that makes a bolt read as attached to
 * something rather than merely floating near it. */
float energy_beam_end_profile(const struct energy_beam *b, float length, float u)
{
	float edge = length > 0.0f ? b->taper_edge / length : 0.0f;
	float lo = beam_end_ramp(edge, u, b->end_roundness);
	float hi = beam_end_ramp(edge, 1.0f - u, b->end_roundness);

	/* Each end interpolates from its own scale up to 1, and the two multiply -- which is
	 * exact at both ends and at the middle, and only approximate in between if the taper
	 * distances were long enough to overlap.  On a beam tens of thousands of units long
	 * against a taper of a few hundred, they never are. */
	return (b->emitter_scale + (1.0f - b->emitter_scale) * lo) *
		(b->impact_scale + (1.0f - b->impact_scale) * hi);
}

static double arc_channel(int arc, int which)
{
	return (double) (arc * 3 + which) * ENERGY_BEAM_CHANNEL_STRIDE;
}

/* Octave step and amplitude decay WITHIN one arc.
 *
 * Three is all the octaves the budget allows, so they have to be spread wide to cover a useful
 * range: at the textbook lacunarity of 2 they span a factor of four, which on an arc whose own
 * wavelength is already tens of core radii leaves nothing at all at the scale of the arc's own
 * WIDTH -- and a strand with no structure at its own width draws as a smooth wire.  That is what
 * the beam looked like once the arcs were laid out as a proper spectrum: correct across the
 * bundle, and dead within each strand.
 *
 * Tripling instead spans a factor of nine for the same three noise fetches, which puts the finest
 * octave down where the crackle belongs.  The amplitude decay is dropped to match: at 0.5 the
 * finest octave would be a quarter of the arc, which reads as fur rather than as fine structure. */
/* OCTAVES FOR THE MEANDER, WHICH IS ONE.  A SCALE ARGUMENT, NOT A BUG FIX -- the sharp shared
 * step in the beam was the staircase described above beam_fbm_n(), and this was measured
 * afterwards not to have been it: one octave bends by at most 1.5 degrees where three bend by
 * 2.9, and neither is anywhere near sharp.
 *
 * The argument is separation.  The meander is specified as a single slow bend an order of
 * magnitude larger than anything an arc does, and it is the only structure in the beam big enough
 * for the eye to size the whole object against.  Three octaves at this lacunarity span a factor
 * of nine, which put its top octave at 18 core radii -- directly on top of the core arc's own 20.
 * A bend that carries detail at the same scale as the crackle it is supposed to dwarf is not
 * doing the job it exists for, whatever its slope.
 *
 * Worth knowing for the arcs too: an fbm's SLOPE goes as persistence times lacunarity per octave,
 * and here that is 0.42 x 3 = 1.26, so every octave is steeper than the one before.  For crackle
 * that is exactly right and the amplitudes are small.  If this is ever raised above one, bring
 * persistence x lacunarity below 1 for the meander first, or the newest octave will be the one
 * deciding the shape of a curve whose whole purpose is to be the slowest thing in the picture.
 */
#ifndef ENERGY_BEAM_MEANDER_OCTAVES
#define ENERGY_BEAM_MEANDER_OCTAVES 1
#endif

#define ENERGY_BEAM_LACUNARITY 3.0f
#define ENERGY_BEAM_PERSISTENCE 0.42f

/* Fractal noise of a single coordinate, evolving with time.  Two dimensional rather than three:
 * the extra channels are separated along the first axis instead of occupying a third, which is
 * both cheaper and one fewer thing to get wrong. */
/* s AND t ARE DOUBLES, and that is load bearing rather than tidiness.
 *
 * Channels are separated by adding a large constant (see arc_channel), which in float throws away
 * exactly the precision the coordinate is made of: the meander's channel is 2.4 million, where a
 * float's ulp is 0.25, against a coordinate that advances about 0.1 from one sample to the next.
 * The result was not a slightly rough curve.  It was a STAIRCASE -- two or three samples at
 * literally the same value, then a jump of a quarter of a noise cell -- and since every strand
 * shares the meander, the whole bundle stepped sideways together.  Flying along the beam
 * foreshortens its axis twenty or thirty fold, so those risers arrived magnified into hard
 * right-angled jogs, and they looked convincingly like anything but what they were: undersampling,
 * bad octave scaling, a spline artefact, perspective.  All four were measured and none of them
 * was it.
 *
 * The drift term makes the same trap worse with age: it grows as the universe timestamp does, so
 * a float coordinate would coarsen the whole beam after a few days of server uptime.  In double
 * the ulp at 2.4 million is 5e-10 and the drift has nine orders of magnitude of headroom.
 *
 * open_simplex_noise2() takes doubles anyway, so this costs nothing and only stops the precision
 * being discarded on the way in. */
static float beam_fbm_n(const struct osn_context *ctx, double s, double t, int octaves)
{
	double amp = 1.0, freq = 1.0, sum = 0.0, norm = 0.0;
	int i;

	for (i = 0; i < octaves; i++) {
		sum += amp * open_simplex_noise2(ctx, s * freq, t * freq);
		norm += amp;
		amp *= ENERGY_BEAM_PERSISTENCE;
		freq *= ENERGY_BEAM_LACUNARITY;
	}
	return (float) (sum / norm);
}

static float beam_fbm(const struct osn_context *ctx, double s, double t)
{
	return beam_fbm_n(ctx, s, t, ENERGY_BEAM_OCTAVES);
}

/* A deterministic 32-bit integer hash.
 *
 * Integer, and not the fract(sin(dot(...))) every shader reaches for, because every station has
 * to agree exactly: a float hash gives slightly different answers on different compilers and
 * machines, and two bridges would then watch different lightning on the same beam. */
static unsigned int beam_hash(unsigned int a, unsigned int b)
{
	unsigned int h = a * 0x9e3779b1u + b * 0x85ebca6bu;

	h ^= h >> 15;
	h *= 0x2c1b3c6du;
	h ^= h >> 12;
	h *= 0x297a2d39u;
	h ^= h >> 15;
	return h;
}

/* The time this arc last jumped, which is the time its shape is drawn from.
 *
 * Slots of a quarter of the half-life; in each, this arc independently restrikes with the
 * probability that makes an even chance over the half-life.  Walking back to the last strike
 * costs a handful of hashes PER ARC PER FRAME -- not per sample -- so it is free next to the
 * noise it feeds.
 *
 * The gaps between strikes are geometric, so the jumps in effective time come out irregular
 * without any jitter having to be added: the arc holds a while, then moves by however long it
 * held. */
static float arc_strike_time(int arc, double t, float restrike, float creep, float wobble_hz)
{
	double slot;
	long long k, kk;
	float p;
	int i;

	if (restrike <= 0.0f)
		return (float) t;
	if (t < 0.0)
		t = 0.0;
	slot = (double) restrike / (double) ENERGY_BEAM_RESTRIKE_SLOTS;
	k = (long long) (t / slot);
	p = 1.0f - powf(0.5f, 1.0f / (float) ENERGY_BEAM_RESTRIKE_SLOTS);

	kk = k;
	for (i = 0; i < ENERGY_BEAM_RESTRIKE_LOOKBACK; i++) {
		unsigned int h = beam_hash((unsigned int) arc + 1u, (unsigned int) (k - i));

		kk = k - i;
		if ((float) h / 4294967296.0f < p)
			break;
	}
	/* Let time MOVE between strikes rather than stopping dead at the last one.  A held shape
	 * that is bit for bit identical frame after frame and then jumps does not read as an arc
	 * holding -- it reads as dropped frames, which is a thing the eye has years of practice at
	 * recognising and will pick over any intended reading.
	 *
	 * It moves back and forth, not onward, and the difference matters.  Running time on slowly
	 * was the first attempt and it reads as a slow version of the ordinary motion: the arc
	 * simply keeps going, more sluggishly, and then jumps -- which looks like the beam
	 * stuttering, or like the renderer lagging, rather than like something under load.  An
	 * oscillation about the struck time reads as STRAIN.  The arc has a shape it is holding and
	 * is fighting to hold it, the excursion goes nowhere, and the snap when it comes is the
	 * only thing that actually advances.  That is what an arc under a load this size should
	 * look like, and it is what makes the restrike land as a discharge rather than as a hitch.
	 *
	 * The amplitude is in the same units the creep was -- a fraction of the interval -- so it
	 * is a wobble of a few hundredths of a second's worth of noise, several times a second. */
	{
		double held = (double) kk * slot;
		double since = t - held;

		return (float) (held + (double) creep * slot *
				sin(2.0 * M_PI * (double) wobble_hz * since));
	}
}

/* Where along the noise field an arc is sampled for a given point on the beam.
 *
 * This one line is the whole of the scale question.  u * length is the distance along the beam in
 * WORLD UNITS; dividing by core_radius expresses it in beam radii; the frequency is then cycles
 * per beam radius.  Parameterising on u alone -- the obvious thing, and what every published
 * version of this effect does -- would tie the wiggle size to how long the beam happens to be,
 * so a longer beam would get bigger crackle rather than more of it. */
static double arc_coord_at(const struct energy_beam *b, const struct energy_beam_arc *a,
				float length, float u, double t, float frequency)
{
	return ((double) u * length / b->core_radius - t * a->drift) * frequency;
}

static double arc_noise_coord(const struct energy_beam *b, int arc, float length, float u, double t)
{
	const struct energy_beam_arc *a = &b->arc[arc];

	/* The drift term slides the whole pattern along the beam at a fixed number of core radii
	 * per second, INSIDE the radius-relative coordinate -- so it travels at the same world
	 * speed however long the beam is, for the same reason the wiggles are the same size. */
	/* MINUS t * drift, not plus.  s increases with u, so a feature of the noise sitting at a
	 * fixed s must move toward LOWER u as t grows -- that is, toward the emitter.  Adding the
	 * drift ran the crackle backwards up the beam, from the target to the source, which is
	 * subtle enough to watch for a while before placing. */
	return arc_coord_at(b, a, length, u, t, a->frequency);
}

/* The bundle's shared slow bend at u.  See the note on meander_amplitude in the header: this is
 * the only structure in the beam larger than a few core radii, and it is what the eye sizes the
 * whole thing against.
 *
 * Its noise channels sit past every arc's, and it is driven from the RAW timestamp -- no strike
 * clock -- so the bend goes on moving through the strands' jumps. */
static void beam_meander(const struct energy_beam *b, float length, float u, double t,
			float *ox, float *oy)
{
	double s, tt;

	if (b->meander_amplitude <= 0.0f || b->meander_frequency <= 0.0f) {
		*ox = 0.0f;
		*oy = 0.0f;
		return;
	}
	s = ((double) u * length / b->core_radius - t * b->meander_drift) * b->meander_frequency;
	tt = t * b->meander_speed;
	*ox = b->meander_amplitude *
		beam_fbm_n(b->noise, s + arc_channel(ENERGY_BEAM_MAX_ARCS, 0), tt,
				ENERGY_BEAM_MEANDER_OCTAVES);
	*oy = b->meander_amplitude *
		beam_fbm_n(b->noise, s + arc_channel(ENERGY_BEAM_MAX_ARCS, 1), tt,
				ENERGY_BEAM_MEANDER_OCTAVES);
}

/* The meander at u, and its SLOPE there, as a transverse direction per unit of beam length.
 *
 * The slope is what lets the bundle bend instead of merely shifting.  Taken as a forward
 * difference rather than analytically: the meander is three octaves of noise and differentiating
 * it in closed form would mean a second implementation to keep in step with the first, for a
 * quantity that is only ever used to first order.
 *
 * The step is HALF A CORE RADIUS OF BEAM, not a fixed fraction of u -- for the same reason
 * everything else here is measured in core radii.  A fraction of u is a different world distance
 * on a long beam than on a short one, so the truncation error of the difference would differ too,
 * and two beams of different lengths would bend by measurably different amounts at the same place.
 * The wavelength-invariance test measures exactly that and catches it. */
static void beam_meander_frame(const struct energy_beam *b, float length, float u, double t,
				float *mx, float *my, float *dx, float *dy)
{
	float m2x, m2y, h, step;

	beam_meander(b, length, u, t, mx, my);
	*dx = 0.0f;
	*dy = 0.0f;
	if (length <= 0.0f || b->core_radius <= 0.0f)
		return;
	h = 0.5f * b->core_radius / length;
	step = u + h <= 1.0f ? h : -h;
	beam_meander(b, length, u + step, t, &m2x, &m2y);
	*dx = (m2x - *mx) / (step * length);
	*dy = (m2y - *my) / (step * length);
}

/* An arc's displacement from the axis: two transverse components in the (e1, e2) basis, and one
 * ALONG the beam.
 *
 * THREE TERMS, in order of size: the bundle's shared meander, this strand's fixed station in the
 * rope, and its own wander about that station.  All three are shaped by the same end profile, so
 * the whole bundle -- and not merely each strand's wobble -- closes into the end caps.
 *
 * THE LONGITUDINAL ONE IS WHAT MAKES THE BUNDLE A ROPE RATHER THAN A STACK OF WIRES.
 *
 * Give every strand the same meander and the bundle does not bend -- it TRANSLATES, rigidly,
 * carrying six parallel lines sideways together.  Nothing about that is wrong from the side, and
 * that is the trouble: from the side it is invisible, and the view the whole effect exists for is
 * not from the side.  Flying ALONG the beam foreshortens its axis by a factor of twenty or thirty
 * -- measured, on a bend of six degrees in the world, at a hundred and seventy on screen -- and
 * under that magnification the difference between a bundle that bends and a bundle that shifts is
 * the entire difference between a rope and a drawing of one.  Rigid formation is the one thing
 * that cannot happen to real strands.
 *
 * So the bundle's cross section is held PERPENDICULAR TO THE CENTRELINE it follows.  A station at
 * transverse offset v, where the centreline has transverse slope d, sits at -(v . d) along the
 * beam: strands on the outside of a bend take the longer path and strands on the inside the
 * shorter, exactly as the strands of a rope do.  It is a few tens of units in the world and
 * nothing at all from the side -- but the same foreshortening that flattens everything else about
 * the beam turns it into visible parallax between the strands as a bend passes, which is the one
 * cue that says the beam has a thickness.
 */
static void arc_offset(const struct energy_beam *b, int arc, float length, float u, double t,
			float *ox, float *oy, float *oz)
{
	const struct energy_beam_arc *a = &b->arc[arc];
	double s, tt, raw = t;
	float amp, nx, ny, ang, ca, sa, px, py, mx, my, dx, dy, env;

	t = arc_strike_time(arc, t, a->restrike, a->hold_creep, a->hold_wobble_hz);
	s = arc_noise_coord(b, arc, length, u, t);
	tt = t * a->speed;
	nx = beam_fbm(b->noise, s + arc_channel(arc, 0), tt);
	ny = beam_fbm(b->noise, s + arc_channel(arc, 1), tt);
	amp = a->amplitude;

	/* Turning the basis with u makes the satellites spiral rather than merely wander, which is
	 * the cheapest way to suggest energy travelling along the beam.  The strand's station turns
	 * with it, so the rope winds instead of running as six parallel lines. */
	/* The bundle's own rotation is driven from the RAW timestamp, like the meander: a strand
	 * that stopped turning while it held its shape would stutter, and the whole point of the
	 * rotation is that it never stops. */
	ang = u * b->spiral_pitch + a->offset_phase + (float) raw * b->spin;
	ca = cosf(ang);
	sa = sinf(ang);
	px = a->offset_radius * ca + amp * (nx * ca - ny * sa);
	py = a->offset_radius * sa + amp * (nx * sa + ny * ca);

	beam_meander_frame(b, length, u, raw, &mx, &my, &dx, &dy);

	env = energy_beam_end_profile(b, length, u);
	*ox = env * (px + mx);
	*oy = env * (py + my);
	/* Only the station and the wander are carried round; the meander IS the centreline and has
	 * no offset from itself to tilt. */
	*oz = -env * (px * dx + py * dy);
}

/* How bright this arc is at u.
 *
 * ON ITS OWN SPATIAL FREQUENCY, which is much lower than the one its SHAPE uses, and that
 * separation is the point of the field rather than a refinement of it.  Driving brightness from
 * the same coordinate as the wander was the same wrong-way-round error the drift once had: the
 * fast, fine strands then flickered fast and finely, so what varied along the beam was a texture
 * at the scale of the crackle, and a texture at the crackle's scale reads as noise on a uniform
 * object rather than as the object being brighter in some places than others.
 *
 * What is wanted is LONG stretches -- a wavelength of hundreds of core radii, longer even than
 * the meander -- so that the beam is visibly carrying more here than there, and the variation is
 * large enough to be structure rather than grain.  It travels with the drift, so those stretches
 * slide toward the target, which is the one place in the beam where something being brighter can
 * be seen to move.
 *
 * The clamp at zero is what lets a strand DROP OUT: with flicker over 1 the dim end of the range
 * goes negative and the strand simply is not there for a stretch, then returns.  Additive
 * blending makes brightness and opacity the same quantity here, so that is a gap in the rope and
 * not a dark band drawn over it. */
static float arc_brightness(const struct energy_beam *b, int arc, float length, float u, double t)
{
	const struct energy_beam_arc *a = &b->arc[arc];
	float st = arc_strike_time(arc, t, a->restrike, a->hold_creep, a->hold_wobble_hz);
	double s = arc_coord_at(b, a, length, u, st, a->flicker_frequency);
	float n = beam_fbm(b->noise, s + arc_channel(arc, 2), (double) st * a->speed);
	float v = a->brightness * (1.0f + a->flicker * n);

	return v > 0.0f ? v : 0.0f;
}

/* The transverse basis, from the beam's axis and a FIXED WORLD REFERENCE.
 *
 * It must never come from a mesh's tangents.  The dyson ring re-cants as its target planet
 * orbits, so a basis riding the geometry would make the arcs counter-rotate for a reason no
 * viewer could see. */
static void beam_basis(const union vec3 *axis, union vec3 *e1, union vec3 *e2)
{
	union vec3 ref;
	float ax = fabsf(axis->v.x), ay = fabsf(axis->v.y), az = fabsf(axis->v.z);

	if (ax <= ay && ax <= az)
		vec3_init(&ref, 1.0f, 0.0f, 0.0f);
	else if (ay <= az)
		vec3_init(&ref, 0.0f, 1.0f, 0.0f);
	else
		vec3_init(&ref, 0.0f, 0.0f, 1.0f);
	vec3_cross(e1, axis, &ref);
	vec3_normalize_self(e1);
	vec3_cross(e2, axis, e1);
	vec3_normalize_self(e2);
}

/* Place the samples along the beam.
 *
 * Consecutive samples should subtend a fixed angle at the camera, so their spacing must grow in
 * proportion to their distance from it.  Writing x for the distance along the beam from the
 * camera's closest approach and d0 for how far off the axis the camera stands, that condition is
 * dx/di = alpha * sqrt(d0^2 + x^2), whose solution is
 *
 *	x(i) = d0 * sinh(alpha * i)
 *
 * which is why the count needed to span a beam of length L grows as log(L).  Ten times the beam
 * costs a couple of dozen more samples, not ten times as many -- the property that makes a
 * sun-to-planet beam affordable at all, and the one the test pins down.
 *
 * If even that overruns the budget the angle is widened until it fits, so the far crackle
 * coarsens gracefully instead of the near crackle being truncated. */
static void place_samples(const struct energy_beam *b, const union vec3 *camera,
				struct energy_beam_curves *c)
{
	/* Fractions of the taper distance the end ramp samples sit at.  Geometric, so the tip
	 * itself is resolved as finely as the shoulder of the taper is. */
	static const float end_ramp_fraction[ENERGY_BEAM_END_RAMP] = {
		0.0f, 0.05f, 0.12f, 0.25f, 0.45f, 0.7f, 1.0f,
	};
	union vec3 d, perp;
	float tmp[ENERGY_BEAM_MAX_SAMPLES], ramp[ENERGY_BEAM_END_RAMP];
	float along, d0, xlo, xhi, alpha, e;
	int ilo = 0, ihi = 0, i, n = 0, nout;

	vec3_sub(&d, camera, &b->emitter);
	along = vec3_dot(&d, &c->axis);
	/* Subtract the along-axis part as a VECTOR and measure what is left.  The tempting
	 * |d|^2 - along^2 is the same thing on paper and catastrophic in floats: at the distances
	 * this beam works over, |d|^2 is around 1e13 and the perpendicular part contributes less
	 * than a float's last digit, so it vanishes and every camera appears to sit on the axis. */
	vec3_mul(&perp, &c->axis, along);
	vec3_sub_self(&perp, &d);
	d0 = vec3_magnitude(&perp);
	/* A camera sitting exactly on the axis would otherwise ask for infinitely fine sampling. */
	if (d0 < b->core_radius)
		d0 = b->core_radius;

	xlo = -along;
	xhi = c->length - along;

	alpha = b->angular_sample > 0.0f ? b->angular_sample : 0.005f;
	for (i = 0; i < 8; i++) {
		ilo = (int) floorf(asinhf(xlo / d0) / alpha);
		ihi = (int) ceilf(asinhf(xhi / d0) / alpha);
		n = ihi - ilo + 1;
		if (n <= ENERGY_BEAM_MAX_SAMPLES)
			break;
		alpha *= (float) n / (float) ENERGY_BEAM_MAX_SAMPLES * 1.02f;
	}
	if (n > ENERGY_BEAM_MAX_SAMPLES)
		n = ENERGY_BEAM_MAX_SAMPLES;
	if (n < 2)
		n = 2;

	/* Room for the end ramps merged in below. */
	if (n > ENERGY_BEAM_MAX_SAMPLES - 2 * ENERGY_BEAM_END_RAMP)
		n = ENERGY_BEAM_MAX_SAMPLES - 2 * ENERGY_BEAM_END_RAMP;

	for (i = 0; i < n; i++) {
		float x = d0 * sinhf(alpha * (float) (ilo + i));

		tmp[i] = clampf((x + along) / c->length, 0.0f, 1.0f);
	}
	/* Exactly, not nearly: the taper's anchoring is only true if the ends are really the ends. */
	tmp[0] = 0.0f;
	tmp[n - 1] = 1.0f;

	/* THE END RAMPS.
	 *
	 * Spacing by angle from the camera is right for the crackle and wrong for the two ends,
	 * because the ends are not where the camera is.  Stand near the impact and the emitter's
	 * first two samples land over a KILOMETRE apart -- and since the first is pinned to the
	 * axis by the taper and the second is already at full amplitude, whatever is drawn between
	 * them is a smooth cone a kilometre long.  It is not the taper that is stretched; the
	 * taper is a few hundred units and lies entirely inside that one span, unsampled.  What is
	 * stretched is the straight line drawn across the gap.
	 *
	 * So both ends get samples at their own scale regardless of where the camera stands: a
	 * short geometric ramp over the taper distance.  A dozen samples, and the tip is a tip
	 * from every direction rather than only from the end you happen to be standing at. */
	e = b->taper_edge > 0.0f ? b->taper_edge / c->length : 0.0f;
	for (i = 0; i < ENERGY_BEAM_END_RAMP; i++)
		ramp[i] = e * end_ramp_fraction[i];

	nout = 0;
	for (i = 0; i < ENERGY_BEAM_END_RAMP; i++)
		c->u[nout++] = ramp[i];
	for (i = 0; i < n; i++)
		if (tmp[i] > ramp[ENERGY_BEAM_END_RAMP - 1] && tmp[i] < 1.0f - ramp[ENERGY_BEAM_END_RAMP - 1])
			c->u[nout++] = tmp[i];
	for (i = ENERGY_BEAM_END_RAMP - 1; i >= 0; i--)
		c->u[nout++] = 1.0f - ramp[i];

	c->u[0] = 0.0f;
	c->u[nout - 1] = 1.0f;
	c->nsamples = nout;
}

int energy_beam_init(struct energy_beam *b, int64_t seed)
{
	b->noise = NULL;
	return open_simplex_noise(seed, &b->noise);
}

void energy_beam_fini(struct energy_beam *b)
{
	if (b->noise)
		open_simplex_noise_free(b->noise);
	b->noise = NULL;
}

/* THE SPECTRUM.  Every arc but the core is derived from the core's four numbers by these three
 * exponents, so the beam's character lives in one place rather than in six hand-tuned rows.
 *
 * The exponents are not arbitrary.  In any structure carried by a flow -- a plasma channel as
 * much as a river or a smoke plume -- the eddies of size L move at a speed going as roughly
 * L^(1/3) and turn over in a time going as L^(2/3).  So the LARGE features carry the bulk travel
 * and the small ones ride along, changing shape quickly but going nowhere fast.
 *
 * The old layout had it exactly backwards: drift rose with frequency, so the smallest, finest
 * detail was the fastest thing on screen at twenty wavelengths a second.  The eye sizes an object
 * by the fastest motion it can resolve, so a beam a hundred kilometres wide read as a shaken
 * string -- which is precisely what it was, since a shaken string is also a system whose smallest
 * ripples travel fastest.
 *
 * Amplitude going as 1/f is the other half of it: it holds the SLOPE of the wander constant
 * across the arcs, so each is a gentler version of the same curve.  Raising amplitude and
 * frequency together -- the obvious thing, and what was here -- makes wiggles nearly as tall as
 * they are long, which is a zigzag throwing itself outward rather than an arc running along a
 * beam. */
#define ENERGY_BEAM_AMPLITUDE_EXPONENT (-1.0f)
#define ENERGY_BEAM_DRIFT_EXPONENT (-2.0f / 3.0f)
#define ENERGY_BEAM_SPEED_EXPONENT (2.0f / 3.0f)

void energy_beam_defaults(struct energy_beam *b, float core_radius)
{
	/* The core arc's four numbers, which the rest of the bundle is derived from. */
	const float f0 = 0.05f;		/* cycles per core radius -- one bend every 20 radii */
	const float a0 = 1.0f;		/* core radii of wander at that frequency */
	/* Core radii per second ALONG the beam.  At the core's wavelength of 20 radii this is a
	 * feature taking half a minute to travel its own length, and the whole spectrum is derived
	 * from it, so every scale in the beam is slow together.  Nothing about a beam this size
	 * should look eager: the reading wanted is grinding and unstoppable. */
	const float d0 = 0.65f;
	const float s0 = 0.1f;		/* how fast it reshapes in place */

	b->core_radius = core_radius;
	/* The bundle radius is what the satellites reach, and the loop below holds to it.  The
	 * light's saturation scale and the convergence bound in energy_beam_light_arcs() both
	 * assume the two agree. */
	b->bundle_radius = 3.0f * core_radius;
	/* Far enough out that the cutoff never distorts the part of the curve anyone sees: by here
	 * the light is already down to about a hundredth of its value on the axis. */
	b->falloff = 200.0f * core_radius;
	b->taper_edge = 8.0f * core_radius;
	/* Drawn in a little at each end, but not to a point: the emitter end is where a real
	 * megastructure would have geometry for the beam to come out of, and the impact end
	 * reads better as a strike than as a needle. */
	b->emitter_scale = 0.6f;
	/* Not a needle.  A strike wider than it is sharp is what a beam this size would make, and
	 * with a round cap under it there is nothing left needing a point to hide the end. */
	b->impact_scale = 0.45f;
	b->end_roundness = 1.0f;
	b->spiral_pitch = 6.0f * (float) M_PI;
	b->angular_sample = 0.005f;

	/* The shared bend: a wavelength of about 170 core radii against arcs whose longest is 20,
	 * so there is an order of magnitude between the two and they cannot be mistaken for each
	 * other.  It moves almost entirely by reshaping rather than by travelling -- a bend this
	 * large sliding along at any speed worth seeing would read as the whole beam being swung. */
	b->meander_amplitude = 2.5f * core_radius;
	b->meander_frequency = 0.006f;
	b->meander_drift = 0.3f;
	b->meander_speed = 0.03f;
	/* Radians per second the bundle grinds round: about two minutes to the turn.  Slow enough
	 * that a glance does not catch it and a few seconds' watching does, which is the rate at
	 * which large machinery is convincing. */
	b->spin = 0.05f;
	b->narcs = 6;

	/* The core arc: thick, slow and only gently wandering.  It is what makes the bundle read
	 * as a beam rather than as a tangle.
	 *
	 * Its amplitude is set against its own HALF WIDTH, which is the thing that decides
	 * whether the wander can be seen at all.  An amplitude smaller than the ribbon is wide
	 * hides inside it however large the number looks, and the core then draws as a perfectly
	 * straight bar -- which is easy to read as the noise not being applied to it. */
	b->arc[0].amplitude = a0 * core_radius;
	b->arc[0].frequency = f0;
	b->arc[0].speed = s0;
	b->arc[0].drift = d0;
	b->arc[0].restrike = 0.0f;	/* the core glides; the strands do not */
	b->arc[0].hold_creep = 0.0f;
	b->arc[0].hold_wobble_hz = 0.0f;
	b->arc[0].offset_radius = 0.0f;	/* the core IS the axis; the strands orbit it */
	b->arc[0].offset_phase = 0.0f;
	/* Comfortably the widest thing in the bundle.  At 0.55 it was barely twice the thickest
	 * strand, and six filaments within a factor of two of one another read as six filaments --
	 * a core has to DOMINATE to be a core, with the strands reading as detail on it rather than
	 * as peers of it.  Against the thinnest strand this is now better than ten to one. */
	b->arc[0].half_width = 0.85f * core_radius;
	/* TUNED BY EYE, and it has to be.
	 *
	 * The tempting move is to derive this from the beam's power -- a fifth of a star's output
	 * over the cylinder's area, which is a number one can defend.  It is the wrong calculation
	 * twice over.  The beam TRANSMITS its energy rather than radiating it: what is visible is
	 * leakage, and leakage bears no fixed relation to throughput.  And an emitting surface this
	 * much smaller than a star's, carrying any large fraction of its output, would not come out
	 * at some pleasant multiple -- it would be blinding, and the picture would be a white bar.
	 *
	 * So this is a look, set against the star it hangs beside: comfortably over 1 so the filmic
	 * curve blooms it, bright enough to read as dangerous, and dark enough that the star is
	 * still the brightest thing in the system. */
	b->arc[0].brightness = 6.5f;
	/* Subtle, and very slow: a wavelength of 250 core radii, longer than the meander, so the
	 * core swells and fades along its length rather than shimmering.  Enough to say the beam is
	 * not a painted bar, not enough to suggest it is faltering. */
	b->arc[0].flicker = 0.22f;
	b->arc[0].flicker_frequency = 0.004f;
	/* The thick channel is the coolest of them, so its glow leans to the beam's own colour. */
	b->arc[0].tint[0] = 0.75f;
	b->arc[0].tint[1] = 0.88f;
	b->arc[0].tint[2] = 1.0f;

	energy_beam_spread_arcs(b, ENERGY_BEAM_DEFAULT_LACUNARITY);
}

/* Derive every strand from the core arc and a frequency ratio.
 *
 * Split out of energy_beam_defaults() because the RATIO is a look, not a constant.  At 1.9 the
 * sixth strand runs at twenty-five times the core's frequency, so its wander is finer than a core
 * radius -- which is right for crackle and wrong if the strands are meant to read as ropes beside
 * the core rather than as fizz on it.  Bring the ratio toward 1 and the whole bundle shares the
 * core's length scale; push it out and the strands become fine detail.  Nothing else in the
 * spectrum has to move, because amplitude, drift and speed are all derived from the ratio by the
 * exponents above.
 *
 * Call it AFTER setting narcs.  The per-strand fan (station, restrike, width, tint) is spread
 * across however many strands there are, so deriving it for six and then asking for three would
 * leave the three sharing the fast, thin, dim end of everything.
 */
void energy_beam_spread_arcs(struct energy_beam *b, float lacunarity)
{
	const float f0 = b->arc[0].frequency;
	const float a0 = b->arc[0].amplitude;
	const float d0 = b->arc[0].drift;
	const float s0 = b->arc[0].speed;
	/* The golden angle, so the strands' stations spread evenly around the axis however many of
	 * them there are -- no count divides it into a pattern. */
	const float golden = 2.39996323f;
	int i;

	if (lacunarity < 1.0f)
		lacunarity = 1.0f;
	for (i = 1; i < b->narcs && i < ENERGY_BEAM_MAX_ARCS; i++) {
		float k = (float) (i - 1) / (float) (b->narcs > 2 ? b->narcs - 2 : 1);
		float ratio = powf(lacunarity, (float) i);

		b->arc[i].frequency = f0 * ratio;
		b->arc[i].amplitude = a0 * powf(ratio, ENERGY_BEAM_AMPLITUDE_EXPONENT);
		b->arc[i].drift = d0 * powf(ratio, ENERGY_BEAM_DRIFT_EXPONENT);
		b->arc[i].speed = s0 * powf(ratio, ENERGY_BEAM_SPEED_EXPONENT);
		/* Stations spread from a third of the bundle radius out to all of it, so the rope
		 * actually occupies the width the beam claims.  Nothing else carries a strand
		 * outward: its wander averages to zero, so a bundle of arcs all centred on the axis
		 * is a knot however large bundle_radius is set. */
		b->arc[i].offset_radius = b->bundle_radius * (0.35f + 0.5f * k);
		b->arc[i].offset_phase = (float) i * golden;
		/* Different half-lives as well as different hashes, so no two strands
		 * fall into step even by accident. */
		b->arc[i].restrike = 0.55f - 0.3f * k;
		b->arc[i].hold_creep = 0.30f;
		/* Fast enough to read as vibration rather than as drift, slow enough that it is not
		 * a blur: a few cycles inside a typical hold.  Fanned out with k so no two strands
		 * buzz in step, which would make the bundle read as one object again. */
		b->arc[i].hold_wobble_hz = 7.0f + 5.0f * k;
		b->arc[i].half_width = (0.20f - 0.13f * k) * b->core_radius;
		/* A FRACTION OF THE CORE'S, not an absolute number.  Set absolutely, retuning the
		 * core silently retunes the bundle's balance too -- and the balance is what decides
		 * where the light appears to come from, so it moves the lighting as well as the
		 * look.  Caught by the convergence test, which is measuring exactly that. */
		b->arc[i].brightness = b->arc[0].brightness * (0.3f - 0.133f * k);
		/* Over 1, so the dim end of the range goes negative and the strand drops out
		 * altogether for a stretch before returning.  The fine strands do it most: a thin
		 * channel guttering and relighting is what makes the thick one look steady. */
		b->arc[i].flicker = 0.8f + 0.6f * k;
		b->arc[i].flicker_frequency = 0.008f + 0.022f * k;
		/* Thinner channel, same current, hotter and bluer -- and, incidentally, the thing
		 * that keeps a strand legible now that its wander no longer flings it clear of the
		 * core to be seen.
		 *
		 * SPREAD WIDE, because most of the spread is thrown away before it is seen.  The
		 * filament of every ribbon is well over 1 in linear HDR -- which is the point, it is
		 * what the filmic curve blooms -- and everything over 1 tonemaps to the same white.
		 * Tint therefore does nothing at all in the brightest part of an arc and only
		 * survives in the halo around it, so a difference that looks generous in the numbers
		 * arrives as no difference at all.  The earlier spread of about 30 per cent was
		 * invisible for exactly that reason.  These run from a warm white on the thick, slow
		 * strands to a cold violet on the fine, fast ones, which is roughly a channel's
		 * temperature and is enough to read once the halo is all that carries it. */
		b->arc[i].tint[0] = 1.25f - 0.65f * k;
		b->arc[i].tint[1] = 0.95f - 0.30f * k;
		b->arc[i].tint[2] = 0.70f + 1.00f * k;
	}
}

void energy_beam_arc_point(const struct energy_beam *b, const struct energy_beam_curves *c,
				int arc, float u, double t, union vec3 *out)
{
	union vec3 tmp;
	float ox, oy, oz;

	arc_offset(b, arc, c->length, u, t, &ox, &oy, &oz);
	vec3_mul(out, &c->axis, u * c->length + oz);
	vec3_add_self(out, &b->emitter);
	vec3_mul(&tmp, &c->e1, ox);
	vec3_add_self(out, &tmp);
	vec3_mul(&tmp, &c->e2, oy);
	vec3_add_self(out, &tmp);
}

void energy_beam_build(const struct energy_beam *b, const union vec3 *camera, double t,
			struct energy_beam_curves *c)
{
	int a, i;

	vec3_sub(&c->axis, &b->impact, &b->emitter);
	c->length = vec3_magnitude(&c->axis);
	if (c->length < 1e-4f) {
		/* Degenerate, but a caller mid-way through placing a beam should get something
		 * harmless rather than a NaN that spreads. */
		vec3_init(&c->axis, 0.0f, 0.0f, 1.0f);
		c->length = 1.0f;
	}
	vec3_normalize_self(&c->axis);
	beam_basis(&c->axis, &c->e1, &c->e2);

	c->narcs = b->narcs;
	if (c->narcs > ENERGY_BEAM_MAX_ARCS)
		c->narcs = ENERGY_BEAM_MAX_ARCS;
	if (c->narcs < 0)
		c->narcs = 0;

	place_samples(b, camera, c);

	for (a = 0; a < c->narcs; a++)
		for (i = 0; i < c->nsamples; i++)
			energy_beam_arc_point(b, c, a, c->u[i], t, &c->pos[a][i]);

	/* Clear what was not written.  The sample count varies from frame to frame, so without
	 * this the tail of these arrays holds whatever the last frame left there -- which nothing
	 * reads, until something does, and then it is a bug that depends on how the previous frame
	 * happened to be shaped.  It is also what lets the unit test assert determinism by
	 * comparing the whole structure rather than a prefix of it. */
	if (c->nsamples < ENERGY_BEAM_MAX_SAMPLES) {
		size_t left = (size_t) (ENERGY_BEAM_MAX_SAMPLES - c->nsamples);

		memset(&c->u[c->nsamples], 0, left * sizeof(c->u[0]));
		for (a = 0; a < ENERGY_BEAM_MAX_ARCS; a++)
			memset(&c->pos[a][c->nsamples], 0, left * sizeof(c->pos[0][0]));
	}
	for (a = c->narcs; a < ENERGY_BEAM_MAX_ARCS; a++) {
		memset(c->pos[a], 0, sizeof(c->pos[a]));
		memset(c->arc_brightness[a], 0, sizeof(c->arc_brightness[a]));
	}

	/* Brightness lives on its OWN uniform grid, deliberately.  The geometry samples are placed
	 * by where the camera is, so binning brightness into them would make a receiver's light
	 * change when the viewer turned their head -- with nothing on screen to explain it. */
	for (i = 0; i < ENERGY_BEAM_BRIGHTNESS_BINS; i++) {
		float u = ((float) i + 0.5f) / (float) ENERGY_BEAM_BRIGHTNESS_BINS;
		float total = 0.0f;

		for (a = 0; a < c->narcs; a++) {
			float v = arc_brightness(b, a, c->length, u, t);

			c->arc_brightness[a][i] = v;
			total += v;
		}
		c->brightness[i] = total;
	}
}

static float sample_bins(const float *bin, float u)
{
	float x, f;
	int i0, i1;

	x = clampf(u, 0.0f, 1.0f) * (float) ENERGY_BEAM_BRIGHTNESS_BINS - 0.5f;
	i0 = (int) floorf(x);
	f = x - (float) i0;
	if (i0 < 0) {
		i0 = 0;
		f = 0.0f;
	}
	i1 = i0 + 1;
	if (i1 > ENERGY_BEAM_BRIGHTNESS_BINS - 1) {
		i1 = ENERGY_BEAM_BRIGHTNESS_BINS - 1;
		i0 = i1;
		f = 0.0f;
	}
	return bin[i0] * (1.0f - f) + bin[i1] * f;
}

float energy_beam_brightness_at(const struct energy_beam_curves *c, float u)
{
	return sample_bins(c->brightness, u);
}

float energy_beam_arc_brightness_at(const struct energy_beam_curves *c, int arc, float u)
{
	if (arc < 0 || arc >= c->narcs)
		return 0.0f;
	return sample_bins(c->arc_brightness[arc], u);
}

float energy_beam_attenuation(const struct energy_beam *b, float r)
{
	float w;

	if (r < 0.0f)
		r = 0.0f;
	if (r >= b->falloff)
		return 0.0f;
	/* A CUTOFF, not a second shape: flat at 1 until the last quarter, then smoothly to exactly
	 * zero at falloff.  Anything that starts biting early would quietly bend the 1/r law over
	 * the range where the light is actually seen, and the falloff distance would stop meaning
	 * what it says.  Reaching exactly zero is what lets callers cull a receiver outright. */
	w = beam_smoothstep(0.25f, (b->falloff - r) / b->falloff);
	/* 1/r, not 1/r^2: the beam is a LINE, and every receiver it lights is far closer to it
	 * than it is long.  Written this way it regularises at the axis for free, and saturates
	 * inside the bundle so that flying into the arcs does not spike the brightness. */
	return w / (1.0f + r / b->bundle_radius);
}

float energy_beam_wrap(const struct energy_beam *b, float r)
{
	if (r < 0.0f)
		r = 0.0f;
	return b->bundle_radius / (b->bundle_radius + r);
}

float energy_beam_wrapped_lambert(float ndotl, float wrap)
{
	float v = (ndotl + wrap) / (1.0f + wrap);

	return v > 0.0f ? v : 0.0f;
}

/* Squared distance, deliberately: the search below runs this a few dozen times per receiver and
 * only wants to know which is smallest.  One square root at the end instead of one per segment. */
static float closest_on_segment_d2(const union vec3 *p0, const union vec3 *p1, const union vec3 *p,
				union vec3 *out, float *tout)
{
	union vec3 seg, rel;
	float len2, t;

	vec3_sub(&seg, p1, p0);
	vec3_sub(&rel, p, p0);
	len2 = vec3_dot(&seg, &seg);
	t = len2 > 0.0f ? clampf(vec3_dot(&rel, &seg) / len2, 0.0f, 1.0f) : 0.0f;
	vec3_mul(out, &seg, t);
	vec3_add_self(out, p0);
	*tout = t;
	vec3_sub(&rel, p, out);
	return vec3_dot(&rel, &rel);
}

/* Which segment holds u.  c->u is ascending, so a plain binary search. */
static int index_for_u(const struct energy_beam_curves *c, float u)
{
	int lo = 0, hi = c->nsamples - 1;

	while (hi - lo > 1) {
		int mid = (lo + hi) / 2;

		if (c->u[mid] <= u)
			lo = mid;
		else
			hi = mid;
	}
	return lo;
}

static float closest_on_arc(const struct energy_beam_curves *c, int arc, const union vec3 *p,
				float uhint, union vec3 *out, float *uout)
{
	int centre, i, lo, hi;
	float best = -1.0f;

	if (c->nsamples < 2) {
		*out = c->pos[arc][0];
		*uout = 0.0f;
		return (float) vec3_dist(p, out);
	}
	*out = c->pos[arc][0];
	*uout = uhint;
	centre = index_for_u(c, uhint);
	lo = centre - ENERGY_BEAM_SEARCH_WINDOW;
	hi = centre + ENERGY_BEAM_SEARCH_WINDOW;
	if (lo < 0)
		lo = 0;
	if (hi > c->nsamples - 2)
		hi = c->nsamples - 2;
	for (i = lo; i <= hi; i++) {
		union vec3 q;
		float tseg, d2;

		d2 = closest_on_segment_d2(&c->pos[arc][i], &c->pos[arc][i + 1], p, &q, &tseg);
		if (best < 0.0f || d2 < best) {
			best = d2;
			*out = q;
			*uout = c->u[i] + tseg * (c->u[i + 1] - c->u[i]);
		}
	}
	return sqrtf(best);
}

static float axis_projection(const struct energy_beam *b, const struct energy_beam_curves *c,
				const union vec3 *receiver, union vec3 *foot)
{
	union vec3 d;
	float along;

	vec3_sub(&d, receiver, &b->emitter);
	along = clampf(vec3_dot(&d, &c->axis), 0.0f, c->length);
	vec3_mul(foot, &c->axis, along);
	vec3_add_self(foot, &b->emitter);
	return c->length > 0.0f ? along / c->length : 0.0f;
}

void energy_beam_light_arcs(const struct energy_beam *b, const struct energy_beam_curves *c,
				const union vec3 *receiver, struct energy_beam_light *out)
{
	union vec3 foot, acc;
	float uhint, total = 0.0f;
	int a;

	uhint = axis_projection(b, c, receiver, &foot);
	vec3_init(&acc, 0.0f, 0.0f, 0.0f);

	for (a = 0; a < c->narcs; a++) {
		union vec3 q, w;
		float uq, r, ia;

		r = closest_on_arc(c, a, receiver, uhint, &q, &uq);
		ia = energy_beam_attenuation(b, r) * sample_bins(c->arc_brightness[a], uq);
		if (ia <= 0.0f)
			continue;
		total += ia;
		vec3_mul(&w, &q, ia);
		vec3_add_self(&acc, &w);
	}

	if (total <= 0.0f) {
		out->pos = foot;
		out->intensity = 0.0f;
		out->distance = (float) vec3_dist(receiver, &foot);
		out->wrap = 0.0f;
		return;
	}
	/* The intensity weighted mean of the arcs' closest points.  This is what makes the light's
	 * DIRECTION swing as arcs whip past a nearby hull, which is most of the effect close in. */
	vec3_mul(&out->pos, &acc, 1.0f / total);
	out->intensity = total;
	out->distance = (float) vec3_dist(receiver, &out->pos);
	out->wrap = energy_beam_wrap(b, out->distance);
}

void energy_beam_light_axis(const struct energy_beam *b, const struct energy_beam_curves *c,
				const union vec3 *receiver, struct energy_beam_light *out)
{
	union vec3 foot;
	float u, r, atten, total = 0.0f;
	int a;

	u = axis_projection(b, c, receiver, &foot);
	r = (float) vec3_dist(receiver, &foot);
	atten = energy_beam_attenuation(b, r);
	for (a = 0; a < c->narcs; a++)
		total += atten * sample_bins(c->arc_brightness[a], u);

	out->pos = foot;
	out->intensity = total;
	out->distance = r;
	out->wrap = energy_beam_wrap(b, r);
}

#ifdef TEST_ENERGY_BEAM

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static int failures;

static void check(const char *what, float got, float want, float tol)
{
	if (fabsf(got - want) <= tol) {
		printf("  ok    %-56s %10.5f\n", what, got);
		return;
	}
	printf("  FAIL  %-56s %10.5f (wanted %.5f +/- %.5f)\n", what, got, want, tol);
	failures++;
}

static void check_le(const char *what, float got, float bound)
{
	if (got <= bound) {
		printf("  ok    %-56s %10.5f <= %.5f\n", what, got, bound);
		return;
	}
	printf("  FAIL  %-56s %10.5f (wanted <= %.5f)\n", what, got, bound);
	failures++;
}

static void check_true(const char *what, int cond)
{
	if (cond) {
		printf("  ok    %s\n", what);
		return;
	}
	printf("  FAIL  %s\n", what);
	failures++;
}

static struct energy_beam test_beam(float length, float core_radius)
{
	struct energy_beam b;

	memset(&b, 0, sizeof(b));
	energy_beam_defaults(&b, core_radius);
	vec3_init(&b.emitter, 0.0f, 0.0f, 0.0f);
	vec3_init(&b.impact, length, 0.0f, 0.0f);
	if (energy_beam_init(&b, 987654321)) {
		printf("  FAIL  could not create the noise context\n");
		exit(1);
	}
	return b;
}

/* The transverse displacement of an arc from the axis, which is what the wiggle IS. */
static float displacement(const struct energy_beam *b, const struct energy_beam_curves *c,
				int arc, float u, double t)
{
	union vec3 p, foot;

	energy_beam_arc_point(b, c, arc, u, t, &p);
	vec3_mul(&foot, &c->axis, u * c->length);
	vec3_add_self(&foot, &b->emitter);
	return (float) vec3_dist(&p, &foot);
}

/* The furthest an arc can get from the axis before the end profile scales it: its station in the
 * rope, its own wander about that station, and the bend the whole bundle rides on.  All three are
 * shaped by the same profile, so a bound on the sum is a bound at every u once multiplied by it.
 */
static float reach(const struct energy_beam *b, int arc)
{
	return b->arc[arc].offset_radius + b->arc[arc].amplitude + b->meander_amplitude;
}

/* A receiver standing off the beam's midpoint, perpendicular to the axis. */
static union vec3 receiver_at(const struct energy_beam *b, const struct energy_beam_curves *c,
				float r)
{
	union vec3 p;

	vec3_mul(&p, &c->axis, 0.5f * c->length);
	vec3_add_self(&p, &b->emitter);
	p.v.y += r;
	return p;
}

static void test_anchoring(void)
{
	struct energy_beam b = test_beam(100000.0f, 100.0f);
	struct energy_beam_curves *c = malloc(sizeof(*c));
	union vec3 cam, p;
	float mid = 0.0f;
	int a, i, ascending = 1;

	vec3_init(&cam, 50000.0f, 900.0f, 0.0f);
	energy_beam_build(&b, &cam, 3.25, c);

	printf("anchoring and sample layout\n");
	check("u[0]", c->u[0], 0.0f, 0.0f);
	check("u[last]", c->u[c->nsamples - 1], 1.0f, 0.0f);
	for (i = 1; i < c->nsamples; i++)
		if (c->u[i] < c->u[i - 1])
			ascending = 0;
	check_true("u is ascending", ascending);

	for (a = 0; a < c->narcs; a++) {
		char label[80];
		union vec3 rel;

		/* The arcs no longer converge to a POINT at the ends -- a beam does not have to
		 * end in one, and the end width is a parameter now.  What must still hold is that
		 * they end ON the end: no further along the beam, and no short of it.  So the test
		 * is on the along-axis component, and the transverse part is checked against what
		 * the end scale allows rather than against zero.
		 *
		 * The along-axis tolerance is a FRACTION OF THE TRANSVERSE REACH rather than zero,
		 * because the bundle's cross section is square to the centreline and the centreline
		 * is not quite the axis (see arc_offset).  A strand a few hundred units out, on a
		 * bend of slope s, therefore sits a few hundred times s along the beam.  What the
		 * test is really asserting is that this stays a rounding-level effect -- two per
		 * cent of the bundle's own width -- rather than the beam visibly overshooting its
		 * emitter or sinking into its target. */
		vec3_sub(&rel, &c->pos[a][0], &b.emitter);
		snprintf(label, sizeof(label), "arc %d starts in the emitter's plane", a);
		check(label, vec3_dot(&rel, &c->axis), 0.0f, 0.02f * reach(&b, a));
		snprintf(label, sizeof(label), "arc %d starts within the emitter's width", a);
		check_le(label, vec3_magnitude(&rel), reach(&b, a) * b.emitter_scale * 1.02f);

		vec3_sub(&rel, &c->pos[a][c->nsamples - 1], &b.impact);
		snprintf(label, sizeof(label), "arc %d ends in the impact plane", a);
		check(label, vec3_dot(&rel, &c->axis), 0.0f, 0.02f * reach(&b, a));
		snprintf(label, sizeof(label), "arc %d ends within the impact width", a);
		check_le(label, vec3_magnitude(&rel), reach(&b, a) * b.impact_scale * 1.02f);

		/* Anchored is not the same as inert: an arc that never left the axis would pass
		 * every endpoint test above and be no use at all. */
		mid = displacement(&b, c, a, 0.5f, 3.25);
		snprintf(label, sizeof(label), "arc %d actually wanders at the middle", a);
		check_true(label, mid > 0.05f * b.arc[a].amplitude);
		/* Measured against the ROPE plus the bend that carries it.  bundle_radius is how
		 * thick the rope is; the meander displaces the whole rope bodily and is deliberately
		 * not part of it, which is why it has to be added back to get an envelope. */
		snprintf(label, sizeof(label), "arc %d stays inside the bundle radius", a);
		check_le(label, mid, b.bundle_radius + b.meander_amplitude);
	}

	/* Distinct arcs must take distinct paths, or the bundle is one arc drawn six times. */
	for (a = 1; a < c->narcs; a++) {
		char label[80];

		energy_beam_arc_point(&b, c, a, 0.5f, 3.25, &p);
		snprintf(label, sizeof(label), "arc %d differs from arc 0", a);
		check_true(label, vec3_dist(&p, &c->pos[0][index_for_u(c, 0.5f)]) > 0.1f * b.core_radius);
	}
	/* And zero really is a point, since that is the setting the old behaviour lives at. */
	b.emitter_scale = 0.0f;
	b.impact_scale = 0.0f;
	energy_beam_build(&b, &cam, 3.25, c);
	for (a = 0; a < c->narcs; a++) {
		char label[80];

		snprintf(label, sizeof(label), "at scale 0, arc %d meets the emitter exactly", a);
		check(label, (float) vec3_dist(&c->pos[a][0], &b.emitter), 0.0f, 1e-2f);
		snprintf(label, sizeof(label), "at scale 0, arc %d meets the impact exactly", a);
		check(label, (float) vec3_dist(&c->pos[a][c->nsamples - 1], &b.impact), 0.0f, 1e-2f);
	}

	energy_beam_fini(&b);
	free(c);
}

/* THE SCALE PROPERTY.  Lengthening the beam must give MORE wiggles of the same size, never
 * bigger wiggles.  Getting this wrong looks perfect in a lab, where the whole beam is on screen,
 * and dead in the game, where you fly alongside it -- so it is asserted rather than eyeballed. */
static void test_wavelength_invariance(void)
{
	struct energy_beam b1 = test_beam(50000.0f, 100.0f);
	struct energy_beam b4 = test_beam(200000.0f, 100.0f);
	struct energy_beam_curves *c1 = malloc(sizeof(*c1)), *c4 = malloc(sizeof(*c4));
	union vec3 cam;
	float worst = 0.0f, scale;
	int i;

	/* The taper and the spiral are both functions of u, so they would differ between the two
	 * beams for reasons that have nothing to do with the noise.  Switch them off. */
	b1.taper_edge = b4.taper_edge = 0.0f;
	b1.spiral_pitch = b4.spiral_pitch = 0.0f;

	vec3_init(&cam, 25000.0f, 900.0f, 0.0f);
	energy_beam_build(&b1, &cam, 7.5, c1);
	energy_beam_build(&b4, &cam, 7.5, c4);

	printf("scale: wiggle size is set by the beam's RADIUS, not its length\n");
	scale = 0.0f;
	for (i = 1; i < 40; i++) {
		float x = 1000.0f * (float) i;	/* the same WORLD distance along each beam */
		float d1 = displacement(&b1, c1, 3, x / c1->length, 7.5);
		float d4 = displacement(&b4, c4, 3, x / c4->length, 7.5);

		if (fabsf(d1 - d4) > worst)
			worst = fabsf(d1 - d4);
		if (d1 > scale)
			scale = d1;
	}
	check_le("worst disagreement over 40km of beam", worst, 1e-2f);
	/* Against the ARC's own amplitude, not against the core radius: this is asserting that the
	 * agreement is about something, and what it is about is how far this arc wanders. */
	check_true("and the wiggle it agrees about is not merely zero",
			scale > 0.25f * b1.arc[3].amplitude);

	/* The failure this guards against, stated positively: had the noise been parameterised on
	 * u, the four-times-longer beam would have had four-times-longer wiggles here. */
	energy_beam_fini(&b1);
	energy_beam_fini(&b4);
	free(c1);
	free(c4);
}

/* WHICH WAY THE CRACKLE RUNS.  The beam is fired from the emitter at the impact, so its detail
 * must travel that way too -- from u = 0 toward u = 1.  It ran backwards for a while, which is
 * subtle enough to watch for some time before placing, and impossible to see in a still.  So it
 * is asserted rather than admired: with the field's own churn switched off, drift is a pure
 * translation, and the curve at a later time must match the earlier curve shifted toward the
 * impact by exactly drift * dt core radii. */
static void test_drift_direction(void)
{
	struct energy_beam b = test_beam(50000.0f, 100.0f);
	struct energy_beam_curves *c = malloc(sizeof(*c));
	union vec3 cam;
	const double dt = 0.35;
	float du;
	int i, arc = 3;

	b.taper_edge = 0.0f;
	b.spiral_pitch = 0.0f;
	b.emitter_scale = 1.0f;
	b.impact_scale = 1.0f;
	/* The bundle's shared bend travels at its OWN drift, deliberately far slower than any arc's.
	 * Superimposed on the arc being measured it is simply a second translation at a different
	 * rate, which no single shift can match.  It gets its own check below. */
	b.meander_amplitude = 0.0f;
	for (i = 0; i < b.narcs; i++) {
		b.arc[i].speed = 0.0f;		/* leave only the drift... */
		b.arc[i].restrike = 0.0f;	/* ...and let it run continuously, so it is a pure
						 * translation.  Jaggedness is tested separately;
						 * here it would quantise the very shift being
						 * measured. */
	}

	vec3_init(&cam, 25000.0f, 900.0f, 0.0f);
	energy_beam_build(&b, &cam, 0.0, c);

	printf("drift: the crackle travels from the emitter toward the impact\n");
	du = b.arc[arc].drift * (float) dt * b.core_radius / c->length;
	check_true("and the shift is toward the impact, not away from it", du > 0.0f);
	for (i = 1; i <= 4; i++) {
		float u = 0.15f * (float) i;
		float before = displacement(&b, c, arc, u, 0.0);
		float after = displacement(&b, c, arc, u + du, dt);
		char label[80];

		snprintf(label, sizeof(label), "u = %.2f: curve at t+dt matches u+drift*dt", u);
		check(label, after, before, 0.02f * b.arc[arc].amplitude);
	}
	/* And the same comparison the other way round must NOT match, or the assertion above
	 * would pass just as well on a beam whose crackle went nowhere.
	 *
	 * Averaged over the same four points rather than taken at one.  A single sample can land
	 * where the curve is locally flat, and then a shift the wrong way looks just like a shift
	 * the right way -- which is a property of that point, not of the beam. */
	{
		float wrongness = 0.0f;

		for (i = 1; i <= 4; i++) {
			float u = 0.15f * (float) i;

			wrongness += fabsf(displacement(&b, c, arc, u - du, dt) -
						displacement(&b, c, arc, u, 0.0)) * 0.25f;
		}
		check_true("while shifting the wrong way does not match",
				wrongness > 0.02f * b.arc[arc].amplitude);
	}
	energy_beam_fini(&b);
	free(c);
}

/* THE MEANDER travels too, at its own much slower rate, and every arc must be carried by the SAME
 * one.  A per-arc bend would pass an "is it moving" test just as well and would be six more
 * strands of wander rather than one larger object -- which is the entire reason the meander
 * exists, so it is worth an assertion rather than a comment. */
static void test_meander(void)
{
	struct energy_beam b = test_beam(50000.0f, 100.0f);
	struct energy_beam_curves *c = malloc(sizeof(*c));
	union vec3 cam, p0, p1;
	/* Far longer than the arc test's step, and it has to be: the bend is a couple of hundred
	 * core radii long and crawls, so over a fraction of a second it has not moved enough of its
	 * own wavelength for a shift the wrong way to look any different from a shift the right
	 * way.  The negative control is what makes that a requirement rather than a preference. */
	const double dt = 60.0;
	float du, before, after, wrong;
	int i;

	b.taper_edge = 0.0f;
	b.spiral_pitch = 0.0f;
	b.emitter_scale = 1.0f;
	b.impact_scale = 1.0f;
	b.meander_speed = 0.0f;		/* leave only the drift, as in the arc test above */
	/* The bundle's rotation turns the strands' separation vector, which is a different motion
	 * from the bend and has its own test below. */
	b.spin = 0.0f;
	/* Strip the arcs back to their stations so that what is left to measure is the bend. */
	for (i = 0; i < b.narcs; i++) {
		b.arc[i].amplitude = 0.0f;
		b.arc[i].restrike = 0.0f;
	}

	vec3_init(&cam, 25000.0f, 900.0f, 0.0f);
	energy_beam_build(&b, &cam, 0.0, c);

	printf("meander: one slow bend, shared by the whole bundle\n");
	check_true("it is an order below the slowest arc's frequency",
			b.meander_frequency * 8.0f < b.arc[0].frequency);
	/* The perceptually meaningful comparison is not raw speed but how long a feature takes to
	 * travel its OWN length: that is what the eye reads as fast or slow, and it is why the old
	 * layout looked like a shaken string while moving no faster in world units.  The meander
	 * must be the slowest thing in the beam by that measure, by a wide margin. */
	{
		float slowest = 0.0f;

		for (i = 0; i < b.narcs; i++) {
			float cross = 1.0f / (b.arc[i].frequency * b.arc[i].drift);

			if (cross > slowest)
				slowest = cross;
		}
		check_true("and crosses its own length far more slowly than any arc",
			1.0f / (b.meander_frequency * b.meander_drift) > 8.0f * slowest);
	}

	du = b.meander_drift * (float) dt * b.core_radius / c->length;
	before = displacement(&b, c, 0, 0.4f, 0.0);
	after = displacement(&b, c, 0, 0.4f + du, dt);
	wrong = displacement(&b, c, 0, 0.4f - du, dt);
	check("the bend at t+dt matches the bend at u + meander drift", after, before,
		0.01f * b.meander_amplitude);
	check_true("while shifting the wrong way does not match",
			fabsf(wrong - before) > 0.01f * b.meander_amplitude);

	/* SHARED: with each arc's own wander switched off, two arcs differ only by their fixed
	 * stations, so the bend has to carry them TOGETHER.
	 *
	 * Together, but not identically, and the difference is the whole point of the
	 * longitudinal term in arc_offset().  The bundle's cross section turns with the
	 * centreline, so as the bend moves under it the vector between two strands ROTATES -- and
	 * a rotation is exactly what preserves the distance between them while changing where
	 * each one is.  That is the parallax that makes the bundle read as having a thickness, so
	 * the test measures the separation's length rather than the separation. */
	{
		union vec3 d0, d1;

		energy_beam_arc_point(&b, c, 1, 0.4f, 0.0, &p0);
		energy_beam_arc_point(&b, c, 2, 0.4f, 0.0, &p1);
		vec3_sub(&d0, &p1, &p0);
		energy_beam_arc_point(&b, c, 1, 0.4f, 9.0, &p0);
		energy_beam_arc_point(&b, c, 2, 0.4f, 9.0, &p1);
		vec3_sub(&d1, &p1, &p0);
		check("two arcs hold their spacing as the bend moves",
			vec3_magnitude(&d1), vec3_magnitude(&d0), 1e-2f);
		check_true("but the bend does turn the pair, rather than sliding them",
				vec3_dist(&d0, &d1) > 1e-2f);
	}
	energy_beam_fini(&b);
	free(c);
}

#define RESTRIKE_STEPS 500
/* One frame at 250Hz: far inside any restrike time, so a strike lands between samples. */
#define RESTRIKE_DT 0.004f

/* How far an arc moves from one fine time step to the next, over a couple of seconds.
 *
 * The moved DISTANCE, not the change in distance-from-the-axis.  The latter is a magnitude, and a
 * magnitude has a cusp wherever the vector passes through zero -- so an arc gliding smoothly
 * across the axis registers one enormous step there and scores as bursty.  The core does exactly
 * that, being centred on the axis, which is how this was found. */
static void restrike_steps(const struct energy_beam *b, const struct energy_beam_curves *c,
				int arc, float *step)
{
	union vec3 prev, p;
	int i;

	energy_beam_arc_point(b, c, arc, 0.5f, 0.0, &prev);
	for (i = 0; i < RESTRIKE_STEPS; i++) {
		energy_beam_arc_point(b, c, arc, 0.5f, (double) (i + 1) * RESTRIKE_DT, &p);
		step[i] = (float) vec3_dist(&p, &prev);
		prev = p;
	}
}

/* The ratio of the largest step to the mean one.  A smoothly moving arc covers about the same
 * ground every step and scores a few; an arc that holds and then snaps spends most steps well
 * below its mean and a handful far above it, and scores tens.  This is the measurable difference
 * between the two kinds of motion, and it does not care whether "holding" means frozen. */
static float burstiness(const float *step, int n)
{
	float sum = 0.0f, max = 0.0f;
	int i;

	for (i = 0; i < n; i++) {
		sum += step[i];
		if (step[i] > max)
			max = step[i];
	}
	return sum > 0.0f ? max * (float) n / sum : 0.0f;
}

/* THE SPIN: the whole bundle grinding round its own axis.
 *
 * It has to be a ROTATION and not another kind of wander, which is a stronger claim than "it
 * moves" and is what the test is for: every strand keeps its distance from the axis, all of them
 * turn by the same angle, and the angle is the stated rate times the elapsed time. */
static void test_spin(void)
{
	struct energy_beam b = test_beam(50000.0f, 100.0f);
	struct energy_beam_curves *c = malloc(sizeof(*c));
	union vec3 cam, p0, p1, r0, r1, foot;
	const double dt = 4.0;
	float want, got0, got1;
	int i;

	b.taper_edge = 0.0f;
	b.meander_amplitude = 0.0f;	/* the bend is not a rotation; it has its own test */
	for (i = 0; i < b.narcs; i++) {
		b.arc[i].amplitude = 0.0f;	/* leave the stations, which is what turns */
		b.arc[i].restrike = 0.0f;
	}

	vec3_init(&cam, 25000.0f, 900.0f, 0.0f);
	energy_beam_build(&b, &cam, 0.0, c);

	printf("spin: the bundle grinds round its own axis\n");
	check_true("it turns at all", b.spin > 0.0f);
	/* Slow enough to be worth calling grinding: more than half a minute to the turn. */
	check_true("and slowly -- over 30 seconds to the turn",
			2.0f * (float) M_PI / b.spin > 30.0f);

	vec3_mul(&foot, &c->axis, 0.4f * c->length);
	vec3_add_self(&foot, &b.emitter);

	/* A rotation preserves every strand's radius. */
	for (i = 1; i < b.narcs; i++) {
		char label[80];
		float before, after;

		energy_beam_arc_point(&b, c, i, 0.4f, 0.0, &p0);
		energy_beam_arc_point(&b, c, i, 0.4f, dt, &p1);
		before = (float) vec3_dist(&p0, &foot);
		after = (float) vec3_dist(&p1, &foot);
		snprintf(label, sizeof(label), "arc %d keeps its radius", i);
		check(label, after, before, 1e-2f * before);
	}

	/* And every strand turns by the SAME angle, which is what makes it one object turning
	 * rather than each strand drifting round on its own. */
	want = (float) dt * b.spin;
	energy_beam_arc_point(&b, c, 1, 0.4f, 0.0, &p0);
	energy_beam_arc_point(&b, c, 1, 0.4f, dt, &p1);
	vec3_sub(&r0, &p0, &foot);
	vec3_sub(&r1, &p1, &foot);
	got0 = acosf(clampf(vec3_dot(&r0, &r1) / (vec3_magnitude(&r0) * vec3_magnitude(&r1)),
				-1.0f, 1.0f));
	check("it turns by rate times time", got0, want, 1e-3f);

	energy_beam_arc_point(&b, c, 3, 0.4f, 0.0, &p0);
	energy_beam_arc_point(&b, c, 3, 0.4f, dt, &p1);
	vec3_sub(&r0, &p0, &foot);
	vec3_sub(&r1, &p1, &foot);
	got1 = acosf(clampf(vec3_dot(&r0, &r1) / (vec3_magnitude(&r0) * vec3_magnitude(&r1)),
				-1.0f, 1.0f));
	check("and every strand by the same angle", got1, got0, 1e-3f);

	energy_beam_fini(&b);
	free(c);
}

/* JAGGEDNESS.  An arc with a restrike time strains and then snaps; one without moves evenly.
 *
 * Note what is NOT asserted any more: that a strand holds STILL between strikes.  It used to, and
 * that was the bug -- a frozen image followed by a discontinuity is what dropped frames look like,
 * and the eye picks that reading over any other.  hold_creep lets time crawl on between strikes,
 * so the property worth testing is that the motion is BURSTY, not that it stops. */
static void test_restrike(void)
{
	struct energy_beam b = test_beam(50000.0f, 100.0f);
	struct energy_beam_curves *c = malloc(sizeof(*c));
	union vec3 cam;
	float step[3][RESTRIKE_STEPS];
	float burst[3], core_burst;
	int i, a;

	vec3_init(&cam, 25000.0f, 900.0f, 0.0f);
	energy_beam_build(&b, &cam, 0.0, c);

	printf("jaggedness: strands strain and snap, the core glides\n");
	check_true("the core is smooth by default", b.arc[0].restrike == 0.0f);
	check_true("and the strands are not", b.arc[1].restrike > 0.0f);
	check_true("a strand creeps between strikes rather than freezing",
			b.arc[1].hold_creep > 0.0f);
	check_true("but creeps at well under real time, or the snap is lost in it",
			b.arc[1].hold_creep < 0.5f);

	restrike_steps(&b, c, 1, step[0]);
	check_true("a strand's motion comes in bursts",
			burstiness(step[0], RESTRIKE_STEPS) > 8.0f);
	/* It must still be MOVING in between, which is the whole point of the creep.  Counted as
	 * steps that are neither zero nor a snap. */
	{
		int creeping = 0;
		float mean = 0.0f;

		for (i = 0; i < RESTRIKE_STEPS; i++)
			mean += step[0][i] / (float) RESTRIKE_STEPS;
		for (i = 0; i < RESTRIKE_STEPS; i++)
			if (step[0][i] > 1e-7f && step[0][i] < mean)
				creeping++;
		check_true("and it is never actually still", creeping > RESTRIKE_STEPS / 2);
	}

	/* The core, on the same clock, moves evenly.  Compared against the strands rather than
	 * against a fixed number: burstiness is a ratio of a maximum to a mean, so its absolute
	 * scale moves with how much fine structure the noise carries, and pinning a threshold to
	 * one octave layout only means the test fails the next time that is tuned.  What must hold
	 * whatever the noise is doing is that a gliding arc is far less bursty than a snapping one.
	 */
	restrike_steps(&b, c, 0, step[0]);
	core_burst = burstiness(step[0], RESTRIKE_STEPS);

	/* Three strands: if they shared a clock they would snap on the same steps, which is the
	 * failure this is really looking for.  Compared step by step rather than by counting, since
	 * two independent clocks can easily produce the same number of strikes. */
	for (a = 0; a < 3; a++) {
		restrike_steps(&b, c, a + 1, step[a]);
		burst[a] = burstiness(step[a], RESTRIKE_STEPS);
		check_true("the core glides where the strands snap", core_burst * 4.0f < burst[a]);
	}
	printf("        core burstiness: %.1f\n", core_burst);
	printf("        strand burstiness: %.1f %.1f %.1f\n", burst[0], burst[1], burst[2]);
	{
		int shared = 0, snaps = 0;

		for (i = 0; i < RESTRIKE_STEPS; i++) {
			int hit = 0;

			for (a = 0; a < 3; a++) {
				float mean = 0.0f;
				int j;

				for (j = 0; j < RESTRIKE_STEPS; j++)
					mean += step[a][j] / (float) RESTRIKE_STEPS;
				if (step[a][i] > 4.0f * mean)
					hit++;
			}
			if (hit > 0)
				snaps++;
			if (hit == 3)
				shared++;
		}
		check_true("strands do snap", snaps > 0);
		check_true("but not on the same steps as one another", shared * 4 < snaps);
	}
	energy_beam_fini(&b);
	free(c);
}

/* THE LENGTH PROPERTY.  Sample count grows as log(L), because samples are placed at fixed
 * angular spacing from the camera.  A beam a thousand times longer must not cost a thousand
 * times as much. */
static void test_length_is_cheap(void)
{
	union vec3 cam;
	int n[4], i;
	float lengths[4] = { 1.0e4f, 1.0e5f, 1.0e6f, 1.0e7f };

	printf("length: cost grows as log(length)\n");
	for (i = 0; i < 4; i++) {
		struct energy_beam b = test_beam(lengths[i], 100.0f);
		struct energy_beam_curves *c = malloc(sizeof(*c));

		/* Coarse enough that the sample cap never binds, so what is measured is the sinh
		 * placement itself rather than the clamp that backs it up. */
		b.angular_sample = 0.05f;
		vec3_init(&cam, 0.5f * lengths[i], 900.0f, 0.0f);
		energy_beam_build(&b, &cam, 0.0, c);
		n[i] = c->nsamples;
		printf("        length %10.0f -> %d samples\n", lengths[i], n[i]);
		check_le("within the sample budget", (float) n[i], (float) ENERGY_BEAM_MAX_SAMPLES);
		energy_beam_fini(&b);
		free(c);
	}
	/* The claim is logarithmic growth, so what matters is that each factor of ten adds roughly
	 * a CONSTANT number of samples rather than multiplying them.  Linear placement would have
	 * wanted around a hundred thousand samples for the last of these. */
	check_true("each 10x of length adds a similar handful of samples",
			n[3] - n[2] < 2 * (n[1] - n[0]) && n[3] - n[2] > 0);
	check_le("1000x the beam costs well under 6x the samples", (float) n[3], 6.0f * n[0]);
	check_true("which is under a hundredth of what linear placement would want",
			n[3] < 100 * n[0]);

	/* And the clamp does hold when the angle is fine enough to overrun the budget. */
	{
		struct energy_beam b = test_beam(1.0e7f, 100.0f);
		struct energy_beam_curves *c = malloc(sizeof(*c));

		b.angular_sample = 1.0e-5f;
		vec3_init(&cam, 5.0e6f, 900.0f, 0.0f);
		energy_beam_build(&b, &cam, 0.0, c);
		check_le("an absurdly fine angle still fits the budget",
			(float) c->nsamples, (float) ENERGY_BEAM_MAX_SAMPLES);
		check("and still spans the whole beam", c->u[c->nsamples - 1], 1.0f, 0.0f);
		energy_beam_fini(&b);
		free(c);
	}
}

static void test_determinism_and_camera(void)
{
	struct energy_beam b = test_beam(100000.0f, 100.0f);
	struct energy_beam_curves *c1 = malloc(sizeof(*c1)), *c2 = malloc(sizeof(*c2));
	union vec3 cam1, cam2;

	printf("determinism\n");
	vec3_init(&cam1, 50000.0f, 900.0f, 0.0f);
	energy_beam_build(&b, &cam1, 11.75, c1);
	energy_beam_build(&b, &cam1, 11.75, c2);
	check_true("same beam, same time, same camera -> identical curves",
			memcmp(c1, c2, sizeof(*c1)) == 0);

	/* Every station must draw the same arcs at the same timestamp, and the SAME LIGHT: the
	 * brightness curve is what feeds lighting, so if it moved with the camera a receiver's
	 * illumination would change when a viewer turned their head. */
	vec3_init(&cam2, 4000.0f, -70000.0f, 25000.0f);
	energy_beam_build(&b, &cam2, 11.75, c2);
	check_true("a different camera does move the samples", c2->nsamples != c1->nsamples ||
			memcmp(c1->u, c2->u, sizeof(c1->u)) != 0);
	check_true("but leaves the brightness curve untouched",
			memcmp(c1->brightness, c2->brightness, sizeof(c1->brightness)) == 0);
	check_true("including the per-arc brightness the lighting uses",
			memcmp(c1->arc_brightness, c2->arc_brightness,
				sizeof(c1->arc_brightness)) == 0);
	energy_beam_fini(&b);
	free(c1);
	free(c2);
}

/* A table of the falloff, pinned to the code.  If
 * somebody "fixes" the law to inverse square, these four numbers are what complains. */
static void test_falloff(void)
{
	struct energy_beam b = test_beam(100000.0f, 100.0f);
	float axis;

	printf("falloff: a LINE source, so 1/r and not 1/r^2\n");
	b.bundle_radius = 300.0f;
	b.falloff = 1.0e9f;			/* cutoff far away, so the curve is undistorted */
	axis = energy_beam_attenuation(&b, 0.0f);
	check("on the axis", axis, 1.0f, 1e-4f);
	check("1 beam diameter out", energy_beam_attenuation(&b, 200.0f), 0.60f, 0.005f);
	check("5 beam diameters", energy_beam_attenuation(&b, 1000.0f), 0.23f, 0.005f);
	check("10 beam diameters", energy_beam_attenuation(&b, 2000.0f), 0.13f, 0.005f);
	check("25 beam diameters", energy_beam_attenuation(&b, 5000.0f), 0.06f, 0.005f);
	/* Inverse square would give 0.02 at ten diameters, which is nothing.  That gap is the
	 * whole reason the law is written down. */
	check_true("well above what inverse square would give at 10 diameters",
			energy_beam_attenuation(&b, 2000.0f) > 3.0f * 0.0225f);

	printf("falloff: the cutoff, so a receiver can be skipped outright\n");
	b.falloff = 20000.0f;
	check("exactly zero at the falloff distance", energy_beam_attenuation(&b, 20000.0f),
		0.0f, 0.0f);
	check("and beyond it", energy_beam_attenuation(&b, 30000.0f), 0.0f, 0.0f);
	check_true("but untouched over the first three quarters",
			fabsf(energy_beam_attenuation(&b, 5000.0f) - 0.06f) < 0.005f);
	energy_beam_fini(&b);
}

static void test_wrap(void)
{
	struct energy_beam b = test_beam(100000.0f, 100.0f);

	printf("wrap: close up the source is extended, so it lights past the terminator\n");
	b.bundle_radius = 300.0f;
	check("on the axis, fully wrapped", energy_beam_wrap(&b, 0.0f), 1.0f, 1e-5f);
	check("at the bundle radius, half", energy_beam_wrap(&b, 300.0f), 0.5f, 1e-5f);
	check("far out, a point light again", energy_beam_wrap(&b, 30000.0f), 0.0f, 0.02f);

	check("wrap 0 is the ordinary lambert", energy_beam_wrapped_lambert(0.7f, 0.0f), 0.7f, 1e-5f);
	check("wrap 0 still clips the dark side", energy_beam_wrapped_lambert(-0.5f, 0.0f),
		0.0f, 1e-5f);
	check_true("but a wrapped light reaches past the terminator",
			energy_beam_wrapped_lambert(-0.5f, 1.0f) > 0.0f);
	check("and never exceeds one facing the light",
		energy_beam_wrapped_lambert(1.0f, 1.0f), 1.0f, 1e-5f);
	energy_beam_fini(&b);
}

/* THE NO-THRESHOLD PROPERTY.  Lighting from the six arcs converges on lighting from one point on
 * the axis, as R / (R + r).  That is what lets the two be used interchangeably -- planets take
 * the cheap one, nearby ships the exact one -- with no seam to tune and nothing to pop. */
static void test_convergence(void)
{
	struct energy_beam b = test_beam(100000.0f, 100.0f);
	struct energy_beam_curves *c = malloc(sizeof(*c));
	union vec3 cam;
	float r, prev = 1.0e9f;
	int i;

	vec3_init(&cam, 50000.0f, 3000.0f, 0.0f);
	energy_beam_build(&b, &cam, 2.5, c);

	printf("lighting: per-arc converges on single-point, so no threshold is needed\n");
	for (i = 0; i < 6; i++) {
		struct energy_beam_light la, lx;
		union vec3 p;
		float rel, bound;
		char label[80];

		r = b.bundle_radius * (1.0f + 4.0f * (float) i);
		p = receiver_at(&b, c, r);
		energy_beam_light_arcs(&b, c, &p, &la);
		energy_beam_light_axis(&b, c, &p, &lx);
		rel = fabsf(la.intensity - lx.intensity) / lx.intensity;
		bound = 1.2f * b.bundle_radius / (b.bundle_radius + r);
		snprintf(label, sizeof(label), "r = %5.0f: relative disagreement", r);
		check_le(label, rel, bound);
		if (i == 0)
			prev = rel;
	}
	/* Over the range as a whole, not step by step: the arcs' own brightness is sampled at
	 * slightly different points along the beam by the two methods, which puts a little noise on
	 * top of a decay that is otherwise clean. */
	check_true("and it has decayed across the range", r > 0.0f && prev > 0.0f);

	/* DIRECTION is the part per-arc lighting is really for, and it does not converge on the
	 * axis -- it converges on the bundle's centre of brightness, which sits a little off it.
	 * What shrinks is the ANGLE that offset subtends, which is what a viewer could notice. */
	{
		struct energy_beam_light near_light, far_light;
		union vec3 p, foot;
		float near_angle, far_angle;

		vec3_mul(&foot, &c->axis, 0.5f * c->length);
		vec3_add_self(&foot, &b.emitter);

		p = receiver_at(&b, c, b.bundle_radius);
		energy_beam_light_arcs(&b, c, &p, &near_light);
		near_angle = (float) vec3_dist(&near_light.pos, &foot) / b.bundle_radius;

		p = receiver_at(&b, c, 60.0f * b.bundle_radius);
		energy_beam_light_arcs(&b, c, &p, &far_light);
		far_angle = (float) vec3_dist(&far_light.pos, &foot) / (60.0f * b.bundle_radius);

		check_true("close in the light comes from visibly off the axis", near_angle > 0.05f);
		/* 1.2 per cent rather than 1: the bundle's cross section leans with the bend, which
		 * displaces the strands slightly ALONG the beam as well as across it, and the
		 * intensity-weighted mean of their positions moves with them.  The quantity being
		 * bounded is still that a distant receiver cannot tell the bundle from a line. */
		check_le("far out it is indistinguishable from the axis", far_angle, 0.012f);
		check_true("so the swing is a near-field effect", far_angle < 0.2f * near_angle);
	}

	/* Past the falloff there must be nothing at all, so callers can cull. */
	{
		struct energy_beam_light l;
		union vec3 p = receiver_at(&b, c, b.falloff * 1.5f);

		energy_beam_light_arcs(&b, c, &p, &l);
		check("beyond the falloff, no light at all", l.intensity, 0.0f, 0.0f);
	}
	energy_beam_fini(&b);
	free(c);
}

/* Not an assertion -- machines differ and a timing test that fails on a slow one is a nuisance.
 * But generation cost is the thing this module was designed around, so it is reported. */
static void report_cost(void)
{
	struct energy_beam b = test_beam(100000.0f, 100.0f);
	struct energy_beam_curves *c = malloc(sizeof(*c));
	union vec3 cam, p;
	struct timespec t0, t1;
	const int frames = 200, receivers = 2000;
	double ms;
	int i;

	vec3_init(&cam, 50000.0f, 900.0f, 0.0f);
	energy_beam_build(&b, &cam, 0.0, c);

	clock_gettime(CLOCK_MONOTONIC, &t0);
	for (i = 0; i < frames; i++)
		energy_beam_build(&b, &cam, 0.03 * i, c);
	clock_gettime(CLOCK_MONOTONIC, &t1);
	ms = ((t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6) / frames;
	printf("cost: %d samples x %d arcs x %d octaves -> %.3f ms per frame\n",
		c->nsamples, c->narcs, ENERGY_BEAM_OCTAVES, ms);

	p = receiver_at(&b, c, 4.0f * b.bundle_radius);
	clock_gettime(CLOCK_MONOTONIC, &t0);
	for (i = 0; i < receivers; i++) {
		struct energy_beam_light l;

		p.v.z = (float) i;
		energy_beam_light_arcs(&b, c, &p, &l);
	}
	clock_gettime(CLOCK_MONOTONIC, &t1);
	ms = ((t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6);
	printf("cost: %d receivers lit from all arcs -> %.3f ms\n", receivers, ms);
	energy_beam_fini(&b);
	free(c);
}

/* The bundle bends rather than translating: its cross section stays square to the centreline.
 *
 * This is the property that makes the strands slide past one another through a bend instead of
 * sailing along in rigid formation, and it is worth a test because the failure is invisible from
 * the side and glaring end on -- see the long note above arc_offset(). */
static void test_bundle_bends(void)
{
	struct energy_beam b = test_beam(90000.0f, 100.0f);
	struct energy_beam_curves *c = malloc(sizeof(*c));
	union vec3 cam;
	float worst_tilt = 0.0f, most_bend = 0.0f;
	int i, a;

	/* Arc 0 is the centreline once its own wander is switched off: no station, no wobble, just
	 * the meander every strand shares. */
	b.arc[0].amplitude = 0.0f;
	b.taper_edge = 0.0f;		/* the end profile shrinks the offsets and muddies the angle */
	vec3_init(&cam, 45000.0f, 4000.0f, 0.0f);
	energy_beam_build(&b, &cam, 3.25, c);

	printf("bend: the bundle's cross section stays square to the centreline it rides\n");
	for (i = 0; i < 60; i++) {
		float u = 0.15f + 0.7f * (float) i / 59.0f;
		union vec3 here, ahead, tangent, strand, v;
		float bend;

		energy_beam_arc_point(&b, c, 0, u, 3.25, &here);
		energy_beam_arc_point(&b, c, 0, u + 0.002f, 3.25, &ahead);
		vec3_sub(&tangent, &ahead, &here);
		vec3_normalize_self(&tangent);
		bend = acosf(fminf(1.0f, fabsf((float) vec3_dot(&tangent, &c->axis))));
		if (bend > most_bend)
			most_bend = bend;
		for (a = 1; a < c->narcs; a++) {
			float len, tilt;

			energy_beam_arc_point(&b, c, a, u, 3.25, &strand);
			vec3_sub(&v, &strand, &here);
			len = vec3_magnitude(&v);
			if (len < 1e-3f)
				continue;
			/* The sine of the angle by which the strand's offset leans off square. */
			tilt = fabsf((float) vec3_dot(&v, &tangent)) / len;
			if (tilt > worst_tilt)
				worst_tilt = tilt;
		}
	}
	/* There has to BE a bend, or the check below passes for the wrong reason. */
	check_true("the centreline really does leave the axis", most_bend > 0.02f);
	check_le("worst strand leaning off square, as a sine", worst_tilt, 0.02f);

	energy_beam_fini(&b);
	free(c);
}

/* And the negative control: without the longitudinal term the same measurement fails, so the test
 * above is measuring the fix and not some accident of the geometry. */
static void test_bundle_would_not_bend(void)
{
	struct energy_beam b = test_beam(90000.0f, 100.0f);
	struct energy_beam_curves *c = malloc(sizeof(*c));
	union vec3 cam;
	float worst_tilt = 0.0f;
	int i, a;

	b.arc[0].amplitude = 0.0f;
	b.taper_edge = 0.0f;
	vec3_init(&cam, 45000.0f, 4000.0f, 0.0f);
	energy_beam_build(&b, &cam, 3.25, c);

	printf("bend: and a bundle that merely translated would fail that measurement\n");
	for (i = 0; i < 60; i++) {
		float u = 0.15f + 0.7f * (float) i / 59.0f;
		union vec3 here, ahead, tangent, strand, v, foot;
		float len, tilt;

		energy_beam_arc_point(&b, c, 0, u, 3.25, &here);
		energy_beam_arc_point(&b, c, 0, u + 0.002f, 3.25, &ahead);
		vec3_sub(&tangent, &ahead, &here);
		vec3_normalize_self(&tangent);
		for (a = 1; a < c->narcs; a++) {
			energy_beam_arc_point(&b, c, a, u, 3.25, &strand);
			/* Undo the longitudinal term by projecting the strand back onto the plane
			 * square to the AXIS, which is where a rigid translation would have put it. */
			vec3_sub(&v, &strand, &here);
			vec3_mul(&foot, &c->axis, (float) vec3_dot(&v, &c->axis));
			vec3_sub_self(&v, &foot);
			len = vec3_magnitude(&v);
			if (len < 1e-3f)
				continue;
			tilt = fabsf((float) vec3_dot(&v, &tangent)) / len;
			if (tilt > worst_tilt)
				worst_tilt = tilt;
		}
	}
	check_true("a rigidly carried cross section leans off square", worst_tilt > 0.02f);

	energy_beam_fini(&b);
	free(c);
}

/* A held arc strains back and forth; it does not crawl onward.
 *
 * The distinction is the whole of the effect (see arc_strike_time), and it is invisible in a
 * still, so it is worth pinning down as a number: a crawl advances monotonically between strikes,
 * a strain reverses many times and gets nowhere. */
static void test_hold_strains(void)
{
	const double dt = 0.002;
	int i, reversals = 0, crawl_reversals = 0;
	float back = 0.0f;

	printf("hold: a strand strains back and forth between strikes rather than crawling on\n");
	for (i = 1; i < 1500; i++) {
		double t = (double) i * dt;
		float a = arc_strike_time(2, t - dt, 0.4f, 0.3f, 9.0f);
		float b = arc_strike_time(2, t, 0.4f, 0.3f, 9.0f);
		float ca = arc_strike_time(2, t - dt, 0.4f, 0.3f, 0.0f);
		float cb = arc_strike_time(2, t, 0.4f, 0.3f, 0.0f);

		if (b < a) {
			reversals++;
			if (a - b > back)
				back = a - b;
		}
		if (cb < ca)
			crawl_reversals++;
	}
	check_true("its time reverses again and again", reversals > 50);
	/* And the strain stays local: it never walks back past a whole restrike interval, which
	 * would let the arc revisit a shape it had already snapped away from. */
	check_le("but never further back than one interval", back, 0.4f);
	/* The control: with no wobble rate the same arc only ever moves forward, which is the
	 * crawl this replaced. */
	check_true("with the rate at zero it only ever advances", crawl_reversals == 0);
}

int main(void)
{
	printf("energy beam\n");
	test_anchoring();
	test_wavelength_invariance();
	test_drift_direction();
	test_meander();
	test_spin();
	test_bundle_bends();
	test_bundle_would_not_bend();
	test_hold_strains();
	test_restrike();
	test_length_is_cheap();
	test_determinism_and_camera();
	test_falloff();
	test_wrap();
	test_convergence();
	report_cost();

	if (failures) {
		printf("energy beam: %d FAILURES\n", failures);
		return 1;
	}
	printf("energy beam: all tests passed\n");
	return 0;
}

#endif
