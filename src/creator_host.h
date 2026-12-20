#ifndef CREATOR_HOST_H
#define CREATOR_HOST_H
#include "prop_builds.h"
#include "ps5_stream_world.h"
#include "teleports.h"

typedef struct {
    PropBuilds builds;
    Teleports locations;
    const char *build_path, *location_path;
    bool builds_ok, locations_ok, pending, from_remote;
    CreatorAction op;
    unsigned slot;
    uint32_t seq;
} CreatorHost;

void creator_init(CreatorHost *host, const char *build_path, const char *location_path);
bool creator_submit(CreatorHost *host, Ps5StreamWorld *world, CreatorAction op,
                    unsigned value, const char *text, bool remote);
// Locking one module also cancels its uncompleted remote jobs. Existing
// objects and phone-initiated requests remain under local control.
bool creator_gate(CreatorHost *host, Ps5StreamWorld *world, StreamEffects *effects,
                  CreatorAction gate, bool enabled);
// Returns NULL when idle or still waiting for the script thread.
const char *creator_poll(CreatorHost *host, Ps5StreamWorld *world);
#endif
