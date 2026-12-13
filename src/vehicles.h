#ifndef VEHICLES_H
#define VEHICLES_H

#include <stdbool.h>
#include <stdint.h>

#define VEHICLE_ID_NONE UINT16_C(0)

typedef struct {
    uint16_t id;        // One-based menu position, also used by HTTP.
    uint8_t cat;
    uint8_t is_aircraft;
    uint64_t hash;
    const char *name;
} VehicleEntry;

int vehicle_count(void);
int vehicle_cat_count(void);
const char *vehicle_cat_name(int cat);
int vehicle_cat_item_count(int cat);
const VehicleEntry *vehicle_cat_item(int cat, int index);
const VehicleEntry *vehicle_by_id(uint16_t veh_id);
bool vehicle_is_aircraft(uint16_t veh_id);

#endif
