#ifndef VEHICLES_H
#define VEHICLES_H

#include <stdbool.h>
#include <stdint.h>

#define VEHICLE_ID_NONE UINT16_C(0)
#define VEHICLE_CAT_COUNT 11
#define VEHICLE_AIRCRAFT_CAT 7
#define VEHICLE_TOTAL_COUNT 254

typedef struct {
    uint16_t id;        // 1..254
    uint8_t cat;        // 0..10
    uint8_t is_aircraft;
    uint64_t hash;      // 64-bit MurmurHash3 model archetype hash
    const char *name;
} VehicleEntry;

int vehicle_cat_count(void);
const char *vehicle_cat_name(int cat);
int vehicle_cat_item_count(int cat);
const VehicleEntry *vehicle_cat_item(int cat, int index);
const VehicleEntry *vehicle_by_id(uint16_t veh_id);
bool vehicle_is_aircraft(uint16_t veh_id);

#endif
