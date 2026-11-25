#ifndef SNIS_DAMCON_SYSTEMS_H
#define SNIS_DAMCON_SYSTEMS_H

#ifdef DEFINE_SNIS_DAMCON_SYSTEMS_GLOBALS
#define GLOBAL extern
#else
#define GLOBAL
#endif

#define DAMCON_SYSTEM_COUNT 10
#define DAMCON_PARTS_PER_SYSTEM 3
#define DAMCON_WAYPOINT_MAX_NEIGHBORS 10
#define DAMCON_DEFAULT_WAYPOINT 50

struct damcon_waypoint_data_entry {
	int n, x, y;
	int neighbor[DAMCON_WAYPOINT_MAX_NEIGHBORS];
};

GLOBAL char *damcon_part_name(uint8_t system, uint8_t part);
GLOBAL char *damcon_system_name(uint8_t system);
GLOBAL char *damcon_tool_name(uint8_t tool);
GLOBAL char *damcon_damage_name(uint8_t damage);
GLOBAL float damcon_base_price(int system, int part);
GLOBAL const struct damcon_waypoint_data_entry *damcon_waypoint_table(int *count);
GLOBAL const struct damcon_waypoint_data_entry *damcon_waypoint_lookup(int n);
#undef GLOBAL
#endif

