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
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "quat.h"
#include "mathutils.h"
#include "matrix.h"
#include "vertex.h"
#include "triangle.h"
#include "mesh.h"
#include "material.h"
#include "entity.h"
#include "snis_alloc.h"
#include "entity_private.h"
#include "thrust_attachment.h"
#include "hdr_scene.h"
#include "hdr_models.h"
#include "mesh_slide.h"
#include "hdr_shield_form.h"
#include "hdr_shield_motion.h"
#include "hdr_shields.h"
#include "hdr_hull_leaks.h"

#define MAX_SHELLS 64		/* shapes of ship */
#define MAX_STRUCK 48		/* ships lit at once */

#if SHIELD_FORM_MAX_PARTS > HDR_SHIELD_MAX_MOVED
#error a shield has more moving parts than the renderer has room for
#endif

/* A shield's own time runs this much slower than the clock, for its light, its motion and its failing
 * alike. */
#define PACE 0.5f
#define HIT_LIFE 6.0f		/* its seconds, until nothing is left of it to see; the shader has it too */
#define HIT_DARK 2.0f		/* and until a weak shield's panel is back */
#define LEAVING 1.5f		/* and that the shell takes to go, at the end of that */

/* Below this strength the shell flickers, more the weaker it is. */
#define FLICKER_BELOW 0.4f
#define FLICKER_HZ 14.0f

/* A shield weaker than this is as good as down, as the game tells the crew: what hits the ship hits its
 * hull. */
#define DOWN 0.06f
#define HULL_HIT_LIFE 3.0	/* seconds, by when the last spark is out */
#define BEAM_WAITS 0.2		/* and that a beam's hit waits for the beam to say where it is */

#define HUG 1.0f
#define MARGIN 0.03f		/* of the ship's radius */
#define FACETS 180		/* about how many */
#define CUBES 11		/* to the ship's length */
#define PLATES 7
#define REST 0.2f		/* how much of it shows where nothing has lately hit it */
#define PANE_NITS 90.0f
#define EDGE_NITS 1400.0f
#define HIT_NITS 80000.0f

/* Enough of a ship to fit a shell to. */
#define ENOUGH_TRIANGLES 20000

/* The game's plume before it is stretched: shields go round the engines' jets too. */
#define PLUME_LENGTH 18.0f
#define PLUME_NOZZLE 1.3f
#define PLUME_SIDES 6

static const float gold[3] = { 1.0f, 0.62f, 0.2f };
static const float sea[3] = { 0.1f, 0.85f, 0.7f };
static const float failing[3] = { 1.0f, 0.13f, 0.03f };	/* the light of a hit on a weak one */

static const char * const style_names[SHIELD_NSTYLES] = { "glass", "rounded", "facets", "cubes", "bubble",
					"panels", "cells", "net" };

/* A shell, fitted once to each shape of ship. */
static struct shell {
	const struct mesh *ship;		/* what it was fitted to: the game's, */
	const struct mesh_slide *slide;		/* or this in its place */
	struct shield_fit how;
	enum { UNFITTED, FITTED, HOPELESS } state;
	union vec3 *hull;			/* three corners to a triangle */
	int nhull;				/* triangles, the jets with them, */
	int nship;				/* and the ship's own, which are first */
	struct shield_form form;
	struct mesh *mesh;
} shell[MAX_SHELLS];
static int nshells;

static struct struck {
	const struct entity *e;			/* only to know it by; NULL if this is free */
	const struct mesh *ship;
	int is_station;
	float strength;
	int nstrikes;
	struct strike {
		union vec3 way;			/* from the ship to the hit, as the ship lies */
		enum hdr_hit_kind kind;
		double when;
		int placed;			/* whether these, on the bare hull, are known */
		union vec3 at, normal;
	} strike[HDR_SHIELD_MAX_HITS];
	struct hdr_shield look;
	/* Where it is in the frame being made, if it is. */
	const struct shell *shell;
	union vec3 pos;
	union quat orientation;
	float scale;
} struck[MAX_STRUCK];
static pthread_mutex_t struck_lock = PTHREAD_MUTEX_INITIALIZER;

static double now;

/* How far each lights a shield, 0 to 1. */
static const float power_of[] = { [HDR_HIT_BOLT] = 0.25f, [HDR_HIT_BEAM] = 0.5f, [HDR_HIT_TORPEDO] = 1.0f };

/* And how big a hole each makes in a bare hull, to a torpedo's. */
static const float hole_of[] = { [HDR_HIT_BOLT] = 0.25f, [HDR_HIT_BEAM] = 0.4f, [HDR_HIT_TORPEDO] = 1.0f };

static double clock_now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double) t.tv_sec + 1e-9 * (double) t.tv_nsec;
}

void hdr_shield_struck(const struct entity *e, const union vec3 *way, enum hdr_hit_kind kind,
			float strength, int is_station)
{
	struct struck *s = NULL;
	struct strike *k;
	double t = clock_now();
	union quat back;
	int i;

	if (!e || !e->high_poly || vec3_dot(way, way) <= 0.0f)
		return;
	pthread_mutex_lock(&struck_lock);
	for (i = 0; i < MAX_STRUCK && !s; i++)
		if (struck[i].e == e && struck[i].ship == e->high_poly)
			s = &struck[i];
	for (i = 0; i < MAX_STRUCK && !s; i++)
		if (!struck[i].e)
			s = &struck[i];
	if (!s) {
		pthread_mutex_unlock(&struck_lock);
		return;
	}
	if (s->e != e) {
		s->nstrikes = 0;
		s->e = e;
		s->ship = e->high_poly;
	}
	s->is_station = is_station;
	s->strength = strength;
	if (s->nstrikes < HDR_SHIELD_MAX_HITS) {
		k = &s->strike[s->nstrikes++];
	} else {
		k = &s->strike[0];		/* the oldest */
		for (i = 1; i < s->nstrikes; i++)
			if (s->strike[i].when < k->when)
				k = &s->strike[i];
	}
	quat_inverse(&back, &e->orientation);
	quat_rot_vec(&k->way, way, &back);
	vec3_normalize_self(&k->way);
	k->kind = kind;
	k->placed = 0;
	k->when = t;
	pthread_mutex_unlock(&struck_lock);
}

void hdr_shields_begin(void)
{
	int i, j;

	now = clock_now();
	pthread_mutex_lock(&struck_lock);
	for (i = 0; i < MAX_STRUCK; i++) {
		struct struck *s = &struck[i];

		for (j = 0; j < s->nstrikes;) {
			if ((now - s->strike[j].when) * PACE > HIT_LIFE)
				s->strike[j] = s->strike[--s->nstrikes];
			else
				j++;
		}
		if (s->nstrikes == 0)
			s->e = NULL;
		s->shell = NULL;
	}
	pthread_mutex_unlock(&struck_lock);
}

/* 0 to 1, the same for the same n and channel. */
static float hash(int n, uint32_t channel)
{
	uint32_t h = (uint32_t) n * 0x9e3779b1u ^ channel * 0x85ebca6bu;

	h ^= h >> 16;
	h *= 0x7feb352du;
	h ^= h >> 15;
	h *= 0x846ca68bu;
	h ^= h >> 16;
	return (float) (h >> 8) / (float) (1 << 24);
}

/* 0 while the shield is strong, and 1 when it is all but gone; the shader has the same. */
static float weakness(float strength)
{
	float x = (strength - 0.15f) / (0.8f - 0.15f);

	x = fminf(fmaxf(x, 0.0f), 1.0f);
	return 1.0f - x * x * (3.0f - 2.0f * x);
}

/* The shell as a mesh, each vertex with its panel's number in w and its distances to that panel's
 * sides in the tangent, for the shader. */
static struct mesh *shell_mesh(const struct shield_form *f)
{
	struct mesh *m = calloc(1, sizeof(*m));
	int i, j;

	if (!m)
		return NULL;
	m->geometry_mode = MESH_GEOMETRY_TRIANGLES;
	m->ntriangles = f->ntriangles;
	m->nvertices = f->ntriangles * 3;
	m->t = calloc(m->ntriangles, sizeof(*m->t));
	m->v = calloc(m->nvertices, sizeof(*m->v));
	if (!m->t || !m->v) {
		mesh_free(m);
		return NULL;
	}
	for (i = 0; i < m->ntriangles; i++) {
		const struct shield_form_triangle *t = &f->triangle[i];

		for (j = 0; j < 3; j++) {
			struct vertex *v = &m->v[i * 3 + j];

			m->t[i].v[j] = v;
			v->x = t->at[j].v.x;
			v->y = t->at[j].v.y;
			v->z = t->at[j].v.z;
			v->w = t->follows[j] + 1024.0f * t->kind;	/* small enough to be exact */
			m->t[i].vnormal[j].x = t->normal[j].v.x;
			m->t[i].vnormal[j].y = t->normal[j].v.y;
			m->t[i].vnormal[j].z = t->normal[j].v.z;
			m->t[i].vtangent[j].x = t->edge[j][0];
			m->t[i].vtangent[j].y = t->edge[j][1];
			m->t[i].vtangent[j].z = t->edge[j][2];
		}
		m->t[i].n = m->t[i].vnormal[0];
	}
	m->radius = mesh_compute_radius(m);
	return m;
}

/* The one that fits shells, as some take many frames: whose turn it is with one is all that the lock is
 * for. */
static struct shell *to_fit;
static int fit_done;
static pthread_mutex_t fit_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t fit_asked = PTHREAD_COND_INITIALIZER;

static void *fit_shells(__attribute__((unused)) void *unused)
{
	pthread_mutex_lock(&fit_lock);
	for (;;) {
		struct shell *s;

		while (!to_fit || fit_done)
			pthread_cond_wait(&fit_asked, &fit_lock);
		s = to_fit;
		pthread_mutex_unlock(&fit_lock);
		if (s->hull && shield_form_fit(&s->form, s->hull, s->nhull, &s->how) == 0)
			s->mesh = shell_mesh(&s->form);
		pthread_mutex_lock(&fit_lock);
		fit_done = 1;
	}
	return NULL;
}

/* Takes in the shell last fitted, and sends for the next. */
static void fit_some(void)
{
	static int started;
	pthread_t thread;
	int i;

	pthread_mutex_lock(&fit_lock);
	if (to_fit && fit_done) {
		to_fit->state = to_fit->mesh ? FITTED : HOPELESS;
		to_fit = NULL;
		fit_done = 0;
	}
	for (i = 0; i < nshells && !to_fit; i++)
		if (shell[i].state == UNFITTED)
			to_fit = &shell[i];
	if (to_fit && !started) {
		started = pthread_create(&thread, NULL, fit_shells, NULL) == 0;
		if (!started) {
			fprintf(stderr, "hdr_shields: cannot start a thread to fit shields\n");
			to_fit->state = HOPELESS;
			to_fit = NULL;
		}
	}
	pthread_cond_signal(&fit_asked);
	pthread_mutex_unlock(&fit_lock);
}

/* The corners of what a shell is to go round: the ship, by its detailed model if it has one, and its
 * engines' jets. */
static void gather_hull(struct shell *s, unsigned int race)
{
	const struct mesh_slide_level *l = NULL;
	const struct thrust_attachment_point *ap = hdr_model_ports(s->ship, race);
	int i, j, k, n, nports = ap ? ap->nports : 0;
	union vec3 *p;

	for (i = 0; s->slide && i < s->slide->nlevels; i++) {
		l = &s->slide->level[i];
		if (l->nindices <= 3 * ENOUGH_TRIANGLES)
			break;
	}
	n = l ? l->nindices / 3 : s->ship->ntriangles;
	p = malloc(sizeof(*p) * 3 * (n + nports * PLUME_SIDES));
	s->hull = p;
	s->nhull = n + nports * PLUME_SIDES;
	s->nship = n;
	if (!p)
		return;
	for (i = 0; i < n; i++)
		for (j = 0; j < 3; j++, p++) {
			if (l) {
				const float *at = l->v[l->index[3 * i + j]].pos;

				vec3_init(p, at[0], at[1], at[2]);
			} else {
				const struct vertex *v = s->ship->t[i].v[j];

				vec3_init(p, v->x, v->y, v->z);
			}
		}
	for (i = 0; i < nports; i++)		/* from the outlet's middle to the jet's far end */
		for (j = 0; j < PLUME_SIDES; j++)
			for (k = 0; k < 3; k++, p++) {
				float angle = 2.0f * (float) M_PI * (j + (k == 2)) / PLUME_SIDES;

				vec3_init(p, k ? -PLUME_LENGTH : 0.0f, k ? PLUME_NOZZLE * cosf(angle) : 0.0f,
						k ? PLUME_NOZZLE * sinf(angle) : 0.0f);
				vec3_mul_self(p, ap->port[i].scale);
				vec3_add_self(p, &ap->port[i].pos);
			}
}

/* The shell for what D draws, if it is ready. */
static struct shell *shell_for(const struct hdr_drawable *d, const struct mesh *ship, int is_station,
				unsigned int race)
{
	const char *name = is_station ? "glass" : hdr_model_shield(race);
	struct shell *s;
	int i, style = SHIELD_ROUNDED;

	for (i = 0; i < nshells; i++)
		if (shell[i].ship == ship && shell[i].slide == d->slide && shell[i].how.split == is_station)
			return shell[i].state == FITTED ? &shell[i] : NULL;
	if (nshells >= MAX_SHELLS || ship->radius <= 0.0f)
		return NULL;
	for (i = 0; name && i < SHIELD_NSTYLES; i++)
		if (strcmp(style_names[i], name) == 0)
			style = i;
	s = &shell[nshells++];
	memset(s, 0, sizeof(*s));
	s->ship = ship;
	s->slide = d->slide;
	s->how.style = style;
	s->how.split = is_station;
	s->how.hug = HUG;
	s->how.margin = MARGIN * d->m->radius;
	s->how.count = style == SHIELD_CUBES ? CUBES : style == SHIELD_PANELS ? PLATES : FACETS;
	gather_hull(s, race);
	return NULL;
}

/* A ship's shield as it is lit now. */
struct lit {
	const struct shell *shell;
	struct hdr_shield *look;
	struct shield_hit moved_by[HDR_SHIELD_MAX_HITS];	/* the same hits as look has */
	float weak;
};

/* What a panel's distance from a hit is measured to: its middle, or its cube's, so that all the
 * sides of one light alike. */
static void panel_middle(const struct shell *s, const struct shield_form_triangle *t, union vec3 *at)
{
	*at = t->at[0];		/* its panel's middle; and a square's is half a cube from its sides */
	if (s->form.style == SHIELD_CUBES) {
		union vec3 in;

		vec3_mul(&in, &t->normal[0], -t->edge[0][0]);
		vec3_add_self(at, &in);
	}
}

/* How lit a hit leaves a panel, by its shares of the pool of light and of the rim that runs out ahead of
 * it.  The shield is excited all at once, and then settles: quickly to begin with, and then for seconds,
 * so that it glows wherever it has lately been under fire.  pool() in the shader does the same. */
static float excited(float share, float rim, float since)
{
	float settling = 0.45f * expf(-since / 0.35f) + 0.55f * expf(-since / 1.5f);

	return (1.5f * share * settling + 0.6f * rim * expf(-since / 0.4f)) *
			fminf(1.0f, fmaxf(0.0f, HIT_LIFE - since));
}

/* A hit's light on the panels, for the styles that have them: the pool of it that swells and sinks on
 * the rounded skin (see pool() in pbr_shield.shader), so that it goes as far on every style, but with
 * each panel all lit alike. */
static void add_pool(struct lit *lit, int panel, const union vec3 *at, float power, float age)
{
	const struct shell *s = lit->shell;
	float reach = (0.1f + 0.62f * power) * (1.0f - 0.75f * expf(-age * 7.0f)) * s->mesh->radius;
	union vec3 from = *at, middle;
	int i;

	for (i = 0; i < s->form.nparts; i++) {
		float x = vec3_dist(&s->form.middle[i], &s->form.middle[panel]) / reach, rim = (x - 0.92f) / 0.2f;

		lit->look->panel[i] += excited(expf(-2.2f * x * x), expf(-rim * rim), age);
	}
	if (s->form.nparts)
		return;		/* and how weak it is shows by its parts, not by any going dark */
	for (i = 0; i < s->form.ntriangles; i++)
		if (s->form.triangle[i].panel == panel) {	/* the one struck is lit in full */
			panel_middle(s, &s->form.triangle[i], &from);
			break;
		}
	for (i = 0; i < s->form.ntriangles; i++) {
		const struct shield_form_triangle *t = &s->form.triangle[i];
		float x, rim, share;

		if (i && t->panel == t[-1].panel)
			continue;	/* once for each panel */
		panel_middle(s, t, &middle);
		x = vec3_dist(&middle, &from) / reach;
		rim = (x - 0.92f) / 0.2f;
		share = expf(-2.2f * x * x);
		lit->look->panel[t->panel] += excited(share, expf(-rim * rim), age);
		/* A weak shield's panel goes out after it, and is slow to come back. */
		lit->look->idle[t->panel] *= 1.0f - lit->weak * share * fmaxf(0.0f, 1.0f - age / HIT_DARK);
	}
}

/* A hit on a panel, this hard, that began age seconds ago ago: its light on every panel, and
 * the place itself. */
static void add_hit(struct lit *lit, int panel, const union vec3 *at, float power, float age)
{
	int slot = lit->look->nhits;
	float *hit;

	if (age < 0.0f || age > HIT_LIFE || slot >= HDR_SHIELD_MAX_HITS)
		return;
	if (!shield_form_smooth(lit->shell->form.style))
		add_pool(lit, panel, at, power, age);
	lit->look->nhits++;
	lit->look->power[slot] = power;
	hit = lit->look->hit[slot];
	hit[0] = at->v.x;
	hit[1] = at->v.y;
	hit[2] = at->v.z;
	hit[3] = age;
	lit->moved_by[slot].at = *at;
	lit->moved_by[slot].panel = panel;
	lit->moved_by[slot].power = power;
	lit->moved_by[slot].age = age;
}

/* The skin attends to what struck it last: each newer hit quiets the light of those before it, so that
 * under steady fire patterns do not pile up and hide the ship. */
static void attend(struct hdr_shield *l)
{
	int i, j;

	for (i = 0; i < l->nhits; i++) {
		l->attended[i] = 1.0f;
		for (j = 0; j < l->nhits; j++) {
			float x = fminf(l->hit[j][3] / 0.25f, 1.0f);

			if (l->hit[j][3] < l->hit[i][3])
				l->attended[i] *= 1.0f - 0.6f * (0.5f + 0.5f * l->power[j]) * x * x * (3.0f - 2.0f * x);
		}
	}
}

/* Where its parts are, for a style that has them, and which of them there are. */
static void move_shell(struct lit *lit)
{
	static struct shield_part_motion m[SHIELD_FORM_MAX_PARTS];
	struct hdr_shield *l = lit->look;
	const struct shell *s = lit->shell;
	int i, n;

	l->nmoved = 0;
	if (s->form.nparts <= 0)
		return;
	n = s->form.nparts;
	if (n > SHIELD_FORM_MAX_PARTS)
		n = SHIELD_FORM_MAX_PARTS;
	if (n > HDR_SHIELD_MAX_MOVED)
		n = HDR_SHIELD_MAX_MOVED;
	if (n > HDR_SHIELD_MAX_PANELS)
		n = HDR_SHIELD_MAX_PANELS;
	shield_motion(&s->form, lit->moved_by, l->nhits, l->strength, l->time, m);
	l->nmoved = n;
	for (i = 0; i < l->nmoved; i++) {
		memcpy(l->move[i], m[i].row, sizeof(l->move[i]));
		l->idle[i] *= m[i].shown;
		l->panel[i] *= m[i].shown;
	}
}

float hdr_shield_excited(const struct entity *e)
{
	float newest = HIT_LIFE;
	int i, j;

	pthread_mutex_lock(&struck_lock);
	for (i = 0; i < MAX_STRUCK; i++) {
		if (struck[i].e != e || struck[i].ship != e->high_poly || struck[i].strength < DOWN)
			continue;
		for (j = 0; j < struck[i].nstrikes; j++)
			newest = fminf(newest, (float) (now - struck[i].strike[j].when) * PACE);
	}
	pthread_mutex_unlock(&struck_lock);
	newest = clampf(1.0f - newest / HIT_LIFE, 0.0f, 1.0f);
	return newest * newest;
}

int hdr_shield_dress(struct hdr_drawable *drawn, const struct hdr_drawable *d, const struct entity *e)
{
	static struct struck copy;		/* so as not to keep the lock */
	struct hdr_shield *l = NULL;
	const struct shell *s;
	struct lit lit;
	float newest = HIT_LIFE;
	int i, tick = (int) fmod(now * PACE * FLICKER_HZ, 1e6), number = 0;
	const float *color;

	pthread_mutex_lock(&struck_lock);
	for (i = 0; i < MAX_STRUCK && !l; i++)
		if (struck[i].e && struck[i].e == e && struck[i].ship == e->high_poly) {
			copy = struck[i];
			l = &struck[i].look;	/* that only this thread uses */
			number = i;
		}
	pthread_mutex_unlock(&struck_lock);
	if (!l)
		return 0;
	fit_some();
	s = shell_for(d, e->high_poly, copy.is_station, copy.is_station ? 0 : hdr_model_race(e->high_poly));
	if (!s)
		return 0;
	struck[number].shell = s;	/* as with look */
	struck[number].pos = d->pos;
	struck[number].orientation = d->orientation;
	struck[number].scale = d->scale;
	if (copy.strength < DOWN)
		return 0;

	lit.shell = s;
	lit.look = l;
	lit.weak = weakness(copy.strength);
	color = s->form.style == SHIELD_CELLS ? sea : gold;
	memset(l, 0, sizeof(*l));
	l->style = s->form.style;
	l->strength = copy.strength;
	l->time = (float) fmod(now * PACE, 1000.0);
	for (i = 0; i < 3; i++) {
		l->color[i] = color[i];
		l->hit_color[i] = color[i] + (failing[i] - color[i]) * lit.weak;
		l->center[i] = s->form.center.vec[i];
	}
	l->pane_nits = PANE_NITS;
	l->edge_nits = EDGE_NITS;
	l->hit_nits = HIT_NITS;
	l->size = s->form.style == SHIELD_BUBBLE ? s->form.radius : s->mesh->radius;
	l->npanels = s->form.npanels;
	for (i = 0; i < l->npanels; i++) {
		float unsteady = fmaxf(0.0f, 1.0f - copy.strength / FLICKER_BELOW);

		/* Each panel by itself drops out for a moment now and then. */
		l->idle[i] = l->strength *
				(hash(tick, 100 + i + 1000 * number) < 0.6f * unsteady ? 0.15f : 1.0f);
	}
	for (i = 0; i < copy.nstrikes; i++) {
		float age = (float) (now - copy.strike[i].when) * PACE;
		union vec3 from, inward, at;
		int panel;

		vec3_mul(&from, &copy.strike[i].way, 3.0f * s->form.radius);
		vec3_add_self(&from, &s->form.center);
		vec3_mul(&inward, &copy.strike[i].way, -1.0f);
		panel = shield_form_strike(&s->form, &from, &inward, &at);
		if (panel >= 0)
			add_hit(&lit, panel, &at, power_of[copy.strike[i].kind], age);
		newest = fminf(newest, age);
	}
	l->rest = REST * fminf(1.0f, fmaxf(0.0f, (HIT_LIFE - newest) / LEAVING));
	attend(l);
	/* More hits excite it further, but never without end. */
	for (i = 0; i < l->npanels; i++)
		l->panel[i] = 1.6f * (1.0f - expf(-l->panel[i] / 1.6f));
	move_shell(&lit);

	memset(drawn, 0, sizeof(*drawn));
	drawn->m = s->mesh;
	drawn->pos = d->pos;
	drawn->orientation = d->orientation;
	drawn->scale = d->scale;
	drawn->alpha = 1.0f;
	drawn->no_cast_shadow = 1;
	drawn->shield = l;
	return 1;
}

/* Where a line from from in the unit direction dir first meets a hull, as far on as this at the most, and
 * the unit normal there, toward from; all in the ship's own space.  0 if it does not. */
static int strike_hull(const struct shell *s, const union vec3 *from, const union vec3 *dir, float most,
			float *far, union vec3 *normal)
{
	int i, found = 0;

	for (i = 0; s->hull && i < s->nship; i++) {	/* Moller and Trumbore */
		const union vec3 *c = &s->hull[3 * i];
		union vec3 ab, ac, p, q, to;
		float det, u, v, t;

		vec3_sub(&ab, &c[1], &c[0]);
		vec3_sub(&ac, &c[2], &c[0]);
		vec3_cross(&p, dir, &ac);
		det = vec3_dot(&ab, &p);
		if (fabsf(det) < 1.0e-9f)
			continue;
		vec3_sub(&to, from, &c[0]);
		u = vec3_dot(&to, &p) / det;
		if (u < 0.0f || u > 1.0f)
			continue;
		vec3_cross(&q, &to, &ab);
		v = vec3_dot(dir, &q) / det;
		if (v < 0.0f || u + v > 1.0f)
			continue;
		t = vec3_dot(&ac, &q) / det;
		if (t < 0.0f || t > most)
			continue;
		most = t;
		found = 1;
		vec3_cross(normal, &ab, &ac);
	}
	if (!found)
		return 0;
	*far = most;
	vec3_normalize_self(normal);
	if (vec3_dot(normal, dir) > 0.0f)
		vec3_mul_self(normal, -1.0f);
	return 1;
}

float hdr_shield_beam_reach(const union vec3 *from, const union vec3 *dir, float length)
{
	union vec3 end;
	int i, j;

	vec3_mul(&end, dir, length);
	vec3_add_self(&end, from);
	pthread_mutex_lock(&struck_lock);
	for (i = 0; i < MAX_STRUCK; i++) {
		struct struck *s = &struck[i];
		union vec3 start, way, at, normal;
		union quat back;
		float radius, far;

		if (!s->e || !s->shell)
			continue;
		radius = s->shell->mesh->radius * s->scale;
		if (vec3_dist(&s->pos, &end) > 0.5f * radius + 8.0f || vec3_dist(&s->pos, from) < radius)
			continue;
		quat_inverse(&back, &s->orientation);
		vec3_sub(&start, from, &s->pos);
		quat_rot_vec_self(&start, &back);
		vec3_mul_self(&start, 1.0f / s->scale);
		quat_rot_vec(&way, dir, &back);
		if (s->strength >= DOWN) {
			if (shield_form_strike(&s->shell->form, &start, &way, &at) >= 0)
				length = fminf(length, vec3_dist(&start, &at) * s->scale);
			break;
		}
		if (!strike_hull(s->shell, &start, &way, 1.2f * length / s->scale, &far, &normal))
			break;
		length = far * s->scale;
		for (j = 0; j < s->nstrikes; j++) {	/* its sparks fly from where it ends */
			struct strike *k = &s->strike[j];

			if (k->kind != HDR_HIT_BEAM || k->placed || vec3_dot(&k->way, &way) > -0.9f)
				continue;
			k->placed = 1;
			k->normal = normal;
			vec3_mul(&k->at, &way, far);
			vec3_add_self(&k->at, &start);
		}
		break;
	}
	pthread_mutex_unlock(&struck_lock);
	return length;
}

/* Where a hit is on the hull: straight in from its way, or if that goes through a gap, somewhere on the
 * hull from there. */
static void place_strike(const struct shell *s, struct strike *k)
{
	float out = 2.0f * s->mesh->radius, far;
	union vec3 from, dir, aim;
	int i;

	vec3_mul(&from, &k->way, out);
	vec3_mul(&dir, &k->way, -1.0f);
	for (i = 0; i < 4; i++) {
		if (strike_hull(s, &from, &dir, 2.0f * out, &far, &k->normal)) {
			vec3_mul(&k->at, &dir, far);
			vec3_add_self(&k->at, &from);
			k->placed = 1;
			return;
		}
		aim = s->hull[3 * (int) (hash((int) fmod(k->when * 1000.0, 1.0e9), i) * (s->nship - 1))];
		vec3_sub(&dir, &aim, &from);
		vec3_normalize_self(&dir);
	}
	k->placed = -1;		/* nowhere */
}

int hdr_shields_bare_hits(struct hdr_bare_hit *hit, int max)
{
	int i, j, n = 0;

	pthread_mutex_lock(&struck_lock);
	for (i = 0; i < MAX_STRUCK; i++) {
		struct struck *s = &struck[i];

		if (!s->e || !s->shell || !s->shell->hull || s->shell->nship < 1 || s->strength >= DOWN)
			continue;
		for (j = 0; j < s->nstrikes && n < max; j++) {
			struct strike *k = &s->strike[j];
			double age = now - k->when;

			if (age < 0.0 || age > HULL_HIT_LIFE)
				continue;
			if (!k->placed && (k->kind != HDR_HIT_BEAM || age > BEAM_WAITS)) {
				place_strike(s->shell, k);
				if (k->placed > 0)
					hdr_hull_leak_open(s->e, &k->at, &k->normal, hole_of[k->kind]);
			}
			if (k->placed <= 0)
				continue;
			hit[n].kind = k->kind;
			hit[n].age = (float) age;
			hit[n].seed = (unsigned int) fmod(k->when * 1000.0, 1.0e9);
			quat_rot_vec(&hit[n].normal, &k->normal, &s->orientation);
			quat_rot_vec(&hit[n].at, &k->at, &s->orientation);
			vec3_mul_self(&hit[n].at, s->scale);
			vec3_add_self(&hit[n].at, &s->pos);
			n++;
		}
	}
	pthread_mutex_unlock(&struck_lock);
	return n;
}
