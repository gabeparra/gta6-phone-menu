#ifndef CREATOR_STORE_H
#define CREATOR_STORE_H
#include "creator_types.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

// Small fixed schemas. The reader only accepts the keys and field order
// emitted by these writers. Parse into a temporary book, then commit once.
typedef struct { const char *p; } SlotReader;
typedef bool (*SlotReadFn)(SlotReader *, void *, unsigned);
typedef bool (*SlotWriteFn)(FILE *, const void *);
bool slot_take(SlotReader *r, const char *token);
bool slot_floats(SlotReader *r, float *values, unsigned n);
bool location_valid(Location point);
bool slots_load(const char *path, void *book, size_t size, unsigned limit, SlotReadFn read_slot);
bool slots_save(const char *path, const void *book, SlotWriteFn write_slots);
#endif
