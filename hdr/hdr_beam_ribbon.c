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
#include <stdlib.h>

#include "quat.h"
#include "vertex.h"
#include "triangle.h"
#include "mesh.h"
#include "energy_beam.h"
#include "hdr_beam_ribbon.h"

/* Points along a ribbon, as against points where the noise was evaluated.
 *
 * These are two different budgets and conflating them is what made the first version of this
 * facet visibly when flown close to.  The NOISE budget is bounded because noise is expensive
 * -- 0.6 ms a frame at 512 samples -- and because past a few thousand units the crackle is
 * sub-pixel anyway.  The GEOMETRY budget exists for a quite different reason: a bright thin
 * ribbon shows every one of its corners, so it needs points wherever it is large on screen,
 * which is exactly where the noise budget has least to say.
 *
 * So the samples are interpolated up with a Catmull-Rom spline through the generated points.
 * The curve really is smooth between them -- it is fractal noise, not a random walk -- so the
 * spline is recovering the shape rather than inventing one, and it costs no noise at all. */
#define BEAM_MAX_RIBBON_SAMPLES 2048

/* A ribbon at full size: two vertices per point, two triangles per span.  Allocated once and
 * rewritten in place ever after, because the arcs change every frame and re-fabricating a mesh
 * per frame would leak a vertex buffer per frame in every backend that caches one. */
struct mesh *beam_ribbon_alloc(void)
{
	struct mesh *m;
	int maxv = 2 * BEAM_MAX_RIBBON_SAMPLES;
	int maxt = 2 * (BEAM_MAX_RIBBON_SAMPLES - 1);

	m = calloc(1, sizeof(*m));
	if (!m)
		return NULL;
	m->geometry_mode = MESH_GEOMETRY_TRIANGLES;
	m->nvertices = maxv;
	m->ntriangles = 0;
	m->v = calloc((size_t) maxv, sizeof(*m->v));
	m->t = calloc((size_t) maxt, sizeof(*m->t));
	m->tex = calloc((size_t) maxt * 3, sizeof(*m->tex));
	if (!m->v || !m->t || !m->tex) {
		free(m->v);
		free(m->t);
		free(m->tex);
		free(m);
		return NULL;
	}
	return m;
}

void beam_ribbon_look(struct beam_ribbon_view *v, const union vec3 *eye, const union vec3 *fwd,
			const union vec3 *up, float fov, int screen_width, int screen_height)
{
	float aspect = screen_height > 0 ? (float) screen_width / (float) screen_height : 1.0f;
	float ht = tanf(0.5f * fov);

	v->eye = *eye;
	v->fwd = *fwd;
	v->up = *up;
	vec3_cross(&v->right, fwd, up);
	/* Half the frustum's DIAGONAL angle, with a generous margin: a point just outside is about
	 * to come in, and a ribbon that popped at the frustum edge would be a far worse artefact
	 * than the work this saves. */
	v->cos_limit = cosf(atanf(ht * sqrtf(1.0f + aspect * aspect)) + 0.35f);
	if (v->cos_limit < -1.0f)
		v->cos_limit = -1.0f;
	v->per_pixel = 2.0f * ht / (float) (screen_height > 0 ? screen_height : 1);
}

/* Is this point outside the cone that contains the view frustum?  A subtraction and a dot, which
 * is what makes it worth doing per span. */
static int outside_view(const union vec3 *p, const union vec3 *eye, const union vec3 *fwd,
			float cos_limit)
{
	union vec3 d;
	float len;

	vec3_sub(&d, p, eye);
	len = vec3_magnitude(&d);
	if (len <= 0.0f)
		return 0;
	return vec3_dot(&d, fwd) / len < cos_limit;
}

/* One span of a CENTRIPETAL Catmull-Rom, reduced to a Hermite: the two endpoints and the two
 * tangents at them, already scaled for a parameter running 0 to 1 across the span. */
struct beam_span {
	union vec3 p1, p2, m1, m2;
};

/* Prepare that span from four consecutive samples.
 *
 * THE KNOTS ARE NOT EVENLY SPACED, and the uniform Catmull-Rom that was here assumed they were.
 * They are nowhere near it: samples are placed so that consecutive ones subtend a fixed angle at
 * the camera, which is a sinh law, so a span abreast of the camera can be a thousand times
 * shorter than one at the far end of the beam.  Fed to the uniform form the curve overshoots --
 * but far worse, its TANGENT swings, and the tangent is what the ribbon's facing direction is
 * built from.
 *
 * That was the whole of the transverse striping.  Measured on a smooth arc, the sine of the angle
 * between arc and view fell from 0.44 to 0.035 and back between two ADJACENT ribbon points, so
 * anything computed from it -- a brightness correction, a degeneracy guard -- painted a hard
 * one-pixel bar straight across the beam.  Two separate attempts to fix the striping by changing
 * what was done with that number could not have worked, because the number itself was wrong.
 *
 * alpha = 0.5, the centripetal parameterisation: knots spaced by the SQUARE ROOT of the chord
 * length.  It is the choice that provably admits no cusps and no self intersections however
 * uneven the spacing gets, which is exactly the guarantee wanted here.
 */
static void beam_span_prepare(const union vec3 *p0, const union vec3 *p1, const union vec3 *p2,
				const union vec3 *p3, struct beam_span *s)
{
	float d01 = sqrtf((float) vec3_dist(p0, p1));
	float d12 = sqrtf((float) vec3_dist(p1, p2));
	float d23 = sqrtf((float) vec3_dist(p2, p3));
	union vec3 d;

	/* A clamped neighbour at either end of the polyline gives a zero length knot interval, and
	 * the formulae below then reduce by themselves to a one sided difference -- which is the
	 * right answer there.  The guard is only against dividing by nothing. */
	if (d12 < 1e-6f)
		d12 = 1e-6f;
	if (d01 + d12 < 1e-6f)
		d01 = 1e-6f;
	if (d12 + d23 < 1e-6f)
		d23 = 1e-6f;

	s->p1 = *p1;
	s->p2 = *p2;
	vec3_sub(&d, p2, p0);
	vec3_mul(&s->m1, &d, d12 / (d01 + d12));
	vec3_sub(&d, p3, p1);
	vec3_mul(&s->m2, &d, d12 / (d12 + d23));
}

/* The point at t along a prepared span, in the cubic Hermite basis. */
static void beam_span_point(const struct beam_span *s, float t, union vec3 *out)
{
	float t2 = t * t, t3 = t2 * t;
	float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f;
	float h10 = t3 - 2.0f * t2 + t;
	float h01 = -2.0f * t3 + 3.0f * t2;
	float h11 = t3 - t2;

	out->v.x = h00 * s->p1.v.x + h10 * s->m1.v.x + h01 * s->p2.v.x + h11 * s->m2.v.x;
	out->v.y = h00 * s->p1.v.y + h10 * s->m1.v.y + h01 * s->p2.v.y + h11 * s->m2.v.y;
	out->v.z = h00 * s->p1.v.z + h10 * s->m1.v.z + h01 * s->p2.v.z + h11 * s->m2.v.z;
}

/* And its tangent, differentiated rather than differenced.
 *
 * A finite difference looked equivalent and was not: a step past t = 1 leaves the span and
 * evaluates the cubic where it is extrapolating, which on a sharp corner swings the tangent
 * right round.  The ribbon then turns inside out for one point and throws a bright spike
 * perpendicular to the arc -- which reads as the beam sparking, so it is easy to accept as
 * intentional and hard to attribute once accepted. */
static void beam_span_tangent(const struct beam_span *s, float t, union vec3 *out)
{
	float t2 = t * t;
	float h00 = 6.0f * t2 - 6.0f * t;
	float h10 = 3.0f * t2 - 4.0f * t + 1.0f;
	float h01 = -6.0f * t2 + 6.0f * t;
	float h11 = 3.0f * t2 - 2.0f * t;

	out->v.x = h00 * s->p1.v.x + h10 * s->m1.v.x + h01 * s->p2.v.x + h11 * s->m2.v.x;
	out->v.y = h00 * s->p1.v.y + h10 * s->m1.v.y + h01 * s->p2.v.y + h11 * s->m2.v.y;
	out->v.z = h00 * s->p1.v.z + h10 * s->m1.v.z + h01 * s->p2.v.z + h11 * s->m2.v.z;
}

/* A point's projection: where it lands in the camera's tangent space, and how far away it is.
 *
 * (x, y) is in units where 1 is the same number of pixels horizontally and vertically -- the
 * frustum is built as top = tan(fov/2) * near with right = aspect * top, so the two axes share a
 * focal length.  A world length w at depth z subtends w / z here, which is what makes the two
 * comparable in build_ribbon() below. */
struct beam_screen {
	float x, y, z;
};

/* Where the ribbon steps sideways from the curve, WORKED OUT AFTER THE PROJECTION.
 *
 * A ribbon standing in for a glowing tube has exactly one job: to cover, on screen, the band the
 * tube would cover.  That is a statement about the projected curve, so it is answered by
 * projecting the curve and taking the perpendicular there -- not by building a frame in three
 * dimensions and hoping it points somewhere useful once the camera has had its way with it.
 *
 * THIS SUPERSEDES THREE SUCCESSIVE ATTEMPTS AT A 3D FRAME, and the history is worth keeping
 * because all three failed the same way and the next one would have too:
 *
 *	cross(tangent, to_eye)		Perpendicular to the arc and square to the view, which
 *					is right.  But where the arc runs nearly along the line
 *					of sight the cross product's DIRECTION is decided by the
 *					small part of the tangent that does not, and that part
 *					swings wildly as the arc wiggles.  The width direction
 *					then turns bodily between adjacent points and the quad
 *					between them rasterises as a hard bar across the beam.
 *					Flying ALONG the beam puts its whole visible length into
 *					that regime, so it was never an edge case.
 *	e1/e2 switched at a threshold	A hard ninety degree jump in attitude.  Measured at 88
 *					degrees between adjacent points; drew the same bar.
 *	transported + blended + clamped	Stable, but the frame no longer faces the camera, so the
 *					ribbon shows its edge as it rolls and the tube reads as
 *					the flat strip of tape it actually is.
 *
 * The last one is the interesting failure: every cure for the spinning made the ribbon turn away
 * from the viewer, because facing the viewer was the very thing that made it spin.  There is no
 * settlement to be had in three dimensions -- the two requirements are in direct conflict there,
 * and they stop conflicting the moment the question is asked in the plane it is really about.
 *
 * The arithmetic, in the camera's own basis.  With rel = point - eye and
 * (x, y, z) = (rel.right, rel.up, rel.fwd), the point lands at (x/z, y/z), a space in which one
 * unit is the same number of pixels horizontally and vertically -- the frustum is built as
 * top = tan(fov/2) * near with right = aspect * top, so the two axes share a focal length.
 * Differentiating along the curve gives ((dx z - x dz), (dy z - y dz)) / z^2, and z^2 is positive
 * so it cannot turn the direction; rotate that by a quarter turn for the screen perpendicular
 * (px, py).  Mapping back is the part that comes out unexpectedly clean: a world step of
 * right * a + up * b -- no component along fwd -- moves the projection by exactly (a, b) / z, so
 * the world direction wanted is just right * px + up * py.
 *
 * TWO PROPERTIES FALL OUT, both of which used to need code.
 *
 * It cannot spin.  The result is a continuous function of the projected tangent, which turns as
 * fast as the curve turns ON SCREEN and no faster.  The frame clamp that used to enforce that as
 * a separate rule is gone, along with the stable reference it had to be measured against.
 *
 * It cannot foreshorten.  `side` is perpendicular to the view axis, so a half width of w draws w
 * across at any orientation -- which is correct, and was not true before: a tube of radius w seen
 * end on still presents a disc of radius w, where the old ribbon narrowed to nothing and took the
 * illusion of volume with it.
 *
 * The one degeneracy left is the arc pointing at the camera, where the projected tangent shrinks
 * and no perpendicular is well determined.  Report the exactly-zero case and let the caller hold
 * the last direction -- but note that ZERO IS NOT WHERE THE TROUBLE STARTS, which is the same
 * lesson the 3D cross product taught and it survives the change of venue.  Long before the
 * tangent vanishes it is short and its DIRECTION is decided by whatever the curve is doing at a
 * scale far below the ribbon's own width, so it swings freely while the points it belongs to are
 * all landing on the same few pixels.  Where that happened, this drew a fan of spikes instead of
 * a line.  The caller gates on it, because the caller is the one that knows how wide the ribbon
 * is going to be; see the note there.
 */
static int ribbon_side(const union vec3 *here, const union vec3 *along, const union vec3 *eye,
			const union vec3 *fwd, const union vec3 *cam_up, const union vec3 *cam_right,
			union vec3 *side, struct beam_screen *s)
{
	union vec3 rel, vert;
	float dx, dy, dz, tx, ty, len;

	vec3_sub(&rel, here, eye);
	s->x = vec3_dot(&rel, cam_right);
	s->y = vec3_dot(&rel, cam_up);
	s->z = vec3_dot(&rel, fwd);
	if (s->z <= 1e-6f)
		return 0;
	s->x /= s->z;
	s->y /= s->z;
	dx = vec3_dot(along, cam_right);
	dy = vec3_dot(along, cam_up);
	dz = vec3_dot(along, fwd);
	tx = dx - s->x * dz;
	ty = dy - s->y * dz;
	len = sqrtf(tx * tx + ty * ty);
	if (len <= 1e-12f)
		return 0;
	/* Quarter turn, and the division that normalises it: right and up are orthonormal, so a
	 * unit (px, py) makes a unit `side` with nothing further to do. */
	vec3_mul(side, cam_right, -ty / len);
	vec3_mul(&vert, cam_up, tx / len);
	vec3_add_self(side, &vert);
	return 1;
}

/* Turn one arc's polyline into a camera facing triangle strip.
 *
 * At each point the ribbon steps either side of the curve along the SCREEN perpendicular of the
 * projected tangent -- see ribbon_side() above for why that, and not a frame built in three
 * dimensions.  The tangent comes from the spline rather than from the raw polyline, so a kink in
 * the samples does not put a kink in the ribbon's edges.
 *
 * The two texture coordinates carry quite different things, and energy_beam.shader's comment
 * says why: v is ACROSS the ribbon (-1 .. 1, the only thing the cross section is a function of)
 * while u is the arc's emitted BRIGHTNESS here.  Baking brightness into the vertices keeps the
 * whole arc one draw with nothing to look up per fragment, and it is why the detail layers of
 * design section 1.5 can be added without touching the shader.
 */
void beam_ribbon_build(struct mesh *m, const struct energy_beam *beam,
			const struct energy_beam_curves *curves, int arc,
			const struct beam_ribbon_view *view, float smooth, float min_pixels)
{
	int i, j, out = 0, sub, n = curves->nsamples, have_prev = 0, have_prev_screen = 0;
	union vec3 prev_side;
	struct beam_screen prev_screen = { 0.0f, 0.0f, 0.0f };
	struct beam_span span;
	const union vec3 *eye = &view->eye, *fwd = &view->fwd;
	const union vec3 *cam_up = &view->up, *cam_right = &view->right;
	float cos_limit = view->cos_limit;
	float half_width = beam->arc[arc].half_width;
	/* World units per pixel at unit distance.  The minimum ribbon width is expressed through
	 * this so that a differently sized window widens a thin arc by the same amount ON SCREEN
	 * rather than by the same amount in the world. */
	float per_pixel = view->per_pixel;

	if (n > ENERGY_BEAM_MAX_SAMPLES)
		n = ENERGY_BEAM_MAX_SAMPLES;
	if (n < 2) {
		m->ntriangles = 0;
		return;
	}

	have_prev = 0;
	prev_side = *cam_right;
	sub = (int) (smooth + 0.5f);
	if (sub < 1)
		sub = 1;
	while (sub > 1 && (n - 1) * sub + 1 > BEAM_MAX_RIBBON_SAMPLES)
		sub--;
	if ((n - 1) * sub + 1 > BEAM_MAX_RIBBON_SAMPLES)
		n = (BEAM_MAX_RIBBON_SAMPLES - 1) / sub + 1;

	for (i = 0; i < n - 1; i++) {
		const union vec3 *p = curves->pos[arc];
		const union vec3 *a = &p[i > 0 ? i - 1 : 0];
		const union vec3 *b = &p[i];
		const union vec3 *c = &p[i + 1];
		const union vec3 *d = &p[i + 2 < n ? i + 2 : n - 1];
		float u0 = curves->u[i], u1 = curves->u[i + 1];
		/* The last span emits its far end too, so the ribbon reaches the impact point. */
		int steps = (i == n - 2) ? sub + 1 : sub;

		/* OFF SCREEN SPANS ARE NOT SUBDIVIDED.
		 *
		 * A sun-to-planet beam is tens of thousands of units long and almost none of it is
		 * ever in frame, yet every point of it was being splined twice, normalised and
		 * measured.  Testing the span's two ENDS costs two dot products and skips all of
		 * that; testing each interpolated point instead -- which is where this started --
		 * saves almost nothing, because by then the spline has already been evaluated.
		 *
		 * The span still emits a vertex pair, at no width and no brightness.  It cannot be
		 * dropped outright: the ribbon is one strip, and a hole would be joined across. */
		if (out + 1 < 2 * BEAM_MAX_RIBBON_SAMPLES &&
			outside_view(b, eye, fwd, cos_limit) &&
			outside_view(c, eye, fwd, cos_limit)) {
			m->v[out].x = b->v.x;
			m->v[out].y = b->v.y;
			m->v[out].z = b->v.z;
			m->v[out].w = 0.0f;
			m->v[out + 1] = m->v[out];
			out += 2;
			continue;
		}

		beam_span_prepare(a, b, c, d, &span);
		for (j = 0; j < steps; j++) {
			union vec3 here, along, to_eye, side, left, right;
			struct beam_screen scr;
			float t = (float) j / (float) sub;
			float dist, min_half, w, bright, uhere, step;
			int have_side;

			beam_span_point(&span, t, &here);
			beam_span_tangent(&span, t, &along);

			vec3_sub(&to_eye, eye, &here);
			dist = vec3_magnitude(&to_eye);

			uhere = u0 + t * (u1 - u0);
			bright = energy_beam_arc_brightness_at(curves, arc, uhere);

			/* NOTHING IS DONE WITH `facing` HERE, and that is the fix rather than an
			 * omission.  It was `bright *= facing`, and that was wrong twice over.
			 *
			 * Wrong physically: a glowing tube seen end on is BRIGHTER per pixel, not
			 * dimmer, because the line of sight passes through more of it.  The chord
			 * through a cylinder goes as 1/sin(theta) while its screen area goes as
			 * sin(theta); the two cancel and the total light is unchanged.  A ribbon of
			 * the same width already carries very nearly the right amount, so multiplying
			 * by sin(theta) took away light that was not there to lose.
			 *
			 * Wrong visibly, which is what actually mattered.  Fly ALONG the beam -- which
			 * is the view the whole effect exists for -- and the arcs run nearly parallel
			 * to the line of sight, so sin(theta) is small over the entire visible length
			 * and swings by an order of magnitude every time a strand wiggles across the
			 * view.  Anything computed from it then paints a hard, dead horizontal bar
			 * across the beam at every crossing, and regular transverse bars are precisely
			 * what the eye reads as a stack of flat ribbons rather than as a volume.
			 *
			 * The degenerate case it was meant to cover is handled where it belongs, in
			 * the geometry: below the threshold above, the side vector is held at the last
			 * good one instead of being recomputed from rounding error.  A ribbon sighted
			 * down its own length is then merely foreshortened, which is what it should be.
			 */

			w = half_width;
			min_half = 0.5f * min_pixels * per_pixel * dist;
			if (w < min_half && min_half > 0.0f) {
				bright *= w / min_half;
				w = min_half;
			}

			/* Shape the ends, AFTER the minimum width above -- that floor exists to
			 * stop a thin arc flickering at a distance, and applied last it would hold
			 * the ends open and undo whatever shape was asked for.  The very same curve
			 * the arcs' own amplitude uses, so a ribbon can neither clip the arc it
			 * wraps nor trail a skirt past it.  Brightness follows the width, so an end
			 * drawn in dims rather than merely narrowing. */
			{
				float endw = energy_beam_end_profile(beam, curves->length, uhere);

				w *= endw;
				bright *= endw;
			}

			/* THE RIBBON'S OWN WIDTH IS THE YARDSTICK for whether it has a direction.
			 *
			 * Everything above is settled first because of this test.  A perpendicular is
			 * only meaningful if the curve travels further across the screen than the
			 * ribbon is wide; below that the points pile onto the same pixels, the
			 * projected tangent is decided by structure finer than anything that can be
			 * drawn, and its direction swings freely from one point to the next.  Emitting
			 * a full width quad at each of those attitudes drew a fan of spikes -- and
			 * spikes are what an arc coming toward the viewer produced, which is exactly
			 * the case the whole effect is for.
			 *
			 * So compare like with like, in the tangent space where both are measurable: a
			 * half width of w at depth z subtends w / z, against the step the projection
			 * actually took.  Under it, hold the last direction.  Nothing is lost by doing
			 * so, because that stretch of ribbon covers a few pixels and any attitude
			 * covers them equally; what is gained is that it covers them ONCE.
			 */
			have_side = ribbon_side(&here, &along, eye, fwd, cam_up, cam_right, &side, &scr);
			step = have_prev_screen ?
				hypotf(scr.x - prev_screen.x, scr.y - prev_screen.y) : 0.0f;
			if (have_side && scr.z > 0.0f) {
				if (have_prev && step * scr.z < w)
					side = prev_side;
				prev_screen = scr;
				have_prev_screen = 1;
			} else {
				side = prev_side;
			}

			/* Keep the ribbon's two edges on the sides they were on at the last point.
			 * The screen perpendicular follows the sign of the projected tangent, and
			 * wherever the arc doubles back on screen that sign flips. */
			if (have_prev && vec3_dot(&side, &prev_side) < 0.0f)
				vec3_mul_self(&side, -1.0f);

			prev_side = side;
			have_prev = 1;

			vec3_mul(&left, &side, -w);
			vec3_add_self(&left, &here);
			vec3_mul(&right, &side, w);
			vec3_add_self(&right, &here);

			if (out + 1 >= 2 * BEAM_MAX_RIBBON_SAMPLES)
				break;
			m->v[out].x = left.v.x;
			m->v[out].y = left.v.y;
			m->v[out].z = left.v.z;
			m->v[out].w = bright;
			m->v[out + 1].x = right.v.x;
			m->v[out + 1].y = right.v.y;
			m->v[out + 1].z = right.v.z;
			m->v[out + 1].w = bright;
			out += 2;
		}
	}

	m->nvertices = out;
	m->ntriangles = out >= 4 ? (out / 2 - 1) * 2 : 0;
	for (i = 0; i < m->ntriangles / 2; i++) {
		struct triangle *ta = &m->t[2 * i], *tb = &m->t[2 * i + 1];
		struct texture_coord *ca = &m->tex[2 * i * 3], *cb = &m->tex[(2 * i + 1) * 3];
		float b0 = m->v[2 * i].w, b1 = m->v[2 * i + 2].w;

		ta->v[0] = &m->v[2 * i];
		ta->v[1] = &m->v[2 * i + 1];
		ta->v[2] = &m->v[2 * i + 2];
		ca[0].u = b0;
		ca[0].v = -1.0f;
		ca[1].u = b0;
		ca[1].v = 1.0f;
		ca[2].u = b1;
		ca[2].v = -1.0f;

		tb->v[0] = &m->v[2 * i + 1];
		tb->v[1] = &m->v[2 * i + 3];
		tb->v[2] = &m->v[2 * i + 2];
		cb[0].u = b0;
		cb[0].v = 1.0f;
		cb[1].u = b1;
		cb[1].v = 1.0f;
		cb[2].u = b1;
		cb[2].v = -1.0f;
	}
}
