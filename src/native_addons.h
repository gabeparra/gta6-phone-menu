#ifndef NATIVE_ADDONS_H
#define NATIVE_ADDONS_H

#include "addons.h"
#include "game_flight_tick.h"
#include "http_server.h"
#include "physique_api.h"

typedef PhoneReply (*AddonRequest)(uint16_t port, const char *method, const char *path,
                                   int timeout_ms, char *out, size_t cap);
typedef struct {
    GameFlightState flight;
    PhysApp *phys;
    AddonState *menu;
    AddonRequest request;
    uint64_t prev_us, hook_calls;
    unsigned fly_misses, phys_misses;
    bool flight_ready, external_flight, external_phys;
} NativeAddons;

void native_addons_init(NativeAddons *n, AddonState *menu, PhysApp *phys, AddonRequest request);
void native_flight_sync(NativeAddons *n);
void native_physique_sync(NativeAddons *n);
bool native_physique_ready(const StreamIpcBlock *snap);
void native_flight_poll(NativeAddons *n, bool hook_present);
void native_physique_poll(NativeAddons *n);
// Only accept the documented user controls. An external owner receives the
// identical command. A failed command is never retried on a second provider.
int native_addon_request(NativeAddons *n, const char *method, const char *path, char *out, size_t cap);

#endif
