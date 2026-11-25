#include <stddef.h>
#include <stdint.h>
#define DEFINE_SNIS_DAMCON_SYSTEMS_GLOBALS
#include "snis_damcon_systems.h"
#undef DEFINE_SNIS_DAMCON_SYSTEMS_GLOBALS

#include "arraysize.h"
#include "build_bug_on.h"

static char *damcon_system_names[] = {
	"SHIELD SYSTEM",
	"IMPULSE DRIVE",
	"WARP DRIVE",
	"MANEUVERING",
	"PHASER BANKS",
	"SENSORS",
	"TRANSPORTER",
	"TRACTOR BEAM",
	"LIFE SUPPORT",
	"REPAIR STATION",
};

/* base prices of damcon parts... */
static float damcon_part_price[][DAMCON_PARTS_PER_SYSTEM] = {
	{ 75.0, 60.0, 90.0, },		/* shield system parts */
	{ 200.0, 300.0, 450.0, },	/* impulse drive parts */
	{ 250.0, 349.0, 700.0, },	/* warp drive parts */
	{ 300.0, 130.0, 79.0, },	/* maneuvering parts */
	{ 250.0, 302.0, 179.0, },	/* Phaser bank parts */
	{ 325.0, 269.0, 167.0, },	/* sensor system parts */
	{ 75.0,	105.0, 211.0, },	/* transporter system parts */
	{ 70.0, 350.0, 102.0, },	/* tractor beam system parts */
	{ 370.0, 250.0, 590.0, },	/* life support system parts */
	{ 0.0, 0.0, 0.0, },		/* repair station parts... special case, no parts. */
};

static char *damcon_part_names[][DAMCON_PARTS_PER_SYSTEM] = {
	{	/* shield system parts */
		"VON KURNATOWSKI FIELD GENERATOR",
		"FURION REFLECTOR MATRIX",
		"PHOTONIC CHARGE STABILIZER",
		/* "PHASE CONJUGATE BARYON REFLECTOR",
		"TACHYONIC ENERGY ABSORPTION MATRIX",  */
	},
	{	/* impulse drive parts */
		"POSITRON EMITTER TUBE",
		/* "PLASMA CURRENT REGULATOR",
		"WILHELM JUNCTION", */
		"ANTIMATTER BACKFLASH SUPPRESSOR",
		"POSITRONIC CHARGING COIL",
	},
	{	/* warp drive parts */
		/* "RELATIVISTIC TORQUE AMPLIFIER", */
		"TRANSIENT WORMHOLE SUPPRESSOR",
		/* "PLASMA WASTEGATE CONTROLLER", */
		"HIBBERT SPACE MULTIPLEXER",
		"SAGAN CONUNDRUM RESOLVER",
	},
	{	/* maneuvering parts */
		"INERTIAL NAVIGATION MODULE",
		/* "THRUSTER CONTROL MODULE", */
		"HIBBERT SPACE TRANSFER COMPUTER",
		/* "STAR TRACKING MODULE", */
		"FURION SPIN GYROSCOPE",
	},
	{	/* Phaser bank parts */
		"PHASED ENLUXINATOR",
		/* "PHASE TRANSFER MATRIX", */
		"ANNULAR PHASE CONJUGATOR",
		/* "PHOTONIC PHASE TUNER", */
		"SIX CHANNEL ROSE FREQUENCY MODULATOR",
	},
	{	/* sensor system parts */
		"FURION DETECTOR ARRAY",
		/* "HARMONIC DAMPER CIRCUIT", */
		/* "HARMONIC DIFFERENTIAL AMPLIFIER", */
		"SUBHARMONIC OMNI-STABILIZER",
		"FURION-PHOTON TRANSFORMER ",
	},
	{	/* transporter system parts */
		"RADIONIC DETECTOR COIL",
		/* "RADIONIC FIELD MODULATOR", */
		/* "ANTENNA CONTROL MODULE", */
		"HIBBERT SPACE FURIONIC AMPLIFIER",
		"FURIONIC FIELD MULTIPLEXER",
	},
	{	/* tractor beam system parts */
		"VAN GRINSVEN FIELD MODULATOR",
		"DUAL STAGE ION BRAKE",
		"GRAVITON INDUCTION UNIT",
		/* "BLACK HOLE SUPPRESSOR",
		"TURBO-GRAVITASER COLLIMATOR", */
	},
	{	/* life support beam system parts */
		"OXYGEN GENERATOR",
		"CO2 SCRUBBER",
		"GAS RATIO CONTROLLER",
	},
	{	/* repair station parts... special case, no parts. */
		"RS BUG", /* if you see these in the game, it's a bug. */
		"RS BUG",
		"RS BUG",
		/* "RS BUG",
		"RS BUG", */
	},
};

static char *damcon_tools[] = {
	"Magneto-forceps",
	"photon wrench",
	"tuning knife",
	"furionic multimeter",
	"furionic calibrator",
	"Hibbert entangler",
};

static char *damcon_damages[] = {
	"is shorted out",
	"is blown",
	"has melted down",
	"is burned out",
	"has vaporized",
	"is destroyed",
	"has malfunctioned",
	"has faulted",
	"is malfunctioning",
	"is unresponsive",
	"needs to be replaced",
	"is not functional",
	"has ceased to be",
	"is pining for the fjords",
};

char *damcon_part_name(uint8_t system, uint8_t part)
{
	BUILD_ASSERT(ARRAYSIZE(damcon_system_names) == DAMCON_SYSTEM_COUNT);

	if (system >= ARRAYSIZE(damcon_part_names))
		return "UNKNOWN";
	if (part >= DAMCON_PARTS_PER_SYSTEM)
		return "UNKNOWN";
	return damcon_part_names[system][part];
}

char *damcon_system_name(uint8_t system)
{
	if (system >= ARRAYSIZE(damcon_system_names))
		return "UNKNOWN";
	return damcon_system_names[system];
}

char *damcon_tool_name(uint8_t tool)
{
	if (tool >= ARRAYSIZE(damcon_tools))
		return "UNKNOWN";
	return damcon_tools[tool];
}

char *damcon_damage_name(uint8_t damage)
{
	if (damage >= ARRAYSIZE(damcon_damages))
		return "UNKNOWN";
	return damcon_damages[damage];
}

float damcon_base_price(int system, int part)
{
	return damcon_part_price[system][part];
}

/******************************************************************************

The waypoint_data below describes the following 65-node network of waypoints
(rows 0..4 have 12 nodes each in the same pattern, plus bottom bay 60..64):

    ---------------------------------------------------------------------------
    |                                                                         |
    |            0 --------- 1 ----- 2 ----- 3 --------- 4                    |
    |          /   \       / | \   / | \   / | \       /   \                  |
    |        5 ----- 6       |  \ /  |  \ /  |       7 ----- 8                |
    |                        9 --+-- 10 -+-- 11                               |
    |                       / \ / \  |  / \ / \                               |
    |           12 -------- 13 ---- 14 ---- 15 -------- 16                    |
    |          /   \      /  | \   / | \   / |  \      /   \                  |
    |       17 ----- 18      |  \ /  |  \ /  |      19 ----- 20               |
    |                       21 --+-- 22 -+-- 23                               |
    |                       / \ / \  |  / \ / \                               |
    |           24 -------- 25 ---- 26 ---- 27 -------- 28                    |
    |          /   \      /  | \   / | \   / |  \      /   \                  |
    |       29 ----- 30      |  \ /  |  \ /  |      31 ----- 32               |
    |                       33 --+-- 34 -+-- 35                               |
    |                       / \ / \  |  / \ / \                               |
    |           36 -------- 37 ---- 38 ---- 39 -------- 40                    |
    |          /   \      /  | \   / | \   / |  \      /   \                  |
    |       41 ----- 42      |  \ /  |  \ /  |      43 ----- 44               |
    |                       45 --+-- 46 -+-- 47                               |
    |                       / \ / \  |  / \ / \                               |
    |           48 -------- 49 ---- 50 ---- 51 -------- 52                    |
    |          /   \      /  | \   / | \   / |  \      /   \                  |
    |       53 ----- 54      |  \ /  |  \ /  |      55 ----- 56               |
    |                       57 --+-- 58 -+-- 59                               |
    |                       / \ / \  |  / \ / \                               |
    |           60 -------- 61 ---- 62 ---- 63 -------- 64                    |
    |                                                                         |
    ---------------------------------------------------------------------------
*******************************************************************************/

#define WAYPOINTBASE (-1166)
#define WAYPOINTY(n) (WAYPOINTBASE + (n) * 166)

static const struct damcon_waypoint_data_entry damcon_waypoint_data[] = {
	{  0, -210, WAYPOINTY(0),      { 1, 5, 6, -1 }, },
	{  1,  -95, WAYPOINTY(0),      { 0, 2, 6, 9, 10, -1 }, },
	{  2,    0, WAYPOINTY(0),      { 1, 3, 9, 10, 11, -1 }, },
	{  3,   95, WAYPOINTY(0),      { 2, 4, 7, 10, 11, -1 }, },
	{  4,  213, WAYPOINTY(0),      { 3, 7, 8, -1 }, },
	{  5, -340, WAYPOINTY(0) + 38, { 0, 6, -1 }, },
	{  6, -210, WAYPOINTY(0) + 38, { 0, 1, 5, -1 }, },
	{  7,  213, WAYPOINTY(0) + 38, { 3, 4, 8, -1 }, },
	{  8,  340, WAYPOINTY(0) + 38, { 4, 7, -1 }, },
	{  9,  -95, WAYPOINTY(1),      { 1, 2, 10, 13, 14, -1 }, },
	{ 10,    0, WAYPOINTY(1),      { 1, 2, 3, 9, 11, 13, 14, 15, -1 }, },
	{ 11,   95, WAYPOINTY(1),      { 2, 3, 10, 14, 15, -1 }, },
	{ 12, -210, WAYPOINTY(2),      { 13, 17, 18, -1 }, },
	{ 13,  -95, WAYPOINTY(2),      { 9, 10, 12, 14, 18, 21, 22, -1 }, },
	{ 14,    0, WAYPOINTY(2),      { 9, 10, 11, 13, 15, 21, 22, 23, -1 }, },
	{ 15,   95, WAYPOINTY(2),      { 10, 11, 14, 16, 19, 22, 23, -1 }, },
	{ 16,  213, WAYPOINTY(2),      { 15, 19, 20, -1 }, },
	{ 17, -340, WAYPOINTY(2) + 38, { 12, 18, -1 }, },
	{ 18, -210, WAYPOINTY(2) + 38, { 12, 13, 17, -1 }, },
	{ 19,  213, WAYPOINTY(2) + 38, { 15, 16, 20, -1 }, },
	{ 20,  340, WAYPOINTY(2) + 38, { 16, 19, -1 }, },
	{ 21,  -95, WAYPOINTY(3),      { 13, 14, 22, 25, 26, -1 }, },
	{ 22,    0, WAYPOINTY(3),      { 13, 14, 15, 21, 23, 25, 26, 27, -1 }, },
	{ 23,   95, WAYPOINTY(3),      { 14, 15, 22, 26, 27, -1 }, },
	{ 24, -210, WAYPOINTY(4),      { 25, 29, 30, -1 }, },
	{ 25,  -95, WAYPOINTY(4),      { 21, 22, 24, 26, 30, 33, 34, -1 }, },
	{ 26,    0, WAYPOINTY(4),      { 21, 22, 23, 25, 27, 33, 34, 35, -1 }, },
	{ 27,   95, WAYPOINTY(4),      { 22, 23, 26, 28, 31, 34, 35, -1 }, },
	{ 28,  213, WAYPOINTY(4),      { 27, 31, 32, -1 }, },
	{ 29, -340, WAYPOINTY(4) + 38, { 24, 30, -1 }, },
	{ 30, -210, WAYPOINTY(4) + 38, { 24, 25, 29, -1 }, },
	{ 31,  213, WAYPOINTY(4) + 38, { 27, 28, 32, -1 }, },
	{ 32,  340, WAYPOINTY(4) + 38, { 28, 31, -1 }, },
	{ 33,  -95, WAYPOINTY(5),      { 25, 26, 34, 37, 38, -1 }, },
	{ 34,    0, WAYPOINTY(5),      { 25, 26, 27, 33, 35, 37, 38, 39, -1 }, },
	{ 35,   95, WAYPOINTY(5),      { 26, 27, 34, 38, 39, -1 }, },
	{ 36, -210, WAYPOINTY(6),      { 37, 41, 42, -1 }, },
	{ 37,  -95, WAYPOINTY(6),      { 33, 34, 36, 38, 42, 45, 46, -1 }, },
	{ 38,    0, WAYPOINTY(6),      { 33, 34, 35, 37, 39, 45, 46, 47, -1 }, },
	{ 39,   95, WAYPOINTY(6),      { 34, 35, 38, 40, 43, 46, 47, -1 }, },
	{ 40,  213, WAYPOINTY(6),      { 39, 43, 44, -1 }, },
	{ 41, -340, WAYPOINTY(6) + 38, { 36, 42, -1 }, },
	{ 42, -210, WAYPOINTY(6) + 38, { 36, 37, 41, -1 }, },
	{ 43,  213, WAYPOINTY(6) + 38, { 39, 40, 44, -1 }, },
	{ 44,  340, WAYPOINTY(6) + 38, { 40, 43, -1 }, },
	{ 45,  -95, WAYPOINTY(7),      { 37, 38, 46, 49, 50, -1 }, },
	{ 46,    0, WAYPOINTY(7),      { 37, 38, 39, 45, 47, 49, 50, 51, -1 }, },
	{ 47,   95, WAYPOINTY(7),      { 38, 39, 46, 50, 51, -1 }, },
	{ 48, -180, WAYPOINTY(8),      { 49, 53, 54, -1 }, },
	{ 49,  -95, WAYPOINTY(8),      { 45, 46, 48, 50, 54, 57, 58, -1 }, },
	{ 50,    0, WAYPOINTY(8),      { 45, 46, 47, 49, 51, 57, 58, 59, -1 }, },
	{ 51,   95, WAYPOINTY(8),      { 46, 47, 50, 52, 55, 58, 59, -1 }, },
	{ 52,  213, WAYPOINTY(8),      { 51, 55, 56, -1 }, },
	{ 53, -320, WAYPOINTY(8) + 38, { 48, 54, -1 }, },
	{ 54, -180, WAYPOINTY(8) + 38, { 48, 49, 53, -1 }, },
	{ 55,  213, WAYPOINTY(8) + 38, { 51, 52, 56, -1 }, },
	{ 56,  340, WAYPOINTY(8) + 38, { 52, 55, -1 }, },
	{ 57,  -95, WAYPOINTY(9),      { 49, 50, 58, 61, 62, -1 }, },
	{ 58,    0, WAYPOINTY(9),      { 49, 50, 51, 57, 59, 61, 62, 63, -1 }, },
	{ 59,   95, WAYPOINTY(9),      { 50, 51, 58, 62, 63, -1 }, },
	{ 60, -210, WAYPOINTY(10),     { 61, -1 }, },
	{ 61,  -95, WAYPOINTY(10),     { 57, 58, 60, 62, -1 }, },
	{ 62,    0, WAYPOINTY(10),     { 57, 58, 59, 61, 63, -1 }, },
	{ 63,   95, WAYPOINTY(10),     { 58, 59, 62, 64, -1 }, },
	{ 64,  213, WAYPOINTY(10),     { 63, -1 }, },
};

#undef WAYPOINTY
#undef WAYPOINTBASE

const struct damcon_waypoint_data_entry *damcon_waypoint_table(int *count)
{
	if (count)
		*count = ARRAYSIZE(damcon_waypoint_data);
	return damcon_waypoint_data;
}

const struct damcon_waypoint_data_entry *damcon_waypoint_lookup(int n)
{
	size_t i;

	if (n >= 0 && (size_t) n < ARRAYSIZE(damcon_waypoint_data) &&
		damcon_waypoint_data[n].n == n)
		return &damcon_waypoint_data[n];
	for (i = 0; i < ARRAYSIZE(damcon_waypoint_data); i++)
		if (damcon_waypoint_data[i].n == n)
			return &damcon_waypoint_data[i];
	return NULL;
}

