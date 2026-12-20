#include "garage.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

static const VehicleEntry *by_model(uint64_t model)
{
    if (model)
        for (int id = 1; id <= vehicle_count(); ++id) {
            const VehicleEntry *v = vehicle_by_id((uint16_t)id);
            if (v && v->hash == model) return v;
        }
    return NULL;
}

const VehicleEntry *garage_vehicle(const Garage *g, unsigned slot)
{
    return g && slot && slot <= GARAGE_SLOTS ? by_model(g->cars[slot - 1].model) : NULL;
}

bool garage_set(Garage *g, unsigned slot, GarageCar car)
{
    if (!g || !slot || slot > GARAGE_SLOTS || !by_model(car.model)) return false;
    g->cars[slot - 1] = car;
    return true;
}

// Fixed-width hex strings preserve all 64 model bits through JSON clients.
size_t garage_format(const Garage *g, char *out, size_t cap)
{
    if (!g || !out || !cap) return 0;
    int n = snprintf(out, cap, "{\"version\":1,\"slots\":[");
    if (n < 0 || (size_t)n >= cap) return 0;
    size_t len = (size_t)n;
    bool comma = false;
    for (unsigned slot = 1; slot <= GARAGE_SLOTS; ++slot) {
        const GarageCar *c = &g->cars[slot - 1];
        if (!c->model) continue;
        if (!garage_vehicle(g, slot)) return 0;
        n = snprintf(out + len, cap - len,
                     "%s{\"slot\":%u,\"model\":\"%016llx\",\"paint\":\"%08x\",\"wrap\":\"%08x\"}",
                     comma ? "," : "", slot, (unsigned long long)c->model, c->paint, c->wrap);
        if (n < 0 || (size_t)n >= cap - len) return 0;
        len += (size_t)n;
        comma = true;
    }
    if (cap - len < 4) return 0;
    memcpy(out + len, "]}\n", 4);
    return len + 3;
}

typedef struct { const char *p, *end; } Reader;

static void whitespace(Reader *r)
{
    while (r->p < r->end && (*r->p == ' ' || *r->p == '\r' || *r->p == '\n' || *r->p == '\t'))
        ++r->p;
}

static bool take(Reader *r, const char *token)
{
    whitespace(r);
    size_t n = strlen(token);
    if (n > (size_t)(r->end - r->p) || memcmp(r->p, token, n)) return false;
    r->p += n;
    return true;
}

static bool hex_key(Reader *r, unsigned width, uint64_t *out)
{
    if (!take(r, "\"") || (size_t)(r->end - r->p) <= width) return false;
    uint64_t value = 0;
    for (unsigned i = 0; i < width; ++i) {
        unsigned c = (unsigned char)*r->p++;
        if (c >= '0' && c <= '9') c -= '0';
        else if (c >= 'a' && c <= 'f') c = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') c = c - 'A' + 10;
        else return false;
        value = (value << 4) | c;
    }
    *out = value;
    return *r->p++ == '"';
}

// Accept just the versioned writer schema. Commit only after the entire file validates.
bool garage_parse(Garage *g, const char *data, size_t len)
{
    if (!g || !data || !len || len >= GARAGE_JSON_MAX) return false;
    Reader r = {data, data + len};
    Garage next = {0};
    if (!take(&r, "{") || !take(&r, "\"version\"") || !take(&r, ":") || !take(&r, "1") ||
        !take(&r, ",") || !take(&r, "\"slots\"") || !take(&r, ":") || !take(&r, "[")) return false;
    if (!take(&r, "]")) {
        do {
            if (!take(&r, "{") || !take(&r, "\"slot\"") || !take(&r, ":")) return false;
            whitespace(&r);
            if (r.p == r.end || *r.p < '1' || *r.p > '9') return false;
            unsigned slot = (unsigned)(*r.p++ - '0');
            if (r.p != r.end && *r.p == '0') { ++r.p; slot *= 10; }
            uint64_t model, paint, wrap;
            if (slot > GARAGE_SLOTS || next.cars[slot - 1].model ||
                !take(&r, ",") || !take(&r, "\"model\"") || !take(&r, ":") || !hex_key(&r, 16, &model) ||
                !take(&r, ",") || !take(&r, "\"paint\"") || !take(&r, ":") || !hex_key(&r, 8, &paint) ||
                !take(&r, ",") || !take(&r, "\"wrap\"") || !take(&r, ":") || !hex_key(&r, 8, &wrap) ||
                !take(&r, "}") || !garage_set(&next, slot, (GarageCar){model, (uint32_t)paint, (uint32_t)wrap}))
                return false;
        } while (take(&r, ","));
        if (!take(&r, "]")) return false;
    }
    if (!take(&r, "}")) return false;
    whitespace(&r);
    if (r.p != r.end) return false;
    *g = next;
    return true;
}

bool garage_load(Garage *g, const char *path)
{
    if (!g || !path || !*path) return false;
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        if (errno != ENOENT) return false;
        *g = (Garage){0};
        return true;
    }
    char buf[GARAGE_JSON_MAX];
    size_t len = fread(buf, 1, sizeof(buf), fp);
    bool ok = !ferror(fp) && feof(fp);
    return fclose(fp) == 0 && ok && garage_parse(g, buf, len);
}

bool garage_save(const Garage *g, const char *path)
{
    char tmp[512], buf[GARAGE_JSON_MAX];
    if (!path || !*path) return false;
    int n = snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    size_t len = garage_format(g, buf, sizeof(buf));
    if (!len || n <= 0 || (size_t)n >= sizeof(tmp)) return false;
    FILE *fp = fopen(tmp, "wb");
    if (!fp) return false;
    bool ok = fwrite(buf, 1, len, fp) == len && fflush(fp) == 0;
    if (fclose(fp) == 0 && ok && rename(tmp, path) == 0) return true;
    remove(tmp);
    return false;
}
