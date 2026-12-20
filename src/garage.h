#ifndef GARAGE_H
#define GARAGE_H

#include "cave_ipc.h"
#include "vehicles.h"
#include <stddef.h>

enum { GARAGE_JSON_MAX = 1536 };
typedef struct { GarageCar cars[GARAGE_SLOTS]; } Garage;

// A zero model is an empty slot. Only models in the phone's own catalog can spawn.
const VehicleEntry *garage_vehicle(const Garage *g, unsigned slot);
bool garage_set(Garage *g, unsigned slot, GarageCar car);
size_t garage_format(const Garage *g, char *out, size_t cap);
bool garage_parse(Garage *g, const char *data, size_t len);
bool garage_load(Garage *g, const char *path);
bool garage_save(const Garage *g, const char *path);

#endif
