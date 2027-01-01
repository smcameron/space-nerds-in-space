/*
	shadow_lab: a standalone scene sandbox for iterating on the cascaded shadow
	mapping (CSM) shaders.  It loads a small scene of ships and a planet, lets you
	fly a free camera around, and (in later phases) possess ships, orbit the sun,
	and toggle the shadow debug views live.  It is deliberately not a physically
	plausible simulation; it exists only to make the shadow shaders quick to evaluate.

	THIS FILE IS AI-GENERATED AND IS PLACED IN THE PUBLIC DOMAIN.

	This is a self-contained ancillary tool: it links the SNIS engine but adds no
	logic to the core game.  Per CONTRIBUTING.md, AI-generated ancillary tooling is
	permitted when clearly marked as such and dedicated to the public domain.  The
	author(s) disclaim all copyright and neighboring rights to this file to the
	fullest extent permitted by law.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>
#include <errno.h>
#include <limits.h>
#include <getopt.h>
#include <locale.h>

#ifdef __APPLE__
#include <SDL2.h>
#else
#include <SDL.h>
#endif

#include "mtwist.h"
#include "vertex.h"
#include "triangle.h"
#include "open-simplex-noise.h"
#include "snis_ship_type.h"
#include "snis_graph.h"
#include "graph_dev.h"
#include "black_hole_lens.h"
#include "quat.h"
#include "material.h"
#include "entity.h"
#include "mesh.h"
#include "stl_parser.h"
#include "mathutils.h"
#include "snis_typeface.h"
#include "snis_cardinal_colors.h"
#include "star_light.h"
#include "solarsystem_config.h"
#include "snis_asset_dir.h"
#include "string-utils.h"
#include "opengl_cap.h"
#include "build_info.h"
#include "png_utils.h"
#include "arraysize.h"
#include "snis_xwindows_hacks.h"
#ifndef USE_GLES
#include "hdr/hdr_entities.h"
#include "hdr/hdr_renderer.h"
#endif

#define DEFAULT_FOV (40.0 * M_PI / 180.0)
#define FPS 60

static int SCREEN_WIDTH = 1600;
static int SCREEN_HEIGHT = 900;
static int screen_offset_x;
static int screen_offset_y;
static int window_manager_can_constrain_aspect_ratio = 0;
static float original_aspect_ratio;
static int time_to_set_window_size = 0;
static int real_screen_width;
static int real_screen_height;
static char *program;
static float FOV = DEFAULT_FOV;
static int display_frame_stats = 1;
static int frame_counter = 0;
static int reload_shaders = 0;
static int use_hdr = 0;			/* draw with the HDR renderer; see hdr/hdr_renderer.h */
static const char *picture_file;	/* save a picture here, say how long a frame takes, and quit */
static double picture_draw_time = 1.0e6;	/* the least of its frames, as others may be drawing too */
#define PICTURE_FRAME 240		/* once the textures have loaded and the exposure has settled */
static int helpmode = 0;
static int help_page = 0;
static SDL_Window *screen;

/* The scene.  A fixed-capacity list of objects rebuilt into the entity context each frame. */
#define MAX_SCENE_OBJECTS 64
enum scene_object_kind { SCENE_SHIP, SCENE_PLANET, SCENE_ATMOSPHERE, SCENE_ASTEROID,
				SCENE_STARBASE, SCENE_BLACK_HOLE };
struct scene_object {
	enum scene_object_kind kind;
	struct mesh *mesh;
	struct material *material;
	union vec3 pos;
	union quat orientation;
	/* Heading angles, in radians.  orientation is rebuilt from these rather than being
	 * rotated in place; see orientation_from_angles(). */
	float yaw, pitch, roll;
	/* This ship's gun turret: where it sits on the hull, in the model's own (already
	 * scaled) coordinates, and where it is currently aimed.  Every ship carries its own,
	 * so possessing a different ship aims a different turret and the others hold their
	 * aim.  See turret_mount_point(). */
	union vec3 turret_mount;
	float turret_azimuth, turret_elevation;
	/* Entity alpha.  Only the atmosphere shell uses anything but 1.0; snis_client draws it
	 * at 0.5, and MATERIAL_ATMOSPHERE multiplies its own u_Alpha by this. */
	float alpha;
	float scale;
	int color;
	int no_cast_shadow;
};
static struct scene_object scene[MAX_SCENE_OBJECTS];
static int scene_object_count;
static int planet_index = -1; /* scene[] index of the planet, for live radius/distance edits */
/* scene[] index of the atmosphere shell.  snis_client parents the shell to the planet
 * (update_entity_parent() in its update_planet()) so it inherits position and scale; the lab
 * builds a flat scene[] with no parenting, so update_atmosphere() slaves it by hand instead. */
static int atmosphere_index = -1;
/* Unit bearing of the tunable planet in the ecliptic, set at build time.  The distance dial
 * slides it along this line, so moving it cannot change which way it lies relative to the
 * other planet -- the bearing separation between the two is the whole point of having two. */
static union vec3 planet_bearing = { { 1.0, 0.0, 0.0 } };
static float scene_scale = 1000.0; /* characteristic spacing of the scene, set at load time */

/* Free-fly camera. */
static union vec3 cam_pos = { { -2500.0, 1500.0, -2500.0 } };
static union quat cam_orientation = IDENTITY_QUAT_INITIALIZER;
/* The camera's heading, which cam_orientation is rebuilt from each frame.  See
 * orientation_from_angles() for why the orientation is not rotated in place. */
static float cam_yaw, cam_pitch, cam_roll;
static float move_speed; /* per-frame translation, derived from scene_scale */

/* Possession: the fly controls drive either the free camera (slot -1) or one ship, which the
 * camera then chases.  Tab cycles free camera -> ship 0 -> ... -> free camera. */
static int controlled_slot = -1;
static int ship_slots[MAX_SCENE_OBJECTS]; /* scene[] indices of ships, in possess order */
static int ship_slot_count;

/* Arcade "atmospheric" flight for the possessed ship: it flies where its nose points, with
 * throttle acceleration and drag (momentum) rather than realistic 6-DOF space flight.  The
 * chase camera trails behind and above and eases toward its target, catching up to the ship's
 * heading faster the quicker you go. */
static float ship_speed;      /* current speed along the nose, world units per SECOND */
static float ship_max_speed;  /* set from the scene scale in build_scene */
static float ship_accel;      /* throttle acceleration, units per second per second */
/* Seconds since the previous frame.  Every rate below is per second and is scaled by this,
 * so the lab flies the same on any machine.  It used to be per FRAME, which made every
 * speed a function of how fast the host could draw -- fine for eyeballing a shadow, useless
 * for tuning anything whose look depends on how fast you are travelling. */
static float frame_dt = 1.0f / (float) FPS;
/* Multiplier on every flight speed.  The lab's speeds are derived from its own scene scale,
 * which is a couple of hundred units across -- right for easing a ship through a penumbra
 * band, and about fourteen times slower than the game's ship, which does 900 units/sec
 * (MAX_PLAYER_VELOCITY 30 per tick at 30Hz).  The star field is tuned in tens of thousands
 * of units, so judging its drift needs the game's speed, not the lab's.  Rather than pick
 * one and break the other, make it a dial and put the resulting speed on the HUD. */
static float speed_scale = 1.0;
/* The chase rig's orientation trails the ship's a little; the camera is placed behind and
 * above within this (lagged) frame and looks at the ship, so a turn briefly shows the ship
 * from the side before the camera swings in behind it. */
static union quat chase_cam_orientation = IDENTITY_QUAT_INITIALIZER;
static int chase_initialized;  /* 0 to snap the rig to the ship on the first possessed frame */

/* Turret view (F2 while possessing a ship): a faithful copy of the gun turret rig that
 * snis_client's show_weapons_camera_view() sets up, so the CSM can be evaluated at the scale
 * the gunner actually sees.  This is the one view in the game where the camera sits *inside*
 * the shadow-casting geometry, so it stresses the cascade fit differently from every other
 * view.  Everything here mirrors snis_client.c: the mount point, the eye offset above the
 * turret, the near plane and the field of view.  The values are quoted rather than shared
 * because they are #defines private to snis_client.c. */
/* snis_client hardcodes the mount at (-4, 5.45, 0) * SHIP_MESH_SCALE, because the game only
 * ever puts a turret on the player's ship.  Here any ship can be possessed, so derive the
 * mount from the hull's bounding box instead: on the centreline, a third of the way back from
 * the nose, sitting just clear of the top surface.  The two fractions below reproduce the
 * game's authored position on the wombat to the centimetre, and place the turret sensibly on
 * hulls of any size or shape. */
#define TURRET_MOUNT_LENGTHWISE (0.325) /* station along the hull, as a fraction from the tail */
#define TURRET_EYE_LIFT (0.75 * SHIP_MESH_SCALE)  /* view_offset, in the turret's own frame */
#define TURRET_NEAR_PLANE (1.6666 * SHIP_MESH_SCALE) /* NEAR_CAMERA_PLANE * SHIP_MESH_SCALE */
#define TURRET_FOV (45.0 * M_PI / 180.0)          /* ANGLE_OF_VIEW, at zoom 0 */
static int turret_view = 0;    /* 1 = look through the possessed ship's turret */
/* The turret's aim in the ship's local frame, i.e. snis_client's weap_orientation.  The mouse
 * drives this instead of the ship's heading while in turret view, exactly as the weapons
 * station works: the gunner aims, they do not steer.
 *
 * A turret has two degrees of freedom and no roll, so it is held as azimuth and elevation and
 * the quaternion is rebuilt from them.  That also makes its travel limits expressible: the
 * elevation range is the game's, from snis_server.c's turret_move(), which stops the barrel
 * before it can swing down through the hull it is bolted to. */
#define TURRET_ELEVATION_LOWER_LIMIT (-30.0 * M_PI / 180.0) /* snis_server.c turret_move() */
#define TURRET_ELEVATION_UPPER_LIMIT (90.0 * M_PI / 180.0)
static struct mesh *turret_mesh;

static float mouse_sensitivity = 0.003;
static float roll_rate = 0.02f * (float) FPS; /* radians per second */
static float ambient_light = 0.015; /* match snis_client's default so lighting mirrors the game */
static int shadow_debug_mode = 0;   /* 0 = off, 1 = shadow factor, 2 = cascade index */
static int mouse_look_active = 0;
static float mouse_accum_dx = 0.0;
static float mouse_accum_dy = 0.0;

/* Which parameter mode is up, or -1 to fly.  See the parameter grid further down: the modes
 * borrow the movement keys, so nearly every continuously-polled control has to ask first. */
static int active_lab_mode = -1;

static int lab_tuning(void)
{
	return active_lab_mode >= 0;
}

/* Sun.  Stored as an orbit (azimuth/elevation/distance) about the scene centre so it can be
 * swept live with the arrow keys; sun_pos is derived from it each frame.  sun_radius is the
 * star's world-unit radius that drives the analytic planet-shadow penumbra (mirrors
 * snis_client's star_radius). */
static union vec3 scene_center = { { 0.0, 0.0, 0.0 } };
static union vec3 sun_pos = { { 40000.0, 60000.0, 30000.0 } };
static float sun_azimuth = 0.6;
/* Elevation 0 puts the sun in the ecliptic, level with the planets and the ship cluster, so
 * azimuth alone drags a planet across it. */
static float sun_elevation = 0.0;
static float sun_distance = 90000.0;
static float sun_radius = 2812.5; /* = default star_diameter (5625) / 2 */
static float deepest_planet_shade = 0.0; /* deepest analytic ship shading this frame, for the HUD */

/* The sun is drawn with the dedicated sun shader (MATERIAL_SUN): a world-scale solid disc plus
 * a screen-scale procedural bloom.  The billboard is sized to the bloom's on-screen extent (a
 * fraction of the camera distance) but never smaller than the disc, and the shader's disc
 * radius is set each frame from sun_radius / billboard size so the disc stays world-scale
 * (grows as you approach) while the bloom stays a constant apparent size. */
#define SUN_BILLBOARD_MARGIN 1.1 /* billboard is this much larger than the glow's visible extent, so the
				   * falloff is never clipped off square at the quad's edge */
static float sun_temperature = 5980.0; /* Kelvin; sets the star's blackbody colour.  A fit of sun.png's
					* glow hue to the blackbody locus lands on 5980K, which is
					* long-standing default was already the texture's colour. */
static float sun_glow_extent = 1.0; /* last frame's glow extent in star radii, for the HUD */

/* Star-coloured lighting (see star_light.c / set_star_light_tint()): tint every lit object's
 * sun-lit term toward the star's colour by sun_light_tint, its shaded/ambient term toward the
 * star's complement by sun_dark_tint, and darken the shaded side by sun_shadow_darkening.
 * All three 0 = the old untinted look. */
static float sun_light_tint = 0.45;
static float sun_dark_tint = 0.06;
static float sun_shadow_darkening = 0.0;
static struct mesh *sun_mesh;
static struct material sun_material;

/* The textured-billboard sun -- what snis_client draws today -- kept here alongside the shader
 * sun purely so the two can be compared.  The shader's parameters are meant to REPRODUCE this
 * image, so being able to flip between them in place (or stand them side by side) is what makes
 * the fit checkable rather than a matter of opinion.
 *
 * Built exactly as snis_client's load_per_solarsystem_textures() builds it: texture mapped
 * unlit, spherical billboard, alpha blended.  Sized by snis_client's update_sun_size() rule --
 * 2 * sun_radius * texture_width / sun_texture_disc_pixels world units -- so the star's disc
 * WITHIN the texture comes out 2 * sun_radius across, the same size as the shader's disc.  The
 * rest of the texture is glow, which is why this billboard is so much larger than the star.
 *
 * The two differ in kind, not just in tuning: the texture is entirely world-scale, so its glow
 * grows as you approach, while the shader's bloom is screen-scale and holds a constant apparent
 * size.  They can only agree at one camera distance.
 */
/* The solar system being previewed.  Every system ships its own sun texture and its own star
 * parameters, and they differ enormously -- discs from 50 to 140 px, temperatures from a red
 * dwarf to a blue giant -- so tuning the shader against one of them says nothing about the
 * others.  Being able to step through the lot is what makes the parameters checkable.
 *
 * Configs are read from solarsystem_dir and IMAGES from asset_dir, which are usually the same
 * place but need not be: while pre-seeding parameters the configs live in a scratch directory
 * that holds no artwork, so the two are resolved separately.
 */
#define MAX_LAB_SOLARSYSTEMS 64
static char asset_dir[PATH_MAX + 1];
static char solarsystem_dir[PATH_MAX + 1];
static char *solarsystem_name[MAX_LAB_SOLARSYSTEMS];
static int nsolarsystems;
static int current_solarsystem = -1;
static struct solarsystem_asset_spec *solarsystem_assets;

/* Defined down with the other asset loading, but reached from the key handler above it. */
static void cycle_solarsystem(int delta);

enum sun_style { SUN_STYLE_SHADER, SUN_STYLE_TEXTURE, SUN_STYLE_SIDE_BY_SIDE };
static const char * const sun_style_name[] = { "SHADER", "TEXTURE", "SIDE BY SIDE" };
static int sun_style = SUN_STYLE_SHADER;
static struct material sun_texture_material;
static float sun_texture_width = 512.0;		/* pixels, read from the PNG header */
static float sun_texture_disc_pixels = 96.0;	/* diameter of the disc within the texture, in pixels;
						 * solarsystem_config's star_diameter_pixels default */

/* The black holes, for iterating on the skybox's gravitational lensing (see
 * graph_dev_set_gravitational_lenses() and share/snis/shader/skybox.frag).  Off by default:
 * this is a shadow lab, and extra bodies in the sky would get in the way of the work it
 * already does.  It comes up showing one, which is the arrangement all the tuning below was
 * done against; Shift+` adds the rest.
 *
 * Hole 0 is parked ANTI-SOLAR -- directly away from the sun as seen from the ship cluster.
 * Putting it in front of the sun is the tempting choice and the wrong one: the sun is a 3D
 * entity drawn after the skybox, so it is not lensed at all, and all an eclipse buys you is the
 * sun's bloom washing over the very region where the ring and the arcs live.  Anti-solar puts
 * it against the darkest part of the sky with nothing competing, and it stays there as the
 * arrow keys swing the sun.  The others are spread around that bearing.
 *
 * The radii are game-legal (MIN/MAX_BLACK_HOLE_RADIUS is 500..2000, snis.h) and the distances
 * are an order beyond the planet's 3570, so the apparent sizes are representative of the game
 * rather than of whatever happens to look good here.  lens_strength is the Einstein radius as
 * a multiple of the disc's apparent radius.
 *
 * These values were tuned by eye here and are the ones the game should start from.  They are
 * deliberately restrained: the thing should read as an absence, found by the way the starfield
 * bends around it and by the hole it punches in that field, not by glowing.  At radius 500 and
 * 25000 out the disc is only about 1.2 degrees across, which is small enough that you notice
 * the distortion before you notice the object -- which is the point.  The two ring emissions
 * are turned right down for the same reason; brighter and it starts to look like an ordinary
 * lit object rather than a hole.
 *
 * Why more than one: the shader has MAX_GRAVITATIONAL_LENSES (3) slots, while snis_server makes
 * NBLACK_HOLES (2) per solar system and mission scripts add more on top -- OPERATION_MONKEYWRENCH
 * alone adds two.  A single hole cannot show any of what follows from that, so the layout below
 * is built to make it visible: five holes against three slots means the selection in
 * update_black_holes() visibly binds, and holes 1 and 2 are placed to overlap on screen at
 * mismatched depth, which is the one arrangement where the billboards and the lensing disagree
 * about what is in front of what.  See the note on that in update_black_holes(). */
#define NUM_LAB_BLACK_HOLES 5
static const struct black_hole_layout {
	float azimuth;		/* degrees off the anti-solar bearing, about that bearing's up axis */
	float elevation;	/* degrees above it */
	float radius;
	float distance;
} black_hole_layout[NUM_LAB_BLACK_HOLES] = {
	{   0.0,  0.0,  500.0, 25000.0 }, /* as it has always been: the tuning reference */
	{   8.0,  0.0, 2000.0, 60000.0 }, /* far and large, overlapping ... */
	{   9.0,  0.0,  500.0, 18000.0 }, /* ... this one, near and small, in front of it */
	{ -20.0,  0.0, 1200.0, 35000.0 },
	{   0.0, 15.0,  800.0, 45000.0 },
};
static int black_hole_enabled = 0;
static int black_hole_count = 1; /* how many are live, 1..NUM_LAB_BLACK_HOLES; Shift+` cycles */
/* Per-hole, seeded from the layout.  Only hole 0 is live-tunable: it is the
 * reference, and leaving the rest fixed keeps the deliberate 1/2 overlap steady while you tune. */
static float black_hole_radius[NUM_LAB_BLACK_HOLES];
static float black_hole_distance[NUM_LAB_BLACK_HOLES];
static float black_hole_lens_strength = 1.7;
static float black_hole_swirl = 0.1;
static float black_hole_ring_glow = 0.04; /* Einstein ring's emission, in black_hole.frag */

/* The star field: distant stars, a separate thing from snis_client's space dust.  The dust
 * fills a sphere the camera sits inside and streaks past to sell speed; the field is held at
 * arm's length so it cannot streak, and reads as a sky.  Off by default -- this is a shadow
 * lab, and a sky full of points is one more thing between the eye and the shadows.
 *
 * The radius is the CLOSEST a star may come, so it is really a drift-rate dial: parallax rate
 * is speed over distance, so no star sweeps faster than speed/radius. */
static int nstar_field_stars;
static float star_field_radius = 8750.0;
static int star_field_initialized;
/* snis.h MAX_PLAYER_VELOCITY (30 per tick) at the game's 30Hz tick, so the HUD can say how
 * fast a star drifts for a player rather than only for this camera. */
#define SNIS_TOP_SPEED_PER_SECOND (30.0 * 30.0)
/* Measured camera speed, in world units per second, and the star drift it produces.
 *
 * These have to be measured rather than assumed.  The free camera moves move_speed per
 * FRAME (scene_scale * 0.02, so 24 units at the usual spacing), five times that with shift,
 * and nothing caps the frame rate -- so the lab's camera runs at tens of thousands of units
 * per second, tens of times the game's 900.  Quoting the game's figure on the HUD made the
 * radius look like it bought far more than it did. */
static float measured_cam_speed; /* of whatever is being flown, units per second */
static int black_hole_index[NUM_LAB_BLACK_HOLES]; /* scene[] indices, for position/scale updates */
static int black_hole_lensed[NUM_LAB_BLACK_HOLES]; /* won a lens slot this frame; HUD readout */
static float black_hole_coverage[NUM_LAB_BLACK_HOLES]; /* fraction of the window it distorts */

/* How far out the distortion is worth counting, as a multiple of the Einstein radius.  The
 * deflection is einstein^2 / theta, so it has no outer edge to find: it just thins out forever,
 * and asking where some percentile of it lies has no answer, since the effect integrated over
 * the sky diverges.  A cutoff has to be chosen, so choose it by what can be seen: by three
 * Einstein radii out the sky is displaced by a third of one, which is where the arcs stop being
 * arcs and become a faint smear.  Only the ranking depends on this, and only when a hole is
 * near the edge of the window: a hole fully in view scores as its area either way. */
#define BLACK_HOLE_LENS_EXTENT 3.0
static struct mesh *black_hole_mesh;
static struct material black_hole_material;

/* Which black hole a scene slot is, or -1.  A scan, because there are five of them. */
static int black_hole_slot(int scene_index)
{
	int i;

	for (i = 0; i < NUM_LAB_BLACK_HOLES; i++)
		if (black_hole_index[i] == scene_index)
			return i;
	return -1;
}

static float sun_tint[3] = { 1.0, 1.0, 1.0 }; /* off-locus deviation; see solarsystem_config.h */

static void update_sun_color(void)
{
	star_light_tinted_blackbody_color(sun_temperature, sun_tint, &sun_material.sun.color.red,
			&sun_material.sun.color.green, &sun_material.sun.color.blue);
}

/* Planet-shadow test controls (independent of the CSM depth-map shadows). */
enum planet_shade_mode { PLANET_SHADE_SOFT, PLANET_SHADE_BINARY, PLANET_SHADE_OFF };
static int planet_shade_mode = PLANET_SHADE_SOFT;
static int show_shade_panel = 1; /* per-ship lit/penumbra/umbra readout (viewing-independent) */
static const char * const planet_shade_mode_name[] = { "SOFT", "BINARY", "OFF" };

/* Per-ship analytic shade this frame, recorded during the draw loop for the HUD panel.  The
 * in_shade term only darkens a ship's sun-facing side, which is often hidden behind the
 * planet in an umbra test, so this numeric readout is the reliable way to see the mode
 * (SOFT ramps through the penumbra; BINARY jumps at 0.5; OFF stays 0). */
static float ship_shade[MAX_SCENE_OBJECTS];
static int ship_shade_count;

static struct mesh *planet_mesh;
static struct mesh *starbase_mesh;
static struct mesh *asteroid_mesh;
static struct material asteroid_material;
static struct material planet_material;
static struct material atmosphere_material;
/* MATERIAL_ATMOSPHERE takes a POINTER to this, so it has to outlive build_scene(). */
static float atmosphere_brightness = 1.0;

/* Analytic planet umbra/penumbra shading, mirroring snis_client's update_shading_planet():
 * returns the deepest fraction (0.0 = fully lit, 1.0 = full umbra) of the sun's disc that any
 * scene planet blocks as seen from pos, via the angular overlap of the two discs. */
static float compute_planet_shade_fraction(const union vec3 *pos)
{
	int i;
	union vec3 to_sun, to_planet;
	float sun_dist, planet_dist;
	double alpha_sun, alpha_planet, theta, occlusion, deepest;

	vec3_sub(&to_sun, &sun_pos, (union vec3 *) pos);
	sun_dist = vec3_magnitude(&to_sun);
	if (sun_dist <= 0.0)
		return 0.0;
	alpha_sun = asin(clamp(sun_radius / sun_dist, 0.0, 1.0));
	deepest = 0.0;
	for (i = 0; i < scene_object_count; i++) {
		struct scene_object *p = &scene[i];

		if (p->kind != SCENE_PLANET)
			continue;
		vec3_sub(&to_planet, &p->pos, (union vec3 *) pos);
		planet_dist = vec3_magnitude(&to_planet);
		if (planet_dist >= sun_dist) /* planet is farther away than the sun */
			continue;
		if (planet_dist <= p->scale) { /* inside the planet (scale holds its radius) */
			occlusion = 1.0;
		} else {
			alpha_planet = asin(clamp(p->scale / planet_dist, 0.0, 1.0));
			theta = acos(clamp(vec3_dot(&to_sun, &to_planet) /
						(sun_dist * planet_dist), -1.0, 1.0));
			occlusion = disc_occlusion_fraction(alpha_sun, alpha_planet, theta);
		}
		if (occlusion > deepest)
			deepest = occlusion;
	}

	switch (planet_shade_mode) {
	case PLANET_SHADE_BINARY: /* the old hack: a hard on/off at half occlusion */
		return deepest > 0.5 ? 1.0 : 0.0;
	case PLANET_SHADE_OFF:
		return 0.0;
	case PLANET_SHADE_SOFT:
	default:
		return (float) deepest;
	}
}

static struct mesh *snis_read_model(char *path)
{
	float minx, miny, minz, maxx, maxy, maxz;
	struct mesh *m;

	m = read_mesh(path);
	if (!m) {
		fprintf(stderr, "shadow_lab: bad mesh file '%s'\n", path);
		return NULL;
	}
	mesh_aabb(m, &minx, &miny, &minz, &maxx, &maxy, &maxz);
	printf("%s aabb = (%f,%f,%f), (%f, %f, %f) radius=%f\n",
		path, minx, miny, minz, maxx, maxy, maxz, m->radius);
	return m;
}

/* Load a model that may not be present, quietly.  Not every model is in every asset tree --
 * the source tree carries the ship .obj models but almost none of the downloaded art -- so
 * this returns NULL rather than exiting; every caller treats the model as optional. */
static struct mesh *read_optional_model(const char *relative_path)
{
	char path[PATH_MAX];
	struct mesh *m;

	snprintf(path, sizeof(path), "%s/%s", asset_dir, relative_path);
	m = read_mesh(path);
	if (!m)
		fprintf(stderr, "shadow_lab: optional model '%s' not found\n", path);
	return m;
}

/* Highest point of the hull directly above (px, pz): drop a vertical ray through the model and
 * keep the highest triangle it hits.  Returns 0 if the ray misses the hull entirely.
 *
 * Sampling nearby vertices instead is not good enough.  On a coarse hull -- the conqueror is
 * 465 vertices for a 70 unit ship -- the triangle actually covering the mount point can have
 * all three of its corners outside any sensible sampling window, so the sampled height comes
 * out below the real surface and the turret ends up buried in the hull. */
static int hull_top_above(struct mesh *hull, float px, float pz, float *top)
{
	int i, found = 0;
	float best = 0.0;

	for (i = 0; i < hull->ntriangles; i++) {
		struct vertex *a = hull->t[i].v[0];
		struct vertex *b = hull->t[i].v[1];
		struct vertex *c = hull->t[i].v[2];
		float l1, l2, l3, y;
		/* Barycentric coordinates of (px, pz) in the triangle seen from above. */
		float d = (b->z - c->z) * (a->x - c->x) + (c->x - b->x) * (a->z - c->z);

		if (fabsf(d) < 1e-9)
			continue; /* edge-on in plan view, so it covers no area to hit */
		l1 = ((b->z - c->z) * (px - c->x) + (c->x - b->x) * (pz - c->z)) / d;
		l2 = ((c->z - a->z) * (px - c->x) + (a->x - c->x) * (pz - c->z)) / d;
		l3 = 1.0 - l1 - l2;
		if (l1 < 0.0 || l2 < 0.0 || l3 < 0.0)
			continue; /* the ray passes outside this triangle */
		y = l1 * a->y + l2 * b->y + l3 * c->y;
		if (!found || y > best) {
			best = y;
			found = 1;
		}
	}
	*top = best;
	return found;
}

/* Work out where a gun turret sits on a hull.
 *
 * The game has nothing to read here: no turret mount appears in ship_types.txt or in any asset
 * file (the .scad_params.h files next to the models are thrust attachment points, for engine
 * flares).  snis_client simply hardcodes the position, in two places with slightly different
 * values, and gets away with it because only the player's ship ever carries a turret.
 *
 * So derive it.  Pick a station a third of the way back from the nose, on the centreline, find
 * the hull's surface directly above that point, and lift by the distance from the turret
 * model's origin to its underside so it rests on the skin rather than sinking into it.  On the
 * wombat this lands within a couple of centimetres of the position the game hardcodes. */
static void turret_mount_point(struct mesh *hull, union vec3 *mount)
{
	float minx, miny, minz, maxx, maxy, maxz;
	float station, top, underside;

	mesh_aabb(hull, &minx, &miny, &minz, &maxx, &maxy, &maxz);
	station = minx + TURRET_MOUNT_LENGTHWISE * (maxx - minx);
	if (!hull_top_above(hull, station, 0.0, &top))
		top = maxy; /* nothing above that point; fall back to the bounding box */

	underside = 0.0;
	if (turret_mesh) {
		float tminx, tminy, tminz, tmaxx, tmaxy, tmaxz;

		mesh_aabb(turret_mesh, &tminx, &tminy, &tminz, &tmaxx, &tmaxy, &tmaxz);
		underside = -tminy;
	}
	vec3_init(mount, station, top + underside, 0.0);
}

static struct scene_object *add_scene_object(enum scene_object_kind kind, struct mesh *m,
		struct material *material, float x, float y, float z, float scale, int color)
{
	struct scene_object *o;

	if (scene_object_count >= MAX_SCENE_OBJECTS) {
		fprintf(stderr, "shadow_lab: too many scene objects (max %d)\n", MAX_SCENE_OBJECTS);
		return NULL;
	}
	o = &scene[scene_object_count++];
	o->kind = kind;
	o->mesh = m;
	o->material = material;
	o->pos.v.x = x;
	o->pos.v.y = y;
	o->pos.v.z = z;
	o->orientation = (union quat) IDENTITY_QUAT_INITIALIZER;
	o->yaw = 0.0;
	o->pitch = 0.0;
	o->roll = 0.0;
	o->turret_azimuth = 0.0;
	o->turret_elevation = 0.0;
	vec3_init(&o->turret_mount, 0.0, 0.0, 0.0);
	if (kind == SCENE_SHIP && m)
		turret_mount_point(m, &o->turret_mount);
	o->scale = scale;
	o->color = color;
	o->no_cast_shadow = 0;
	o->alpha = 1.0;
	return o;
}

/* The scene's ships.  Each model is authored in its own frame; the game brings it into the
 * nose-along-+x / up-along-+y game frame with per-model rotations from ship_types.txt, so we
 * replicate those here (only the wombat needs any) or the possessed ship faces the wrong way.
 * Angles are passed to quat_init_axis() exactly as the game does. */
struct lab_ship_model {
	const char *path;
	char axis[3];   /* rotation axes applied in order (matching ship_types.txt) */
	float angle[3]; /* matching angles in degrees, as written in ship_types.txt */
	int nrot;
};
/* The rest of the game's world-scale ladder.  Shadow tuning has to hold across all of it, not
 * just at ship scale, so the scene carries one of each.  Every factor below is quoted from the
 * game so the lab measures what the game renders:
 *
 *   turret          spaceship_turret.stl x SHIP_MESH_SCALE       ->     0.8 units thick
 *   player ship     wombat x SHIP_MESH_SCALE                     ->    15 unit radius
 *   starbase        starbase mesh x STARBASE_SCALE_FACTOR        ->   210 unit radius
 *   asteroid        asteroid.stl x { 3, 10, 20 }                 ->  96 / 319 / 639 radius
 *
 * That is a range of nearly 800:1 between the smallest caster and the largest.  Asteroids are
 * the extreme case: NASTEROID_SCALES (snis.h) is a *count* of three entity scales, applied in
 * snis_client.c as "s ? s * 10 : 3.0" for s in 0..2 -- so the largest asteroid has a radius
 * over 40x the player ship's, and its diameter is a third of the entire shadow coverage
 * distance.  Starbases instead take their factor at mesh load, like ships do. */
#define STARBASE_SCALE_FACTOR (2.0)   /* snis.h */
#define ASTEROID_SCALE_SMALL (3.0)    /* snis_client.c: s ? s * 10 : 3.0, for s = 0, 1, 2 */
#define ASTEROID_SCALE_MEDIUM (10.0)
#define ASTEROID_SCALE_LARGE (20.0)
/* Matches snis_client's init_meshes(), which distorts the asteroid models with this seed. */
#define ASTEROID_NOISE_SEED (77374223LL)
#define ASTEROID_DISTORTION (0.25)

static const struct lab_ship_model phase1_ship_models[] = {
	{ "models/wombat/snis3006.obj", { 'x', 'y' }, { -90.0, 90.0 }, 2 },
	{ "models/disruptor/disruptor.obj", { 0 }, { 0 }, 0 },
	{ "models/enforcer/enforcer.obj", { 0 }, { 0 }, 0 },
	{ "models/conqueror/conqueror.obj", { 0 }, { 0 }, 0 },
};

static void apply_model_rotations(struct mesh *m, const struct lab_ship_model *spec)
{
	int j;

	for (j = 0; j < spec->nrot; j++) {
		union quat q;
		float radians = spec->angle[j] * M_PI / 180.0; /* ship_types.txt angles are degrees */

		quat_init_axis(&q, (float) (spec->axis[j] == 'x'), (float) (spec->axis[j] == 'y'),
				(float) (spec->axis[j] == 'z'), radians);
		mesh_rotate(m, &q);
	}
}

/* Asteroids are cubemap-textured in the game rather than uv-mapped, so they need the same
 * six-file cubemap load snis_client does.  The face ordering is snis_client's
 * load_cubemap_textures(): SNIS numbers its cube faces differently from OpenGL, hence the
 * shuffle.  Returns 0 if the textures are missing, which leaves the asteroid untextured. */
static unsigned int load_cubemap(const char *prefix)
{
	char filename[6][PATH_MAX + 1];
	int i;

	for (i = 0; i < 6; i++)
		snprintf(filename[i], sizeof(filename[i]), "%s/textures/%s%d.png", asset_dir, prefix, i);

	return graph_dev_load_cubemap_texture(0, 0, filename[1], filename[3], filename[4],
						filename[5], filename[0], filename[2]);
}

static void build_scene(void)
{
	int i;
	int nships = sizeof(phase1_ship_models) / sizeof(phase1_ship_models[0]);
	struct mesh *ship_mesh[8];
	float max_radius = 0.0;
	float spacing;

	for (i = 0; i < nships; i++) {
		char path[PATH_MAX];

		snprintf(path, sizeof(path), "%s/%s", asset_dir, phase1_ship_models[i].path);
		ship_mesh[i] = snis_read_model(path);
		if (!ship_mesh[i])
			exit(1);
		apply_model_rotations(ship_mesh[i], &phase1_ship_models[i]);
		/* Match snis_client's model load (see its init_meshes(): mesh_scale(ship_mesh_map[i],
		 * SHIP_MESH_SCALE * extra_scaling)).  Without this the lab's ships are twice their
		 * in-game size, and since the shadow tunables below are absolute world-unit values,
		 * every shadow-resolution result measured here would be twice as good as the game's.
		 * extra_scaling is per ship type in ship_types.txt and is not modelled here. */
		mesh_scale(ship_mesh[i], SHIP_MESH_SCALE);
		if (ship_mesh[i]->radius > max_radius)
			max_radius = ship_mesh[i]->radius;
	}

	/* The gun turret, mounted on the possessed ship in turret view.  snis_client scales this
	 * by SHIP_MESH_SCALE at load too, and the turret mount point above is expressed in the
	 * same already-scaled world units.  Optional: the turret view still works without it,
	 * just with no close-up caster, so a missing model must not kill the lab. */
	turret_mesh = read_optional_model("models/spaceship_turret.stl");
	if (turret_mesh)
		mesh_scale(turret_mesh, SHIP_MESH_SCALE);

	/* Space the ships out relative to the largest one, but keep the cluster inside the
	 * shadow map's coverage distance so all cascades are exercised at once. */
	spacing = max_radius * 4.0;
	if (spacing < 120.0)
		spacing = 120.0;
	if (spacing > 1200.0)
		spacing = 1200.0;
	scene_scale = spacing;

	/* The occluders for the analytic planet umbra/penumbra test.  Both lie in the ecliptic --
	 * the XZ plane through the ship cluster, perpendicular to the +Y polar axis -- so that
	 * swinging the sun's azimuth (left/right arrows) drags each of them in turn between the
	 * sun and the cluster, sweeping the ships through the penumbra into the umbra.
	 *
	 * The single planet used to sit on the -Y axis with the sun orbiting IT rather than the
	 * ships, which put the one interesting body directly on the pole and made an eclipse a
	 * two-handed job.  An ecliptic costs nothing for the shadow work -- disc_occlusion_fraction()
	 * takes only angular quantities, so nothing spatial survives it -- and it is what any body
	 * orbiting the star has to share if a shadow cast from near the star is to sweep across it.
	 *
	 * The second planet is bigger and further out on a different bearing.  Two of them is what
	 * makes a shadow cast from the star legible: one body going dark could be anything, but two
	 * going dark a few seconds apart, in the order their bearings predict, can only be
	 * something sweeping past the star. */
	planet_mesh = mesh_unit_spherified_cube(64);
	if (planet_mesh) {
		/* Game-legal absolute sizes and distances, so what is measured here transfers to
		 * the game.  disc_occlusion_fraction() takes only angular quantities, so the
		 * penumbra depends on the sun's and planet's *angular* radii and their angular
		 * separation -- nothing spatial survives.  The star is snis_client's default
		 * (star_diameter 5625, so radius 2812.5) at a game-typical 100000; the planet is
		 * MIN_PLANET_RADIUS (800, snis.h).  That leaves the ship->planet distance as the
		 * single tuned dial: 3570 puts the penumbra band at roughly the ship cluster's
		 * span, so several ships straddle the terminator at once.  Umbra still forms
		 * easily (planet subtends ~12.8 degrees against the sun's ~1.6).  Radius and
		 * distance are both live on the SCENE mode's grid, as are the sun's on SUN. */
		static const struct {
			float azimuth;	/* bearing in the ecliptic, radians */
			float distance;
			float radius;
		} planet_layout[] = {
			{ 0.0, 3570.0, 800.0 },	 /* the umbra-test planet; the tuned one */
			{ 1.4, 9000.0, 1200.0 },
		};
		float planet_r = planet_layout[0].radius;
		struct material *pmat;
		struct scene_object *p, *atm;
		unsigned int n;

		/* Use the game's textured-planet material, not a bare mesh.  A NULL material falls
		 * through to single_color_lit_shader, which is one of the few shaders that always
		 * honoured the star light tint -- so a grey sphere here responded to the tint while
		 * the game's actual planets, on the cubemap shader, ignored it entirely.  That let
		 * star light tint be tuned against a preview no planet in the game rendered like.
		 * Keep this on the real material so the discrepancy cannot come back. */
		material_init_textured_planet(&planet_material);
		planet_material.textured_planet.texture_id = load_cubemap("planet-texture4-");
		pmat = planet_material.textured_planet.texture_id ? &planet_material : NULL;
		p = add_scene_object(SCENE_PLANET, planet_mesh, pmat,
				planet_layout[0].distance, 0.0, 0.0, planet_r, GRAY50);

		/* The atmosphere shell, built the way snis_client builds it (see the has_atmosphere
		 * branch of update_planet()): a slightly larger sphere at alpha 0.5 carrying
		 * MATERIAL_ATMOSPHERE.  It is here for the same reason the planet now carries its
		 * real material -- the atmosphere is tinted by the star's colour, and a preview
		 * that omits it cannot show a purple star leaving a white halo. */
		material_init_atmosphere(&atmosphere_material);
		atmosphere_material.atmosphere.brightness = &atmosphere_brightness;
		atmosphere_material.atmosphere.brightness_modifier = 1.0;
		atmosphere_material.atmosphere.ring_material = NULL;
		atm = add_scene_object(SCENE_ATMOSPHERE, planet_mesh, &atmosphere_material,
				planet_layout[0].distance, 0.0, 0.0,
				planet_r * atmosphere_material.atmosphere.scale, WHITE);
		if (atm) {
			atm->alpha = 0.5;
			atm->no_cast_shadow = 1;
			atmosphere_index = (int) (atm - scene);
		}
		if (p) {
			p->color = GRAY50;
			/* The planet must not cast into the CSM depth map: planet->ship shadowing is
			 * handled analytically (in_shade), and a planet-sized hard-edged caster in the
			 * shadow map otherwise sweeps across and blacks out whole ships as the cascades
			 * refit.  This matches the plan's "planets cast never" policy. */
			p->no_cast_shadow = 1;
			planet_index = (int) (p - scene);
			vec3_init(&planet_bearing, cosf(planet_layout[0].azimuth), 0.0,
					sinf(planet_layout[0].azimuth));
		}
		/* The rest of the layout.  Only the first is live-tunable; leaving the others
		 * fixed keeps the bearing separation steady while the first one is moved. */
		for (n = 1; n < ARRAYSIZE(planet_layout); n++) {
			struct scene_object *q;
			float x = planet_layout[n].distance * cosf(planet_layout[n].azimuth);
			float z = planet_layout[n].distance * sinf(planet_layout[n].azimuth);

			q = add_scene_object(SCENE_PLANET, planet_mesh, pmat,
						x, 0.0, z, planet_layout[n].radius, GRAY50);
			if (!q)
				continue;
			q->color = GRAY50;
			q->no_cast_shadow = 1;
		}
		/* The sun orbits the ship cluster at the origin, not the planet: with everything
		 * in one plane, azimuth alone now drags each planet in turn across the star. */
		scene_center.v.x = 0.0;
		scene_center.v.y = 0.0;
		scene_center.v.z = 0.0;
		sun_distance = 100000.0; /* game-typical; SUN_DIST_LIMIT is 30000 (snis.h) */
		/* NOT sun_radius.  How far the star sits from the cluster is this scene's business,
		 * but how big it is belongs to the solar system, and load_solarsystem() has already
		 * worked it out from the config by the time we get here.  Setting it here threw that
		 * away, so every system opened with the default 2812.5 star whatever its config said
		 * -- and then jumped to the right size the moment you stepped to the next system,
		 * since cycling runs load_solarsystem() without build_scene().  The static
		 * initialiser still supplies the default when there is no config at all. */
	}

	/* A tight ship cluster so several ships sit inside the penumbra band at once and shadow
	 * each other for the CSM test. */
	add_scene_object(SCENE_SHIP, ship_mesh[0 % nships], NULL, 0.0, 0.0, 0.0, 1.0, WHITE);
	if (nships > 1)
		add_scene_object(SCENE_SHIP, ship_mesh[1], NULL, spacing * 0.6, spacing * 0.2, 0.0, 1.0, AMBER);
	if (nships > 2)
		add_scene_object(SCENE_SHIP, ship_mesh[2], NULL,
				-spacing * 0.4, spacing * 0.05, spacing * 0.6, 1.0, WHITE);
	if (nships > 3)
		add_scene_object(SCENE_SHIP, ship_mesh[3], NULL,
				spacing * 0.25, -spacing * 0.25, spacing * 0.8, 1.0, WHITE);

	/* A starbase and the three asteroid scales, at their true game sizes, spread far enough
	 * apart not to intersect.  These exist to check that one CSM calibration holds across the
	 * whole size ladder: fly up to each and compare the HUD's cascade texel against the
	 * feature you are looking at.  They are ordinary opaque casters, so they also shadow each
	 * other and the ships.  Positions are absolute, as they are in the game. */
	/* The first entry in the game's starbase_models.txt, and an .obj, so read_obj_file()
	 * builds its texture-mapped material from starbase.mtl and it renders as it does in
	 * game.  (The .stl starbases later in that list carry no material at all.) */
	starbase_mesh = read_optional_model("models/starbase/starbase.obj");
	if (starbase_mesh) {
		mesh_scale(starbase_mesh, STARBASE_SCALE_FACTOR);
		add_scene_object(SCENE_STARBASE, starbase_mesh, NULL, 700.0, 0.0, 0.0, 1.0, RED);
	}

	asteroid_mesh = read_optional_model("models/asteroid.stl");
	if (asteroid_mesh) {
		struct osn_context *osn;
		struct material *mat;

		/* snis_client distorts the asteroid models at load and re-averages their normals;
		 * do the same so the surface detail that self-shadows is the game's, not a
		 * smooth STL. */
		if (open_simplex_noise(ASTEROID_NOISE_SEED, &osn) == 0) {
			mesh_distort(asteroid_mesh, ASTEROID_DISTORTION, osn);
			open_simplex_noise_free(osn);
		}
		mesh_set_average_vertex_normals(asteroid_mesh);
		/* mesh_scale() and mesh_distort() re-upload the mesh themselves, but
		 * mesh_set_average_vertex_normals() does not, so the smoothed normals have to be
		 * pushed explicitly or the GPU keeps the STL's flat per-face ones and the asteroid
		 * renders faceted.  snis_client's init_meshes() ends the same sequence this way. */
		mesh_graph_dev_init(asteroid_mesh);

		/* The .stl carries no material, so supply the cubemap one the game uses. */
		material_init_texture_cubemap(&asteroid_material);
		asteroid_material.texture_cubemap.texture_id = load_cubemap("asteroid1-");
		mat = asteroid_material.texture_cubemap.texture_id ? &asteroid_material : NULL;

		add_scene_object(SCENE_ASTEROID, asteroid_mesh, mat, -450.0, 0.0, 350.0,
				ASTEROID_SCALE_SMALL, AMBER);
		add_scene_object(SCENE_ASTEROID, asteroid_mesh, mat, 300.0, 0.0, -900.0,
				ASTEROID_SCALE_MEDIUM, AMBER);
		add_scene_object(SCENE_ASTEROID, asteroid_mesh, mat, -1600.0, 0.0, 1400.0,
				ASTEROID_SCALE_LARGE, AMBER);
	}

	/* The black holes: camera-facing billboards carrying the procedural event-horizon material
	 * (MATERIAL_BLACK_HOLE). The disc's edge has to sit at a known angle for the lensing to
	 * line up against it -- see black_hole.frag.
	 * Positions and scales are refreshed every frame by update_black_holes(), so the values
	 * here only have to be non-degenerate.  They must not cast into the CSM depth map -- a
	 * caster this size sweeping across would black out the whole scene, the same reason the
	 * planet is excluded.
	 *
	 * All of them share one material and one mesh.  disc_radius is a ratio in the billboard's
	 * UV space rather than an absolute size, so the same value serves every hole whatever its
	 * radius; snis_client will share a single material the same way.  Those radii and the
	 * matching billboard scale are set together by update_black_holes(), since the lens strength
	 * they depend on can be changed while running. */
	for (i = 0; i < NUM_LAB_BLACK_HOLES; i++)
		black_hole_index[i] = -1;
	black_hole_mesh = mesh_fabricate_billboard(1.0, 1.0);
	if (black_hole_mesh) {
		material_init_black_hole(&black_hole_material);
		for (i = 0; i < NUM_LAB_BLACK_HOLES; i++) {
			struct scene_object *bh;

			black_hole_radius[i] = black_hole_layout[i].radius;
			black_hole_distance[i] = black_hole_layout[i].distance;
			bh = add_scene_object(SCENE_BLACK_HOLE, black_hole_mesh,
					&black_hole_material, 0.0, 0.0, 0.0,
					2.0 * black_hole_radius[i], WHITE);
			if (bh) {
				bh->no_cast_shadow = 1;
				black_hole_index[i] = (int) (bh - scene);
			}
		}
	}

	/* Record the ships, in order, as the possess-cycle slots. */
	ship_slot_count = 0;
	for (i = 0; i < scene_object_count; i++) {
		if (scene[i].kind == SCENE_SHIP && ship_slot_count < MAX_SCENE_OBJECTS)
			ship_slots[ship_slot_count++] = i;
	}

	/* Per second, not per frame.  The 60 keeps the feel these had when they were
	 * per-frame values at the loop's 60fps. */
	move_speed = spacing * 0.02 * FPS;
	/* Possessed-ship flight: a slower top speed than the free camera so a ship can be eased
	 * through the narrow penumbra band, reached over about a second of throttle. */
	ship_max_speed = spacing * 0.008 * FPS;
	ship_accel = ship_max_speed * 0.06 * FPS;

	/* Seed the shadow tunables to the values tuned here (and now the game defaults); all
	 * remain adjustable live.  Six cascades split purely logarithmically (lambda 1.0, see
	 * entity.c) hold shadow quality roughly constant with viewing distance, which is what
	 * lets the coverage reach 14000 -- far enough for a starbase or a large asteroid -- for
	 * almost no cost near the camera.  A small blend band hides the cascade seams and fades
	 * the last cascade to lit at the coverage edge. */
	set_shadow_map_max_distance(14000.0);
	set_shadow_map_num_cascades(6);
	set_shadow_map_split_lambda(1.0);
	graph_dev_set_shadow_bias(2.0, 4.0);
	graph_dev_set_shadow_pcf_radius(1);
	graph_dev_set_shadow_blend(0.2);

	/* Aim the camera at the ship cluster from behind and above. */
	{
		union vec3 base_fwd = { { 1.0, 0.0, 0.0 } };
		union vec3 up = { { 0.0, 1.0, 0.0 } };
		union vec3 desired_fwd;

		cam_pos.v.x = -2.0 * spacing;
		cam_pos.v.y = 1.3 * spacing;
		cam_pos.v.z = -2.0 * spacing;
		vec3_sub(&desired_fwd, &(union vec3){ { 0.0, 0.0, 0.0 } }, &cam_pos);
		vec3_normalize_self(&desired_fwd);
		quat_from_u2v(&cam_orientation, &base_fwd, &desired_fwd, &up);
	}
}

/* Build an orientation from heading angles, in the basis camera_basis() uses: yaw about up
 * (+y), then pitch about the yawed right axis (+z), then roll about the nose (+x).
 *
 * Everything that is aimed here keeps its angles as scalars and calls this each frame, rather
 * than rotating a stored quaternion by the frame's mouse delta.  Composing incremental
 * rotations does not commute, so moving the mouse in a circle does not return to where it
 * started -- it leaves a little roll behind every lap, which is what made the horizon tilt.
 * Rebuilding from angles has no history to accumulate error in, and it makes the turret's
 * limits expressible, since they are limits on the angles.  (The representation was already
 * quaternions; it was the integration that drifted, not the quaternions.) */
static void orientation_from_angles(union quat *q, float yaw, float pitch, float roll)
{
	union quat qy, qp, qr;

	quat_init_axis(&qy, 0.0, 1.0, 0.0, yaw);
	quat_init_axis(&qp, 0.0, 0.0, 1.0, pitch);
	quat_init_axis(&qr, 1.0, 0.0, 0.0, roll);
	quat_mul(q, &qy, &qp);
	quat_mul_self(q, &qr);
	quat_normalize_self(q);
}

/* Pitch has to stop short of straight up or down: at exactly +/-90 degrees yaw and roll act on
 * the same axis and the heading becomes ambiguous. */
#define MAX_PITCH (89.0 * M_PI / 180.0)

static float clamp_pitch(float pitch)
{
	if (pitch > MAX_PITCH)
		return MAX_PITCH;
	if (pitch < -MAX_PITCH)
		return -MAX_PITCH;
	return pitch;
}

/* Extract the camera's forward/up/right basis vectors from its orientation quaternion. */
static void camera_basis(const union quat *o, union vec3 *fwd, union vec3 *up, union vec3 *right)
{
	fwd->v.x = 1.0; fwd->v.y = 0.0; fwd->v.z = 0.0;
	up->v.x = 0.0; up->v.y = 1.0; up->v.z = 0.0;
	right->v.x = 0.0; right->v.y = 0.0; right->v.z = 1.0;
	quat_rot_vec_self(fwd, o);
	quat_rot_vec_self(up, o);
	quat_rot_vec_self(right, o);
}

/* Steer from the right-drag mouse and Q/E, shared by the free camera and the possessed ship.
 * Accumulates into the caller's angles and rebuilds the orientation from them. */
static void apply_look_controls(union quat *orientation, float *yaw, float *pitch, float *roll)
{
	const Uint8 *keys = SDL_GetKeyboardState(NULL);

	*yaw -= mouse_accum_dx * mouse_sensitivity;
	*pitch = clamp_pitch(*pitch - mouse_accum_dy * mouse_sensitivity);
	mouse_accum_dx = 0.0;
	mouse_accum_dy = 0.0;

	/* Q and E are roll only while nothing is being tuned; a parameter mode owns the whole
	 * left hand.  The mouse is never taken away, so the view can still be aimed at whatever
	 * the value being tuned is supposed to change. */
	if (!lab_tuning()) {
		if (keys[SDL_SCANCODE_Q])
			*roll += roll_rate * frame_dt;
		if (keys[SDL_SCANCODE_E])
			*roll -= roll_rate * frame_dt;
	}

	orientation_from_angles(orientation, *yaw, *pitch, *roll);
}

/* Free-fly camera: look controls plus WASD/RF translation along its own basis. */
static void fly_controls(union vec3 *pos, union quat *orientation, float speed)
{
	const Uint8 *keys = SDL_GetKeyboardState(NULL);
	union vec3 fwd, up, right, step;

	if (keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT])
		speed *= 5.0;
	speed *= speed_scale * frame_dt;

	apply_look_controls(orientation, &cam_yaw, &cam_pitch, &cam_roll);
	camera_basis(orientation, &fwd, &up, &right);

	if (lab_tuning())
		return; /* WASD/RF are the parameter grid while a mode is up */

	if (keys[SDL_SCANCODE_W]) {
		step = fwd; vec3_mul_self(&step, speed); vec3_add_self(pos, &step);
	}
	if (keys[SDL_SCANCODE_S]) {
		step = fwd; vec3_mul_self(&step, -speed); vec3_add_self(pos, &step);
	}
	if (keys[SDL_SCANCODE_D]) {
		step = right; vec3_mul_self(&step, speed); vec3_add_self(pos, &step);
	}
	if (keys[SDL_SCANCODE_A]) {
		step = right; vec3_mul_self(&step, -speed); vec3_add_self(pos, &step);
	}
	if (keys[SDL_SCANCODE_R]) {
		step = up; vec3_mul_self(&step, speed); vec3_add_self(pos, &step);
	}
	if (keys[SDL_SCANCODE_F]) {
		step = up; vec3_mul_self(&step, -speed); vec3_add_self(pos, &step);
	}
}

/* Arcade flight for a possessed ship: turn with the mouse/Q-E, throttle with W (forward) and
 * S (brake/reverse), coast with drag, and move along the nose.  The ship goes where it points
 * (atmosphere-like) but keeps momentum. */
static void fly_ship(struct scene_object *ship, int steer_with_mouse)
{
	const Uint8 *keys = SDL_GetKeyboardState(NULL);
	union vec3 fwd, up, right, step;

	/* Steer the ship by its heading angles.  In turret view the mouse aims the turret
	 * instead, and the caller has already consumed the accumulated motion, so only roll
	 * and throttle apply. */
	if (steer_with_mouse) {
		apply_look_controls(&ship->orientation, &ship->yaw, &ship->pitch, &ship->roll);
	} else {
		if (!lab_tuning()) {
			if (keys[SDL_SCANCODE_Q])
				ship->roll += roll_rate * frame_dt;
			if (keys[SDL_SCANCODE_E])
				ship->roll -= roll_rate * frame_dt;
		}
		orientation_from_angles(&ship->orientation, ship->yaw, ship->pitch, ship->roll);
	}

	/* The throttle is on the grid's keys too, so it stops responding while a mode is up.
	 * Momentum and drag carry on, which is what makes it safe: the ship coasts to a stop
	 * rather than freezing mid-flight. */
	if (!lab_tuning()) {
		if (keys[SDL_SCANCODE_W])
			ship_speed += ship_accel * frame_dt;
		if (keys[SDL_SCANCODE_S])
			ship_speed -= ship_accel * 1.5 * frame_dt; /* brake harder than it speeds up */
	}
	/* Drag, as a rate rather than a per-frame factor: 0.985 per frame at 60fps is a time
	 * constant of about 1.1 seconds, and powf keeps that constant whatever the frame rate. */
	ship_speed *= powf(0.985f, frame_dt * (float) FPS);
	if (ship_speed > ship_max_speed)
		ship_speed = ship_max_speed;
	if (ship_speed < -ship_max_speed * 0.4) /* reverse is slower than forward */
		ship_speed = -ship_max_speed * 0.4;

	camera_basis(&ship->orientation, &fwd, &up, &right);
	step = fwd; vec3_mul_self(&step, ship_speed * speed_scale * frame_dt);
	vec3_add_self(&ship->pos, &step);
}

/* Is the turret rig actually in use?  turret_view is only meaningful while a ship is
 * possessed; the free camera has no turret to look through. */
static int turret_view_active(void)
{
	return turret_view && controlled_slot >= 0 && controlled_slot < ship_slot_count;
}

/* Drive whatever is currently controlled.  Free camera: fly the camera directly.  A possessed
 * ship: fly the ship and trail it with a lagging third-person chase camera, so flying a ship
 * through the planet's penumbra updates its analytic shade live. */
static void update_camera(void)
{
	struct scene_object *ship;
	union vec3 fwd, up, right, aim, look_dir, offset;
	union vec3 base_fwd = { { 1.0, 0.0, 0.0 } };
	float dist, lift;

	if (controlled_slot < 0 || controlled_slot >= ship_slot_count) {
		fly_controls(&cam_pos, &cam_orientation, move_speed);
		return;
	}

	ship = &scene[ship_slots[controlled_slot]];

	if (turret_view) {
		union vec3 mount = ship->turret_mount;
		union vec3 eye = { { 0.0, TURRET_EYE_LIFT, 0.0 } };

		/* Aim the turret with the mouse, in the ship's local frame, then fly the ship
		 * without mouse steering.  Consume the mouse motion here so fly_ship() does not
		 * also apply it.  Elevation is clamped to the turret's real travel, so the barrel
		 * cannot be swung down through the hull. */
		union quat turret_orientation;

		ship->turret_azimuth -= mouse_accum_dx * mouse_sensitivity;
		ship->turret_elevation -= mouse_accum_dy * mouse_sensitivity;
		if (ship->turret_elevation < TURRET_ELEVATION_LOWER_LIMIT)
			ship->turret_elevation = TURRET_ELEVATION_LOWER_LIMIT;
		if (ship->turret_elevation > TURRET_ELEVATION_UPPER_LIMIT)
			ship->turret_elevation = TURRET_ELEVATION_UPPER_LIMIT;
		mouse_accum_dx = 0.0;
		mouse_accum_dy = 0.0;
		orientation_from_angles(&turret_orientation, ship->turret_azimuth,
					ship->turret_elevation, 0.0);
		fly_ship(ship, 0);

		/* Exactly snis_client's show_weapons_camera_view(): the camera orientation is the
		 * ship's composed with the turret's, the mount point is in ship-local coordinates,
		 * and the eye sits a little above the turret in the turret's own frame. */
		quat_mul(&cam_orientation, &ship->orientation, &turret_orientation);
		quat_rot_vec_self(&mount, &ship->orientation);
		quat_rot_vec_self(&eye, &cam_orientation);
		vec3_add(&cam_pos, &ship->pos, &mount);
		vec3_add_self(&cam_pos, &eye);
		chase_initialized = 0; /* re-snap the chase rig when we drop back out */
		return;
	}

	fly_ship(ship, 1);

	/* The rig orientation trails the ship's by a small fixed amount (the lag), snapping to it
	 * on the first possessed frame.  Everything below is derived from this one frame, so the
	 * camera stays on the behind-and-above axis rather than drifting off to one side. */
	if (!chase_initialized) {
		chase_cam_orientation = ship->orientation;
		chase_initialized = 1;
	} else {
		union quat prev = chase_cam_orientation;

		quat_nlerp(&chase_cam_orientation, &prev, &ship->orientation, 0.15);
	}

	/* Behind and above the ship in the lagged rig frame, looking at the ship (aimed a little
	 * low so it sits slightly above centre) with the rig's own up so the view banks with it.
	 * A turn briefly shows the ship from the side until the rig swings in behind. */
	camera_basis(&chase_cam_orientation, &fwd, &up, &right);
	dist = scene_scale * 0.5;
	lift = scene_scale * 0.18;
	cam_pos = ship->pos;
	offset = fwd; vec3_mul_self(&offset, -dist); vec3_add_self(&cam_pos, &offset);
	offset = up; vec3_mul_self(&offset, lift); vec3_add_self(&cam_pos, &offset);
	/* Aim ahead of the ship (and a little down) so the space in front of it is centred and
	 * clearly visible, with the ship itself sitting in the lower part of the frame. */
	aim = ship->pos;
	offset = fwd; vec3_mul_self(&offset, dist * 0.8); vec3_add_self(&aim, &offset);
	offset = up; vec3_mul_self(&offset, -lift * 0.2); vec3_add_self(&aim, &offset);
	vec3_sub(&look_dir, &aim, &cam_pos);
	vec3_normalize_self(&look_dir);
	quat_from_u2v(&cam_orientation, &base_fwd, &look_dir, &up);
}

/* Sweep the sun around the scene centre with the arrow keys (azimuth/elevation) and derive
 * its world position.  Held continuously for a smooth sweep through the planet's penumbra. */
static void update_sun(void)
{
	const Uint8 *keys = SDL_GetKeyboardState(NULL);
	float rate = 0.01;
	float ce, se;

	if (keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT])
		rate *= 4.0;
	if (keys[SDL_SCANCODE_LEFT])
		sun_azimuth -= rate;
	if (keys[SDL_SCANCODE_RIGHT])
		sun_azimuth += rate;
	if (keys[SDL_SCANCODE_UP])
		sun_elevation += rate;
	if (keys[SDL_SCANCODE_DOWN])
		sun_elevation -= rate;
	if (sun_elevation > 1.55)
		sun_elevation = 1.55;
	if (sun_elevation < -1.55)
		sun_elevation = -1.55;

	ce = cosf(sun_elevation);
	se = sinf(sun_elevation);
	sun_pos.v.x = scene_center.v.x + sun_distance * ce * cosf(sun_azimuth);
	sun_pos.v.y = scene_center.v.y + sun_distance * se;
	sun_pos.v.z = scene_center.v.z + sun_distance * ce * sinf(sun_azimuth);
}

/* Park the black holes around the line from the ship cluster out to the sun, so they keep the
 * sun behind them as update_sun() swings the sun around, and hand the best few to the skybox
 * shader.
 *
 * The shader wants angles, not positions: theta_obj is the disc's apparent angular radius, the
 * Einstein radius is a multiple of it (which is what puts the ring outside the disc rather than
 * buried under it), and the disc radius doubles as the shader's floor on theta -- the mapping
 * is singular at dead centre, and the billboard drawn over it is what hides that.
 *
 * There can be more holes than the shader has slots, which is the situation snis_client will be
 * in.  The selection below is the one the client is to use, so that what the lab shows is what
 * the game will do: rank by angular Einstein radius, and drop anything behind the camera.
 *
 * Ranking by angle and not by distance is the whole point.  Radius runs 500..2000, a fourfold
 * spread, so a large far hole can subtend more sky than a small near one and bend four times the
 * solid angle despite being further away -- which is exactly what layout entries 1 and 2 are set
 * up to demonstrate.  Distance ranking picks the wrong one of that pair.
 *
 * Note what this does NOT fix.  The lensing is a distortion of the skybox, so it sits at
 * infinity with no depth of its own, while the billboards are depth-sorted normally.  Where two
 * holes overlap on screen the nearer one's disc correctly covers the farther one's arcs, but the
 * nearer one's ARCS are painted over by the farther one's disc, which is wrong.  Entries 1 and 2
 * overlap deliberately so that this is visible here rather than discovered in the game.  Fixing
 * it means lensing as a depth-aware post-process, which is a different and much larger design. */
static void update_black_holes(void)
{
	struct graph_dev_gravitational_lens lens[MAX_GRAVITATIONAL_LENSES];
	struct black_hole_lens_hole hole[NUM_LAB_BLACK_HOLES];
	struct black_hole_lens_view view;
	float coverage[NUM_LAB_BLACK_HOLES];
	int chosen[MAX_GRAVITATIONAL_LENSES];
	int map[NUM_LAB_BLACK_HOLES]; /* compacted hole -> layout slot, for the HUD */
	union vec3 antisolar, base_up, base_right, anchor;
	float half_size;
	int i, n, nholes = 0;

	for (i = 0; i < NUM_LAB_BLACK_HOLES; i++) {
		black_hole_lensed[i] = 0;
		black_hole_coverage[i] = 0.0;
	}

	/* Anti-solar, anchored on the ship cluster at the origin rather than on scene_center (the
	 * planet, 3570 away): the cluster is where you actually watch this from, so aiming from
	 * there is what keeps the sun squarely behind the camera instead of merely behind the
	 * planet.  See the note by the globals for why anti-solar and not in front of the sun.
	 *
	 * Kept up to date even while the holes are switched off, so that switching them on has
	 * current positions to aim the camera at rather than wherever they were last left. */
	vec3_init(&anchor, 0.0, 0.0, 0.0);
	vec3_sub(&antisolar, &anchor, &sun_pos);
	vec3_normalize_self(&antisolar);
	/* A basis about that bearing, for the layout's azimuth/elevation offsets.  World up is only
	 * a seed for the cross products; if the sun ever swings to straight overhead and makes it
	 * degenerate, any other axis does, so fall back to one that cannot be parallel to it. */
	vec3_init(&base_up, 0.0, 1.0, 0.0);
	if (fabsf(vec3_dot(&antisolar, &base_up)) > 0.999)
		vec3_init(&base_up, 1.0, 0.0, 0.0);
	vec3_cross(&base_right, &antisolar, &base_up);
	vec3_normalize_self(&base_right);
	vec3_cross(&base_up, &base_right, &antisolar);
	vec3_normalize_self(&base_up);

	/* All the holes share one material, so the geometry is worked out once here rather than per
	 * hole.  It has to be redone every frame even so, because the lens strength is a live knob
	 * (the SKY mode's EINSTEIN) and it is what puts the Einstein ring at its radius. */
	half_size = material_black_hole_set_geometry(&black_hole_material, black_hole_lens_strength);
	black_hole_material.black_hole.glow_brightness = black_hole_ring_glow;

	for (i = 0; i < NUM_LAB_BLACK_HOLES; i++) {
		union quat q;
		union vec3 dir;

		if (black_hole_index[i] < 0)
			continue;
		dir = antisolar;
		quat_init_axis_v(&q, &base_up, degrees_to_radians(black_hole_layout[i].azimuth));
		quat_rot_vec_self(&dir, &q);
		quat_init_axis_v(&q, &base_right, degrees_to_radians(black_hole_layout[i].elevation));
		quat_rot_vec_self(&dir, &q);
		vec3_mul_self(&dir, black_hole_distance[i]);
		vec3_add(&scene[black_hole_index[i]].pos, &anchor, &dir);
		/* The billboard stands off past the outermost ring so the glow has somewhere to go
		 * instead of being clipped at the quad's edge, and the UV radii inside the material
		 * are scaled back by the same factor so the horizon itself stays exactly
		 * black_hole_radius across.  That is what makes the disc's apparent radius equal the
		 * shadow_radius handed to the lens below, which is the whole reason for drawing it
		 * procedurally -- so both come from the one call above and cannot drift apart. */
		scene[black_hole_index[i]].scale = 2.0 * half_size * black_hole_radius[i];
	}

	if (!black_hole_enabled) {
		graph_dev_set_gravitational_lenses(0, NULL);
		return;
	}

	/* The same frustum render_scene() is about to set up, since the whole point of the scoring
	 * is where things land in this window.  Zooming into the turret view narrows the field of
	 * view and so changes which holes are worth a slot. */
	view.cam_pos = cam_pos;
	view.cam_orientation = cam_orientation;
	view.fov = turret_view_active() ? TURRET_FOV : FOV;
	view.screen_width = SCREEN_WIDTH;
	view.screen_height = SCREEN_HEIGHT;

	/* Compact the live holes down, since a slot in the layout can be empty.  The id handed to
	 * the selector is the hole's own index, which is what its swirl has always been derived
	 * from, and map[] carries the index back for the HUD. */
	for (i = 0; i < black_hole_count; i++) {
		if (black_hole_index[i] < 0)
			continue;
		hole[nholes].pos = scene[black_hole_index[i]].pos;
		hole[nholes].radius = black_hole_radius[i];
		hole[nholes].id = i;
		map[nholes] = i;
		nholes++;
	}

	n = black_hole_lens_select(hole, nholes, &view, black_hole_lens_strength, black_hole_swirl,
					lens, chosen, coverage);

	for (i = 0; i < nholes; i++)
		black_hole_coverage[map[i]] = coverage[i];
	for (i = 0; i < n; i++)
		black_hole_lensed[map[chosen[i]]] = 1;
	graph_dev_set_gravitational_lenses(n, n ? lens : NULL);
}

/* Keep the atmosphere shell wrapped around the planet.  The planet's radius and distance are
 * both editable live (keys 3/4 and 5/6), and the shell is a plain scene[] entry rather than a
 * child entity, so nothing would otherwise follow those edits: the halo kept its build-time
 * size while the planet grew or shrank inside it, and stayed behind when the planet moved.
 * Refreshed every frame, in the manner of update_black_hole(), so that any future edit to the
 * planet is picked up without having to remember to touch the shell too. */
static void update_atmosphere(void)
{
	if (planet_index < 0 || atmosphere_index < 0)
		return;
	scene[atmosphere_index].pos = scene[planet_index].pos;
	scene[atmosphere_index].scale = scene[planet_index].scale *
					atmosphere_material.atmosphere.scale;
}

/* Split into chunks purely because a single literal this long is past what C99 requires a
 * compiler to accept (4095 characters).  The chunk boundaries are NOT page breaks: help_walk()
 * counts lines straight through them, so the split point is arbitrary and only the total
 * matters, and a page break can land anywhere. */
static const char * const help_text[] = {
	"SHADOW LAB\n\n"
	"  A sandbox for iterating on the cascaded shadow mapping shaders, the star, and the\n"
	"  lighting they share.\n\n"
	"  HOW THE CONTROLS WORK\n"
	"  - AN F-KEY PUTS UP A MODE.  THE SAME KEY AGAIN DROPS BACK TO FLYING.\n"
	"  - WHILE A MODE IS UP THE LEFT HAND IS A GRID OF INCREASE / DECREASE PAIRS, THE SAME\n"
	"    SIX COLUMNS IN EVERY MODE.  THE BANNER UNDER THE TITLE NAMES WHAT EACH PAIR DOES\n"
	"    AND SHOWS ITS VALUE, SO NOTHING HERE HAS TO BE MEMORISED.\n"
	"        1/Q  2/W  3/E  4/R  5/T  6/Y      (TOP ROW: 1-6 UP, Q-Y DOWN)\n"
	"        A/Z  S/X  D/C  F/V  G/B  H/N      (HOME ROW: A-H UP, Z-N DOWN)\n"
	"  - SHIFT            A COARSE STEP (FIVE AT ONCE), IN EVERY MODE, ON EVERY PAIR\n"
	"  - TRANSLATION AND ROLL ARE SUSPENDED WHILE A MODE IS UP, SINCE THE GRID IS SITTING\n"
	"    ON WASD/QE/RF.  MOUSE-LOOK AND THE SUN'S ARROW KEYS STAY LIVE IN EVERY MODE, SO\n"
	"    YOU CAN AIM THE VIEW AND SWING THE SUN WHILE TUNING.  DROP OUT OF THE MODE TO FLY.\n\n"
	,
	"  FLYING (WHEN NO MODE IS UP)\n"
	"  - W / S            MOVE FORWARD / BACK   (POSSESSED SHIP: THROTTLE / BRAKE-REVERSE)\n"
	"  - A / D            STRAFE LEFT / RIGHT\n"
	"  - R / F            MOVE UP / DOWN\n"
	"  - Q / E            ROLL LEFT / RIGHT\n"
	"  - HOLD RIGHT MOUSE MOVE MOUSE TO LOOK AROUND (STEERS THE SHIP WHEN POSSESSING ONE)\n"
	"  - SHIFT            MOVE FASTER\n"
	"  - TAB              POSSESS THE NEXT SHIP, THEN BACK TO THE FREE CAMERA\n"
	"  - SHIFT+TAB        TOGGLE TURRET / CHASE VIEW WHILE POSSESSING A SHIP\n"
	"  - [ / ]            PREVIOUS / NEXT SOLAR SYSTEM\n"
	"  - THE SHIP FLIES WHERE ITS NOSE POINTS AND KEEPS MOMENTUM; A CHASE CAM TRAILS IT.\n"
	"    FLY ONE THROUGH THE PENUMBRA TO WATCH ITS SHADE RAMP LIT -> UMBRA ON THE PANEL.\n\n"
	"  GUN TURRET VIEW\n"
	"  - RIGHT-DRAG AIMS THE TURRET; THE SHIP DOES NOT STEER, AS AT THE REAL WEAPONS\n"
	"    STATION.  W/S THROTTLE, Q/E ROLL, ARROW KEYS SWING THE SUN VS YOUR AIM.\n"
	"  - COPIES snis_client's show_weapons_camera_view(): MOUNT, EYE OFFSET, NEAR\n"
	"    PLANE 0.83, 45 DEG FOV.  ONLY VIEW WITH THE CAMERA INSIDE THE CASTER.\n"
	"  - EVERY SHIP CARRIES ITS OWN TURRET AND KEEPS ITS AIM, SO YOU CAN AIM ONE, TAB\n"
	"    TO THE FREE CAMERA AND WATCH ITS SHADOW TRACK THE HULL FROM OUTSIDE.\n\n"
	,
	"  F2 SHADOW MODE\n"
	"  - COVERAGE IS HOW FAR THE CASCADES REACH; CASCADES AND LAMBDA DECIDE HOW THAT\n"
	"    DISTANCE IS DIVIDED UP.  LAMBDA 1.0 IS A PURE LOGARITHMIC SPLIT, AND THE STEP IS\n"
	"    FINE BECAUSE ONLY THE LAST STRETCH BELOW 1.0 DOES ANYTHING INTERESTING.\n"
	"  - BIAS-SLOPE PUSHES THE DEPTH PASS AWAY ALONG THE LIGHT RAY, WHICH DETACHES\n"
	"    SHADOWS FROM THEIR CASTERS IF OVERDONE.  NORMAL-OFF LIFTS THE LOOKUP ALONG THE\n"
	"    SURFACE NORMAL INSTEAD, IN TEXELS, WHICH KILLS GRAZING ACNE WITHOUT DETACHING.\n"
	"  - PCF-RADIUS IS THE FILTER HALF-WIDTH IN TEXELS, APPLIED IN EVERY CASCADE; WITH A\n"
	"    LOGARITHMIC SPLIT A FIXED RADIUS IS A FIXED PENUMBRA ON SCREEN.\n"
	"  - BLEND IS THE CROSS-CASCADE BAND; 0 GIVES HARD CASCADE BOUNDARIES.\n"
	"  - CASCADE-INDEX TINT: red=0 (nearest) green=1 blue=2 yellow=3 cyan=4 magenta=5\n"
	"    gray=none.  THE HUD'S CASCADE 0 LINE GIVES THE TEXEL SIZE -- THE FINEST SHADOW\n"
	"    THE MAP CAN HOLD (THE TURRET IS ~0.8 UNITS THICK).  AIM-TO-SUN MATTERS: THE\n"
	"    ORTHO BOX IS FITTED ONLY 1% PAST THE FRUSTUM'S FAR-FROM-LIGHT CORNER.  16:9 HERE\n"
	"    VS 4:3 IN GAME MAKES LAB TEXELS ~15 PERCENT COARSER; THE HUD SHOWS THIS WINDOW'S\n"
	"    TRUE FIGURE.\n\n"
	,
	"  F3 SUN MODE\n"
	"  - THE HUD HAS TWO SUN LINES.  STAR IS THIS SOLAR SYSTEM'S AND IS WHAT GOES IN ITS\n"
	"    assets.txt.  OPTICS IS SHARED BY EVERY STAR -- CHANGE IT ONLY IF EVERY STAR LOOKS\n"
	"    WRONG THE SAME WAY.\n"
	"  - STYLE CYCLES SHADER / TEXTURE / SIDE BY SIDE.  THE TEXTURE IS WHAT THE GAME DRAWS\n"
	"    TODAY (sun.png ON A PLAIN BILLBOARD) AND THE SHADER'S SETTINGS ARE MEANT TO\n"
	"    REPRODUCE IT, SO FLIP BETWEEN THEM IN PLACE TO CHECK THE MATCH -- A FLICKER SHOWS\n"
	"    UP DIFFERENCES A SIDE-BY-SIDE LETS THE EYE AVERAGE AWAY.  THEY CAN ONLY AGREE AT\n"
	"    ONE CAMERA DISTANCE: THE TEXTURE IS ENTIRELY WORLD-SCALE, SO ITS GLOW GROWS AS YOU\n"
	"    CLOSE IN, WHILE THE SHADER'S GLOW IS SIZED BY THE STAR'S BRIGHTNESS.  THE TEXTURE\n"
	"    ALSO HAS STARBURST RAYS THE SHADER HAS NO TERM FOR.\n"
	"  - TEMPERATURE IS COLOUR ONLY.  IT NO LONGER SETS BRIGHTNESS -- THAT IS WHY IT USED\n"
	"    TO FIGHT THE TINT.  PICK IT TO MATCH THE HUE, NOTHING ELSE.\n"
	"  - BRIGHTNESS IS THE LINEAR HDR SURFACE BRIGHTNESS, AND IS WHAT SETS HOW BIG THE\n"
	"    WHITE-HOT CORE AND THE GLOW ARE.  IT SPANS SIX DECADES, SO USE SHIFT.\n"
	"  - EDGE IS THE DISC'S LIMB WIDTH, AN ALPHA FADE AT THE RIM.  KEEP IT SMALL -- JUST\n"
	"    ENOUGH TO ANTIALIAS.\n"
	"  - PSF-W AND PSF-P ARE THE POINT SPREAD'S WIDTH IN STAR RADII AND ITS POWER-LAW TAIL.\n"
	"    THERE IS NO AMPLITUDE: THE PROFILE IS NORMALISED TO 1 AT THE STAR'S CENTRE, SO ITS\n"
	"    LEVEL IS THE BRIGHTNESS AND NOTHING ELSE.  A POWER LAW IS SCALE FREE, SO ONE\n"
	"    SETTING SERVES EVERY STAR AND BRIGHTNESS ALONE MOVES WHERE IT CROSSES WHITE.\n"
	"    GLOW EXTENT ON THE HUD IS DERIVED, NOT SET.  THE STAR HAS NO DIFFRACTION SPIKES:\n"
	"    SEE THE COMMENT IN sun.frag FOR WHY TWO ATTEMPTS AT THEM WERE BOTH REJECTED.\n"
	"  - DISC-PX IS solarsystem_config's \"star diameter pixels\": HOW MUCH OF THE TEXTURE IS\n"
	"    STAR RATHER THAN GLOW.  RAISING IT SHRINKS THE BILLBOARD FOR THE SAME STAR, SO THE\n"
	"    TEXTURE'S GLOW SHRINKS TOO.\n"
	"  - HUD 'TINT' IS NOT ADJUSTABLE HERE.  IT IS MEASURED FROM THE SUN TEXTURE AND\n"
	"    CORRECTS FOR HUES THE BLACKBODY LOCUS CANNOT REACH.  REPORT THE TEMPERATURE YOU\n"
	"    CHOSE AND IT CAN BE RE-DERIVED; A TEMPERATURE CHANGE INVALIDATES THE OLD TINT.\n"
	"  - [ / ] STEP THROUGH THE SOLAR SYSTEMS.  THE HUD SAYS WHETHER THE STAR PARAMETERS\n"
	"    CAME FROM THE SYSTEM'S OWN CONFIG OR ARE JUST DEFAULTS.  IF THEY ARE DEFAULTS,\n"
	"    EVERY SHADER SUN WILL LOOK ALIKE NO MATTER WHICH SYSTEM YOU ARE ON -- RUN WITH\n"
	"    --solarsystem-dir POINTING AT CONFIGS THAT SET THEM.  EACH SYSTEM SHIPS ITS OWN\n"
	"    SUN TEXTURE AND ITS OWN STAR PARAMETERS, AND THEY VARY WIDELY: DISCS FROM 50 TO\n"
	"    140 PX, TEMPERATURES FROM A RED DWARF TO A BLUE GIANT.  PARAMETERS FITTED TO ONE\n"
	"    SAY NOTHING ABOUT THE REST, SO STEP THROUGH THEM ALL.\n\n"
	,
	"  F4 SKY MODE: STAR FIELD\n"
	"  - STARS IS HOW MANY, AND DROPS TO A TRUE ZERO TO SWITCH THE FIELD OFF.  THESE ARE\n"
	"    DISTANT STARS, NOT THE GAME'S SPACE DUST -- THE TWO ARE SEPARATE AND EITHER MAY BE\n"
	"    UP.  DUST FILLS A SPHERE YOU SIT INSIDE AND STREAKS PAST TO SELL SPEED; THE FIELD\n"
	"    IS HELD FAR ENOUGH OFF THAT IT CANNOT STREAK, AND READS AS A SKY.\n"
	"  - NEAREST IS A FLOOR ON DISTANCE, NOT A CEILING, AND SO IS A CEILING ON DRIFT:\n"
	"    PARALLAX RATE IS SPEED OVER DISTANCE, SO NO STAR SWEEPS FASTER THAN SPEED/NEAREST\n"
	"    HOWEVER LONG YOU FLY AT IT.  TOO LOW AND THE SKY BECOMES FALLING SNOW.  JUDGE IT\n"
	"    AT THE SPEED PLAYERS FLY -- RAISE SPEED IN F5 SCENE MODE.\n\n"
	,
	"  F4 SKY MODE: BLACK HOLES (SKYBOX GRAVITATIONAL LENSING)\n"
	"  - HOW-MANY CYCLES HOW MANY ARE UP, 1 TO 5.  THE SHADER HAS ONLY 3 LENS SLOTS, SO\n"
	"    PAST 3 THE SELECTION BINDS AND THE HUD MARKS EACH HOLE LENS OR ---.  A --- HOLE\n"
	"    STILL DRAWS ITS DISC AND PHOTON RING, IT JUST DOES NOT BEND THE SKY.  HOLES 1 AND\n"
	"    2 OVERLAP ON SCREEN AT MISMATCHED DEPTH ON PURPOSE: THE NEAR ONE'S ARCS ARE\n"
	"    WRONGLY COVERED BY THE FAR ONE'S DISC, BECAUSE THE LENSING IS A DISTORTION OF THE\n"
	"    SKYBOX AND SO HAS NO DEPTH OF ITS OWN.\n"
	"  - SELECTION RANKS BY HOW MUCH OF THE WINDOW EACH HOLE'S DISTORTION FALLS ON, SHOWN\n"
	"    AS A PERCENTAGE IN THE HUD, SO A HOLE OFF THE EDGE OR HALF OFF IT DOES NOT TAKE\n"
	"    A SLOT FROM THE ONE YOU ARE LOOKING AT.  WITH NOTHING CLIPPED THIS IS THE SAME\n"
	"    ORDER AS THE ANGULAR EINSTEIN RADIUS, WHICH IS NOT THE SAME AS BY DISTANCE:\n"
	"    RADIUS RUNS 500..2000, SO A LARGE FAR HOLE CAN SUBTEND MORE SKY THAN A SMALL\n"
	"    NEAR ONE -- WHICH IS WHAT HOLES 1 AND 2 SHOW.\n"
	"  - WHICH HOLES GET SLOTS IS RANKED BY COVERAGE, BUT THE SLOTS THEMSELVES ARE FILLED\n"
	"    NEAREST FIRST, BECAUSE THE SHADER BENDS THE RAY BY ONE HOLE AT A TIME IN SLOT\n"
	"    ORDER.  SO A FAR HOLE LENSES SKY THE NEAR ONE HAS ALREADY MOVED, RATHER THAN THE\n"
	"    TWO DEFLECTIONS MERELY ADDING.  THIS ONLY SHOWS WHERE TWO HOLES' DISTORTIONS\n"
	"    OVERLAP -- AS 1 AND 2 DO -- AND IT DOES NOT FIX THE DISC-OVER-ARCS NOTE ABOVE,\n"
	"    WHICH IS AN OCCLUSION PROBLEM, NOT AN ORDERING ONE.\n"
	/* Split here only to keep each string literal under the 4095 characters ISO C99
	 * guarantees; the chunks are drawn one after another, so this is not a page break. */
	,
	"  - HOLE0-DIST AND HOLE0-R MOVE AND SIZE HOLE 0 ONLY.  THE REST STAY PUT SO THE 1 / 2\n"
	"    OVERLAP HOLDS STILL WHILE YOU TUNE.  THE RADIUS IS CLAMPED TO THE GAME'S LEGAL\n"
	"    500..2000, SINCE OUTSIDE THAT IS NOT A SIZE THE GAME CAN PRODUCE.\n"
	"  - LENS-STR IS THE EINSTEIN RADIUS AS A MULTIPLE OF THE DISC; BELOW 1.0 THE RING\n"
	"    HIDES INSIDE THE DISC.  SWIRL SPIRALS THE ARCS (FRAME DRAGGING); 0 IS NONE.\n"
	"  - PHOTON-RING AND PHOTON-WIDE ARE THE DISC'S OWN RIM.  EINSTEIN IS THE OUTER RING,\n"
	"    AT LENS-STR TIMES THE HORIZON RADIUS -- A DIFFERENT RING AT A DIFFERENT RADIUS.\n"
	"  - PARKED ANTI-SOLAR, DIRECTLY AWAY FROM THE SUN, SO NOTHING COMPETES WITH THEM:\n"
	"    THE SUN IS NOT LENSED (IT IS AN ENTITY DRAWN AFTER THE SKYBOX), SO PUTTING\n"
	"    IT BEHIND A HOLE WOULD ONLY WASH THE RING OUT WITH GLARE.\n"
	"  - THE DISC IS A BILLBOARD RUNNING black_hole.frag -- PROCEDURAL, SO ITS EDGE\n"
	"    LANDS AT EXACTLY THE ANGLE THE LENSING FLOORS ITS DEFLECTION AT.  IT DRAWS\n"
	"    BOTH RINGS, SO A HOLE WITH NO LENS SLOT STILL WEARS ITS HALO.  THE ARCS AND\n"
	"    THE INVERTED SECOND IMAGE INSIDE THE RING ARE NOT DRAWN AT ALL: THEY COME\n"
	"    OUT OF ONE TERM IN skybox.frag, AND THEY ARE WHAT A SLOT ACTUALLY BUYS.\n"
	"    HUD SHOWS DISC / RING IN DEGREES: THOSE TRANSFER TO THE GAME, NOT DISTANCE.\n\n"
	,
	"  F5 SCENE MODE\n"
	"  - PLANET-R AND PLANET-DIST SIZE THE PLANET AND MOVE IT AWAY FROM THE SHIP CLUSTER.\n"
	"    FARTHER, WITH A TIGHTER CLUSTER, GIVES A WIDER AND SOFTER PENUMBRA.\n"
	"  - BOTH TEST PLANETS AND THE SHIP CLUSTER LIE IN THE ECLIPTIC (THE XZ PLANE, SQUARE TO\n"
	"    THE +Y POLE), SO SWEEPING THE SUN'S AZIMUTH (LEFT/RIGHT ARROWS) DRAGS EACH PLANET\n"
	"    IN TURN BETWEEN THE SUN AND THE SHIPS.  ONLY THE NEAR ONE IS TUNABLE; THE FAR ONE\n"
	"    STAYS PUT SO THE BEARING SEPARATION BETWEEN THEM HOLDS STILL.\n"
	"  - SPEED SCALES FLIGHT.  THE LAB'S SPEEDS COME FROM ITS OWN SCENE SCALE AND ARE SOME\n"
	"    14x SLOWER THAN THE GAME'S SHIP; RAISE THIS TO JUDGE THE STAR FIELD AT THE SPEED\n"
	"    PLAYERS FLY.\n\n"
	"  F6 SHADE MODE\n"
	"  - PLANET-MODE: SOFT RAMPS THROUGH THE PENUMBRA, BINARY JUMPS AT 0.5, OFF STAYS 0.\n"
	"  - BODY-PANEL TOGGLES THE PER-SHIP LIT / PENUMBRA / UMBRA READOUT.  WATCH IT RATHER\n"
	"    THAN THE HULLS: in_shade ONLY DARKENS A SHIP'S SUN-FACING SIDE, WHICH IS HIDDEN\n"
	"    BEHIND THE PLANET IN A DIRECT UMBRA TEST, SO A CORRECT SHADE CAN BE INVISIBLE.\n"
	"  - LIGHT-TINT LEANS LIT FACES TOWARD THE STAR'S COLOUR, DARK-TINT LEANS SHADED ONES\n"
	"    TOWARD ITS COMPLEMENT, AND DARKENING DEEPENS THE SHADED SIDE.  ALL THREE AT 0 IS\n"
	"    THE FLAT UNTINTED LIGHTING THE GAME HAD BEFORE.  AMBIENT IS THE FLOOR THEY WORK\n"
	"    FROM, AND MATCHES snis_client's DEFAULT.\n\n"
	"  OTHER\n"
	"  - F1               SHOW THIS HELP, THEN PAGE THROUGH IT, THEN CLOSE IT\n"
	"  - F10              RELOAD SHADERS\n"
	"  - F11              TOGGLE FULLSCREEN\n"
	"  - PAUSE            CYCLE THE FRAME-STATS READOUT\n"
	"  - ESC              CLOSE THIS HELP, OR QUIT WHEN IT IS NOT UP\n\n"
	,
};

#define HELP_LINE_HEIGHT 19

/* Walks every line of the help text, counting straight through the chunk boundaries, and
 * returns the total.  When draw is set, the lines in [first, last) are also drawn, starting at
 * y -- so the pass that lays a page out is the same one that counts the lines, and the two
 * cannot disagree about where a page ends. */
static int help_walk(int draw, int first, int last, int y)
{
	unsigned int chunk;
	int line = 0;

	for (chunk = 0; chunk < ARRAYSIZE(help_text); chunk++) {
		const char *text = help_text[chunk];
		char buffer[1024];
		int buflen = 0;
		int i = 0;

		do {
			if (text[i] == '\n' || text[i] == '\0') {
				/* At the terminator, only emit a line if one was actually
				 * accumulated: chunks end with a newline, and drawing the empty
				 * remainder would leave a stray blank line at every boundary. */
				if (text[i] == '\n' || buflen > 0) {
					if (draw && line >= first && line < last) {
						buffer[buflen] = '\0';
						sng_abs_xy_draw_string(buffer, TINY_FONT, 60, y);
						y += HELP_LINE_HEIGHT;
					}
					line++;
				}
				buflen = 0;
				if (text[i] == '\0')
					break;
				i++;
				continue;
			}
			if (buflen < (int) sizeof(buffer) - 1)
				buffer[buflen++] = text[i];
			i++;
		} while (1);
	}
	return line;
}

/* How many lines fit between the top of the text and the footer.  SCREEN_HEIGHT is the fixed
 * drawing extent, not the window -- a resize rescales the output rather than changing the
 * coordinate space -- so this is constant in practice.  It is computed rather than hardcoded so
 * that it stays right if the box inset or the line height is ever changed. */
static int help_lines_per_page(void)
{
	int usable = SCREEN_HEIGHT - 140 - HELP_LINE_HEIGHT; /* box inset, top pad, footer */
	int n = usable / HELP_LINE_HEIGHT;

	return n < 1 ? 1 : n;
}

static int help_page_count(void)
{
	int total = help_walk(0, 0, 0, 0);
	int per = help_lines_per_page();

	return total > 0 ? (total + per - 1) / per : 1;
}

static void draw_help_screen(void)
{
	char buffer[80];
	int per = help_lines_per_page();
	int pages = help_page_count();

	if (help_page >= pages) /* belt and braces; the page count does not change at runtime */
		help_page = pages - 1;

	sng_set_foreground(BLACK);
	sng_current_draw_rectangle(1, 50, 50, SCREEN_WIDTH - 100, SCREEN_HEIGHT - 100);
	sng_set_foreground(GREEN);
	sng_current_draw_rectangle(0, 50, 50, SCREEN_WIDTH - 100, SCREEN_HEIGHT - 100);
	help_walk(1, help_page * per, (help_page + 1) * per, 70);

	snprintf(buffer, sizeof(buffer), "PAGE %d OF %d   F1 %s   ESC CLOSES HELP",
		help_page + 1, pages,
		help_page + 1 < pages ? "NEXT PAGE" : "CLOSES HELP");
	sng_abs_xy_draw_string(buffer, TINY_FONT, 60, SCREEN_HEIGHT - 62);
}

/* Recompute what entity.c's compute_cascade_splits() and compute_shadow_light_matrix() will
 * derive for the nearest cascade, so the HUD can report the shadow map's actual world-space
 * resolution.  Duplicated here rather than exported from entity.c to keep this lab tool from
 * adding surface area to the core engine; it must track entity.c if the split scheme changes.
 *
 * split0 is the far edge of cascade 0, radius is its bounding sphere (which sets the ortho
 * window), and texel is that window divided by the shadow map's resolution -- the smallest
 * shadow feature the map can represent.  Compare it against the size of what you expect to
 * cast: the turret is about 0.8 world units thick. */
#define LAB_SHADOW_MAP_TEXTURE_SIZE 4096 /* must match entity.c's ENTITY_SHADOW_MAP_TEXTURE_SIZE */
static void compute_cascade0_stats(float near_d, float fov, float *split0, float *radius,
					float *texel)
{
	float far_d = get_shadow_map_max_distance();
	int n = get_shadow_map_num_cascades();
	float lambda = get_shadow_map_split_lambda();
	float aspect = (float) SCREEN_WIDTH / (float) SCREEN_HEIGHT;
	float p, log_split, uni_split, cz, hn, wn, hf, wf, dn, df;

	if (n < 1)
		n = 1;
	if (far_d <= near_d) {
		*split0 = 0.0;
		*radius = 0.0;
		*texel = 0.0;
		return;
	}
	p = 1.0 / (float) n;
	log_split = near_d * powf(far_d / near_d, p);
	uni_split = near_d + (far_d - near_d) * p;
	*split0 = lambda * log_split + (1.0 - lambda) * uni_split;

	/* Bounding sphere of the frustum slice [near_d, split0].  The centre is the mean of the
	 * eight corners, which for a symmetric frustum lies on the view axis midway between the
	 * two caps, so only the distance to a near and a far corner is needed. */
	hn = tanf(fov * 0.5) * near_d;
	wn = aspect * hn;
	hf = tanf(fov * 0.5) * (*split0);
	wf = aspect * hf;
	cz = 0.5 * (near_d + *split0);
	dn = sqrtf(wn * wn + hn * hn + (near_d - cz) * (near_d - cz));
	df = sqrtf(wf * wf + hf * hf + (*split0 - cz) * (*split0 - cz));
	*radius = dn > df ? dn : df;
	*texel = 2.0 * *radius / (float) LAB_SHADOW_MAP_TEXTURE_SIZE;
}

/* The star's glow is a power law with no hard edge, so the billboard is sized from where the glow
 * stops being visible rather than from a nominal reach.  A hotter star is brighter, so its glow
 * carries further and its billboard grows: apparent size follows temperature, which is the whole
 * point of driving the star from its temperature. */
static float shader_sun_billboard_size(void)
{
	sun_glow_extent = star_light_glow_extent(sun_material.sun.brightness,
			sun_material.sun.psf_width, sun_material.sun.psf_falloff);
	return 2.0 * SUN_BILLBOARD_MARGIN * sun_radius * sun_glow_extent;
}

/* snis_client's update_sun_size() rule: scale the texture so the disc drawn inside it comes out
 * 2 * sun_radius world units across. */
static float texture_sun_billboard_size(void)
{
	if (sun_texture_disc_pixels < 1.0)
		return 2.0 * sun_radius;
	return 2.0 * sun_radius * sun_texture_width / sun_texture_disc_pixels;
}

static void add_sun_entity(struct entity_context *cx, const union vec3 *pos,
				struct material *m, float billboard_world)
{
	struct entity *e = add_entity(cx, sun_mesh, pos->v.x, pos->v.y, pos->v.z, WHITE);

	if (e) {
		update_entity_scale(e, billboard_world);
		update_entity_material(e, m);
		update_entity_shadow_casting(e, 0); /* a star must not cast into the shadow map */
	}
}

/* Draw the sun in the current style.  SIDE BY SIDE displaces the two billboards perpendicular
 * to the line of sight so both are visible at once -- only the DRAWN positions move, the light
 * still comes from sun_pos, so the scene's lighting and shadows are unaffected.  Flipping
 * between SHADER and TEXTURE in place (the other two styles) is the more sensitive comparison,
 * since a flicker shows up differences that a side-by-side lets the eye average away.
 */
static void draw_sun(struct entity_context *cx, const union vec3 *camera_pos)
{
	union vec3 to_sun, right, offset, pos;
	float shader_size, texture_size, separation;

	if (!sun_mesh)
		return;

	/* Both suns are world-scale now, so neither size depends on the camera; the direction is
	 * still needed to lay them out side by side. */
	vec3_sub(&to_sun, &sun_pos, camera_pos);
	shader_size = shader_sun_billboard_size();
	texture_size = texture_sun_billboard_size();
	sun_material.sun.disc_radius = sun_radius / shader_size;

	if (sun_style != SUN_STYLE_SIDE_BY_SIDE) {
		if (sun_style == SUN_STYLE_TEXTURE)
			add_sun_entity(cx, &sun_pos, &sun_texture_material, texture_size);
		else
			add_sun_entity(cx, &sun_pos, &sun_material, shader_size);
		return;
	}

	/* Half the larger billboard either side of sun_pos, so the two do not overlap whichever
	 * is bigger.  If the sun is straight up the perpendicular is degenerate; fall back to
	 * drawing the shader sun alone rather than stacking them on top of each other. */
	right.v.x = 0.0;
	right.v.y = 1.0;
	right.v.z = 0.0;
	vec3_cross(&offset, &to_sun, &right);
	if (vec3_magnitude(&offset) < 0.0001) {
		add_sun_entity(cx, &sun_pos, &sun_material, shader_size);
		return;
	}
	vec3_normalize_self(&offset);
	separation = 0.55 * (shader_size > texture_size ? shader_size : texture_size);

	vec3_mul(&right, &offset, -separation);
	vec3_add(&pos, &sun_pos, &right);
	add_sun_entity(cx, &pos, &sun_material, shader_size);

	vec3_mul(&right, &offset, separation);
	vec3_add(&pos, &sun_pos, &right);
	add_sun_entity(cx, &pos, &sun_texture_material, texture_size);
}

/* The parameter grid.
 *
 * The lab had grown one keystroke per knob, then two once Shift had to carry a second meaning,
 * until nearly every letter on the keyboard did something and none of it could be guessed.  The
 * modes fix that by giving up something instead of taking more: only one group of parameters is
 * bound at a time, so the same twelve key pairs serve every group.
 *
 * A mode key toggles its mode, and while a mode is up the left hand becomes a grid of
 * increase/decrease pairs -- the same six columns in every mode, so the muscle memory carries
 * over.  Translation and roll go away while tuning, since the grid is sitting on their keys.
 * Mouse-look and the sun's arrow keys stay live in every mode, so the view can be aimed and the
 * sun swept while a value is being tuned -- which is what makes giving up translation an
 * acceptable trade.
 *
 * It is table-driven so the key handling, the on-screen banner and the help text cannot drift
 * apart: all three are generated from the one table.  A parameter reaches its value either
 * through a pointer or through a getter/setter pair, because the shadow map's knobs live behind
 * accessors in graph_dev and several of them clamp or recompute on write.  Integers behind
 * accessors go through float shims rather than earning a kind of their own.
 */

#define LAB_GRID_COLUMNS 6
#define LAB_GRID_SLOTS (LAB_GRID_COLUMNS * 2)

static const int lab_grid_inc_key[LAB_GRID_SLOTS] = {
	SDLK_1, SDLK_2, SDLK_3, SDLK_4, SDLK_5, SDLK_6,
	SDLK_a, SDLK_s, SDLK_d, SDLK_f, SDLK_g, SDLK_h,
};
static const int lab_grid_dec_key[LAB_GRID_SLOTS] = {
	SDLK_q, SDLK_w, SDLK_e, SDLK_r, SDLK_t, SDLK_y,
	SDLK_z, SDLK_x, SDLK_c, SDLK_v, SDLK_b, SDLK_n,
};
static const char * const lab_grid_label[LAB_GRID_SLOTS] = {
	"1/Q", "2/W", "3/E", "4/R", "5/T", "6/Y",
	"A/Z", "S/X", "D/C", "F/V", "G/B", "H/N",
};

enum lab_param_kind {
	LAB_PARAM_MUL,		/* scale by step; for quantities with no natural zero */
	LAB_PARAM_MUL_ZERO,	/* as MUL, but drops to a true 0 below lo and recovers to lo */
	LAB_PARAM_ADD,		/* add step */
	LAB_PARAM_ENUM,		/* cycle an int through names[] */
};

struct lab_param {
	const char *name;
	enum lab_param_kind kind;
	int decimals;			/* how many to print the value to */
	float *value;			/* direct access ... */
	float (*get)(void);		/* ... or through an accessor pair */
	void (*set)(float);
	int *ivalue;			/* ENUM */
	const char * const *names;	/* ENUM */
	int nnames;			/* ENUM */
	float step;			/* multiplier for MUL/MUL_ZERO, increment for ADD */
	float lo, hi;			/* clamped after every step */
	void (*changed)(void);		/* run after a change lands */
};

struct lab_mode {
	const char *name;
	int key;			/* the F-key that toggles it */
	const struct lab_param *param;
	int nparams;
};

static const char * const lab_off_on[] = { "OFF", "ON" };
static const char * const lab_shadow_debug_name[] = { "OFF", "SHADOW-FACTOR", "CASCADE-INDEX" };

/* Shims.  Everything reachable only through an accessor pair, an int, or a clamp that depends
 * on some other value ends up here rather than in the tables. */

static float lab_get_cascades(void)
{
	return get_shadow_map_num_cascades();
}

static void lab_set_cascades(float v)
{
	set_shadow_map_num_cascades((int) roundf(v));
}

static float lab_get_pcf(void)
{
	return graph_dev_get_shadow_pcf_radius();
}

static void lab_set_pcf(float v)
{
	graph_dev_set_shadow_pcf_radius((int) roundf(v));
}

static float lab_get_bias_slope(void)
{
	float factor;

	graph_dev_get_shadow_bias(&factor, NULL);
	return factor;
}

static void lab_set_bias_slope(float v)
{
	float units;

	/* Only the slope-scaled factor is on the grid; the constant units term keeps whatever it
	 * has, since it was never worth a slot of its own. */
	graph_dev_get_shadow_bias(NULL, &units);
	graph_dev_set_shadow_bias(v, units);
}

/* The split lambda is rounded to two places on the way in, as the old ;/' keys did: it is read
 * off the HUD and written into a config, and 0.9500000001 helps nobody. */
static void lab_set_split_lambda(float v)
{
	set_shadow_map_split_lambda(roundf(v * 100.0f) / 100.0f);
}

static void lab_shadow_debug_changed(void)
{
	graph_dev_set_shadow_debug(shadow_debug_mode);
}

/* The star field is rebuilt rather than resized, so anything that changes its shape just marks
 * it stale and lets draw_screen() lay it out again. */
static void lab_star_field_changed(void)
{
	star_field_initialized = 0;
}

static float lab_get_star_count(void)
{
	return nstar_field_stars;
}

static void lab_set_star_count(float v)
{
	nstar_field_stars = (int) roundf(v);
}

static float lab_get_black_hole_count(void)
{
	return black_hole_count;
}

static void lab_set_black_hole_count(float v)
{
	black_hole_count = (int) roundf(v);
}

static float lab_get_hole_distance(void)
{
	return black_hole_distance[0];
}

static void lab_set_hole_distance(float v)
{
	black_hole_distance[0] = v;
}

/* The disc within the sun texture, in pixels.  Clamped against the texture's own width, which
 * is not known until the PNG has been read, so it cannot be a constant in the table. */
static float lab_get_texture_disc_pixels(void)
{
	return sun_texture_disc_pixels;
}

static void lab_set_texture_disc_pixels(float v)
{
	if (v > sun_texture_width)
		v = sun_texture_width;
	sun_texture_disc_pixels = v;
}

static float lab_get_planet_radius(void)
{
	return planet_index >= 0 ? scene[planet_index].scale : 0.0;
}

static void lab_set_planet_radius(float v)
{
	if (planet_index >= 0)
		scene[planet_index].scale = v;
}

/* The planet slides along its own bearing in the ecliptic, away from the ship cluster at the
 * origin.  The sun orbits the cluster, not the planet, so this does not move the scene centre. */
static float lab_get_planet_distance(void)
{
	return planet_index >= 0 ? vec3_magnitude(&scene[planet_index].pos) : 0.0;
}

static void lab_set_planet_distance(float v)
{
	float floor_distance;

	if (planet_index < 0)
		return;
	/* Never let the planet swallow the ship cluster sitting near the origin. */
	floor_distance = scene[planet_index].scale * 1.5;
	if (v < floor_distance)
		v = floor_distance;
	scene[planet_index].pos = planet_bearing;
	vec3_mul_self(&scene[planet_index].pos, v);
}

static const struct lab_param shadow_param[] = {
	{ .name = "SHADOWS", .kind = LAB_PARAM_ENUM, .ivalue = &graph_dev_shadow_map_enabled,
	  .names = lab_off_on, .nnames = 2 },
	{ .name = "DEBUG", .kind = LAB_PARAM_ENUM, .ivalue = &shadow_debug_mode,
	  .names = lab_shadow_debug_name, .nnames = 3, .changed = lab_shadow_debug_changed },
	{ .name = "COVERAGE", .kind = LAB_PARAM_MUL, .decimals = 0,
	  .get = get_shadow_map_max_distance, .set = set_shadow_map_max_distance,
	  .step = 1.25, .lo = 100.0, .hi = 1000000.0 },
	{ .name = "CASCADES", .kind = LAB_PARAM_ADD, .decimals = 0,
	  .get = lab_get_cascades, .set = lab_set_cascades, .step = 1.0, .lo = 1.0, .hi = 16.0 },
	{ .name = "LAMBDA", .kind = LAB_PARAM_ADD, .decimals = 2,
	  /* A deliberately fine step: in compute_cascade_splits() the uniform term is around
	   * 200x the logarithmic one, so lambda spends most of its range dominated by uniform
	   * spacing and only the last stretch below 1.0 does anything interesting -- and 1.0
	   * exactly, a pure logarithmic split, has to be reachable.  Shift crosses the dead
	   * zone quickly. */
	  .get = get_shadow_map_split_lambda, .set = lab_set_split_lambda,
	  .step = 0.01, .lo = 0.0, .hi = 1.0 },
	{ .name = "BIAS-SLOPE", .kind = LAB_PARAM_ADD, .decimals = 1,
	  .get = lab_get_bias_slope, .set = lab_set_bias_slope, .step = 0.5, .lo = 0.0, .hi = 100.0 },
	{ .name = "NORMAL-OFF", .kind = LAB_PARAM_ADD, .decimals = 2,
	  .get = graph_dev_get_shadow_normal_offset, .set = graph_dev_set_shadow_normal_offset,
	  .step = 0.25, .lo = 0.0, .hi = 20.0 },
	{ .name = "PCF-RADIUS", .kind = LAB_PARAM_ADD, .decimals = 0,
	  .get = lab_get_pcf, .set = lab_set_pcf, .step = 1.0, .lo = 0.0, .hi = 8.0 },
	{ .name = "BLEND", .kind = LAB_PARAM_ADD, .decimals = 2,
	  .get = graph_dev_get_shadow_blend, .set = graph_dev_set_shadow_blend,
	  .step = 0.02, .lo = 0.0, .hi = 1.0 },
};

static const struct lab_param sun_param[] = {
	{ .name = "STYLE", .kind = LAB_PARAM_ENUM, .ivalue = &sun_style,
	  .names = sun_style_name, .nnames = ARRAYSIZE(sun_style_name) },
	{ .name = "TEMPERATURE", .kind = LAB_PARAM_MUL, .decimals = 0, .value = &sun_temperature,
	  /* 1900K is where the blackbody approximation's blue channel cuts off. */
	  .step = 1.0526316, .lo = 1900.0, .hi = 40000.0, .changed = update_sun_color },
	{ .name = "BRIGHTNESS", .kind = LAB_PARAM_MUL, .decimals = 1,
	  /* Linear HDR surface brightness, spanning six decades, which is why the coarse step
	   * matters here more than anywhere else on the grid. */
	  .value = &sun_material.sun.brightness, .step = 1.111111, .lo = 0.01, .hi = 1e6 },
	{ .name = "EDGE", .kind = LAB_PARAM_MUL, .decimals = 3,
	  /* The limb's alpha fade.  Keep it small: it is antialiasing, not a feature. */
	  .value = &sun_material.sun.edge_softness, .step = 1.4, .lo = 0.005, .hi = 0.2 },
	{ .name = "PSF-W", .kind = LAB_PARAM_MUL, .decimals = 3,
	  /* Point-spread width in star radii.  Shared by every star; see the HUD's OPTICS line. */
	  .value = &sun_material.sun.psf_width, .step = 1.111111, .lo = 0.05, .hi = 4.0 },
	{ .name = "PSF-P", .kind = LAB_PARAM_MUL, .decimals = 2,
	  /* Power-law tail exponent.  A power law is scale free, so one setting serves every
	   * star and brightness alone decides where the glow crosses white. */
	  .value = &sun_material.sun.psf_falloff, .step = 1.0526, .lo = 1.5, .hi = 12.0 },
	{ .name = "DISC-PX", .kind = LAB_PARAM_ADD, .decimals = 0,
	  /* solarsystem_config's "star diameter pixels": how much of the sun texture is star
	   * rather than glow.  Raising it shrinks the billboard for the same star, so the
	   * texture's glow shrinks with it. */
	  .get = lab_get_texture_disc_pixels, .set = lab_set_texture_disc_pixels,
	  .step = 4.0, .lo = 4.0, .hi = 4096.0 },
	{ .name = "SUN-RADIUS", .kind = LAB_PARAM_MUL, .decimals = 0, .value = &sun_radius,
	  .step = 1.111111, .lo = 1.0, .hi = 100000.0 },
	{ .name = "SUN-DIST", .kind = LAB_PARAM_MUL, .decimals = 0, .value = &sun_distance,
	  .step = 1.111111, .lo = 1000.0, .hi = 10000000.0 },
};

static const struct lab_param sky_param[] = {
	{ .name = "STARS", .kind = LAB_PARAM_MUL_ZERO, .decimals = 0,
	  .get = lab_get_star_count, .set = lab_set_star_count,
	  .step = 2.0, .lo = 1000.0, .hi = 64000.0, .changed = lab_star_field_changed },
	{ .name = "NEAREST", .kind = LAB_PARAM_MUL, .decimals = 0, .value = &star_field_radius,
	  .step = 1.25, .lo = 200.0, .hi = 1000000.0, .changed = lab_star_field_changed },
	{ .name = "BLACK-HOLES", .kind = LAB_PARAM_ENUM, .ivalue = &black_hole_enabled,
	  .names = lab_off_on, .nnames = 2 },
	{ .name = "HOW-MANY", .kind = LAB_PARAM_ADD, .decimals = 0,
	  .get = lab_get_black_hole_count, .set = lab_set_black_hole_count,
	  .step = 1.0, .lo = 1.0, .hi = (float) NUM_LAB_BLACK_HOLES },
	/* Hole 0 only.  It is the reference the layout was tuned against, and leaving the rest
	 * fixed keeps the deliberate 1/2 overlap steady while you move it. */
	{ .name = "HOLE0-DIST", .kind = LAB_PARAM_MUL, .decimals = 0,
	  .get = lab_get_hole_distance, .set = lab_set_hole_distance,
	  .step = 1.111111, .lo = 1.0, .hi = 10000000.0 },
	{ .name = "HOLE0-R", .kind = LAB_PARAM_MUL, .decimals = 0, .value = &black_hole_radius[0],
	  /* MIN/MAX_BLACK_HOLE_RADIUS (snis.h): outside this is not a size the game can produce,
	   * so tuning against it would not transfer. */
	  .step = 1.111111, .lo = 500.0, .hi = 2000.0 },
	{ .name = "PHOTON-RING", .kind = LAB_PARAM_MUL_ZERO, .decimals = 2,
	  .value = &black_hole_material.black_hole.ring_brightness,
	  .step = 1.111111, .lo = 0.02, .hi = 8.0 },
	{ .name = "PHOTON-WIDE", .kind = LAB_PARAM_MUL, .decimals = 3,
	  .value = &black_hole_material.black_hole.ring_width,
	  .step = 1.111111, .lo = 0.005, .hi = 0.5 },
	{ .name = "EINSTEIN", .kind = LAB_PARAM_MUL_ZERO, .decimals = 3,
	  .value = &black_hole_ring_glow, .step = 1.111111, .lo = 0.01, .hi = 4.0 },
	{ .name = "LENS-STR", .kind = LAB_PARAM_ADD, .decimals = 1,
	  /* Below 1.0 the Einstein ring falls inside the disc and is simply not visible. */
	  .value = &black_hole_lens_strength, .step = 0.1, .lo = 0.0, .hi = 6.0 },
	{ .name = "SWIRL", .kind = LAB_PARAM_ADD, .decimals = 1, .value = &black_hole_swirl,
	  .step = 0.1, .lo = -4.0, .hi = 4.0 },
};

static const struct lab_param scene_param[] = {
	{ .name = "PLANET-R", .kind = LAB_PARAM_MUL, .decimals = 0,
	  .get = lab_get_planet_radius, .set = lab_set_planet_radius,
	  .step = 1.111111, .lo = 10.0, .hi = 100000.0 },
	{ .name = "PLANET-DIST", .kind = LAB_PARAM_MUL, .decimals = 0,
	  /* Farther, with a tighter cluster, gives a wider and softer penumbra. */
	  .get = lab_get_planet_distance, .set = lab_set_planet_distance,
	  .step = 1.111111, .lo = 1.0, .hi = 10000000.0 },
	{ .name = "SPEED", .kind = LAB_PARAM_MUL, .decimals = 2, .value = &speed_scale,
	  /* The lab's own scene scale gives speeds some 14x slower than the game's ship; raise
	   * this to judge the star field at the speed players actually fly. */
	  .step = 1.5, .lo = 0.05, .hi = 200.0 },
};

static const struct lab_param shade_param[] = {
	{ .name = "PLANET-MODE", .kind = LAB_PARAM_ENUM, .ivalue = &planet_shade_mode,
	  .names = planet_shade_mode_name, .nnames = 3 },
	{ .name = "BODY-PANEL", .kind = LAB_PARAM_ENUM, .ivalue = &show_shade_panel,
	  .names = lab_off_on, .nnames = 2 },
	{ .name = "AMBIENT", .kind = LAB_PARAM_ADD, .decimals = 3, .value = &ambient_light,
	  .step = 0.005, .lo = 0.0, .hi = 1.0 },
	{ .name = "LIGHT-TINT", .kind = LAB_PARAM_ADD, .decimals = 2, .value = &sun_light_tint,
	  .step = 0.01, .lo = 0.0, .hi = 1.0 },
	{ .name = "DARK-TINT", .kind = LAB_PARAM_ADD, .decimals = 2, .value = &sun_dark_tint,
	  .step = 0.01, .lo = 0.0, .hi = 1.0 },
	{ .name = "DARKENING", .kind = LAB_PARAM_ADD, .decimals = 2,
	  .value = &sun_shadow_darkening, .step = 0.02, .lo = 0.0, .hi = 1.0 },
};

#define LAB_MODE(n, k, p) { .name = (n), .key = (k), .param = (p), \
				.nparams = ARRAYSIZE(p) }

static const struct lab_mode lab_mode[] = {
	LAB_MODE("SHADOW", SDLK_F2, shadow_param),
	LAB_MODE("SUN", SDLK_F3, sun_param),
	LAB_MODE("SKY", SDLK_F4, sky_param),
	LAB_MODE("SCENE", SDLK_F5, scene_param),
	LAB_MODE("SHADE", SDLK_F6, shade_param),
};
#define LAB_NMODES ARRAYSIZE(lab_mode)

/* One step of one parameter.  Shift repeats the step rather than using a second, larger step,
 * so "coarse" means the same thing for a multiplier as for an increment and no parameter needs
 * to carry two step sizes. */
static void lab_param_step(const struct lab_param *p, int dir, int coarse)
{
	float v;
	int i, repeat;

	if (p->kind == LAB_PARAM_ENUM) {
		/* Cycling is already its own coarse step: repeating it would only walk further
		 * round a ring of two or three, which is not a bigger change, just a stranger one. */
		*p->ivalue = (*p->ivalue + (dir > 0 ? 1 : p->nnames - 1)) % p->nnames;
		if (p->changed)
			p->changed();
		return;
	}

	v = p->get ? p->get() : *p->value;
	repeat = coarse ? 5 : 1;
	for (i = 0; i < repeat; i++) {
		if (p->kind == LAB_PARAM_ADD)
			v += dir > 0 ? p->step : -p->step;
		else if (dir > 0 && v <= 0.0)
			v = p->lo;	/* MUL_ZERO climbing back out of a true zero */
		else
			v = dir > 0 ? v * p->step : v / p->step;
		if (v > p->hi)
			v = p->hi;
		if (v < p->lo)
			v = p->kind == LAB_PARAM_MUL_ZERO ? 0.0 : p->lo;
	}
	if (p->set)
		p->set(v);
	else
		*p->value = v;
	if (p->changed)
		p->changed();
}

/* Print a parameter's current value.  The precision is an int rather than a printf format
 * because -Wformat=2 rejects a non-literal format string. */
static void lab_param_value(const struct lab_param *p, char *buf, size_t len)
{
	float v;

	if (p->kind == LAB_PARAM_ENUM) {
		snprintf(buf, len, "%s", p->names[*p->ivalue % p->nnames]);
		return;
	}
	v = p->get ? p->get() : *p->value;
	switch (p->decimals) {
	case 0:
		snprintf(buf, len, "%.0f", v);
		break;
	case 1:
		snprintf(buf, len, "%.1f", v);
		break;
	case 3:
		snprintf(buf, len, "%.3f", v);
		break;
	default:
		snprintf(buf, len, "%.2f", v);
		break;
	}
}

/* The active mode's parameters, four to a row as KEY NAME VALUE.  Returns the next free y. */
static int draw_mode_banner(int y, int dy)
{
	char buffer[256];
	char value[32];
	const struct lab_mode *m;
	int i, len;

	if (!lab_tuning())
		return y;
	m = &lab_mode[active_lab_mode];
	sng_set_foreground(AMBER);
	snprintf(buffer, sizeof(buffer),
		"%s MODE - SHIFT FOR A COARSE STEP - F%d AGAIN TO FLY",
		m->name, m->key - SDLK_F1 + 1);
	sng_abs_xy_draw_string(buffer, TINY_FONT, 10, y);
	y += dy;
	buffer[0] = '\0';
	len = 0;
	for (i = 0; i < m->nparams; i++) {
		lab_param_value(&m->param[i], value, sizeof(value));
		if (len >= 0 && (size_t) len < sizeof(buffer))
			len += snprintf(buffer + len, sizeof(buffer) - len, "%-3s %-12s %-9s ",
					lab_grid_label[i], m->param[i].name, value);
		if (i % 4 == 3 || i == m->nparams - 1) {
			sng_abs_xy_draw_string(buffer, TINY_FONT, 10, y);
			y += dy;
			buffer[0] = '\0';
			len = 0;
		}
	}
	sng_set_foreground(WHITE);
	return y;
}

static void draw_hud(void)
{
	char buffer[160];
	float bias_factor;
	int y = 24;
	const int dy = 24;
	static const char * const debug_name[] = { "OFF", "SHADOW-FACTOR", "CASCADE-INDEX" };
	const char *state = deepest_planet_shade >= 0.999 ? "UMBRA" :
				deepest_planet_shade > 0.001 ? "PENUMBRA" : "LIT";

	graph_dev_get_shadow_bias(&bias_factor, NULL);

	sng_set_foreground(WHITE);
	sng_abs_xy_draw_string("SHADOW LAB - F1 HELP  F2 SHADOW  F3 SUN  F4 SKY  F5 SCENE  F6 SHADE",
		TINY_FONT, 10, y); y += dy;
	y = draw_mode_banner(y, dy);
	if (controlled_slot < 0)
		snprintf(buffer, sizeof(buffer), "CONTROL FREE CAMERA (TAB)   CAM (%.0f, %.0f, %.0f)",
			cam_pos.v.x, cam_pos.v.y, cam_pos.v.z);
	else
		snprintf(buffer, sizeof(buffer),
			"CONTROL SHIP %d (TAB)   SPEED %.0f%%   W/S THROTTLE   VIEW %s (SHIFT+TAB)",
			controlled_slot,
			ship_max_speed > 0.0 ? 100.0 * ship_speed / ship_max_speed : 0.0,
			turret_view_active() ? "TURRET" : "CHASE");
	sng_abs_xy_draw_string(buffer, TINY_FONT, 10, y); y += dy;
	snprintf(buffer, sizeof(buffer), "SUN AZ %.0f EL %.0f DIST %.0f RADIUS %.0f",
		radians_to_degrees(sun_azimuth), radians_to_degrees(sun_elevation),
		sun_distance, sun_radius);
	sng_abs_xy_draw_string(buffer, TINY_FONT, 10, y); y += dy;
	/* Split deliberately: the first line is THIS STAR and belongs in its assets.txt, the
	 * second is the OPTICS and is shared by every star.  Each field names the key that moves
	 * it, so a tuned value can be read straight off and written down. */
	snprintf(buffer, sizeof(buffer),
		"STAR   TEMP %.0fK   BRIGHTNESS %.0f   EDGE %.2f   TINT %.3f/%.3f/%.3f",
		sun_temperature, sun_material.sun.brightness, sun_material.sun.edge_softness,
		sun_tint[0], sun_tint[1], sun_tint[2]);
	sng_abs_xy_draw_string(buffer, TINY_FONT, 10, y); y += dy;
	snprintf(buffer, sizeof(buffer),
		"OPTICS W %.3f   P %.2f   [SHARED BY EVERY STAR]   GLOW EXTENT %.2fR",
		sun_material.sun.psf_width, sun_material.sun.psf_falloff, sun_glow_extent);
	sng_abs_xy_draw_string(buffer, TINY_FONT, 10, y); y += dy;
	snprintf(buffer, sizeof(buffer),
		"SUN STYLE %s   TEXTURE %.0fPX  DISC %.0fPX   GLOW EXTENT %.2f RADII",
		sun_style_name[sun_style], sun_texture_width, sun_texture_disc_pixels,
		sun_glow_extent);
	sng_abs_xy_draw_string(buffer, TINY_FONT, 10, y); y += dy;
	snprintf(buffer, sizeof(buffer), "SOLARSYSTEM %s ([/])   %d OF %d   STAR DIAMETER %.0f   %s",
		current_solarsystem >= 0 ? solarsystem_name[current_solarsystem] : "-",
		current_solarsystem + 1, nsolarsystems, 2.0 * sun_radius,
		solarsystem_assets && solarsystem_assets->star_keys_specified ?
			"STAR PARAMS FROM CONFIG" : "STAR PARAMS ARE DEFAULTS -- SEE --solarsystem-dir");
	sng_abs_xy_draw_string(buffer, TINY_FONT, 10, y); y += dy;
	snprintf(buffer, sizeof(buffer),
		"STAR-LIGHT  LIGHT-TINT %.2f  DARK-TINT %.2f  DARKENING %.2f  AMBIENT %.3f",
		sun_light_tint, sun_dark_tint, sun_shadow_darkening, ambient_light);
	sng_abs_xy_draw_string(buffer, TINY_FONT, 10, y); y += dy;
	if (planet_index >= 0) {
		float pr = scene[planet_index].scale;
		float pd = -scene[planet_index].pos.v.y; /* cluster sits near the origin */

		snprintf(buffer, sizeof(buffer), "PLANET R %.0f  DIST %.0f  GAP %.0f", pr, pd, pd - pr);
		sng_abs_xy_draw_string(buffer, TINY_FONT, 10, y); y += dy;
	}
	if (black_hole_index[0] >= 0) {
		/* DISC and RING are the apparent angular sizes, in degrees: they are what the
		 * lensing is actually made of, and the only numbers here that transfer to the
		 * game unchanged, since distance and radius do not survive the projection.
		 * This first line is hole 0, the one the SKY mode tunes. */
		float dist = vec3_dist(&cam_pos, &scene[black_hole_index[0]].pos);
		float disc = radians_to_degrees(atan2f(black_hole_radius[0], dist > 1.0 ? dist : 1.0));
		int i, len;

		snprintf(buffer, sizeof(buffer),
			"BLACK HOLE %s  R %.0f  DIST %.0f  DISC %.2f DEG  RING %.2f DEG  "
			"STRENGTH %.1f  SWIRL %.1f",
			black_hole_enabled ? "ON" : "OFF", black_hole_radius[0],
			black_hole_distance[0], disc, disc * black_hole_lens_strength,
			black_hole_lens_strength, black_hole_swirl);
		sng_abs_xy_draw_string(buffer, TINY_FONT, 10, y); y += dy;
		snprintf(buffer, sizeof(buffer),
			"BLACK HOLE  PHOTON-RING %.2f WIDTH %.3f  EINSTEIN-RING %.2f  EDGE %.3f",
			black_hole_material.black_hole.ring_brightness,
			black_hole_material.black_hole.ring_width, black_hole_ring_glow,
			black_hole_material.black_hole.edge_softness);
		sng_abs_xy_draw_string(buffer, TINY_FONT, 10, y); y += dy;
		/* One entry per live hole: the Einstein radius in degrees, the percentage of the
		 * window its distortion falls on -- which is what the selection ranks on -- and
		 * whether it won one of the shader's slots.  A hole marked --- still draws its disc
		 * and photon ring, it just does not bend the sky, which is the degradation the game
		 * will show when a mission puts more holes in view than there are slots to lens them
		 * with.  A hole off the edge of the window reads 0% and never takes a slot. */
		len = snprintf(buffer, sizeof(buffer), "BLACK HOLES %d OF %d  %d LENS SLOTS ",
				black_hole_count, NUM_LAB_BLACK_HOLES, MAX_GRAVITATIONAL_LENSES);
		for (i = 0; i < black_hole_count && len > 0 && (size_t) len < sizeof(buffer); i++) {
			float d, deg;

			if (black_hole_index[i] < 0)
				continue;
			d = vec3_dist(&cam_pos, &scene[black_hole_index[i]].pos);
			deg = radians_to_degrees(atan2f(black_hole_radius[i], d > 1.0 ? d : 1.0));
			len += snprintf(buffer + len, sizeof(buffer) - len, " [%d]%.2fDEG %.0f%%%s", i,
					deg * black_hole_lens_strength,
					100.0 * black_hole_coverage[i],
					black_hole_lensed[i] ? "LENS" : "---");
		}
		sng_abs_xy_draw_string(buffer, TINY_FONT, 10, y); y += dy;
	}
	snprintf(buffer, sizeof(buffer), "PLANET SHADE MODE %s   DEEPEST %s (%.2f)",
		planet_shade_mode_name[planet_shade_mode], state, deepest_planet_shade);
	sng_abs_xy_draw_string(buffer, TINY_FONT, 10, y); y += dy;
	snprintf(buffer, sizeof(buffer), "SHADOWS %s   DEBUG %s",
		graph_dev_shadow_map_enabled ? "ON" : "OFF",
		debug_name[shadow_debug_mode % 3]);
	sng_abs_xy_draw_string(buffer, TINY_FONT, 10, y); y += dy;
	snprintf(buffer, sizeof(buffer), "COVERAGE %.0f  CASCADES %d  LAMBDA %.2f",
		get_shadow_map_max_distance(), get_shadow_map_num_cascades(),
		get_shadow_map_split_lambda());
	sng_abs_xy_draw_string(buffer, TINY_FONT, 10, y); y += dy;
	snprintf(buffer, sizeof(buffer),
		"BIAS slope %.1f  NORMAL-OFFSET %.2f texels   PCF %dx%d   BLEND %.2f",
		bias_factor, graph_dev_get_shadow_normal_offset(),
		2 * graph_dev_get_shadow_pcf_radius() + 1, 2 * graph_dev_get_shadow_pcf_radius() + 1,
		graph_dev_get_shadow_blend());
	sng_abs_xy_draw_string(buffer, TINY_FONT, 10, y); y += dy;

	/* Cascade 0's world-space resolution, and how close the aim is to the sun.  These are the
	 * two numbers that decide whether a small close-up caster registers at all: TEXEL is the
	 * finest shadow feature the map can hold (the turret is ~0.8 units thick), and the ortho
	 * volume is fitted only 1% past the frustum's far-from-light corner, so geometry behind
	 * the camera drops out of the map as AIM-TO-SUN goes small. */
	{
		float split0, radius, texel, near_d, fov, aim_deg;
		union vec3 fwd, up, right, to_sun;

		if (turret_view_active()) {
			near_d = TURRET_NEAR_PLANE;
			fov = TURRET_FOV;
		} else {
			near_d = 1.0;
			fov = FOV;
		}
		compute_cascade0_stats(near_d, fov, &split0, &radius, &texel);
		camera_basis(&cam_orientation, &fwd, &up, &right);
		vec3_sub(&to_sun, &sun_pos, &cam_pos);
		vec3_normalize_self(&to_sun);
		aim_deg = radians_to_degrees(acosf(clampf(vec3_dot(&fwd, &to_sun), -1.0, 1.0)));
		snprintf(buffer, sizeof(buffer),
			"CASCADE 0  FAR %.1f  RADIUS %.1f  TEXEL %.4f   AIM-TO-SUN %.0f DEG",
			split0, radius, texel, aim_deg);
		sng_abs_xy_draw_string(buffer, TINY_FONT, 10, y); y += dy;
	}

	/* Per-ship analytic shade, colour-coded by state.  This is the reliable readout: the
	 * in_shade darkening lands on each ship's sun-facing side, which is usually hidden
	 * behind the planet during an umbra test, so the render alone can look unchanged. */
	/* The radius is reported as the two faces of the shell it really describes, since a bare
	 * "radius" reads as an outer bound and it is a floor. */
	snprintf(buffer, sizeof(buffer),
		"STAR FIELD %s  STARS %d  NEAREST %.0f  FURTHEST %.0f",
		nstar_field_stars ? "ON" : "OFF", nstar_field_stars, star_field_radius,
		3.0 * star_field_radius);
	sng_abs_xy_draw_string(buffer, TINY_FONT, 10, y); y += dy;
	/* Both numbers, because they are far apart: this camera is not the game's ship, and
	 * tuning the radius against the drift you can see here would set it for a vehicle that
	 * does not exist. */
	snprintf(buffer, sizeof(buffer),
		"  MAX DRIFT %5.2f DEG/S AT THIS LAB'S %6.0f U/S   |   %.2f DEG/S AT THE GAME'S "
		"%.0f U/S   |   SPEED x%.2f",
		star_field_radius > 0.0 ?
			measured_cam_speed / star_field_radius * 180.0 / M_PI : 0.0,
		measured_cam_speed,
		star_field_radius > 0.0 ?
			SNIS_TOP_SPEED_PER_SECOND / star_field_radius * 180.0 / M_PI : 0.0,
		SNIS_TOP_SPEED_PER_SECOND, speed_scale);
	sng_abs_xy_draw_string(buffer, TINY_FONT, 10, y); y += dy;

	if (show_shade_panel) {
		int s;

		y += dy / 2;
		sng_set_foreground(WHITE);
		sng_abs_xy_draw_string("SHIP SHADE (0.00 LIT .. 1.00 UMBRA):", TINY_FONT, 10, y);
		y += dy;
		for (s = 0; s < ship_shade_count; s++) {
			float f = ship_shade[s];
			const char *st = f >= 0.999 ? "UMBRA" : f > 0.001 ? "PENUMBRA" : "LIT";

			sng_set_foreground(f >= 0.999 ? RED : f > 0.001 ? AMBER : GREEN);
			snprintf(buffer, sizeof(buffer), "  SHIP %d: %.2f  %s", s, f, st);
			sng_abs_xy_draw_string(buffer, TINY_FONT, 10, y);
			y += dy;
		}
		sng_set_foreground(WHITE);
	}
}

static struct entity_context *cx;

static void quit(int code);

/* The window as it stands, before it is swapped, as a PNG. */
static void save_picture(const char *filename)
{
	unsigned char *pixels = malloc((size_t) real_screen_width * real_screen_height * 3);

	if (!pixels)
		return;
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glPixelStorei(GL_PACK_ALIGNMENT, 1);
	glReadPixels(0, 0, real_screen_width, real_screen_height, GL_RGB, GL_UNSIGNED_BYTE, pixels);
	if (png_utils_write_png_image(filename, pixels, real_screen_width, real_screen_height, 0, 1))
		fprintf(stderr, "shadow_lab: could not write %s\n", filename);
	free(pixels);
}

static void draw_screen(void)
{
	int i;
	union vec3 fwd, up, right, at;
	float near_plane, far_plane, fov;
	double draw_began = time_now_double();

	glClearColor(0.0, 0.0, 0.0, 0.0);
	graph_dev_start_frame();

	if (!cx) {
		cx = entity_context_new(MAX_SCENE_OBJECTS + 8, 8);
		set_renderer(cx, FLATSHADING_RENDERER);
	}
	set_ambient_light(cx, ambient_light);
	/* Derive the star-tinted light / complementary ambient from the current star colour and the
	 * live tint/darkening knobs (Shift+7/8 and Shift+9/i).  Uses cx->ambient set just above. */
	set_star_light_tint(cx, sun_material.sun.color.red, sun_material.sun.color.green,
		sun_material.sun.color.blue, sun_light_tint, sun_dark_tint, sun_shadow_darkening);

	/* Frame delta, measured BEFORE anything moves, so this frame's motion uses the time
	 * this frame actually took.  Clamped: a stall, a resize or a breakpoint would otherwise
	 * teleport whatever is being flown halfway across the scene on the next frame. */
	{
		static double prev_time;
		static int have_prev;
		double now = time_now_double();

		if (have_prev && now > prev_time)
			frame_dt = (float) (now - prev_time);
		else
			frame_dt = 1.0f / (float) FPS;
		if (frame_dt > 0.25f)
			frame_dt = 0.25f;
		prev_time = now;
		have_prev = 1;
	}

	update_camera();
	{
		/* Measure whatever is being FLOWN, not the camera.  Possessing a ship puts a
		 * lagging chase camera behind it, so the camera's speed trails the ship's
		 * through every throttle change and only agrees in steady flight -- which is
		 * exactly when you are not looking at the number. */
		static union vec3 prev_pos;
		static int have_prev;
		union vec3 pos, d;

		if (controlled_slot >= 0 && controlled_slot < ship_slot_count)
			pos = scene[ship_slots[controlled_slot]].pos;
		else
			pos = cam_pos;

		if (have_prev && frame_dt > 0.0) {
			float inst;

			vec3_sub(&d, &pos, &prev_pos);
			inst = vec3_magnitude(&d) / frame_dt;
			/* Smoothed, or the readout flickers too fast to read. */
			measured_cam_speed += (inst - measured_cam_speed) * 0.1;
		}
		prev_pos = pos;
		have_prev = 1;
	}
	update_sun();
	update_black_holes(); /* after update_sun(): they are parked around the line out to the sun */
	update_atmosphere();

	camera_basis(&cam_orientation, &fwd, &up, &right);
	vec3_add(&at, &cam_pos, &fwd);

	/* In turret view, match the game's weapons-station camera exactly: the near plane feeds
	 * the cascade split scheme, so using the lab's own 1.0 here would measure a frustum the
	 * gunner never sees. */
	if (turret_view_active()) {
		near_plane = TURRET_NEAR_PLANE;
		fov = TURRET_FOV;
	} else {
		near_plane = 1.0;
		fov = FOV;
	}
	/* The far plane must enclose the sun, which is a normal entity at its true distance and is
	 * frustum-culled like everything else -- entity.c exempts nothing, not even planets and
	 * stars.  snis_client simply sets the far plane to the whole universe (FAR_CAMERA_PLANE =
	 * XKNOWN_DIM) and relies on render_entities() splitting the draw into two depth passes to
	 * keep precision usable across that range; do the same here rather than deriving the far
	 * plane from the scene's size, which silently clipped the star once the ships were scaled
	 * down.  This does not affect the shadow cascades: render_shadow_map() clamps its own far
	 * distance to the shadow coverage distance. */
	far_plane = 2.0 * (vec3_dist(&cam_pos, &sun_pos) + sun_radius);
	if (far_plane < scene_scale * 200.0)
		far_plane = scene_scale * 200.0;
	camera_set_parameters(cx, near_plane, far_plane, SCREEN_WIDTH, SCREEN_HEIGHT, fov);
	camera_set_pos(cx, cam_pos.v.x, cam_pos.v.y, cam_pos.v.z);
	camera_look_at(cx, at.v.x, at.v.y, at.v.z);
	camera_assign_up_direction(cx, up.v.x, up.v.y, up.v.z);
	set_lighting(cx, sun_pos.v.x, sun_pos.v.y, sun_pos.v.z);
	calculate_camera_transform(cx);

	deepest_planet_shade = 0.0;
	ship_shade_count = 0;
	for (i = 0; i < scene_object_count; i++) {
		struct scene_object *o = &scene[i];
		struct entity *e;

		if (o->kind == SCENE_BLACK_HOLE) {
			int slot = black_hole_slot(i);

			if (!black_hole_enabled || slot < 0 || slot >= black_hole_count)
				continue;
		}
		e = add_entity(cx, o->mesh, o->pos.v.x, o->pos.v.y, o->pos.v.z, o->color);
		if (!e)
			continue;
		update_entity_orientation(e, &o->orientation);
		update_entity_scale(e, o->scale);
		/* Prefer the scene object's own material, then fall back to whatever the model
		 * brought with it.  read_obj_file() builds a texture-mapped material from the .obj's
		 * mtllib, but add_entity() starts every entity with a null material_ptr, so without
		 * this the .obj models render untextured -- which is how the ships and the starbase
		 * had been rendering.  .stl models carry no material and need one supplied. */
		if (o->material)
			update_entity_material(e, o->material);
		else if (o->mesh && o->mesh->material)
			update_entity_material(e, o->mesh->material);
		if (o->no_cast_shadow)
			update_entity_shadow_casting(e, 0);
		if (o->alpha < 1.0)
			entity_update_alpha(e, o->alpha);
		/* Everything but the planet receives the analytic planet umbra/penumbra shading
		 * (0.0 lit .. 1.0 umbra), matching snis_client's object_in_shade(); the planet is
		 * lit by its own terminator (surface normal vs. sun) and needs no in-shade term.
		 * Only ships are listed in the HUD shade panel, which is a per-ship readout.
		 * The black hole is excluded too: it is an unlit billboard that the shading would
		 * not touch anyway, and letting it into deepest_planet_shade would report a number
		 * about the scenery rather than about the scene. */
		if (o->kind != SCENE_PLANET && o->kind != SCENE_ATMOSPHERE &&
				o->kind != SCENE_BLACK_HOLE) {
			float frac = compute_planet_shade_fraction(&o->pos);

			entity_set_in_shade(e, frac);
			if (frac > deepest_planet_shade)
				deepest_planet_shade = frac;
			if (o->kind == SCENE_SHIP && ship_shade_count < MAX_SCENE_OBJECTS)
				ship_shade[ship_shade_count++] = frac;
		}
	}

	/* The possessed ship's gun turret.  This is the small close-up caster the turret view
	 * exists to test: about 0.8 world units thick once scaled, against a cascade texel of
	 * roughly 0.13 and a slope-scaled depth bias of comparable size.  Mounted for both the
	 * chase and turret views so it can be inspected from outside and then looked through. */
	for (i = 0; turret_mesh && i < ship_slot_count; i++) {
		struct scene_object *ship = &scene[ship_slots[i]];
		union vec3 mount = ship->turret_mount;
		union vec3 turret_pos;
		union quat turret_local, turret_world;
		struct entity *e;

		quat_rot_vec_self(&mount, &ship->orientation);
		vec3_add(&turret_pos, &ship->pos, &mount);
		orientation_from_angles(&turret_local, ship->turret_azimuth,
					ship->turret_elevation, 0.0);
		quat_mul(&turret_world, &ship->orientation, &turret_local);
		e = add_entity(cx, turret_mesh, turret_pos.v.x, turret_pos.v.y, turret_pos.v.z,
				CYAN); /* snis_client's SHIP_COLOR */
		if (e) {
			update_entity_orientation(e, &turret_world);
			entity_set_in_shade(e, compute_planet_shade_fraction(&ship->pos));
		}
	}

	draw_sun(cx, &cam_pos);

#if MOVING_STARFIELD
	if (!star_field_initialized) {
		star_field_initialized = 1;
		entity_init_star_field(cx, nstar_field_stars, star_field_radius);
	}
	/* The lab rebuilds its scene every frame, so the field's entity has to be put back --
	 * reusing the mesh, so the stars keep their world positions and the sky holds still. */
	entity_readd_star_field(cx);
#endif

#ifdef USE_GLES
	if (use_hdr) {
		fprintf(stderr, "shadow_lab: HDR renderer is not supported in OpenGL ES builds\n");
		use_hdr = 0;
	}
#else
	if (use_hdr && hdr_renderer_prepare() != 0) {
		fprintf(stderr, "shadow_lab: HDR renderer unavailable, falling back to classic renderer\n");
		use_hdr = 0;
	}
	entity_context_set_scene_renderer(cx, use_hdr ? hdr_render_entities : NULL);
#endif
	render_skybox(cx);
	render_entities(cx);
	remove_all_entity(cx);

	if (!picture_file)
		draw_hud();
	if (helpmode)
		draw_help_screen();

	graph_dev_end_frame();
	glFinish();
	if (picture_file && frame_counter >= PICTURE_FRAME / 2)
		picture_draw_time = fmin(picture_draw_time, time_now_double() - draw_began);
	if (picture_file && frame_counter >= PICTURE_FRAME) {
		printf("shadow_lab: %.2f ms a frame\n", 1000.0 * picture_draw_time);
		save_picture(picture_file);
		quit(0);
	}
	SDL_GL_SwapWindow(screen);
	frame_counter++;
}

static void quit(int code)
{
	SDL_Quit();
	exit(code);
}

static void handle_key_down(SDL_Keysym *keysym)
{
	static int fullscreen = 0;
	int i;

	/* Mode select.  A mode key toggles, so pressing the live mode's own key drops back to
	 * flying -- which is what makes it safe for a mode to borrow the movement keys. */
	for (i = 0; i < (int) LAB_NMODES; i++) {
		if (keysym->sym != lab_mode[i].key)
			continue;
		active_lab_mode = (active_lab_mode == i) ? -1 : i;
		return;
	}

	/* The parameter grid.  Only bound while a mode is up; otherwise these keys fly. */
	if (lab_tuning()) {
		const struct lab_mode *m = &lab_mode[active_lab_mode];
		int coarse = (keysym->mod & KMOD_SHIFT) != 0;

		for (i = 0; i < m->nparams && i < LAB_GRID_SLOTS; i++) {
			if (keysym->sym == lab_grid_inc_key[i]) {
				lab_param_step(&m->param[i], 1, coarse);
				return;
			}
			if (keysym->sym == lab_grid_dec_key[i]) {
				lab_param_step(&m->param[i], -1, coarse);
				return;
			}
		}
	}

	switch (keysym->sym) {
	case SDLK_F1:
		/* F1 opens the help, then pages through it, then closes it -- so repeatedly
		 * pressing the key that brought the help up eventually puts it away again,
		 * without needing a second key to leaf through it. */
		if (!helpmode) {
			helpmode = 1;
			help_page = 0;
		} else if (help_page + 1 < help_page_count()) {
			help_page++;
		} else {
			helpmode = 0;
		}
		break;
	case SDLK_F9:
		use_hdr = !use_hdr;
		break;
	case SDLK_F10:
		reload_shaders = 1;
		break;
	case SDLK_F11:
		fullscreen = !fullscreen;
		SDL_SetWindowFullscreen(screen, fullscreen * SDL_WINDOW_FULLSCREEN_DESKTOP);
		break;
	case SDLK_ESCAPE:
		/* Esc dismisses the help if it is up, and only quits otherwise.  Reaching for Esc
		 * to close the help is the reflex, and having that drop the whole lab -- losing
		 * every live tweak with it -- is a rotten trade for one keystroke. */
		if (helpmode)
			helpmode = 0;
		else
			quit(0);
		break;
	case SDLK_PAUSE:
		display_frame_stats = (display_frame_stats + 1) % 3;
		break;
	case SDLK_LEFTBRACKET:
		/* Step through the solar systems.  Each ships its own sun texture and its own
		 * star parameters, so this is what shows whether a set of parameters holds up
		 * across the lot or only suits the one it was fitted to.  Off the grid because it
		 * replaces every value on the SUN mode's row at once: it is which scene you are
		 * in, like TAB, rather than a knob within one. */
		cycle_solarsystem(-1);
		break;
	case SDLK_RIGHTBRACKET:
		cycle_solarsystem(1);
		break;
	case SDLK_TAB:
		/* Shift looks through the possessed ship's gun turret.  Meaningless without a ship,
		 * so ignore it in free-camera mode rather than leaving a latched flag behind. */
		if (keysym->mod & KMOD_SHIFT) {
			if (controlled_slot >= 0)
				turret_view = !turret_view;
			break;
		}
		/* Cycle: free camera -> ship 0 -> ... -> last ship -> free camera. */
		controlled_slot++;
		if (controlled_slot >= ship_slot_count)
			controlled_slot = -1;
		ship_speed = 0.0;       /* start from rest */
		chase_initialized = 0;  /* snap the chase cam on the first frame, then lag */
		if (controlled_slot < 0)
			turret_view = 0; /* the free camera has no turret to look through */
		break;
	default:
		break;
	}
}

static void set_mouse_look(int active)
{
	if (active == mouse_look_active)
		return;
	mouse_look_active = active;
	SDL_SetRelativeMouseMode(active ? SDL_TRUE : SDL_FALSE);
	mouse_accum_dx = 0.0;
	mouse_accum_dy = 0.0;
}

static void process_events(void)
{
	SDL_Event event;

	while (SDL_PollEvent(&event)) {
		switch (event.type) {
		case SDL_KEYDOWN:
			handle_key_down(&event.key.keysym);
			break;
		case SDL_QUIT:
			quit(0);
			break;
		case SDL_WINDOWEVENT:
			if (event.window.event == SDL_WINDOWEVENT_RESIZED ||
				event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
				if (window_manager_can_constrain_aspect_ratio) {
					SDL_GL_GetDrawableSize(screen,
						&real_screen_width, &real_screen_height);
				} else {
					int width, height;

					SDL_GL_GetDrawableSize(screen, &width, &height);
					if (real_screen_width != width || real_screen_height != height) {
						real_screen_width = width;
						real_screen_height = height;
						time_to_set_window_size = 1;
					}
				}
				sng_set_screen_size(real_screen_width, real_screen_height);
			}
			break;
		case SDL_MOUSEBUTTONDOWN:
			if (event.button.button == SDL_BUTTON_RIGHT)
				set_mouse_look(1);
			break;
		case SDL_MOUSEBUTTONUP:
			if (event.button.button == SDL_BUTTON_RIGHT)
				set_mouse_look(0);
			break;
		case SDL_MOUSEMOTION:
			if (mouse_look_active) {
				mouse_accum_dx += event.motion.xrel;
				mouse_accum_dy += event.motion.yrel;
			}
			break;
		}
	}
}

static void enable_sdl_fullscreen_sanity(void)
{
	setenv("SDL_VIDEO_MINIMIZE_ON_FOCUS_LOSS", "0", 0);
}

static void figure_aspect_ratio(SDL_Window *window, int requested_x, int requested_y,
				int *x, int *y)
{
	SDL_GL_GetDrawableSize(window, &real_screen_width, &real_screen_height);
	*x = real_screen_width;
	*y = real_screen_height;
	screen_offset_x = 0;
	screen_offset_y = 0;

	int sw, sh, monitors;
	SDL_Rect bounds;

	monitors = SDL_GetNumVideoDisplays();
	if (monitors < 0)
		return;

	SDL_GetDisplayBounds(0, &bounds);
	sw = bounds.w;
	sh = bounds.h;
	screen_offset_x = bounds.x;
	screen_offset_y = bounds.y;

	if (requested_x <= 0 || requested_y <= 0) {
		*x = sw;
		*y = sh;
		return;
	}
	if (requested_x > requested_y) {
		*x = sw;
		*y = (int) ((double) sw * (double) requested_y / (double) requested_x);
		if (*y > sh) {
			*y = sh;
			*x = (int) ((double) sh * (double) requested_x / (double) requested_y);
		}
	} else {
		*y = sh;
		*x = (int) ((double) sh * (double) requested_x / (double) requested_y);
		if (*x > sw) {
			*y = (int) ((double) sw * (double) requested_y / (double) requested_x);
			*x = sw;
		}
	}
}

static void maybe_resize_window(SDL_Window *window)
{
	if (window_manager_can_constrain_aspect_ratio)
		return;
	if (!time_to_set_window_size)
		return;
	SDL_SetWindowSize(window, real_screen_width, real_screen_height);
	time_to_set_window_size = 0;
}

/* Resolve a path from a solar system's assets.txt.  They are relative to the system's own
 * directory and routinely climb out of it (the default system's sun is ../../textures/sun.png),
 * so they are joined to the system directory and left for the OS to flatten. */
static void solarsystem_asset_path(char *out, size_t outlen, const char *name, const char *relative)
{
	snprintf(out, outlen, "%s/solarsystems/%s/%s", asset_dir, name, relative);
}

static void setup_skybox(const char *skybox_prefix)
{
	int i;
	char filename[6][PATH_MAX + 1];

	for (i = 0; i < 6; i++) {
		char rel[PATH_MAX + 1];

		snprintf(rel, sizeof(rel), "%s%d.png", skybox_prefix, i);
		solarsystem_asset_path(filename[i], sizeof(filename[i]),
					solarsystem_name[current_solarsystem], rel);
	}

	graph_dev_load_skybox_texture(filename[3], filename[1], filename[4],
					filename[5], filename[0], filename[2]);
}

/* Find the solar systems available under solarsystem_dir.  Sorted, so the cycle order is stable
 * from run to run and a given key press always lands on the same star. */
static int compare_solarsystem_names(const void *a, const void *b)
{
	return strcmp(*(const char * const *) a, *(const char * const *) b);
}

static void discover_solarsystems(void)
{
	char path[PATH_MAX + 1];
	struct dirent *entry;
	DIR *dir;

	snprintf(path, sizeof(path), "%s/solarsystems", solarsystem_dir);
	dir = opendir(path);
	if (!dir) {
		fprintf(stderr, "shadow_lab: %s: %s\n", path, strerror(errno));
		return;
	}
	while ((entry = readdir(dir)) != NULL && nsolarsystems < MAX_LAB_SOLARSYSTEMS) {
		char cfg[PATH_MAX + 1];
		struct stat sb;

		if (entry->d_name[0] == '.')
			continue;
		snprintf(cfg, sizeof(cfg), "%s/%s/assets.txt", path, entry->d_name);
		if (stat(cfg, &sb) != 0 || !S_ISREG(sb.st_mode))
			continue;
		solarsystem_name[nsolarsystems++] = strdup(entry->d_name);
	}
	closedir(dir);
	qsort(solarsystem_name, nsolarsystems, sizeof(solarsystem_name[0]),
		compare_solarsystem_names);
}

/* Load one solar system: its star's parameters, its sun texture and its skybox.  Called at
 * startup and again whenever the system is cycled, so everything it touches must be safe to
 * replace at runtime. */
static void load_solarsystem(int index)
{
	char cfg[PATH_MAX + 1], texture[PATH_MAX + 1], whynot[256];
	struct solarsystem_asset_spec *spec;
	int first_load = current_solarsystem < 0;
	char *pixels;
	int w = 0, h = 0, hasalpha = 0;

	if (index < 0 || index >= nsolarsystems)
		return;
	snprintf(cfg, sizeof(cfg), "%s/solarsystems/%s/assets.txt",
		solarsystem_dir, solarsystem_name[index]);
	spec = solarsystem_asset_spec_read(cfg);
	if (!spec) {
		fprintf(stderr, "shadow_lab: could not read %s, keeping the current system\n", cfg);
		return;
	}
	if (solarsystem_assets)
		solarsystem_asset_spec_free(solarsystem_assets);
	solarsystem_assets = spec;
	current_solarsystem = index;

	/* The star's own parameters.  sun_radius drives the analytic planet penumbra as well as
	 * the drawn disc, so it has to follow the config or the shadow stops matching the star. */
	sun_texture_disc_pixels = spec->star_diameter_pixels;
	sun_temperature = spec->star_temperature;
	sun_material.sun.brightness = spec->star_brightness_specified ? spec->star_brightness :
			star_light_star_brightness(spec->star_temperature);
	memcpy(sun_tint, spec->star_tint, sizeof(sun_tint));
	sun_material.sun.edge_softness = spec->sun_edge_softness;
	sun_light_tint = spec->star_light_tint;
	sun_dark_tint = spec->star_dark_tint;
	sun_shadow_darkening = spec->star_shadow_darkening;
	/* The sun style is a VIEW setting here, not a property of the star: SIDE BY SIDE has no
	 * equivalent in a config at all, and having the view flip out from under you every time
	 * you stepped to the next system would defeat the point of stepping through them.  Take
	 * the config's choice as the opening view, then leave it under F3's control. */
	if (first_load)
		sun_style = spec->sun_style == SOLARSYSTEM_SUN_STYLE_TEXTURE ?
				SUN_STYLE_TEXTURE : SUN_STYLE_SHADER;
	update_sun_color();


	if (spec->sun_texture) {
		solarsystem_asset_path(texture, sizeof(texture),
					solarsystem_name[index], spec->sun_texture);
		sun_texture_material.texture_mapped_unlit.texture_id =
			graph_dev_load_texture(texture, 0);
		pixels = png_utils_read_png_image(texture, 0, 0, 0, &w, &h, &hasalpha,
							whynot, sizeof(whynot));
		if (pixels) {
			free(pixels);
			sun_texture_width = w;
		} else {
			fprintf(stderr, "shadow_lab: failed to size sun texture %s: %s\n",
				texture, whynot);
		}
	}
	/* After the texture, because a config that does not state its star's size has it
	 * inferred from that texture's width. */
	sun_radius = 0.5 * solarsystem_star_diameter(spec, sun_texture_width);

	if (spec->skybox_prefix)
		setup_skybox(spec->skybox_prefix);
#ifndef USE_GLES
	if (spec->hdr_skybox) {
		char path[PATH_MAX + 1];

		solarsystem_asset_path(path, sizeof(path), solarsystem_name[current_solarsystem],
					spec->hdr_skybox);
		hdr_set_sky_file(path);
	} else {
		hdr_set_sky_file(NULL);
	}
#endif

	/* Worth saying out loud once.  A tree whose configs predate the star keys gives every
	 * system the same defaults, so the shader sun looks identical everywhere while the
	 * textured one changes -- which reads as a bug in the shader rather than as missing
	 * configuration. */
	if (first_load && spec->star_keys_specified == 0)
		fprintf(stderr,
			"shadow_lab: %s sets no star parameters, so the defaults apply.  If every\n"
			"            system's shader sun looks alike, that is why -- point\n"
			"            --solarsystem-dir at configs that set them.\n", cfg);
}

static void cycle_solarsystem(int delta)
{
	if (nsolarsystems < 1)
		return;
	load_solarsystem((current_solarsystem + delta + nsolarsystems) % nsolarsystems);
}

/* Build both suns, then let load_solarsystem() fill in the parameters and the texture.  The
 * values set here are only what a system's config does not override; every shipped one does. */
static void setup_sun_billboard(void)
{
	sun_mesh = mesh_fabricate_billboard(1.0, 1.0); /* unit billboard, scaled to size per frame */
	material_init_sun(&sun_material);
	update_sun_color(); /* blackbody colour from sun_temperature */

	/* The game's textured sun, for the A/B comparison. */
	material_init_texture_mapped_unlit(&sun_texture_material);
	sun_texture_material.billboard_type = MATERIAL_BILLBOARD_TYPE_SPHERICAL;
	sun_texture_material.texture_mapped_unlit.do_blend = 1;
}

static void usage(void)
{
	fprintf(stderr,
		"usage: shadow_lab [--asset-dir DIR] [--solarsystem-dir DIR] [--solarsystem NAME]\n"
#ifdef USE_GLES
		"                  [--picture FILE]\n"
#else
		"                  [--hdr] [--picture FILE]\n"
#endif
		"  --asset-dir DIR        where the artwork lives.  Defaults to the same place the\n"
		"                         game looks (SNIS_ASSET_DIR, then XDG_DATA_HOME, then\n"
		"                         ~/.local/share/space-nerds-in-space/share/snis).\n"
		"  --solarsystem-dir DIR  where to read solarsystems/NAME/assets.txt from, when that\n"
		"                         is not the asset dir -- for previewing configs being\n"
		"                         edited outside the asset tree.  Images still come from\n"
		"                         the asset dir.\n"
		"  --solarsystem NAME     which solar system to open on.  Default: the first found.\n"
#ifdef USE_GLES
		"  --hdr                  not supported in OpenGL ES builds.\n"
#else
		"  --hdr                  draw with the HDR renderer.  F9 changes between them.\n"
#endif
		"  --picture FILE         save a picture of the opening view as a PNG, say how\n"
		"                         long a frame took to draw, and quit.\n");
	exit(1);
}

static void parse_options(int argc, char *argv[], const char **want_solarsystem)
{
	static struct option options[] = {
		{ "asset-dir", required_argument, NULL, 'a' },
		{ "solarsystem-dir", required_argument, NULL, 'd' },
		{ "solarsystem", required_argument, NULL, 's' },
		{ "hdr", no_argument, NULL, 'H' },
		{ "picture", required_argument, NULL, 'p' },
		{ "help", no_argument, NULL, 'h' },
		{ NULL, 0, NULL, 0 },
	};
	const char *override_dir = NULL;
	int c;

	strlcpy(asset_dir, override_asset_dir(), sizeof(asset_dir));
	while ((c = getopt_long(argc, argv, "a:d:s:Hp:h", options, NULL)) != -1) {
		switch (c) {
		case 'a':
			strlcpy(asset_dir, optarg, sizeof(asset_dir));
			break;
		case 'd':
			override_dir = optarg;
			break;
		case 's':
			*want_solarsystem = optarg;
			break;
		case 'H':
#ifdef USE_GLES
			fprintf(stderr, "shadow_lab: -H/--hdr is not supported in OpenGL ES builds\n");
			exit(1);
#else
			use_hdr = 1;
#endif
			break;
		case 'p':
			picture_file = optarg;
			break;
		default:
			usage();
		}
	}
	/* Configs default to living beside the artwork; --solarsystem-dir splits them apart. */
	strlcpy(solarsystem_dir, override_dir ? override_dir : asset_dir, sizeof(solarsystem_dir));
}

int main(int argc, char *argv[])
{
	const char *want_solarsystem = NULL;
	int i, start = 0;

	setlocale(LC_ALL, "C");
	program = argc >= 0 ? argv[0] : "shadow_lab";
	parse_options(argc, argv, &want_solarsystem);
	enable_sdl_fullscreen_sanity();

	if (SDL_Init(SDL_INIT_VIDEO) < 0) {
		fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
		quit(1);
	}

	uint32_t windowFlags = SDL_WINDOW_RESIZABLE;
	graph_dev_prepare_for_window(&windowFlags);

	screen = SDL_CreateWindow("Shadow Lab", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
			3 * SCREEN_WIDTH / 4, 3 * SCREEN_HEIGHT / 4, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
	if (!screen) {
		fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
		quit(1);
	}

	graph_dev_create_context(screen);

	figure_aspect_ratio(screen, -1, -1, &real_screen_width, &real_screen_height);
	SCREEN_WIDTH = real_screen_width;
	SCREEN_HEIGHT = real_screen_height;
	real_screen_width = (3 * real_screen_width) / 4;
	real_screen_height = (3 * real_screen_height) / 4;
	original_aspect_ratio = (float) real_screen_width / (float) real_screen_height;

	sng_setup_colors(NULL);
	snis_typefaces_init();
	sng_set_font_family(0);
	graph_dev_setup(NULL);
	/* Match the game's tonemapping gain (graph_dev defaults to 1.18; snis_client uses 1.10),
	 * so the star-light tint looks the same here as it will in game. */
	graph_dev_set_tonemapping_gain(1.10);
	setup_sun_billboard();
#ifndef USE_GLES
	/* The scene's star is wherever suits it, so its light does not fall off with distance. */
	hdr_set_star_reference_distance(0.0);
#endif

	discover_solarsystems();
	if (nsolarsystems == 0) {
		fprintf(stderr, "shadow_lab: no solar systems under %s/solarsystems\n",
			solarsystem_dir);
		quit(1);
	}
	if (want_solarsystem) {
		for (i = 0; i < nsolarsystems; i++)
			if (strcmp(solarsystem_name[i], want_solarsystem) == 0)
				start = i;
		if (strcmp(solarsystem_name[start], want_solarsystem) != 0)
			fprintf(stderr, "shadow_lab: no solar system '%s', using '%s'\n",
				want_solarsystem, solarsystem_name[start]);
	}
	load_solarsystem(start);

	SDL_SetWindowSize(screen, real_screen_width, real_screen_height);
	window_manager_can_constrain_aspect_ratio =
		(constrain_aspect_ratio_via_xlib(screen, SCREEN_WIDTH, SCREEN_HEIGHT) == 0);
	sng_set_extent_size(SCREEN_WIDTH, SCREEN_HEIGHT);
	sng_set_screen_size(real_screen_width, real_screen_height);
	sng_set_clip_window(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);

	build_scene();

	const double maxTimeBehind = 0.5;
	double delta = 1.0 / (double) FPS;
	unsigned long frame = 0;
	double currentTime = time_now_double();
	double nextTime = currentTime + delta;

	while (1) {
		currentTime = time_now_double();
		if (currentTime - nextTime > maxTimeBehind)
			nextTime = currentTime;

		if (currentTime >= nextTime) {
			nextTime += delta;
			process_events();
			draw_screen();
			if (frame % FPS == 0) {
				graph_dev_reload_changed_textures();
				graph_dev_reload_changed_cubemap_textures();
			}
			if (reload_shaders) {
				graph_dev_reload_all_shaders();
#ifndef USE_GLES
				hdr_renderer_reload_shaders();
#endif
				reload_shaders = 0;
			}
			frame++;
		} else {
			double timeToSleep = nextTime - currentTime;
			if (timeToSleep > 0)
				sleep_double(timeToSleep);
		}
		maybe_resize_window(screen);
	}
	return 0;
}
