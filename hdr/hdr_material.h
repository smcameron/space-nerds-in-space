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
#ifndef HDR_H__
#define HDR_H__

/* What the HDR renderer needs to light a scene physically.
 *
 * Units are photometric, so that a number here can be checked against the world: radiance
 * as luminance, in candela per square metre (nits), and irradiance as illuminance, in lux.
 * The colours are linear and carry those units, a white of luminance L being (L, L, L).
 */
/* The unit a ship's death's light is carried in, in the HDR renderer: about sunlit white paint,
 * which keeps the game's numbers near 1.  See hdr_renderer.c. */
#define HDR_FIRE_UNIT_NITS 4.0e4f

struct hdr_settings {
	/* The sun.  Its colour comes from its temperature, as a blackbody's; its illuminance is
	 * what it delivers face on at the scene's reference distance, before the scene's
	 * light_scale falloff.  Sunlight above Earth's atmosphere is about 127,000 lux; the sun's
	 * disc, at the same time, has a luminance of about 1.6 billion nits. */
	float sun_temperature;		/* kelvin */
	float sun_illuminance;		/* lux */
	/* How far from the star, in reference distances, when the scene does not say (the
	 * sun feature does).  The light goes as its inverse square, exactly. */
	float sun_distance;
	/* What one unit of the skybox means.  A loaded 8 bit sky is decoded from sRGB first. */
	float sky_luminance;		/* nits */
	/* THE ONE DEPARTURE FROM PHYSICS, and a deliberate one: how many stops the sky's median
	 * sits below white paint in full sun at the reference distance.  The real figure is
	 * about 28, and a sky that dark is never seen in sunlight; this lifts it to where it
	 * is.  0 leaves sky_luminance as given, which is then the physical setting for a sky
	 * that says what its units are.  Set from the sky's median, so every sky sits alike. */
	float sky_contrast;		/* stops */
	/* Whether the sky is drawn.  Off, it still lights the scene; only the background goes. */
	int sky_visible;
	/* The camera.  Manual, ev100 is the exposure, as a photographer's EV at ISO 100.
	 * Otherwise the camera meters, and adapts to what it meters, and compensation shifts
	 * where it settles: by the light falling on the scene, as a hand held incident meter
	 * does, or by the brightest part of the frame.  See hdr_renderer.c. */
	int auto_exposure;		/* HDR_EXPOSURE_* */
	/* How much of a change in the light the metering camera follows, 0 none to 1 all.
	 * Short of all, the change shows: further from the star the scene darkens and the sky
	 * comes up, nearer it burns.  The game's falloff, 1/d^0.46, is the inverse square
	 * seen through 0.77 of it (star_light.h). */
	float adaptation;
	float dark_adaptation;		/* stops a second, at most, as the light fails */
	float light_adaptation;		/* and as it comes back */
	float ev100;
	float exposure_compensation;	/* stops */
	int night_key;			/* metered exposure darkens as the light fails */
	float bloom;			/* how much of the bloom is added, 0 none */
	int planetshine;		/* sunlight off planets onto ships */
	/* How much wider than the star makes it the soft edge of a planet's shadow is, where a
	 * ship or the camera crosses it.  1 is right, but the game's planets are small and its
	 * ships fast: they go through the true edge in a frame or two, as if a light were
	 * switched, where a real orbit takes some seconds. */
	float penumbra;
	int regolith;			/* regolith shading for materials that ask for it */
	int detail;			/* close-up detail tiles, for materials that have them */
	int limb_darkening;		/* a giant's Minnaert limb darkening, for those that ask */
	int clouds;			/* a planet's cloud layer, from its maps */
	int multiple_scattering;	/* an atmosphere's light scattered more than once */
	float ozone;			/* an earthlike atmosphere's ozone, 1 as Earth's */
	int planet_sky;			/* 0: planets get the sky's physical light; 1: the lifted */
	/* The camera's white: the display's own (D65), or the Sun's light, as a camera balanced
	 * for daylight has it -- DSCOVR's among them -- so that sunlit white paint and cloud come
	 * out white, and another star's light is tinted only as it differs from the Sun's. */
	int white_balance;
	/* Antialiasing: the game's SMAA, on the tone-mapped frame.  The game ships with it
	 * off (a debug menu item); here it is on unless turned off. */
	int smaa;
	/* A thrust plume's luminance at an emission of 1 from its shader.  Not physical --
	 * the game's engines are fiction -- but chosen in the frame's units, so the exposure
	 * treats a plume as it treats the engines' own glow (ENGINE_NITS, 1e5) and the sunlit
	 * hull beside it. */
	float plume_nits;
	/* How hot a ship's death burns: a multiplier on every temperature its fireball, flames,
	 * sparks, shrapnel and torn metal glow at, 1 as the game sets them.  The glow is a
	 * blackbody's at the temperature, so this is the one dial on its brightness and colour
	 * together.  See pbr_fire.glsl. */
	float fire_heat;
	/* Today's weapons and shield hits, as light: a beam's strip, its flash, a torpedo and a
	 * laser bolt's particles where their textures are full, and the shield effect's sphere.
	 * Not physical -- a laser in vacuum is invisible -- but chosen in the frame's units. */
	float weapon_nits;
	float shield_nits;
	/* The rest of today's effects that give light: sparks, warps, wormholes, warp gates,
	 * nebulae, lightning and city lights, where their textures are full.  As rough as the
	 * weapons', and to be replaced with them. */
	float effect_nits;
	float cloud_relief;		/* its tops' height at the thickest, in planet radii */
	float planet_detail;		/* a planet's detail tiles' strength, 0 off; see pbr_lit */
	float height_scale;		/* multiplier on planet vertex height displacement; 1 physical */
	/* Each piece of the renderer, to be turned off in turn and judged without (ablation):
	 * the sky's image based light, the occlusion map, normal maps, the roughness and
	 * metalness maps, and the new albedo against the game's texture. */
	int ibl, occlusion, normal_maps, surface_maps, map_albedo;
	/* What occlusion does to the sun: nothing (it is the sky's alone, as physics has it),
	 * micro-shadowing, everything (as the game's painted texture has it), or the cavity
	 * term alone -- the occlusion of geometry too fine for the shadow map, which is all
	 * that can hide the sun that the shadow map has not.  ao_strength scales how much.
	 * See pbr_lit.shader. */
	int ao_sun;
	float ao_strength;
	/* A planetary ring's particles' albedo, as a multiple of what the game's ring texture
	 * implies (about 0.25 linear).  2 makes them about 0.5, as Saturn's icy rings are; 1.7,
	 * about 0.42, by blind round. */
	float ring_albedo;
	int ring_polar;		/* the ring's texture is radius by azimuth; see pbr_ring.shader */
	/* A planet's mean albedo.  The game's planet textures are painted for the screen, not
	 * as reflectance -- planet-texture4 averages 0.16 -- so the texture is scaled to this;
	 * 0.30 is Earth's (Bond) albedo. */
	float planet_albedo;
	/* Time the mapped ships' draws on the GPU, into the readout: what a way of drawing their
	 * detail costs.  Each draw waits for its own timing, so it slows the frame; off unless
	 * asked for. */
	int time_ships;
	/* What spares the GPU work nobody sees: drawables outside the view, or outside a shadow
	 * cascade, left out; coarser meshes for what is small, by lod_pixels, the error in pixels
	 * a coarser mesh may show (0 always draws the full one); and the opaque ones drawn nearest
	 * first, the sky last, so what is hidden is not shaded.  Each can be turned off, to
	 * measure what it is worth. */
	int cull, front_to_back;
	int shadow_map_size;	/* a cascade's width in texels; the game's is 4096 */
	int shadow_fit;		/* each cascade's window drawn in to the ships it shades */
	int shadow_depth;	/* its depth's format: 0 24 bit, the game's, 1 16 bit, 2 float */
	float lod_pixels;
	int lod_slide;		/* a drawable's sliding mesh, if it has one, not its stepped ones */
	int wireframe;		/* draw sliding meshes as their edges alone, to see them change */
	/* Time each frame's passes on the GPU, into the readout's frame. */
	int time_frames;
};

/* One frame's cost, read back a few frames after it was drawn so that asking does not stall. */
struct hdr_frame_cost {
	long frame;			/* counted from 0; -1 before there is one */
	double shadow_ms, scene_ms, post_ms;	/* GPU */
	double cpu_ms;			/* building the frame's commands */
	long shadow_tris, scene_tris;
	int shadow_draws, scene_draws;
};

/* What hdr_renderer found, for a feature to show: the exposure the camera settled on. */
struct hdr_readout {
	int valid;
	float ev100;			/* the exposure used, compensation included */
	float metered_ev100;		/* what the meter asked for, before adapting */
	float night_stops;		/* how much of that the night key took off */
	/* With time_ships, the mapped ships' draws' GPU time summed, milliseconds, and how many:
	 * lit, and into the shadow map. */
	double ship_lit_ms, ship_shadow_ms;
	long ship_lit_draws, ship_shadow_draws;
	struct hdr_frame_cost cost;	/* with time_frames, the latest one back */
};

/* One drawable's surface, metal/roughness.  NULL in the drawable means the renderer works out
 * what it can from the game's material: a texture for albedo, plain dielectric otherwise.
 * A map of 0 means "use the constant". */
struct hdr_material {
	float albedo[3];		/* linear */
	float roughness;		/* perceptual, 0 mirror to 1 matte */
	float metalness;		/* 0 dielectric, 1 metal */
	unsigned int albedo_map;	/* sRGB */
	unsigned int normal_map;	/* tangent space, MikkTSpace */
	unsigned int orm_map;		/* occlusion, roughness, metalness in r, g, b */
	unsigned int emission_map;	/* colour, and log10(nits) / 8 in alpha */
	/* A clear coat and thin-film iridescence (glTF's KHR_materials_clearcoat and
	 * _iridescence): factors on the extension map's channels -- the coat's strength and its
	 * roughness, the iridescence's strength and the film's thickness in r, g, b and a -- or
	 * the values themselves where there is no map.  0, 0, 0, 0 is a surface without either. */
	unsigned int ext_map;
	float clearcoat, clearcoat_roughness, iridescence, film_thickness;
	/* Recesses -- a machinery bay, an intake's well -- drawn by parallax occlusion: the depth
	 * below the surface, 0 to 1 of height_depth model units, and the march's layers, 0 to
	 * draw the normal map alone, as a renderer without the march would. */
	unsigned int height_map;
	float height_depth;
	int parallax_steps;
	int parallax_shadows;		/* whether what is in a recess shades the rest of it from the sun */
	float emission;			/* scale on that luminance, 1 as made */
	/* A thing hot enough to shine, a radiator: its temperature in kelvin where it is hottest,
	 * at heat_from, and at the far end of heat_along from there, both in the mesh's own
	 * space.  0, 0 is cold. */
	float heat, heat_end;
	union vec3 heat_from, heat_along;
	/* A window's pane, clear and smooth: the share of the light behind it that it lets
	 * through, by colour, besides what its two faces reflect.  0 is an opaque surface.  Such
	 * a drawable's alpha must be under 1, which has it drawn after what it is in front of. */
	float transmission[3];
	/* A pane that is a round vessel's, with water behind it: where its middle is and its
	 * radius, in the mesh's own space, 0 for none; how many times over the light across its
	 * whole width is let down by e, by colour; the colour of the water itself where it is
	 * deep, in nits; how much light ripples on what is in it, 0 to 1; and the time, seconds. */
	union vec3 water_at;
	float water_radius, water_depth[3], water_nits[3], water_ripple, water_time;
	/* Close-up detail, as the asteroid generator makes it: two tileable tiles, regolith
	 * and rock, each an albedo modulation (0.5 none) and a tangent space normal map,
	 * blended by a mask on the base UVs and repeated detail_scale times across them.  A
	 * ship's are paint and worn metal, and a third, bare metal, where the mask's green says;
	 * their albedo's alpha scales the roughness too (0.5 none): detail_rough.  And a fourth,
	 * brushed metal's grain along its u, turned texel by texel to run the way detail_brush
	 * says: in its red and green cos and sin of twice the grain's angle from u, in its blue
	 * where there is grain. */
	unsigned int detail_mask, detail_brush;
	unsigned int detail_albedo[4], detail_normal[4];	/* regolith, rock; paint, worn, metal, brushed */
	float detail_scale;
	float detail_brush_scale;	/* the brushed tile's repeats, times detail_scale's */
	int detail_rough;
	int regolith;			/* dusty rock: Lommel-Seeliger, not Lambert; see pbr_lit */
	float minnaert;			/* a giant's limb darkening exponent, k; 0 is Lambert */
	/* A planet's Bond albedo, which its texture's mean is scaled to: by the planet's kind,
	 * from the scene's --planet.  0 leaves it to the settings' planet_albedo. */
	float bond_albedo;
	int ocean;			/* a planet with seas: earthlike, by its kind */
	float atmosphere_density;	/* an atmosphere's molecules, against Earth's; 0 is Earth's */
	float haze_depth;		/* its haze's vertical optical depth; 0 is 0.025 */
	float atmosphere_whiten;	/* how far its scattering colour goes toward white, 0 to 1 */
	float haze_tint[3];		/* optional Mie/dust tint (0,0,0 -> neutral 1,1,1) */
	int earth_air;			/* scatter as Earth's air does, not in the game's colour */
	float air_scale_height;		/* its molecules' scale height over the planet's radius;
					 * 0: the game's, 8/60 of the shell's depth */
	/* A planet's own maps, cubes by direction, from make_planet_maps.py: they take the place
	 * of the game's texture and normal map.  Clouds are a layer of their own, cloud_height
	 * planet radii above the ground.  Its own light, a lava world's, is a cube as the
	 * emission map is (colour, log10(nits) / 8 in alpha), with no floor: the ground's glow
	 * is what it is, not a lamp's that must show by day. */
	unsigned int albedo_cube, normal_cube, orm_cube, cloud_cube, emission_cube, height_cube;
	float cloud_height;
	float height_min, height_max;		/* planet radii, for vertex displacement */
	/* Its detail tiles (Ecumene's PREFIX-detailN.png, optional PREFIX-detail2N.png, and
	 * PREFIX-detail-MATERIAL-*.png): the mask cubes, the tiles as texture arrays (rock, soil,
	 * ice, grass, forest, water, cloud; or legacy 5-layer rock, soil, ice, plants, cloud), and
	 * planet radii over the tile's span. */
	unsigned int pdetail_mask_cube, pdetail_mask2_cube, pdetail_albedo, pdetail_normal;
	float pdetail_scale;
};

#define HDR_EXPOSURE_MANUAL 0
#define HDR_EXPOSURE_INCIDENT 1
#define HDR_EXPOSURE_FRAME 2

#define HDR_DEFAULTS { \
	.sun_temperature = 5778.0f, \
	.sun_illuminance = 127000.0f, \
	.sun_distance = 1.0f, \
	.sky_luminance = 0.01f, \
	.sky_contrast = 5.0f, \
	.sky_visible = 1, \
	.auto_exposure = HDR_EXPOSURE_INCIDENT, \
	.adaptation = 0.77f, \
	.dark_adaptation = 0.25f, \
	.light_adaptation = 2.5f, \
	.ev100 = 15.0f, \
	.exposure_compensation = 0.0f, \
	.night_key = 1, \
	.bloom = 0.04f, \
	.planetshine = 1, \
	.penumbra = 1.0f, \
	.regolith = 1, \
	.detail = 1, \
	.limb_darkening = 1, \
	.clouds = 1, \
	.multiple_scattering = 1, \
	.ozone = 1.0f, \
	.white_balance = 1, \
	.smaa = 1, \
	.plume_nits = 2.0e4f, \
	.fire_heat = 1.0f, \
	.weapon_nits = 4.0e4f, \
	.shield_nits = 4.0e4f, \
	.effect_nits = 4.0e4f, \
	.cloud_relief = 0.002f, \
	.planet_detail = 1.0f, \
	.height_scale = 1.0f, \
	.ibl = 1, \
	.occlusion = 1, \
	.normal_maps = 1, \
	.surface_maps = 1, \
	.map_albedo = 1, \
	.ao_sun = 3, \
	.ao_strength = 1.0f, \
	.ring_albedo = 1.7f, \
	.cull = 1, \
	.shadow_map_size = 2048, \
	.front_to_back = 1, \
	.lod_pixels = 1.0f, \
	.lod_slide = 1, \
	.planet_albedo = 0.30f, \
}

#endif
