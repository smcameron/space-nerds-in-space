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

The waypoint_data below describes the following network of waypoints:

    ------------------------------------------------------------------------
    |                                                                      |
    |           0 ---------------------- 1 ------------------ 2            |
    |         /    \                  /  |  \              /     \         |
    |       24     25             /      |      \        26        27      |
    |                          40 ------ 3 ------ 41                       |
    |                              \     |      /                          |
    |                                  \ |   /                             |
    |           4 ---------------------- 5 ------------------- 6           |
    |         /   \                   /  |   \               /   \         |
    |       28      29             /     |      \          30      31      |
    |                          42 ------ 7 ------ 43                       |
    |                              \     |       /                         |
    |                                 \  |    /                            |
    |           8 ---------------------- 9 ------------------- 10          |
    |         /   \                  /   |  \                /   \         |
    |       32     33              /     |    \            34     35       |
    |                          44 ------ 11 ----- 45                       |
    |                             \      |     /                           |
    |                                \   |  /                              |
    |           12---------------------- 13------------------- 14          |
    |         /   \                  /   |  \                /   \         |
    |       36     37             /      |     \           38     39       |
    |                          46 ------ 15 ----- 47                       |
    |                             \      |     /                           |
    |                                \   |  /                              |
    |           16---------------------- 17------------------- 18          |
    |          /   \                  /  | \                  /   \        |
    |        48     49                   |   \              50     51      |
    |                              /     |     \                           |
    |                            /       |       \                         |
    |                          19-------20------- 21                       |
    |                            \       |        /                        |
    |                              \     |     /                           |
    |                                 \  |  /                              |
    |                                   22-------------------- 23          |
    |                                                                      |
    ------------------------------------------------------------------------
*******************************************************************************/

#define WAYPOINTBASE (-850 - 170 * 2)
#define WAYPOINTY(n) (WAYPOINTBASE + (n) * 170)

static const struct damcon_waypoint_data_entry damcon_waypoint_data[] = {
	{  0, -256, WAYPOINTY(0), { 1, 24, 25, -1 }, },
	{  1,    0, WAYPOINTY(0), { 0, 2, 3, 40, 41, -1 }, },
	{  2,  256, WAYPOINTY(0), { 1, 26, 27, -1 }, },
	{  3,    0, WAYPOINTY(1), { 1, 5, 40, 41, -1 }, },
	{  4, -256, WAYPOINTY(2), { 5, 28, 29, -1 }, },
	{  5,    0, WAYPOINTY(2), { 3, 4, 6, 7, 40, 41, 42, 43, -1 }, },
	{  6,  256, WAYPOINTY(2), { 5, 30, 31, -1 }, },
	{  7,    0, WAYPOINTY(3), { 5, 9, 42, 43, -1 }, },
	{  8, -256, WAYPOINTY(4), { 9, 32, 33, -1 }, },
	{  9,    0, WAYPOINTY(4), { 7, 8, 10, 11, 42, 43, 44, 45, -1 }, },
	{ 10,  256, WAYPOINTY(4), { 9, 34, 35, -1 }, },
	{ 11,    0, WAYPOINTY(5), { 9, 13, 44, 45, -1 }, },
	{ 12, -256, WAYPOINTY(6), { 13, 36, 37, -1 }, },
	{ 13,    0, WAYPOINTY(6), { 11, 12, 14, 15, 44, 45, 46, 47, -1 }, },
	{ 14,  256, WAYPOINTY(6), { 13, 38, 39, -1 }, },
	{ 15,    0, WAYPOINTY(7), { 13, 17, 46, 47, -1 }, },
	{ 16, -256, WAYPOINTY(8), { 17, 48, 49, -1 }, },
	{ 17,    0, WAYPOINTY(8), { 15, 16, 18, 19, 20, 21, 46, 47, -1 }, },
	{ 18,  256, WAYPOINTY(8), { 17, 50, 51, -1 }, },
	{ 19, -100, WAYPOINTY(9), { 17, 20, 22, -1 }, },
	{ 20,    0, WAYPOINTY(9), { 17, 19, 21, 22, -1 }, },
	{ 21,  100, WAYPOINTY(9), { 17, 20, 22, -1 }, },
	{ 22,    0, WAYPOINTY(10), { 19, 20, 21, 23, -1 }, },
	{ 23,  256, WAYPOINTY(10), { 22, -1 }, },
	{ 24, -340, WAYPOINTY(0) + 50, { 0, -1 }, },
	{ 25, -220, WAYPOINTY(0) + 50, { 0, -1 }, },
	{ 26,  340, WAYPOINTY(0) + 50, { 2, -1 }, },
	{ 27,  220, WAYPOINTY(0) + 50, { 2, -1 }, },
	{ 28, -340, WAYPOINTY(2) + 50, { 4, -1 }, },
	{ 29, -220, WAYPOINTY(2) + 50, { 4, -1 }, },
	{ 30,  340, WAYPOINTY(2) + 50, { 6, -1 }, },
	{ 31,  220, WAYPOINTY(2) + 50, { 6, -1 }, },
	{ 32, -340, WAYPOINTY(4) + 50, { 8, -1 }, },
	{ 33, -220, WAYPOINTY(4) + 50, { 8, -1 }, },
	{ 34,  340, WAYPOINTY(4) + 50, { 10, -1 }, },
	{ 35,  220, WAYPOINTY(4) + 50, { 10, -1 }, },
	{ 36, -340, WAYPOINTY(6) + 50, { 12, -1 }, },
	{ 37, -220, WAYPOINTY(6) + 50, { 12, -1 }, },
	{ 38,  340, WAYPOINTY(6) + 50, { 14, -1 }, },
	{ 39,  220, WAYPOINTY(6) + 50, { 14, -1 }, },
	{ 40, -100, WAYPOINTY(1), { 1, 3, 5, -1 }, },
	{ 41,  100, WAYPOINTY(1), { 1, 3, 5, -1 }, },
	{ 42, -100, WAYPOINTY(3), { 5, 7, 9, -1 }, },
	{ 43,  100, WAYPOINTY(3), { 5, 7, 9, -1 }, },
	{ 44, -100, WAYPOINTY(5), { 11, 9, 13, -1 }, },
	{ 45,  100, WAYPOINTY(5), { 11, 9, 13, -1 }, },
	{ 46, -100, WAYPOINTY(7), { 15, 13, 17, -1 }, },
	{ 47,  100, WAYPOINTY(7), { 15, 13, 17, -1 }, },
	{ 48, -340, WAYPOINTY(8) + 50, { 16, -1 }, },
	{ 49, -220, WAYPOINTY(8) + 50, { 16, -1 }, },
	{ 50,  340, WAYPOINTY(8) + 50, { 18, -1 }, },
	{ 51,  220, WAYPOINTY(8) + 50, { 18, -1 }, },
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

