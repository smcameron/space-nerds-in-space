#ifndef __ENERGY_BEAM_H__
#define __ENERGY_BEAM_H__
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

#include <stdint.h>

#include "quat.h"

#ifdef DEFINE_ENERGY_BEAM_GLOBALS
#define GLOBAL
#else
#define GLOBAL extern
#endif

struct osn_context;

/* An energy beam: a bundle of crackling electrical arcs running from an emitter to an impact
 * point, and the light they throw.  This module is all of it that is pure computation, which is to say everything except the
 * ribbon geometry and the shader.
 *
 * The shape of it.  The beam is not one glowing tube but SEVERAL ARCS, each a real curve through
 * space: one thick, slow, nearly straight core arc, and around it a handful of thinner
 * satellites at higher frequency and amplitude.  Each arc is an object with its own path, so it
 * can crackle, flicker, and be individually near to or far from a receiver.  A noise field
 * thresholded over a cylinder's surface would be the obvious alternative and cannot do any of
 * that -- it makes bands in a parameter domain rather than objects.
 *
 * THREE LENGTHS, and telling them apart is most of the battle:
 *
 *	core_radius	the core arc's own radius		order 50..200 world units
 *	bundle_radius	how far the satellites wander from
 *			the axis, and the saturation scale
 *			of the light			order 2..4 * core_radius
 *	falloff		where the light reaches zero	order thousands
 *
 * SCALE IS THE TRAP.  A sun-to-planet beam is 20000..100000 units long against a core radius of
 * perhaps 100: an aspect ratio of hundreds to one.  Every published version of this effect
 * parameterises its noise on a normalised 0..1 coordinate -- "ten ripples end to end" -- which
 * at this aspect ratio puts one wiggle every few thousand units, far bigger than the player's
 * ship.  Seen whole it looks perfect; flown alongside there is a straight glowing line and no
 * crackle at all.  So arc frequency here is CYCLES PER CORE RADIUS, and how many wiggles appear
 * along the beam is a consequence of how long the beam is.  That is the correct dependency, and
 * it is asserted by the unit test.
 *
 * LENGTH COSTS ALMOST NOTHING.  The corollary of the above is that crackle a few thousand units
 * away is sub-pixel and need not be generated at all.  Samples are therefore placed so that
 * consecutive ones subtend a fixed angle at the camera, which works out as x = d0 * sinh(alpha *
 * i) along the beam from the camera's closest approach.  The count needed to span a beam of
 * length L then grows as log(L), so a beam ten times longer costs a couple of dozen more
 * samples rather than ten times as many.  Also asserted by the test.
 *
 * THE LIGHT.  The beam is a LINE source, and every receiver it will ever light is far closer to
 * it than it is long, so irradiance falls as 1/r and not as 1/r^2.  Getting that wrong makes the
 * beam look as though it barely illuminates anything -- at ten beam diameters inverse square
 * gives 0.02 of the axis intensity where the correct law gives 0.13.  Written as
 *
 *	I(r) = window(r) / (1 + r / bundle_radius)
 *
 * it regularises at the axis for free and saturates inside the bundle, so flying INTO the arcs
 * does not spike the brightness.  What changes there instead is that the source stops being a
 * point: a line seen from close up subtends a large solid angle and lights past the terminator,
 * which is energy_beam_light.wrap.
 *
 * Flicker is not invented.  The arcs' own emitted brightness is accumulated against u as the
 * curves are built, so the light pulses in genuine sync with what is on screen, at a cost of one
 * array index.  It is deliberately computed on its own uniform grid rather than from the
 * geometry samples: those are placed by where the CAMERA is, and a light that flickered when you
 * turned your head would be a bug that took a while to find.
 */

/* Room for the core arc plus a handful of satellites; the design's five is the intended use. */
#define ENERGY_BEAM_MAX_ARCS 8
/* At sinh spacing this spans any beam length the game can produce, many times over. */
#define ENERGY_BEAM_MAX_SAMPLES 512
/* Samples devoted to each end's taper, over and above the angular spacing.  See place_samples:
 * the ends are not where the camera is, so spacing by angle from the camera leaves them with a
 * single span thousands of units long and draws the tip as a cone across it. */
#define ENERGY_BEAM_END_RAMP 7
/* Restrike slots per half-life, and how far back to look for the last one.  Four slots puts the
 * per-slot chance at about 0.16; thirty-two slots back leaves under a 0.4% chance of not having
 * found a strike, and the fallback there is simply to have struck. */
#define ENERGY_BEAM_RESTRIKE_SLOTS 4
#define ENERGY_BEAM_RESTRIKE_LOOKBACK 32
/* Resolution of the brightness curve along the beam, and of the 1-D texture built from it. */
#define ENERGY_BEAM_BRIGHTNESS_BINS 256
/* Octaves of the arcs' noise.  Overridable at build time because it is the one knob that trades
 * generation cost against detail directly: the cost is very nearly linear in it. */
#ifndef ENERGY_BEAM_OCTAVES
#define ENERGY_BEAM_OCTAVES 3
#endif

struct energy_beam_arc {
	float amplitude;	/* peak transverse wander, world units */
	float frequency;	/* CYCLES PER CORE RADIUS -- see the note on scale above */
	float speed;		/* how fast the noise field evolves in place */
	/* How fast the whole pattern travels ALONG the beam, in core radii per second.
	 *
	 * Separate from speed, and the more important of the two.  Evolving the field in place
	 * makes the arcs wobble from side to side, which is a poor imitation of an electrical
	 * discharge however fast it is run; what reads as energy flowing is the crackle sliding
	 * bodily toward the target.  Negative runs it back toward the emitter. */
	float drift;
	/* How JAGGED this arc's motion is: the time, in seconds, by which there is an even chance
	 * it has jumped to a new shape.  0 means it moves every frame, which is smooth.
	 *
	 * Real arcs do not glide.  They hold a shape and then snap to another, and a beam whose
	 * strands all slide continuously reads as a ribbon in a current rather than as electricity
	 * however fast it is run.  Each arc tests INDEPENDENTLY, which is most of the effect:
	 * strands sharing a cadence read as one object flickering, where strands on their own
	 * clocks read as several things arcing at once.
	 *
	 * The core arc usually wants 0 and the satellites do not -- a solid beam with jagged
	 * strands around it, rather than the whole bundle stuttering in unison. */
	float restrike;
	/* How far this arc's time strays BETWEEN restrikes, as a fraction of the interval, and how
	 * fast it strays back and forth.
	 *
	 * 0 freezes it, which is what restrike alone used to do and which does not read as an arc
	 * holding its shape -- it reads as the renderer having stopped.  A frozen image followed by
	 * a discontinuity is exactly what dropped frames look like, and the eye has been trained on
	 * dropped frames for years, so it wins.
	 *
	 * The excursion OSCILLATES about the struck time rather than running on from it, and that
	 * is the whole of the effect.  Time crawling onward reads as a slow version of the ordinary
	 * motion -- the arc keeps going, sluggishly, then jumps, which looks like the beam
	 * stuttering.  Time oscillating reads as STRAIN: the arc has a shape, it is fighting to
	 * hold it, the excursion goes nowhere, and the only thing that ever advances is the snap. */
	float hold_creep;
	float hold_wobble_hz;
	/* Fixed transverse offset from the axis: where this strand SITS, before it wanders.
	 *
	 * Without this every arc is centred on the axis and the bundle is a knot however large
	 * bundle_radius is set, because the only thing carrying a strand outward is its own noise
	 * -- which is zero on average.  A bundle whose strands each have a station occupies its
	 * stated radius, and it is what makes a beam read as a wide channel rather than as a bright
	 * thread with fuzz on it.  Turned around the axis by spiral_pitch as u advances, so the
	 * strands wind rather than run parallel. */
	float offset_radius;
	float offset_phase;	/* radians around the axis */
	float half_width;	/* ribbon half width, world units; unused here, carried for the
				 * renderer so that one struct describes an arc completely */
	float brightness;	/* linear HDR, free to exceed 1 -- see the no-clamp rule in 1.6.3 */
	/* 0 steady, 1 swings over the whole range, ABOVE 1 drops out -- the value is clamped at
	 * zero, so a strand with more than unit flicker goes dark for a stretch and comes back.
	 * Additive blending makes brightness and opacity one quantity, so that is a gap in the rope
	 * rather than a dark band painted across it. */
	float flicker;
	/* And the spatial frequency it varies on, in cycles per core radius -- much LOWER than the
	 * arc's own, and deliberately so.  Driven from the arc's frequency, the fast strands
	 * flickered fast and finely, which is a texture at the scale of the crackle and reads as
	 * grain on a uniform object.  Long stretches, hundreds of core radii, read as the beam
	 * carrying more here than there.  It rides the same drift, so they slide toward the
	 * target. */
	float flicker_frequency;
	/* Per arc colour multiplier, applied on top of the beam's own colour by the renderer.
	 *
	 * Physical rather than decorative: a thinner channel carries the same current through less
	 * cross section, runs hotter and therefore bluer.  It also solves a practical problem -- a
	 * satellite whose wander has been brought down to a sane slope sits close enough to the
	 * core to be lost in it, and a colour difference separates the two where a position
	 * difference would have to be exaggerated to do the same job. */
	float tint[3];
};

struct energy_beam {
	union vec3 emitter;	/* A: the fixed point on the dyson ring's axis */
	union vec3 impact;	/* B: where it meets the planet */
	float core_radius;
	float bundle_radius;
	float falloff;
	/* How far from each end the beam changes width, in WORLD UNITS.
	 *
	 * World units and not a fraction of u, for exactly the reason the frequency is in core
	 * radii: a fraction of a beam whose length varies by orders of magnitude is not a fixed
	 * anything.  At 0.02 of a 90km beam the ends spend nearly two kilometres changing width,
	 * which reads as the beam being drawn out rather than as it arriving somewhere. */
	float taper_edge;

	/* What the beam's width becomes AT each end, as a multiple of its width in the middle.
	 *
	 * 1 is a beam of constant width that simply stops -- which is what you want where there
	 * is real emitter geometry to stop against.  Below 1 it draws in, and 0 is a point.  Above
	 * 1 it flares, for a nozzle or a splash at the impact.
	 *
	 * Not a taper to zero, which is what these were: a beam does not have to end in a point,
	 * and forcing one costs an end that could have been shaped instead. */
	float emitter_scale;
	float impact_scale;
	/* How ROUND each end is: 0 a straight ramp, 1 the profile of a sphere.
	 *
	 * A ramp leaves the end horizontally, so the beam arrives at its target as a wedge lying
	 * flat against it, and no amount of shortening the ramp fixes that -- a short wedge is
	 * still a wedge.  The circular profile leaves vertically and flattens as it goes, which is
	 * the silhouette of a round thing meeting a surface.  It is the cheapest thing that stops
	 * the impact reading as a decal painted on the planet. */
	float end_roundness;

	/* THE MEANDER: one slow, very large bend shared by every arc in the bundle.
	 *
	 * This is the scale cue, and it was the thing most conspicuously missing.  A beam whose
	 * only structure is a few core radii long has nothing in it bigger than a ship, so the eye
	 * sizes it against a ship and it reads as a filament however wide it is drawn.  Give it a
	 * bend a hundred radii long and the same picture reads as something you could not see the
	 * end of.
	 *
	 * SHARED, not per arc, and that is the whole point: the bundle has to bend BODILY.  Six
	 * arcs each meandering on their own noise is six more strands of wander, which reads as a
	 * looser tangle rather than as a larger object.
	 *
	 * Driven from the raw timestamp rather than from any arc's restrike clock, so the slow bend
	 * carries on across the strands' jumps -- the beam is never wholly still.
	 */
	float meander_amplitude;	/* world units */
	float meander_frequency;	/* cycles per core radius; an order below any arc's */
	float meander_drift;		/* core radii per second along the beam */
	float meander_speed;		/* how fast the bend reshapes in place */
	float spiral_pitch;	/* radians the transverse basis turns over the whole beam */
	/* Radians per second the whole bundle turns about its OWN axis.
	 *
	 * The spiral pitch is a static twist -- a helix frozen in place, which the eye reads as
	 * shape.  Turning it over time is what reads as MACHINERY: the rope visibly grinds round,
	 * slowly, and slow rotation of something very large is about the strongest cue there is
	 * that the thing is not going to stop because you would like it to.
	 *
	 * It turns the strands' stations, their wander and the spiral together, because it is the
	 * basis that rotates and not any one term.  Deliberately NOT applied to the meander: that
	 * is a bend in space, and swinging it about the axis would read as the beam flailing rather
	 * than as it turning. */
	float spin;
	float angular_sample;	/* radians between samples as seen from the camera */
	int narcs;
	struct energy_beam_arc arc[ENERGY_BEAM_MAX_ARCS];
	struct osn_context *noise;
};

/* One frame's worth of generated curves.  Around 60k, so heap-allocate it; there is one per beam
 * and beams are scenery, not projectiles. */
struct energy_beam_curves {
	union vec3 axis;	/* unit, emitter -> impact */
	union vec3 e1, e2;	/* the transverse basis, from a FIXED WORLD REFERENCE */
	float length;
	int narcs;
	int nsamples;
	float u[ENERGY_BEAM_MAX_SAMPLES];			/* ascending, u[0] == 0, last == 1 */
	union vec3 pos[ENERGY_BEAM_MAX_ARCS][ENERGY_BEAM_MAX_SAMPLES];
	/* Emitted brightness against u.  Camera independent, on a uniform grid. */
	float brightness[ENERGY_BEAM_BRIGHTNESS_BINS];		/* the bundle's total, for shaders */
	float arc_brightness[ENERGY_BEAM_MAX_ARCS][ENERGY_BEAM_BRIGHTNESS_BINS];
};

/* What a receiver should be lit by.  intensity is a linear HDR multiplier for the beam's colour;
 * the caller multiplies in beam_intensity and the colour itself. */
struct energy_beam_light {
	union vec3 pos;		/* where to put the light: the intensity weighted mean of the
				 * arcs' closest points, so the direction swings as arcs pass */
	float intensity;
	float wrap;		/* 0 hard terminator, 1 lights the whole sphere */
	float distance;		/* receiver to pos, world units */
};

/* Allocate the beam's noise context.  Returns 0 on success.  The seed is part of the beam's
 * identity: every station must use the same one or bridges will see different arcs. */
GLOBAL int energy_beam_init(struct energy_beam *b, int64_t seed);
GLOBAL void energy_beam_fini(struct energy_beam *b);

/* Fill in the design's default bundle: one thick slow core arc and five faster satellites,
 * scaled from core_radius.  Does not touch emitter, impact or the noise context. */
/* The frequency ratio from one strand to the next, which energy_beam_defaults() uses.
 *
 * Every strand's amplitude, drift and speed follow from it, so it is the one number that decides
 * whether the bundle shares a length scale or spans one.  At 1.9 the sixth strand runs
 * twenty-five times faster than the core and wanders by less than a core radius, which reads as
 * fizz on the beam; toward 1 the strands take on the core's own scale and read as ropes beside
 * it. */
#define ENERGY_BEAM_DEFAULT_LACUNARITY 1.9f

GLOBAL void energy_beam_defaults(struct energy_beam *b, float core_radius);
/* Re-derive the strands from arc[0] with a different ratio.  Called by energy_beam_defaults();
 * call it again, AFTER setting narcs, to change either. */
GLOBAL void energy_beam_spread_arcs(struct energy_beam *b, float lacunarity);

/* Generate the frame's curves and brightness.  camera decides only where the sample detail is
 * spent (never the brightness); t is the universe timestamp, so every station agrees. */
GLOBAL void energy_beam_build(const struct energy_beam *b, const union vec3 *camera, double t,
				struct energy_beam_curves *c);

/* The width multiplier at u, from the two end scales and the taper distance: emitter_scale at
 * u = 0, impact_scale at u = 1, and 1 through the middle.
 *
 * Public because the ribbon builder must use the SAME curve the arc amplitudes use.  Two copies
 * of this shape would drift, and the failure is quiet -- a ribbon that closes faster than the
 * arcs it wraps clips them, one that closes slower leaves a widening skirt with nothing in it. */
GLOBAL float energy_beam_end_profile(const struct energy_beam *b, float length, float u);

/* One arc evaluated analytically at any u, independent of where the samples happened to land.
 * energy_beam_build() must have run, for the frame; the ribbon builder and the test both want
 * this. */
GLOBAL void energy_beam_arc_point(const struct energy_beam *b, const struct energy_beam_curves *c,
				int arc, float u, double t, union vec3 *out);

/* The bundle's emitted brightness at u, interpolated between bins.  This is the one that goes
 * to a planet's shader as a 1-D texture. */
GLOBAL float energy_beam_brightness_at(const struct energy_beam_curves *c, float u);
/* One arc's share of it, which is what a ribbon bakes into its vertices. */
GLOBAL float energy_beam_arc_brightness_at(const struct energy_beam_curves *c, int arc, float u);

/* The falloff of 1.6.1, on its own.  Mirrored in the lit shaders, so keep the two together. */
GLOBAL float energy_beam_attenuation(const struct energy_beam *b, float r);

/* The wrap width of 1.6.2, and the wrapped Lambert term built from it.  ndotl is the ordinary
 * dot(N, L); the result lights past the terminator as wrap approaches 1. */
GLOBAL float energy_beam_wrap(const struct energy_beam *b, float r);
GLOBAL float energy_beam_wrapped_lambert(float ndotl, float wrap);

/* Light a receiver from the arcs themselves: the closest point on each arc, summed.  This is the
 * one to use.  It is about 120 flops and needs no near/far threshold, because it converges on
 * energy_beam_light_axis() as the receiver retreats -- see the test. */
GLOBAL void energy_beam_light_arcs(const struct energy_beam *b, const struct energy_beam_curves *c,
				const union vec3 *receiver, struct energy_beam_light *out);

/* The same light computed from one point on the STRAIGHT segment.  This is what planets use
 * (1.6.6b: across a body thousands of units wide the arcs' wander is far below what a fragment
 * could show), and what the test measures the per-arc answer against. */
GLOBAL void energy_beam_light_axis(const struct energy_beam *b, const struct energy_beam_curves *c,
				const union vec3 *receiver, struct energy_beam_light *out);

#undef GLOBAL
#endif
