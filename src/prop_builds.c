#include "prop_builds.h"
#include "creator_store.h"
#include <string.h>

const char *const prop_keys[PROP_COUNT] = {
    "ramp", "bowling_ramp", "cone", "ball", "dumpster", "sofa", "toilet", "hay", "flamingo"
};
const char *const prop_labels[PROP_COUNT] = {
    "Bike ramp", "Bowling ramp", "Traffic cone", "Beach ball", "Dumpster", "Sofa",
    "Toilet", "Hay bale", "Lawn flamingo"
};

bool prop_build_valid(const PropBuild *build)
{
    if (!build || !build->count || build->count > PROP_LIMIT) return false;
    for (unsigned i = 0; i < build->count; ++i) {
        const PropPlacement *p = &build->items[i];
        float norm = p->forward[0]*p->forward[0] + p->forward[1]*p->forward[1];
        if (p->kind >= PROP_COUNT || !location_valid(p->point) || !(norm > 0.99f && norm < 1.01f))
            return false;
    }
    return true;
}

static bool read_build(SlotReader *r, void *data, unsigned index)
{
    PropBuild *b = &((PropBuilds *)data)->slots[index];
    if (!slot_take(r, "\"props\"") || !slot_take(r, ":") || !slot_take(r, "[")) return false;
    do {
        if (b->count == PROP_LIMIT || !slot_take(r, "[") || !slot_take(r, "\"")) return false;
        PropPlacement *p = &b->items[b->count++];
        unsigned k = 0;
        for (; k < PROP_COUNT; ++k) {
            size_t n = strlen(prop_keys[k]);
            if (!strncmp(r->p, prop_keys[k], n) && r->p[n] == '"') {
                r->p += n + 1;
                break;
            }
        }
        p->kind = k;
        if (k == PROP_COUNT || !slot_take(r, ",") || !slot_floats(r, p->point.xyz, 3) ||
            !slot_take(r, ",") || !slot_floats(r, p->forward, 2) || !slot_take(r, "]")) return false;
    } while (slot_take(r, ","));
    return slot_take(r, "]") && prop_build_valid(b);
}

static bool write_builds(FILE *fp, const void *data)
{
    const PropBuilds *book = data;
    const char *sep = "";
    for (unsigned i = 0; i < PROP_SLOTS; ++i) {
        const PropBuild *b = &book->slots[i];
        if (!b->count) continue;
        if (!prop_build_valid(b) || fprintf(fp, "%s{\"slot\":%u,\"props\":[", sep, i+1) < 0) return false;
        sep = ",";
        for (unsigned j = 0; j < b->count; ++j) {
            const PropPlacement *p = &b->items[j];
            const float *v = p->point.xyz;
            if (fprintf(fp, "%s[\"%s\",%.9g,%.9g,%.9g,%.9g,%.9g]", j ? "," : "",
                        prop_keys[p->kind], v[0], v[1], v[2], p->forward[0], p->forward[1]) < 0)
                return false;
        }
        if (fputs("]}", fp) < 0) return false;
    }
    return true;
}

bool prop_builds_load(PropBuilds *book, const char *path)
{
    PropBuilds next = {0};
    if (!book || !slots_load(path, &next, sizeof(next), PROP_SLOTS, read_build)) return false;
    *book = next;
    return true;
}

bool prop_builds_update(PropBuilds *book, const char *path, unsigned slot, const PropBuild *build)
{
    if (!book || !slot || slot > PROP_SLOTS || (build && !prop_build_valid(build))) return false;
    PropBuilds next = *book;
    if (!build && !next.slots[slot-1].count) return false;
    next.slots[slot-1] = build ? *build : (PropBuild){0};
    if (!slots_save(path, &next, write_builds)) return false;
    *book = next;
    return true;
}
