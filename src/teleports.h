#ifndef TELEPORTS_H
#define TELEPORTS_H
#include "creator_types.h"
#include <stdbool.h>

typedef struct {
    Location points[TELEPORT_SLOTS];
    bool used[TELEPORT_SLOTS];
} Teleports;

extern const char *const place_keys[PLACE_COUNT];
extern const char *const place_labels[PLACE_COUNT];
extern const Location landmarks[PLACE_SPACE_DROP]; // space_drop is relative
bool teleports_load(Teleports *book, const char *path);
bool teleports_update(Teleports *book, const char *path, unsigned slot, const Location *point);
#endif
