#ifndef PS5_ADDONS_H
#define PS5_ADDONS_H

#include "native_addons.h"
#include "ps5_injector.h"

bool ps5_flight_owned_elsewhere(const Ps5GameSession *s);
bool ps5_flight_attach(const Ps5GameSession *s, NativeAddons *n);
void ps5_flight_release(const Ps5GameSession *s);
void ps5_flight_frame(const Ps5GameSession *s, NativeAddons *n, const PhoneShared *sample,
                      const StreamIpcBlock *traffic, bool playing, bool menu_open);
void ps5_physique_attach(Ps5GameSession *s, PhysApp *app);

#endif
