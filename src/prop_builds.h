#ifndef PROP_BUILDS_H
#define PROP_BUILDS_H
#include "creator_types.h"
#include <stdbool.h>

typedef struct { PropBuild slots[PROP_SLOTS]; } PropBuilds;
extern const char *const prop_keys[PROP_COUNT];
extern const char *const prop_labels[PROP_COUNT];
bool prop_build_valid(const PropBuild *build);
bool prop_builds_load(PropBuilds *book, const char *path);
// One-based slot. Pass NULL to delete. Only mutate the book after rename.
bool prop_builds_update(PropBuilds *book, const char *path, unsigned slot, const PropBuild *build);
#endif
