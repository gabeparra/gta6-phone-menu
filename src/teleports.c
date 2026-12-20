#include "teleports.h"
#include "creator_store.h"

const char *const place_keys[PLACE_COUNT] = {
    "mansion", "center", "courthouse", "opera", "police", "limit_tower", "kensinger", "prison", "space_drop"
};
const char *const place_labels[PLACE_COUNT] = {
    "Cecilia's Mansion", "Cellerica Center", "Anglin Courthouse", "Galina Opera House",
    "Vice-Dale Police Dept.", "Limit Tower", "Kensinger Tower", "Leonida State Prison", "Space drop (4 km)"
};
// Only the entry points of the named rows. No mission entity sets or IPL changes.
// Each point requires an independent floor result before the player can move.
const Location landmarks[PLACE_SPACE_DROP] = {
    {{-1417.3f, 3367.7f, 33.7f}}, {{-1294.6f, 2700.0f, 11.15f}},
    {{-709.02f, 800.56f, 101.88f}}, {{-491.7f, 700.7f, 4.2f}},
    {{-793.5f, 804.2f, 5.6f}}, {{-901.14f, -133.73f, 113.83f}},
    {{-744.38f, 318.84f, 3.5f}}, {{-5022.2f, 1750.32f, 30.1f}}
};

static bool read_location(SlotReader *r, void *data, unsigned index)
{
    Teleports *book = data;
    Location *p = &book->points[index];
    if (!slot_take(r, "\"position\"") || !slot_take(r, ":") || !slot_take(r, "[") ||
        !slot_floats(r, p->xyz, 3) || !slot_take(r, "]") || !location_valid(*p)) return false;
    book->used[index] = true;
    return true;
}

static bool write_locations(FILE *fp, const void *data)
{
    const Teleports *book = data;
    const char *sep = "";
    for (unsigned i = 0; i < TELEPORT_SLOTS; ++i) {
        if (!book->used[i]) continue;
        const float *v = book->points[i].xyz;
        if (!location_valid(book->points[i]) ||
            fprintf(fp, "%s{\"slot\":%u,\"position\":[%.9g,%.9g,%.9g]}", sep, i+1, v[0], v[1], v[2]) < 0)
            return false;
        sep = ",";
    }
    return true;
}

bool teleports_load(Teleports *book, const char *path)
{
    Teleports next = {0};
    if (!book || !slots_load(path, &next, sizeof(next), TELEPORT_SLOTS, read_location)) return false;
    *book = next;
    return true;
}

bool teleports_update(Teleports *book, const char *path, unsigned slot, const Location *point)
{
    if (!book || !slot || slot > TELEPORT_SLOTS || (point && !location_valid(*point))) return false;
    Teleports next = *book;
    if (!point && !next.used[slot-1]) return false;
    next.points[slot-1] = point ? *point : (Location){0};
    next.used[slot-1] = point != NULL;
    if (!slots_save(path, &next, write_locations)) return false;
    *book = next;
    return true;
}
