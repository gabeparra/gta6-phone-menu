#include "vehicles.h"
#include <stddef.h>

typedef struct {
    const char *name;
    uint16_t first;
    uint16_t count;
} VehicleGroup;

// Model keys and class/type data from the PS5 story-mode registry, PPSA38500
// 01.002.001. scripts/vehicle_catalog.py checks data/vehicles.csv and builds
// the phone's own categories and alphabetical lists. See NOTICES.md.
#include "vehicle_catalog.h"

#define COUNT_OF(a) (sizeof(a) / sizeof((a)[0]))
_Static_assert(COUNT_OF(entries) <= UINT16_MAX, "vehicle ID overflow");
_Static_assert(COUNT_OF(groups) <= UINT8_MAX, "vehicle category overflow");

int vehicle_count(void) { return (int)COUNT_OF(entries); }
int vehicle_cat_count(void) { return (int)COUNT_OF(groups); }

const char *vehicle_cat_name(int cat)
{
    return cat >= 0 && cat < vehicle_cat_count() ? groups[cat].name : "Vehicles";
}

int vehicle_cat_item_count(int cat)
{
    return cat >= 0 && cat < vehicle_cat_count() ? groups[cat].count : 0;
}

const VehicleEntry *vehicle_cat_item(int cat, int index)
{
    if (index < 0 || index >= vehicle_cat_item_count(cat)) return NULL;
    return &entries[groups[cat].first + index];
}

const VehicleEntry *vehicle_by_id(uint16_t veh_id)
{
    return veh_id && veh_id <= vehicle_count() ? &entries[veh_id-1] : NULL;
}

bool vehicle_is_aircraft(uint16_t veh_id)
{
    const VehicleEntry *v = vehicle_by_id(veh_id);
    return v && v->is_aircraft;
}
