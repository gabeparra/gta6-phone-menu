#include "creator_store.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

static void space(SlotReader *r) { r->p += strspn(r->p, " \t\r\n"); }

bool slot_take(SlotReader *r, const char *token)
{
    space(r);
    size_t len = strlen(token);
    if (strncmp(r->p, token, len)) return false;
    r->p += len;
    return true;
}

static bool digits(const char **p)
{
    size_t n = strspn(*p, "0123456789");
    *p += n;
    return n != 0;
}

bool slot_floats(SlotReader *r, float *values, unsigned n)
{
    for (unsigned i = 0; i < n; ++i) {
        if (i && !slot_take(r, ",")) return false;
        space(r);
        const char *p = r->p;
        if (*p == '-') ++p;
        if (*p == '0') ++p;
        else if (!digits(&p)) return false;
        if (*p == '.') {
            ++p;
            if (!digits(&p)) return false;
        }
        if (*p == 'e' || *p == 'E') {
            ++p;
            if (*p == '-' || *p == '+') ++p;
            if (!digits(&p)) return false;
        }
        if (p - r->p > 32) return false;
        char *end;
        errno = 0;
        values[i] = strtof(r->p, &end);
        // strtof can report ERANGE for a representable subnormal, including
        // a direction component just emitted by the nine-digit writer.
        if (end != p || (errno && !(errno == ERANGE && values[i] != 0 &&
            values[i] > -1 && values[i] < 1))) return false;
        r->p = p;
    }
    return true;
}

bool location_valid(Location point)
{
    // Numeric sanity limits for persisted floats, not map destinations.
    for (unsigned i = 0; i < 3; ++i)
        if (!(point.xyz[i] > -32768 && point.xyz[i] < 32768)) return false;
    return true;
}

static bool parse_book(SlotReader r, void *book, unsigned limit, SlotReadFn read_slot)
{
    if (!slot_take(&r, "{") || !slot_take(&r, "\"version\"") || !slot_take(&r, ":") ||
        !slot_take(&r, "1") || !slot_take(&r, ",") || !slot_take(&r, "\"slots\"") ||
        !slot_take(&r, ":") || !slot_take(&r, "[")) return false;
    unsigned seen = 0;
    if (!slot_take(&r, "]")) {
        do {
            if (!slot_take(&r, "{") || !slot_take(&r, "\"slot\"") || !slot_take(&r, ":")) return false;
            space(&r);
            if (*r.p < '1' || *r.p > '9') return false;
            unsigned slot = *r.p++ - '0';
            if (*r.p == '0') { ++r.p; slot *= 10; }
            if (slot > limit || (seen & (1u << slot)) || !slot_take(&r, ",") ||
                !read_slot(&r, book, slot - 1) || !slot_take(&r, "}")) return false;
            seen |= 1u << slot;
        } while (slot_take(&r, ","));
        if (!slot_take(&r, "]")) return false;
    }
    if (!slot_take(&r, "}")) return false;
    space(&r);
    return !*r.p;
}

bool slots_load(const char *path, void *book, size_t size, unsigned limit, SlotReadFn read_slot)
{
    if (!path || !*path) return false;
    FILE *fp = fopen(path, "rb");
    if (!fp) return errno == ENOENT;
    char buf[8192];
    size_t n = fread(buf, 1, sizeof(buf), fp);
    bool ok = !ferror(fp) && (n == sizeof(buf) || feof(fp));
    if (fclose(fp) || !ok) return false;
    if (n < sizeof(buf) && !memchr(buf, 0, n)) {
        buf[n] = 0;
        if (parse_book((SlotReader){buf}, book, limit, read_slot)) return true;
    }
    // Never overwrite a damaged original on the next phone save.
    char bad[512];
    int len = snprintf(bad, sizeof(bad), "%s.bad", path);
    if (len > 0 && (size_t)len < sizeof(bad)) {
        fp = fopen(bad, "rb");
        if (fp) fclose(fp);
        else if (errno == ENOENT && rename(path, bad) == 0) {
            memset(book, 0, size);
            return true;
        }
    }
    return false;
}

bool slots_save(const char *path, const void *book, SlotWriteFn write_slots)
{
    if (!path || !*path) return false;
    char tmp[512];
    int n = snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    if (n < 1 || (size_t)n >= sizeof(tmp)) return false;
    FILE *fp = fopen(tmp, "wb");
    if (!fp) return false;
    bool ok = fputs("{\"version\":1,\"slots\":[", fp) >= 0 && write_slots(fp, book) &&
              fputs("]}\n", fp) >= 0 && !ferror(fp) && !fflush(fp);
    if (!fclose(fp) && ok && !rename(tmp, path)) return true;
    remove(tmp);
    return false;
}
