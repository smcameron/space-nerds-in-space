#ifndef __SNIS_H__
#define __SNIS_H__
/*
        Copyright (C) 2010 Stephen M. Cameron 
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

#ifdef SNIS_SERVER_DATA
#ifdef SNIS_CLIENT_DATA
#error "Both SNIS_SERVER_DATA and SNIS_CLIENT_DATA are defined"
#endif
#endif

#ifndef SNIS_SERVER_DATA
#ifndef SNIS_CLIENT_DATA
#error "Neither SNIS_SERVER_DATA nor SNIS_CLIENT_DATA are defined"
#endif
#endif

#include "mesh.h"
#include "material.h"
#include "docking_port.h"
#include "space-part.h"
#include "oriented_bounding_box.h"
#include "shape_collision.h"

#define DEFAULT_SOLAR_SYSTEM "default"
#define SNIS_PROTOCOL_VERSION "SNIS083"
#define TRANSPORTER_TAG_LEN 5
#define COMMON_MTWIST_SEED 97872
/* dimensions of the "known" universe */
#define XKNOWN_DIM 600000.0
#define YKNOWN_DIM (XKNOWN_DIM * 0.2) /* i guess... */
#define ZKNOWN_DIM (XKNOWN_DIM)  /* square universe */

#define UNIVERSE_DIM ((XKNOWN_DIM) * 4.0)
#define UNIVERSE_LIMIT (UNIVERSE_DIM / 2.0) /* plus or minus, x, or y, this is as far as you can go. */

#define SUNX (0.0)
#define SUNY (0.0)
#define SUNZ (0.0)
#define SUN_DIST_LIMIT (XKNOWN_DIM / 20.0)

#define PROXIMITY_DIST2 (25.0 * 25.0)
#define CRASH_DIST2 (40.0 * 40.0)
#define TOWING_DROP_DIST (500.0)
#define TOWING_PICKUP_DIST (40.0)
#define TOW_SHIP_CHARGE (5000.0)

#define MAXGAMEOBJS 5000
#define MAXSPARKS 5000

#define STARBASE_DOCKING_PERM_DIST 12000
#define NASTEROID_MODELS 4
#define NASTEROID_SCALES 3
#define NASTEROID_CLUSTERS 10
#define ASTEROID_CLUSTER_RADIUS 20000
#define ASTEROID_SPEED 10 
#define NEBULA_CLUSTERS 4
#define NEBULAS_PER_CLUSTER 10
#define NNEBULA (NEBULA_CLUSTERS * NEBULAS_PER_CLUSTER)
#define NSPACEMONSTERS 2
#define NWORMHOLE_PAIRS 10
#define NEBULA_RADIUS 5000
#define MIN_NEBULA_RADIUS 200
#define NDERELICTS 20
#define MAX_WARPGATES_PER_STAR_SYSTEM 3

/* Maximum distance between solarsystems that can be warpgated
 * Note, this is on a completely different dimension than all other
 * positions in the game.
 */
#define SNIS_WARP_GATE_THRESHOLD 15.0

#define NBLACK_HOLES 2
#define NPLANETS 6
#define NUM_RTS_BASES 9
#define RTS_HOME_PLANET_BUTTON NUM_RTS_BASES
#define RTS_FLEET_BUTTON (NUM_RTS_BASES + 1)
#define MAX_RTS_MAIN_PLANET_HEALTH 10000
#define RTS_MAX_LASER_MAIN_BASE_DAMAGE 25
#define RTS_MAX_TORPEDO_MAIN_BASE_DAMAGE 50
#define NATMOSPHERE_TYPES 100
#define ATMOSPHERE_TYPE_GEN_SEED 31415927
#define MIN_PLANET_SEPARATION (UNIVERSE_DIM / 10.0)
#define NBASES ((2 * NPLANETS / 3) + 5)

#define OBJTYPE_BRIDGE 9 /* players */
#define OBJTYPE_NPCSHIP 1 /* computer controlled ships */
#define OBJTYPE_ASTEROID 2
#define OBJTYPE_STARBASE 3
#define OBJTYPE_DEBRIS 4
#define OBJTYPE_SPARK 5
#define OBJTYPE_TORPEDO 6
#define OBJTYPE_LASER 7
#define OBJTYPE_EXPLOSION 8
#define OBJTYPE_NEBULA 10 
#define OBJTYPE_WORMHOLE 11
#define OBJTYPE_SPACEMONSTER 12
#define OBJTYPE_PLANET 13
#define OBJTYPE_LASERBEAM 14
#define OBJTYPE_DERELICT 15
#define OBJTYPE_TRACTORBEAM 16
#define OBJTYPE_CARGO_CONTAINER 17
#define OBJTYPE_WARP_EFFECT 18
#define OBJTYPE_SHIELD_EFFECT 19
#define OBJTYPE_DOCKING_PORT 20
#define OBJTYPE_WARPGATE 21
#define OBJTYPE_BLOCK 22
#define OBJTYPE_TURRET 23
#define OBJTYPE_WARP_CORE 24
#define OBJTYPE_BLACK_HOLE 25
#define OBJTYPE_MISSILE 26
#define OBJTYPE_FLARE 27
#define OBJTYPE_CITY 28

#define NCITY_TEXTURES 20

#define SHIELD_EFFECT_LIFETIME 60

#define SNIS_ENTITY_NUPDATE_HISTORY 8

/* Careful, CURRENT / VOLTAGE ratio is twitchy, keep it in the sweet spot
 * MAX_CURRENT between 5 and 10, MAX_VOLTAGE at 1000000.0.
 */	
#define MAX_CURRENT 6.5
#define MAX_COOLANT 10 
#define MAX_VOLTAGE 1000000.0
#define INTERNAL_RESIST 0.000001

/* If ENG_PRESET_NUMBER changes, then you need
 * to update snis_entity_key_value_specification.h
 */
#define ENG_PRESET_NUMBER 10

struct power_model_device {
	uint8_t r1, r2, r3; /* resistance values 0 - 255 */
	uint8_t i; /* current */
};

/* This thing must contain only endian clean data -- single byte values only */
struct power_model_data {
	struct power_model_device maneuvering;
	struct power_model_device warp;
	struct power_model_device impulse;
	struct power_model_device sensors;
	struct power_model_device transporter;
	struct power_model_device phasers;
	struct power_model_device shields;
	struct power_model_device tractor;
	struct power_model_device lifesupport;
	uint8_t voltage;
};

/* Some values of the power_model_device are not user adjustable.
 * The constant values are stored separately.  This is so that if
 * we later adjust them, old values are not read from data files
 * via multiverse.
 */
struct power_model_fixed_value {
	int16_t r1, r2, r3;
};

struct power_model_fixed_value_data {
	struct power_model_fixed_value maneuvering;
	struct power_model_fixed_value warp;
	struct power_model_fixed_value impulse;
	struct power_model_fixed_value sensors;
	struct power_model_fixed_value transporter;
	struct power_model_fixed_value phasers;
	struct power_model_fixed_value shields;
	struct power_model_fixed_value tractor;
	struct power_model_fixed_value lifesupport;
};

struct ship_damage_data {
	uint8_t shield_damage;
	uint8_t impulse_damage;
	uint8_t warp_damage;
	uint8_t maneuvering_damage;
	uint8_t phaser_banks_damage;
	uint8_t sensors_damage;
	uint8_t transporter_damage;
	uint8_t tractor_damage;
	uint8_t lifesupport_damage;
};

#define NUM_POWER_MODEL_SYSTEMS (sizeof(struct ship_damage_data))

struct command_data {
	double x, z;
	uint8_t command;
	uint8_t nids1, nids2;
	__extension__ union {
		uint32_t id[256];
		char text[256];
	};
};

struct damcon_data;

/* tentative ai modes... */
#define AI_MODE_IDLE 0
#define AI_MODE_ATTACK 1
#define AI_MODE_TRAVEL 2
#define AI_MODE_FLEE 3
#define AI_MODE_PATROL 4
#define AI_MODE_FLEET_MEMBER 5
#define AI_MODE_FLEET_LEADER 6
#define AI_MODE_HANGOUT 7
#define AI_MODE_COP 8
#define AI_MODE_MINING_BOT 9
#define AI_MODE_TOW_SHIP 10
#define AI_MODE_CATATONIC 11
#define AI_MODE_AVOID_MISSILE 12
#define AI_MODE_CHASE_CARGO 13
#define AI_MODE_ASTEROID_MINER 14
#define AI_MODE_DOCK_AT_STARBASE 15
/* NOTE: These RTS modes must be contiguous and match the order in rts_unit_data.c order_data[] */
#define AI_MODE_RTS_FIRST_COMMAND 111
#define AI_MODE_RTS_STANDBY 111
#define AI_MODE_RTS_GUARD_BASE 112
#define AI_MODE_RTS_ESCORT 113
#define AI_MODE_RTS_ATK_NEAR_ENEMY 114
#define AI_MODE_RTS_MOVE_TO_WAYPOINT 115
#define AI_MODE_RTS_OCCUPY_NEAR_BASE 116
#define AI_MODE_RTS_ATK_MAIN_BASE 117
#define AI_MODE_RTS_RESUPPLY 118
#define AI_MODE_RTS_OUT_OF_FUEL 119

static const char * const ai_mode_name[] = {
	"IDLE",
	"ATTACK",
	"TRAVEL",
	"FLEE",
	"PATROL",
	"FLEET MEMBER",
	"FLEET LEADER",
	"HANGOUT",
	"COP",
	"MINING BOT",
	"TOW SHIP",
	"CATATONIC",
	"AVOID MISSILE",
	"CHASE CARGO",
	"ASTEROID MINER",
	"DOCK AT STARBASE",
};

static const char * const ai_rts_mode_name[] = {
	"RTS STANDBY",
	"RTS GUARD BASE",
	"RTS ESCORT",
	"RTS ATTACK NEAREST ENEMY",
	"RTS MOVE TO WAYPOINT",
	"RTS OCCUPY NEAREST BASE",
	"RTS ATTACK MAIN BASE",
	"RTS RESUPPLY",
	"RTS OUT OF FUEL",
};

/* distance more than which fleet ships will warp back to position rather than simply flying */
#define FLEET_WARP_DISTANCE 5000.0

/* Roughly every 5 minutes, 1 in 10 guys leaves a fleet */
#define FLEET_LEAVE_CHANCE (10 /* ticks */ * 60 /* secs/min */ * 5 /* mins */ * 10/* guys */)

struct ai_attack_data {
	int32_t victim_id;
};

struct ai_avoid_missile_data {
	uint32_t id; /* Id of pursing missile */
};

struct ai_patrol_data {
#define MAX_PATROL_POINTS 5
	uint8_t npoints;
	uint8_t dest;
	uint8_t oneshot;
	uint8_t max_hangout_time;
	union vec3 p[MAX_PATROL_POINTS];
};

struct ai_cop_data {
	uint8_t npoints;
	uint8_t dest;
	uint8_t oneshot;
	uint8_t max_hangout_time;
	union vec3 p[MAX_PATROL_POINTS];
};

struct ai_fleet_data {
	struct ai_patrol_data patrol;
	int fleet;
	int fleet_position;
};

struct ai_flee_data {
	int warp_countdown;
	int32_t assailant;
};

struct ai_hangout_data {
	uint32_t time_to_go;
};

struct ai_mining_bot_data {
	union quat orbital_orientation;
	uint32_t parent_ship;
	uint32_t asteroid;
	uint16_t countdown;
	uint8_t mode;
#define MINING_MODE_APPROACH_ASTEROID 0
#define MINING_MODE_LAND_ON_ASTEROID 1
#define MINING_MODE_MINE 2
#define MINING_MODE_RETURN_TO_PARENT 3
#define MINING_MODE_STANDBY_TO_TRANSPORT_ORE 4
#define MINING_MODE_STOW_BOT 5
#define MINING_MODE_IDLE 6
	uint8_t gold;
	uint8_t platinum;
	uint8_t germanium;
	uint8_t uranium;
	uint8_t oxygen;
	uint8_t fuel;
	uint8_t object_or_waypoint; /* >= 128 means waypoint, < 128 means the object type */
	uint8_t towing;
	uint8_t reached_destination; /* initially false, true when the mining bot reaches its destination. */
	uint32_t towed_object;
#define MINING_BOT_WAYPOINT_PROXIMITY 400
	double wpx, wpy, wpz; /* waypoint coordinates */
#define MINING_BOT_MAX_ORPHAN_TIME (60 * 10 * 5) /* 5 minutes */
	int orphan_time;
};

struct ai_tow_ship_data {
	uint32_t disabled_ship;
	uint32_t starbase_dispatcher;
	int ship_connected;
};

struct ai_chase_cargo_data {
#define CARGO_CONTAINER_CHASE_DIST (5000.0)
#define CARGO_CONTAINER_NPC_PICKUP_DIST (150)
	uint32_t cargo;
};

struct ai_rts_standby_data {
	uint8_t not_used;
};

struct ai_rts_atk_near_enemy_data {
	uint32_t enemy_id;
};

struct ai_rts_occupy_base_data {
	uint32_t base_id;
};

struct ai_rts_goto_waypoint_data {
	int waypoint;
	uint32_t bridge_ship_id; /* If all bridge clients disconnect, this will break (set orders to standby). */
#define WAYPOINT_CLOSE_ENOUGH 1000
};

struct ai_rts_atk_main_base_data {
	uint32_t base_id;
};

struct ai_rts_guard_base {
	uint32_t base_id;
};

struct ai_rts_resupply {
	uint32_t unit_to_resupply;
};

struct ai_asteroid_miner_data {
	union quat orbital_orientation;
	uint32_t asteroid_id;
	uint32_t last_asteroid_id;
	uint32_t starbase_id;
	uint16_t countdown;
	uint8_t mode;
#define ASTEROID_MINER_SEEK_ASTEROID 0
#define ASTEROID_MINER_APPROACH_ASTEROID 1
#define ASTEROID_MINER_ORBIT_AND_MINE 2
#define ASTEROID_MINER_TRAVEL_TO_STARBASE 3
#define ASTEROID_MINER_UNLOAD_ORE 4
};

struct ai_dock_at_starbase_data {
	uint32_t starbase_id;
	uint32_t docking_port_id;
	uint16_t timer;
	uint8_t state;
#define DOCK_STATE_STAGE 0
#define DOCK_STATE_APPROACH 1
#define DOCK_STATE_DOCKED 2
#define DOCK_STATE_UNDOCK 3
};

union ai_data {
	struct ai_attack_data attack;
	struct ai_avoid_missile_data avoid_missile;
	struct ai_patrol_data patrol;
	struct ai_cop_data cop;
	struct ai_fleet_data fleet;
	struct ai_hangout_data hangout;
	struct ai_flee_data flee;
	struct ai_mining_bot_data mining_bot;
	struct ai_tow_ship_data tow_ship;
	struct ai_chase_cargo_data chase_cargo;
	struct ai_asteroid_miner_data asteroid_miner;
	struct ai_dock_at_starbase_data dock_at_starbase;
	struct ai_rts_standby_data standby;
	struct ai_rts_atk_near_enemy_data atk_near_enemy;
	struct ai_rts_occupy_base_data occupy_base;
	struct ai_rts_atk_main_base_data atk_main_base;
	struct ai_rts_goto_waypoint_data goto_waypoint;
	struct ai_rts_guard_base guard_base;
	struct ai_rts_resupply resupply;
};

struct ai_stack_entry {
	uint8_t ai_mode;
	union ai_data u;
};

#define CARGO_CONTAINER_LIFETIME (4 * 10 * 60) /* 4 minutes */
#define CARGO_CONTAINER_MAX_VELOCITY (MAX_PLAYER_VELOCITY * 0.8)
struct cargo_container_contents {
	int item;
	float qty;
};


struct cargo_bay_info {
	struct cargo_container_contents contents;
	float paid;
	int origin, dest;
	int due_date;
};

#define ATMOSPHERE_DAMAGE_FACTOR (0.1)

/* TODO: we use the same struct ship_data for the player ship and for NPC ships
 * The player ship uses a lot more of the stuff though. We should probably make a
 * slimmer structure for the NPC ships.
 */
struct ship_data {
	uint32_t torpedoes; /* Number of torpedoes left to fire (used by player ships only) */
#define TORPEDO_LIFETIME 40
#define TORPEDO_LOAD_SECONDS 3
#define TORPEDO_VELOCITY (90.0)
#define TORPEDO_WEAPONS_FACTOR (3.0)
#define MISSILE_TARGET_DIST (TORPEDO_VELOCITY * TORPEDO_LIFETIME)
#define LASERBEAM_MISSILE_CHANCE (100) /* Chance out of 1000 that laserbeam destroys missile any given tick of server clock */
#define DEFAULT_MISSILE_VELOCITY (50.0)
#define MISSILE_LIFETIME 120
#define MAX_MISSILE_DELTAV 5
#define MISSILE_EXPLOSION_DAMAGE_DISTANCE (200.0)
#define MISSILE_EXPLOSION_WEAPONS_FACTOR (4.0)
#define MISSILE_NERF_FACTOR (0.2) /* Nerf missiles against player controlled ships */
#define ENEMY_MISSILE_FIRE_CHANCE 10 /* out of 100.  Probably still needs tweaking. */
#define ENEMY_LASER_FIRE_CHANCE 20 /* out of 100 */
#define ENEMY_TORPEDO_FIRE_CHANCE 20 /* out of 100 */
#define SPACEMONSTER_WEAPONS_FACTOR (1.0)
#define TORPEDO_DETONATE_DIST2 (150 * 150)
#define MISSILE_PROXIMITY_DISTANCE (75.0)
#define FLARE_PROXIMITY_DISTANCE (250.0)
#define FLARE_COOLDOWN_TIME (15.0) /* in 10ths of seconds */
#define MISSILE_COUNTERMEASURE_DELAY 20 /* in 10ths of seconds */
#define INITIAL_TORPEDO_COUNT 10
#define INITIAL_MISSILE_COUNT 5
#define LASER_LIFETIME 30
#define LASER_VELOCITY (200.0)
#define LASER_RANGE (LASER_VELOCITY * LASER_LIFETIME)
#define LASER_DETONATE_DIST2 (100 * 100)
#define TURRET_LASER_POWER 20
#define TURRET_LASER_WAVELENGTH 128
#define TURRET_FIRE_INTERVAL 150
#define TURRET_TYPE_BLOCK 0
#define TURRET_TYPE_SHIP 1
#define NPC_TURRET_CHANCE 33
#define NPC_TURRET_FIRE_INTERVAL 30

/* Where the barrels of the ship turret (spaceship_turret.stl) are, relative to the
 * turret's origin, in units of SHIP_MESH_SCALE.
 */
#define SHIP_TURRET_BARREL_X (4.0)
#define SHIP_TURRET_BARREL_Z (1.5)	/* +/- for right/left barrel */
#define PATROL_ATTACK_DIST (LASER_RANGE)
#define LASERBEAM_DURATION 5 
#define MINING_LASER_DURATION 2 
#define MINIMUM_ATTACK_SPEED 3.0
#define MINIMUM_TURN_SPEED 5.0
#define MAX_SLOW_TURN_ANGLE 2 /* degrees */
#define TRANSPORTER_RANGE 2500.0f
#define TRANSPORTER_DURATION 50   /* ticks (~5 seconds at 10Hz) */
#define TRANSPORTER_POWER_THRESHOLD 190 /* minimum power level (out of 255) */
#define BOUNTY_CHANCE (0.1)

/* Max damage dealt per "hit"
 * laser damage is boosted by increased phaser power and diminished
 * by deflector shields.
 * 
 * There are 2 types of lasers -- "laserbeams", and "lasers"
 * "laserbeams" last for a few seconds, and deal damage 5 times per second.
 * and cannot miss.
 *
 * "lasers" are projectile weapons and deal a single dose of damage
 * 
 * lasers deal boosted damage relative to laserbeams by a factor
 * of LASER_PROJECTILE_BOOST because they are single dose weapons,
 * and because they are harder to use (require aiming).
 */
#define LASER_DAMAGE_MAX (4)
#define LASER_PROJECTILE_BOOST 20.0

/* These values are for the player ship, RTS units are different see rts_unit_data.h */
#define FUEL_DURATION (10.0) /* minutes */
#define FUEL_UNITS (FUEL_DURATION * 60.0 * 30.0)
#define FUEL_CONSUMPTION_UNIT ((uint32_t) (UINT_MAX / FUEL_UNITS))
	uint32_t fuel;			/* amount of fuel on the ship.  UINT_MAX == full fuel */

	double velocity;	/* current speed of the ship */
#define MIN_PLAYER_VELOCITY (0.1)
#define MAX_PLAYER_VELOCITY (30.0)
#define MAX_REVERSE_PLAYER_VELOCITY (5.0)
#define MAX_SPACEMONSTER_VELOCITY (MAX_PLAYER_VELOCITY * 1.5)
#define MAX_SPACEMONSTER_ACCEL 2.0
#define PLAYER_VELOCITY_DAMPING (0.97)
#define PLAYER_VELOCITY_INCREMENT (1.0)
	double yaw_velocity, pitch_velocity, roll_velocity; /* in radians / tick */
	double desired_velocity;	/* desired speed. velolocity is pushed towards desired_velocity over time */
#define PLAYER_WARP_SPINUP_TIME 85 /* 8.5 seconds */
#define PLAYER_ORIENTATION_DAMPING (0.85)
#define DAMPING_SUPPRESSION_DECAY (0.98)
#define COMPUTER_STEERING_TIME 120.0f
#define MAX_YAW_VELOCITY (5 * PI / 180.0)
#define YAW_INCREMENT (1 * PI / 180.0)
#define YAW_INCREMENT_FINE (0.2 * PI / 180.0)
#define YAW_DAMPING 0.85
#define MAX_PITCH_VELOCITY (5 * PI / 180.0)
#define PITCH_INCREMENT (1 * PI / 180.0)
#define PITCH_INCREMENT_FINE (0.2 * PI / 180.0)
#define PITCH_DAMPING 0.85
#define MAX_ROLL_VELOCITY (5 * PI / 180.0)
#define ROLL_INCREMENT (1 * PI / 180.0)
#define ROLL_INCREMENT_FINE (0.2 * PI / 180.0)
#define ROLL_DAMPING 0.85
#define MAX_GUN_YAW_VELOCITY (15 * PI / 180.0)
#define GUN_YAW_INCREMENT (3.5 * PI / 180.0)
#define GUN_YAW_INCREMENT_FINE (0.5 * PI / 180.0)
#define GUN_YAW_DAMPING 0.1
#define MAX_SCI_YAW_VELOCITY (15 * PI / 180.0)
#define SCI_AUTO_SWEEP_YAW_VELOCITY (-10.0 * PI / 180.0)
#define SCI_YAW_INCREMENT (3.5 * PI / 180.0)
#define SCI_YAW_INCREMENT_FINE (0.5 * PI / 180.0)
#define SCI_YAW_DAMPING 0.45
	double sci_heading; /* Angle short range science beam is aiming, radians */
#define MAX_SCI_BW_YAW_VELOCITY (85 * PI / 180.0)
#define SCI_BW_YAW_INCREMENT (5 * PI / 180.0)
#define SCI_BW_YAW_INCREMENT_FINE (1 * PI / 180.0)
#define SCI_BW_YAW_DAMPING 0.45
#define MIN_SCI_BEAM_WIDTH (5 * PI / 180.0)
#define MAX_SCIENCE_SCREEN_RADIUS (XKNOWN_DIM / 3.0)
#define MIN_SCIENCE_SCREEN_RADIUS (XKNOWN_DIM / 60.0)
#define SCIENCE_SHORT_RANGE (0.08 * XKNOWN_DIM)
	double sci_beam_width;		/* width of short range science beam in radians */
	double sci_yaw_velocity;	/* radians / tick */
	union quat sciball_orientation;	/* orientation of long range science ball */
	union quat sciball_o[SNIS_ENTITY_NUPDATE_HISTORY]; /* history of science ball orientation */
	double sciball_yawvel, sciball_pitchvel, sciball_rollvel; /* radians / tick */
	union quat weap_orientation, weap_o[SNIS_ENTITY_NUPDATE_HISTORY]; /* weapons orientation + history */
	double weap_yawvel, weap_pitchvel; /* no roll for weapons, radians / tick */
	uint8_t torpedoes_loaded;	/* 1 means torpedo is loaded, 0 not loaded */
	uint8_t torpedoes_loading;	/* 1 means torpedo is currently loading, 0 means not currently loading */
	uint16_t torpedo_load_time;	/* ticks remaining before torpedo finishes loading */
	uint8_t phaser_bank_charge;	/* current level of phaser bank charge, 0 - 255 */
	uint8_t rpm;			/* Not sure this is really used anymore */
	uint8_t throttle;		/* Not sure this is really used anymore */
	uint8_t temp;			/* displayed, but not really used, I think */
#define OXYGEN_DURATION (4.0) /* minutes */
#define OXYGEN_UNITS (OXYGEN_DURATION * 60.0 * 30.0)
#define OXYGEN_CONSUMPTION_UNIT ((uint32_t) (UINT_MAX / OXYGEN_UNITS))
#define OXYGEN_PRODUCTION_UNIT (1.8 * OXYGEN_CONSUMPTION_UNIT)
#define OXYGEN_REPLENISHMENT_UNIT OXYGEN_CONSUMPTION_UNIT
	uint32_t oxygen;		/* amount of oxygen available, UINT_MAX = full oxygen */
	uint8_t shiptype; /* same as snis_entity_science_data subclass */
	uint8_t scizoom;		/* Controlled by science range slider, shared by LRS and SRS */
	uint8_t weapzoom;		/* I think this is not used anymore. */
	uint8_t navzoom;		/* navigation zoom */
	uint8_t mainzoom;		/* main screen zoom */
	uint8_t warpdrive;		/* warp drive setting on navigation screen */
	uint8_t missile_count;		/* How many missiles on board */
	uint8_t phaser_wavelength;	/* wavelength of phaser weapon */
	uint8_t phaser_charge;		/* charge of phaser weapon */
#define WARP_CORE_STATUS_GOOD 0
#define WARP_CORE_STATUS_EJECTED 1
#define WARP_CORE_EXPLOSION_DAMAGE_DISTANCE 10000.0
#define WARP_CORE_EXPLOSION_WEAPONS_FACTOR 30.0
#define WARP_CORE_COUNTDOWN 300 /* 10ths of seconds before ejected warp core explodes */
	uint8_t warp_core_status;	/* 0 = good, 1 = ejected */
	uint8_t reverse;		/* Is the ship in reverse? */
	uint8_t trident;		/* trident mode on nav screen, 1 = ABSOLUTE, 0 = RELATIVE */
#define MAX_AI_STACK_ENTRIES 5
	struct ai_stack_entry ai[MAX_AI_STACK_ENTRIES];	/* Brain states for NPC ships */
	int nai_entries;		/* number of brain states in use */
	int32_t warp_time; /* time remaining until warp engages */
	double dox, doy, doz, dist;	/* destination offsets and distance */
	struct ship_damage_data damage;	/* damage to each of the ships systems. Only used for player ships, not NPCs */
	uint8_t lifeform_count;			/* Lifeforms aboard NPC ship, displayed on science details */
	uint8_t in_secure_area; /* Are cops nearby? */
	uint8_t emf_detector;	/* Used for EMF graph on comms screen */
	uint32_t home_planet;	/* ID of planet NPC ships originate from */
	struct command_data cmd_data;	/* Used for demon builtin commands, somewhat archaic */
	struct damcon_data *damcon;	/* All the objects on the damage control screen, robot, modules, etc. */
	double view_angle;		/* I don't think this is really used. */
	double scibeam_a1, scibeam_a2, scibeam_range; /* used server side to cache sci beam calcs (why?) */

	/* Power and coolant model data.  See power-model.h and power-model.c */
	struct power_model *power_model;
	struct power_model *coolant_model;
	struct power_model_data power_data;
	struct power_model_data coolant_data;
	struct ship_damage_data temperature_data;

	uint8_t exterior_lights; /* 255 = on, 0 = off */
	int32_t next_torpedo_time;		/* rate limits NPC torpedo firing */
#define ENEMY_TORPEDO_FIRE_INTERVAL (12 * 10)	/* 12 seconds */
	int32_t next_laser_time;		/* rate limits NPC laser firing */
#define ENEMY_LASER_FIRE_INTERVAL (6 * 10)	/* 6 seconds */
	int32_t next_missile_time;		/* rate limits NPC missile firing */
#define ENEMY_MISSILE_FIRE_INTERVAL (12 * 10)	/* 12 seconds */
#define TRACTOR_BEAM_MAX_VEL (100.0)
#define MAX_TRACTOR_DIST 5000.0 /* TODO: tweak this */
#define TRACTOR_BEAM_IDEAL_DIST 75.0 /* TODO: tweak this */
	uint32_t tractor_beam;	/* player ship only: 0xffffffff means tractor beam is off.  Otherwise it holds */
				/* the ID of the object being tractored */
				/* For the mining bot, the tractor beam is overloaded to hold the ID of */
				/* salvaged derelicts ("chip id", for bounties) */
				/* For other NPC ships, tractor_beam is unused, I believe */
	uint8_t view_mode;		/* mainscreen view mode (normal or weapons) toggle via shift-W key */
	uint8_t damage_data_dirty; /* used by snis_server to know if damage data needs to be transmitted to clients */
	uint8_t auto_respawn;	/* For NPC ships when they get killed. Lua scripts can make */
				/* NPC ships that don't respawn */
#define NAV_MODE_NORMAL 0
#define NAV_MODE_STARMAP 1
	uint8_t nav_mode;	/* 1 = Normal navigation screen or 0 = starmap mode */
	union vec3 steering_adjustment; /* NPC ship steering adjustments to avoid obstacles */
	float braking_factor;		/* NPC ship braking adjustment to avoid obstacles */
#define MAX_CARGO_BAYS_PER_SHIP 8
	/* struct cargo_container_contents cargo[MAX_CARGO_BAYS_PER_SHIP]; */
	struct cargo_bay_info cargo[MAX_CARGO_BAYS_PER_SHIP]; /* cargo bays */
	int32_t ncargo_bays;					/* cargo bay count */
#define INITIAL_WALLET_MONEY (2500.0f)
#define INITIAL_RTS_WALLET_MONEY (0.0f)
#define RTS_WALLET_REFRESH_PER_BASE_PER_TICK (5.0f)
#define RTS_WALLET_REFRESH_MINIMUM (5.0f)
	float wallet;		/* player's money */
#define THREAT_LEVEL_FLEE_THRESHOLD 50.0 /* arrived at empirically */
	float threat_level;	/* calculated threat level used to drive NPC behavior */
#define THRUST_FLARE_SCALE (0.15)
#define MAX_THRUST_PORTS 5
	int nthrust_ports;	/* number of thrusters */
	struct entity *thrust_entity[MAX_THRUST_PORTS * 2]; /* entities for the flames coming from thrusters */
	int flames_timer;	/* how many ticks before damaged NPC ship stops emitting flames. */
	uint8_t docking_magnets;	/* 1 = magnets engaged, 0 magnets disengaged */
	uint8_t comms_crypto_mode;	/* 1 = comms crypto screen is on, 0 = normal comms */
	uint8_t passenger_berths;	/* count of passenger berths */
	uint8_t mining_bots;		/* count of mining bots */
#define GOOD_DOCKING_PORT_ALIGNMENT 0.85;
#define GOOD_DOCKING_PORT_VDIFF 5.0
	float docking_port_alignment;	/* dot product of ship vector with docking port vector */
	float docking_port_vdiff;	/* magnitude of difference between ship/docking port vel vectors */
	uint32_t orbiting_object_id;	/* Object ID of planet when in "standard orbit" */
	char mining_bot_name[20];	/* Name of ship's mining bot */
	float nav_damping_suppression;	/* 1.0 means suppress nav orientation damping, used on */
					/* collisions to temporarily make steering difficult. */
	union quat computer_desired_orientation; /* for computer steering, e.g. standard orbit, or */
					/* "computer, set a course for the nearest starbase" */
	uint32_t computer_steering_time_left; /* Remaining time for computer steering to be in effect */
					/* used for "computer, set a course for the nearest starbase" */
	uint8_t rts_active_button; /* which comms RTS button is currently active. 255 means none */
	uint8_t alarms_silenced;	/* on engineering screen. 1 means silenced, 0 means not silenced */
	uint8_t missile_lock_detected;	/* Used for message on comms screen about incoming missiles. */
	uint8_t align_sciball_to_ship;	/* Toggle for aligning sciball to ship */
	uint32_t viewpoint_object;	/* Used for mining bot remote camera. */
	union quat current_hg_ant_orientation; /* current high gain antenna orientation */
	union vec3 desired_hg_ant_aim; /* direction we would like high gain antenna to aim */
#define COMMS_SHORT_RANGE 5000
#define COMMS_LONG_RANGE_ANGLE (10.0 * M_PI / 180.0)
/* If comms transmission strength is below Comms transmission strength threshold,
 * then some distortion of messages or dropping of comms messages may occur. The
 * transmission strength takes into account the aiming (or mis-aiming) of the high
 * gain antenna, and potential occluders like planets, nebula, or black holes
 * between transmitter and receiver.
 */
#define COMMS_TRANSMISSION_STRENGTH_THRESHOLD (0.3)
/* For distances longer than COMMS_LONG_DISTANCE_THRESHOLD comms may not work perfectly. */
#define COMMS_LONG_DISTANCE_THRESHOLD (XKNOWN_DIM / 2.0)
	uint8_t sci_auto_sweep;
	uint8_t lights_power;	/* client side: how much power its lights have, 255 for all */
	uint8_t red_alert;	/* client side: whether it is at red alert */
	uint8_t transporter_freq;     /* 0-255, mapped to 0.0-1.0 */
	uint8_t transporter_phase;    /* 0-255, mapped to 0.0-1.0 */
#ifdef SNIS_SERVER_DATA
	/* Which system (weapons, shields, warp drive, etc.) of player ships to target damage on */
	uint8_t targeted_system;
	uint32_t last_seen_near;
	uint8_t plot_armor; /* to keep NPC ships from attacking ships that are key to the plot */
	uint8_t transporter_active;   /* 1 = transport in progress */
	uint8_t transporter_direction; /* 0 = from ship, 1 = to ship */
	uint8_t transporter_progress; /* 0-100 */
	int transporter_timer;        /* countdown ticks */
	char transporter_tag[TRANSPORTER_TAG_LEN + 1];
	uint32_t transporter_target;  /* entity id of matched target, or -1 */
	int transporter_passenger_index; /* if target is a passenger */
#endif
};

#define MIN_COMBAT_ATTACK_DIST 200
#define MAX_COMBAT_ATTACK_DIST LASER_RANGE
#define ATTACK_MODE_GIVE_UP_DISTANCE ((XKNOWN_DIM / 10.0) * 0.9)

struct marketplace_data {
	int item;
	float qty;
	float bid;
	float ask;
	float refill_rate;
};

#define STARBASE_FIRE_CHANCE 25 /* ... out of 1000, 10x per sec */
#define STARBASE_SCALE_FACTOR (2.0)
#define STARBASE_DOCK_TIME (1200) /* 2 minutes */
struct starbase_data {
	uint8_t under_attack;
	uint8_t lifeform_count;
	uint8_t security;
	uint8_t starbase_number;
	uint32_t last_time_called_for_help;
	struct marketplace_data *mkt;
	int associated_planet_id;
	float *bid_price;
	float *part_price;
	int nattackers;
	int attacker[5]; /* track up to 5 attackers at once */
	int32_t next_laser_time;
	int32_t next_torpedo_time;
#define STARBASE_LASER_FIRE_INTERVAL (3.2 * 10) /* 3.27 seconds */ 
#define STARBASE_TORPEDO_FIRE_INTERVAL (2.9 * 10) /* 2.9 seconds */ 
	int32_t docking_port[MAX_DOCKING_PORTS];
	int32_t expected_docker[MAX_DOCKING_PORTS];
	int32_t expected_docker_timer[MAX_DOCKING_PORTS];
	int32_t spin_rate_10ths_deg_per_sec;
	uint8_t occupant[4]; /* factions of occupants. occupant[3] defines who controls the starbase */
	uint32_t time_left_to_build;
	uint8_t build_unit_type;
	uint8_t factions_allowed; /* Bit field, 1 means faction can dock, 0 cannot dock */
				  /* Only in effect if docking_by_faction != 0 && !rts_mode */
#define ALL_FACTIONS_ALLOWED (0xff)
#ifdef SNIS_SERVER_DATA
	/* Data to allow starbases to orbit planets */
	float altitude;		/* Distance from planet center */
	union vec3 orbital_axis;	/* Axis of rotation about planet */
	float orbital_angle;		/* position in orbit, radians */
	float orbital_velocity;		/* Rate of orbit, radians / tick */
	uint8_t plot_armor;
#endif
};

struct nebula_data {
	double r;
	/* avx,avy,avz and ava are components of angular velocity quaternion.
	 * We storethem decomposed into x,y,z,a because we only ever change a
	 * and this saves us decomposing the quaternion every time we need to
	 * change a.
	 */
	float avx, avy, avz, ava;
	union quat unrotated_orientation;
	double phase_angle;
	double phase_speed;
};

struct laser_data {
	uint8_t power;
	uint8_t wavelength;
	uint32_t ship_id;
	union vec3 birth_r;
#ifdef SNIS_SERVER_DATA
	uint8_t targeted_system;
#define TARGET_ALL_SYSTEMS 0xff
#endif
};

/* Client side: a shot is drawn leaving its gun, though the server has it start in the ship's middle. */
struct shot_launch {
	union vec3 from;	/* the gun, from the ship's middle */
	double at;		/* time_now_double(), or 0 if it is drawn where it is */
};

struct torpedo_data {
	uint32_t power;
	uint32_t ship_id;
	struct shot_launch launch;
	uint8_t under_way;	/* client side: it has been seen to move */
#ifdef SNIS_SERVER_DATA
	uint8_t targeted_system;
#endif
};

struct explosion_data {
	uint32_t related_id; /* -1, or which black hole caused the explosion */
	uint16_t nsparks;
	uint16_t velocity;
	uint16_t time;
	uint8_t victim_type;
	uint8_t explosion_type;
#define EXPLOSION_TYPE_REGULAR 0
#define EXPLOSION_TYPE_BLACKHOLE 1
	/* A SHIP'S DEATH.  When the explosion is a ship dying, the client draws it from everything
	 * it needs to know about the ship, carried here -- its type, and the explosion object's own
	 * velocity and orientation, which are the ship's as it died -- since the ship itself is
	 * deleted at the same moment and may be gone by the time the client hears of this.  The
	 * victim's id is the explosion's related_id, and the seed everything cosmetic is drawn
	 * from, so every bridge screen breaks the ship the same way.  See ship_death.h. */
	uint8_t shiptype;
	uint8_t flags;
#define EXPLOSION_FLAG_SHIP_DEATH (1 << 0)	/* a ship died; the rest of this is meaningful */
#define EXPLOSION_FLAG_DERELICT (1 << 1)	/* and left a derelict, orig_ship_id related_id */
};

/* The explosion's velocity on the wire: world units per tick, to this, either way. */
#define EXPLOSION_VELOCITY_SCALE 1000

#define FLARE_COUNT (10)
#define FLARE_SPEED (50.0)
#define FLARE_LIFETIME (30) /* 10ths of secs */
#define FLARE_CONFUSE_CHANCE (0.10) /* 10 percent chance evaluated at 10Hz per flare */
struct flare_data {
	uint16_t time_left;
};

struct spark_data {
	union quat rotational_velocity;
	float shrink_factor;
	struct entity *shield_entity;
	struct material atm_material;
	uint32_t id;
};

struct asteroid_data {
	double r; /* distance from center of universe */
	double angle_offset;
	union quat rotational_velocity;
	float v;
	uint8_t carbon;
	uint8_t nickeliron;
	uint8_t silicates;
	uint8_t preciousmetals;
};

struct cargo_container_data {
	union quat rotational_velocity;
	struct cargo_container_contents contents;
	uint8_t persistent;
	uint8_t not_for_npc_ships;
	char transporter_tag[TRANSPORTER_TAG_LEN + 1]; /* 5 chars + nul */
};

struct warp_effect_data {
#define WARP_EFFECT_LIFETIME 15
#define WARP_EFFECT_MAX_SIZE 60
	float scale;
	int arriving; /* 1 for arriving, 0 for departing */
};

struct docking_port_data {
	uint32_t parent;
	uint32_t docked_guy;
	uint8_t portnumber;
	uint8_t model; /* which starbase model */
	union vec3 vel; /* velocity of docking port (calculated by verlet integration) */
	uint8_t difficulty;
};

struct derelict_data {
	uint32_t orig_ship_id; /* ID of original ship, or -1 if unknown */
	uint8_t shiptype; /* same as snis_entity_science_data subclass */
	union quat rotational_velocity;
	uint8_t persistent;
	uint8_t fuel;
	uint8_t oxygen;
	char *ships_log;
	uint8_t ship_id_chip_present;
	/* It turns from the way the ship was facing as it died: its orientation is its spin since
	 * born, the universe_timestamp it was made at, on top of initial_orientation.  So a wreck is
	 * seen the way up its ship was, on every screen. */
	union quat initial_orientation;
	uint32_t born;
};

struct wormhole_data {
	double dest_x, dest_y, dest_z;
};

struct spacemonster_data {
#define SPACEMONSTER_MODE_FLEE 0
#define SPACEMONSTER_MODE_FIGHT 1
#define SPACEMONSTER_MODE_EAT 2
#define SPACEMONSTER_MODE_PLAY 3
#define SPACEMONSTER_MODE_SLEEP 4
#define SPACEMONSTER_FLEE_DIST 2000.0
#define SPACEMONSTER_AGGRO_RADIUS 6000.0
#define SPACEMONSTER_WAKING_RADIUS 1500.0	/* as far as it notices a ship in its sleep */
#define SPACEMONSTER_COLLISION_RADIUS 200.0
	int movement_countdown;
	uint8_t mode;
	uint32_t seed;
	uint8_t emit_intensity; /* This is what makes the glow effect pulsate */
	uint8_t head_size;
	uint8_t tentacle_size;
	uint32_t interest;
	float dvx, dvy, dvz; /* desired velocity */
#define NTENTACLES 5
#define NTENTACLE_SEGMENTS 7
	struct entity *tentacle[NTENTACLES][NTENTACLE_SEGMENTS];
	float tentacle_angle[NTENTACLES][NTENTACLE_SEGMENTS];
	uint8_t anger, hunger, fear, toughness, health;
	uint32_t home;
	int current_antagonist;
	uint32_t antagonist[5], friend[5];
	uint8_t nantagonists, nfriends;
	uint32_t nearest_asteroid;
	uint32_t nearest_spacemonster;
	uint32_t nearest_ship;
	uint32_t nearest_warp_core;
	float spacemonster_dist;
	float asteroid_dist;
	float ship_dist;
	float warp_core_dist;
	union vec3 dest;
	int decision_age;
};

struct laserbeam_data {
	uint32_t origin;
	uint32_t target;
	struct material *material;
	struct entity *laserflash_entity;
	uint8_t power;
	uint8_t wavelength;
	uint8_t mining_laser;
#ifdef SNIS_SERVER_DATA
	uint8_t targeted_system;
#endif
};

#define MIN_BLACK_HOLE_RADIUS 500.0
#define MAX_BLACK_HOLE_RADIUS 2000.0
#define BLACK_HOLE_INFLUENCE_LIMIT 15.0
#define BLACK_HOLE_EVENT_HORIZON 1.0
#define BLACK_HOLE_VFACTOR 3000.0

struct black_hole_data {
	float radius;
};

#define NO_SHIP_TYPE 255
#define NO_CREW 255

struct missile_data {
	uint32_t target_id;
	uint32_t origin;
	uint8_t ship_type; /* of the ship that fired it, or NO_SHIP_TYPE */
	uint8_t crew; /* that ship's faction, or NO_CREW */
	struct entity *thrust_entity[2]; /* one for exhaust jet, one for exhaust flare */
	struct shot_launch launch;
	float opened; /* client side: how far it has opened to go off, 0 to 1 */
#ifdef SNIS_SERVER_DATA
	uint8_t targeted_system;
#endif
};

struct city_data {
	uint32_t parent_id;
	uint16_t population; /* in 1000's */
	int16_t latitude, longitude;
	double dx, dy, dz; /* offset position from parent, used only server side */
	union quat relative_orientation;
	uint8_t city_texture; /* 0 to NCITY_TEXTURES-1 */
};

struct planet_data {
	uint32_t description_seed;
	char *custom_description;
	uint8_t government;
	uint8_t tech_level;
	uint8_t economy;
#define LOW_SECURITY 0
#define MEDIUM_SECURITY 1
#define HIGH_SECURITY 2
	uint8_t security;
#define MIN_PLANET_RADIUS 800.0f
#define MAX_PLANET_RADIUS 9000.0f
#define MIN_GAS_GIANT_RADIUS 6000.0f
#define MAX_GAS_GIANT_RADIUS 9000.0f
#define MIN_ICE_GIANT_RADIUS 6000.0f
#define MAX_ICE_GIANT_RADIUS 9000.0f
#define MIN_EARTHLIKE_RADIUS 4000.0f
#define MAX_EARTHLIKE_RADIUS 6000.0f
#define MIN_ROCKY_RADIUS 3000.0f
#define MAX_ROCKY_RADIUS 5000.0f
#define SECURITY_RADIUS (MAX_PLANET_RADIUS * 2.0)
#define PLAYER_PLANET_DIST_TOO_CLOSE (200)
#define PLAYER_PLANET_DIST_WARN (400)
#define PLAYER_PLANET_LOW_ALT_WARN (100)
	float radius;
	uint8_t has_atmosphere;
	uint8_t ring_selector;
	uint8_t solarsystem_planet_type;
	uint8_t ring;
	uint8_t atmosphere_r, atmosphere_g, atmosphere_b;
	uint16_t atmosphere_type;
	double atmosphere_scale;
	double atmosphere_brightness;
	uint16_t contraband;
	struct entity *atmosphere;
	struct material atm_material;
	union quat initial_orientation;
	union quat rotational_velocity;
	uint32_t time_left_to_build;
	uint8_t build_unit_type;
	uint8_t habitability; /* divide by 255.0 to get scale from 0.0 to 1.0 */
};

struct warpgate_data {
/* These are used for collision detection with warp gate */
#define WARPGATE_MAJOR_RADIUS 92
#define WARPGATE_MINOR_RADIUS 25
	uint32_t warpgate_number;
#ifdef SNIS_CLIENT_DATA
	struct entity *warp_gate_effect; /* Used for the effect in center of warp gate */
#endif
};

struct block_data {
	uint32_t parent_id;
	struct shape shape;
	union quat relative_orientation;
	double dx, dy, dz; /* offset position from parent, used only server side */
	uint32_t naughty_list[8];
	uint32_t root_id;
	union quat rotational_velocity;
	uint8_t block_material_index; /* For now, 0 for big blocks, 1 for small blocks */
	uint8_t health;
	struct entity *capsule_sphere[2];
};

struct turret_data {
	uint32_t parent_id, root_id;
	union quat relative_orientation;
	uint32_t current_target_id;
	union quat rotational_velocity;
	union quat base_orientation;
	union vec3 up_direction;
	uint8_t health;
	uint8_t turret_type;
	uint8_t ship_type; /* of the ship that it is on, or NO_SHIP_TYPE */
#ifdef SNIS_CLIENT_DATA
	union quat base_orientation_history[SNIS_ENTITY_NUPDATE_HISTORY];
	struct entity *turret_base_entity;
#endif
#ifdef SNIS_SERVER_DATA
	uint8_t fire_countdown;
	uint8_t fire_countdown_reset_value;
	uint8_t mount; /* which of its ship's hard points it is on */
	double dx, dy, dz; /* offset position from parent, used only server side */
	float elevation_lower_limit, elevation_upper_limit; /* radians */
	float azimuth_lower_limit, azimuth_upper_limit;
#endif
};

struct warp_core_data {
	union quat rotational_velocity;
	uint32_t ship_id;
	uint16_t countdown_timer;
	uint8_t ship_type; /* of the ship that it came out of, or NO_SHIP_TYPE */
	uint8_t crew; /* that ship's faction, or NO_CREW */
};

union type_specific_data {
	struct ship_data ship;
	struct laser_data laser;
	struct torpedo_data torpedo;
	struct starbase_data starbase;
	struct explosion_data explosion;
	struct flare_data flare;
	struct nebula_data nebula;
	struct spark_data spark;
	struct asteroid_data asteroid;
	struct wormhole_data wormhole;
	struct spacemonster_data spacemonster;
	struct laserbeam_data laserbeam;
	struct derelict_data derelict;
	struct cargo_container_data cargo_container;
	struct planet_data planet;
	struct city_data city;
	struct warp_effect_data warp_effect;
	struct docking_port_data docking_port;
	struct warpgate_data warpgate;
	struct block_data block;
	struct turret_data turret;
	struct warp_core_data warp_core;
	struct black_hole_data black_hole;
	struct missile_data missile;
};

struct snis_entity;
typedef void (*move_function)(struct snis_entity *o);

struct snis_entity_science_data {
	char *science_text; /* usually, this will be null. */
	char name[20];
	uint8_t subclass;
	uint8_t shield_strength;
	uint8_t shield_wavelength;
	uint8_t shield_width;
	uint8_t shield_depth;
	uint8_t faction;
	uint8_t flags;
#define SDATA_FLAGS_BOUNTY_OFFERED (1 << 0)
#ifdef SNIS_CLIENT_DATA
	uint16_t science_data_known;
#endif
};

/* struct snis_entity is holds data about each entity in the game, like
 * NPC ships, player ships, asteroids, planets, nebula, etc.
 */
struct snis_entity {
	uint32_t id;		/* unique ID of the object (unique within snis_server, and snis_client */
	uint32_t type;		/* what kind of object is this? See OBJTYPE_* defines, above */
	double x, y, z;		/* coordinates of object in space */
	double vx, vy, vz;	/* velocity of object */
	double heading;		/* heading of the object (archaic?) */
	uint16_t alive;		/* when 0, object is no longer alive */
	uint32_t respawn_time;	/* Used in different ways for respawning player ship, and NPC ships */
	union type_specific_data tsd; /* data particular to the type of object */
	move_function move;	/* function to move the object. Varies by object type, and there */
				/* are client and server versions of these functions */
	struct snis_entity_science_data sdata; /* "science" data. Name, type, and shield data */
	union quat orientation; /* Orientation of an object */

#ifdef SNIS_SERVER_DATA
	/* This data only exists on the server */
	uint32_t timestamp;	/* last tick something important about this object changed. Used */
				/* to know if we need to transmit something about this object to */
				/* clients */
	struct space_partition_entry partition; /* Used for collision detection, see space-part.h, space-part.c */
#endif

#ifdef SNIS_CLIENT_DATA
	/* This data only exists on the client */
	struct entity *entity;	/* Corresponding renderer entity */
	int nupdates;		/* number of times this object has been updated. Used for interpolation */
				/* see move_object() in snis_client.c */
	double updatetime[SNIS_ENTITY_NUPDATE_HISTORY]; /* last N update timestamps */
	union vec3 r[SNIS_ENTITY_NUPDATE_HISTORY];	/* last N object x,y,z positions */
	union quat o[SNIS_ENTITY_NUPDATE_HISTORY];	/* last N object orientations */

	struct snis_entity *shading_planet;	/* if object is in shadow of planet, shading_planet will */
				/* point to the planet that casts the shadow on the object. Otherwise null */
				/* See calls to entity_set_in_shade() in snis_client.c, and in_shade parameter */
				/* of graph_dev_raster_texture() in graph_dev_opengl.c */
	float planet_shade_fraction;	/* how much of the sun's disc shading_planet blocks as seen from */
				/* this object, 0.0 (fully lit) to 1.0 (in the umbra). See */
				/* update_shading_planet() in snis_client.c */
#endif
	char ai[6];		/* really hacky NPC AI debug data */
};

/* These are for the robot and various parts on the engineering deck on the damcon screen */

#define MAXDAMCONENTITIES 200  /* per ship */
struct snis_damcon_entity;

typedef void (*damcon_move_function)(struct snis_damcon_entity *o, struct damcon_data *d);
typedef void (*damcon_draw_function)(void *drawable, struct snis_damcon_entity *o);

#define DAMCON_TYPE_SHIELDSYSTEM 0
#define DAMCON_TYPE_IMPULSE 1
#define DAMCON_TYPE_WARPDRIVE 2
#define DAMCON_TYPE_MANEUVERING 3
#define DAMCON_TYPE_PHASERBANK 4
#define DAMCON_TYPE_SENSORARRAY 5
#define DAMCON_TYPE_TRANSPORTER 6
#define DAMCON_TYPE_COMMUNICATIONS DAMCON_TYPE_TRANSPORTER
#define DAMCON_TYPE_TRACTORSYSTEM 7
#define DAMCON_TYPE_LIFESUPPORTSYSTEM 8
#define DAMCON_TYPE_REPAIR_STATION 9
#define DAMCON_TYPE_SOCKET 10
#define DAMCON_TYPE_PART 11
#define DAMCON_TYPE_ROBOT 12
#define DAMCON_TYPE_WAYPOINT 13
/* Threshold beyond which repair requires using the repair station */
#define DAMCON_EASY_REPAIR_THRESHOLD 200

struct damcon_robot_type_specific_data {
	uint32_t cargo_id; /* what the robot is carrying */
#define ROBOT_CARGO_EMPTY 0xffffffff
	double yaw_velocity;
	double desired_velocity, desired_heading;
	uint8_t autonomous_mode;
#define DAMCON_ROBOT_MANUAL_MODE 0
#define DAMCON_ROBOT_FULLY_AUTONOMOUS 1
#define DAMCON_ROBOT_SEMI_AUTONOMOUS 2
	double short_term_goal_x, short_term_goal_y;
	double long_term_goal_x, long_term_goal_y;
	uint8_t robot_state;
#define DAMCON_ROBOT_DECIDE_LTG 3
#define DAMCON_ROBOT_CRUISE 4
#define DAMCON_ROBOT_PICKUP 5
#define DAMCON_ROBOT_REPAIR 6
#define DAMCON_ROBOT_REPLACE 7
#define DAMCON_ROBOT_REPAIR_WAIT 8
	uint32_t damaged_part_id;
	uint32_t repair_socket_id;
};

struct damcon_label_specific_data {
	char value[25];
	int font;
};

struct damcon_part_specific_data {
	uint8_t system, part, damage;
};

struct damcon_system_specific_data {
	uint8_t system;
};

struct damcon_socket_specific_data {
	uint8_t system, part;
	uint32_t contents_id; /* id of what socket contains */
#define DAMCON_SOCKET_EMPTY 0xffffffff
};

struct damcon_waypoint_specific_data {
	int n;
	struct snis_damcon_entity *neighbor[10];
};

union damcon_type_specific_data {
	struct damcon_robot_type_specific_data robot;
	struct damcon_label_specific_data label;
	struct damcon_system_specific_data system;
	struct damcon_part_specific_data part;
	struct damcon_socket_specific_data socket;
#ifdef SNIS_SERVER_DATA
	struct damcon_waypoint_specific_data waypoint;
#endif
};

struct snis_damcon_entity {
	uint32_t id;
	uint32_t ship_id; /* ID of ship this entity is on */
	double x, y, velocity, heading;
#define MIN_ROBOT_VELOCITY (0.1)
#define MAX_ROBOT_VELOCITY (25.0)
#define ROBOT_VELOCITY_INCREMENT (0.5)
#define ROBOT_VELOCITY_DAMPING (0.9)
#define MAX_ROBOT_BRAKING 5.0
#define MAX_ROBOT_ACCELERATION 3.5
#define DAMCON_WALL_DIST (50)
	uint32_t type;
	unsigned int version;
	union damcon_type_specific_data tsd;
	damcon_move_function move;
	void *drawing_data;
};

#define ROBOT_MAX_GRIP_DIST2 (40.0 * 40.0)

struct damcon_data {
	int bridge;
	struct snis_object_pool *pool;	
	struct snis_damcon_entity o[MAXDAMCONENTITIES];
	struct snis_damcon_entity *robot; /* pointers into o[] */
};
#define damcon_index(data, object) ((object) - &(data)->o[0])

#define DAMCONXDIM 800.0
#define DAMCONYDIM 2666.666

/* Time after being killed to wait for respawn */
#define RESPAWN_TIME_SECS 20

#define FICTIONAL_CLOCK_START (4273.0)
#define FICTIONAL_DATE(timestamp) (FICTIONAL_CLOCK_START + (timestamp) / 1000.0)

#define MAX_TRANSPORT_CONTRACTS 100
#define MAX_PASSENGERS (NBASES * 5)
#define PASSENGER_BERTHS 8
#define MAX_PASSENGER_FARE 100000
struct passenger_data {
	char name[50];
	char solarsystem[20];
	char destination_name[20];
	uint32_t location, destination;
	uint32_t fare;
	char transporter_tag[TRANSPORTER_TAG_LEN + 1]; /* 5 chars + nul */
};

/* For waypoints that players can set */
#define MAXWAYPOINTS 10  /* must be small enough to fit on science screen */
struct player_waypoint {
	double x, y, z;
	char name[15];
};

#define object_dist2(a, b) \
	((((a)->x - (b)->x) * ((a)->x - (b)->x)) + \
	 (((a)->y - (b)->y) * ((a)->y - (b)->y)) + \
	 (((a)->z - (b)->z) * ((a)->z - (b)->z)))

#define object_dist(a, b) (sqrtf(object_dist2((a), (b))))

#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif

#endif
