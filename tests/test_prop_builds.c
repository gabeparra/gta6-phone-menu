#define _POSIX_C_SOURCE 200809L
#include "prop_builds.h"
#include <assert.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void corrupt(const char *path, const char *bad)
{
    FILE *fp = fopen(path, "wb");
    assert(fp && fputs(bad, fp) >= 0 && !fclose(fp));
}

int main(void)
{
    char dir[] = "build/props-XXXXXX", path[96], tmp[104], bad[104];
    assert(mkdtemp(dir));
    snprintf(path, sizeof(path), "%s/props.json", dir);
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    snprintf(bad, sizeof(bad), "%s.bad", path);
    PropBuilds saved = {0}, got;
    assert(prop_builds_load(&got, path) && !got.slots[0].count);
    PropBuild b = {.count = PROP_LIMIT};
    for (unsigned i = 0; i < PROP_LIMIT; ++i)
        b.items[i] = (PropPlacement){i % PROP_COUNT, {{(float)i, -1.125f, 1.0e-5f}}, {0.6f, 0.8f}};
    b.items[1].forward[0] = FLT_TRUE_MIN;
    b.items[1].forward[1] = 1;
    assert(!prop_builds_update(&saved, path, 0, &b) && !prop_builds_update(&saved, path, 6, &b));
    assert(!prop_builds_update(&saved, path, 1, NULL));
    for (unsigned slot = 1; slot <= PROP_SLOTS; ++slot) {
        b.items[0].point.xyz[1] = (float)slot;
        assert(prop_builds_update(&saved, path, slot, &b) && access(tmp, F_OK) != 0);
    }
    assert(prop_builds_load(&got, path) && !memcmp(&saved, &got, sizeof(got)));
    b.count++;
    assert(!prop_builds_update(&saved, path, 1, &b));
    b.count--;
    b.items[0].kind = PROP_COUNT;
    assert(!prop_builds_update(&saved, path, 1, &b));
    b.items[0].kind = PROP_CONE;
    b.items[2].forward[1] = NAN;
    assert(!prop_builds_update(&saved, path, 1, &b));
    assert(mkdir(tmp, 0700) == 0 && !prop_builds_update(&saved, path, 1, NULL));
    assert(!rmdir(tmp) && prop_builds_load(&got, path) && !memcmp(&saved, &got, sizeof(got)));
    assert(prop_builds_update(&saved, path, 5, NULL) && prop_builds_load(&got, path));
    assert(!got.slots[4].count && got.slots[3].count == PROP_LIMIT);

    static const char *const malformed[] = {
        "", "{", "{\"version\":2,\"slots\":[]}", "{\"version\":1,\"slots\":[]}x",
        "{\"version\":1,\"slots\":[{\"slot\":0,\"props\":[]}]}",
        "{\"version\":1,\"slots\":[{\"slot\":6,\"props\":[[\"cone\",1,2,3,0,1]]}]}",
        "{\"version\":1,\"slots\":[{\"slot\":2,\"props\":[[\"other\",1,2,3,0,1]]}]}",
        "{\"version\":1,\"slots\":[{\"slot\":2,\"props\":[[\"cone\",1,2,3,0,0]]}]}",
        ("{\"version\":1,\"slots\":[{\"slot\":1,\"props\":[[\"ramp\",1,2,3,0,1]]},"
        "{\"slot\":1,\"props\":[[\"cone\",1,2,3,0,1]]}]}")
    };
    for (size_t i = 0; i < sizeof(malformed)/sizeof(*malformed); ++i) {
        corrupt(path, malformed[i]);
        assert(prop_builds_load(&got, path) && !got.slots[0].count && access(path, F_OK) != 0);
        assert(!remove(bad));
    }
    corrupt(path, "{");
    assert(prop_builds_load(&got, path));
    corrupt(path, "[");
    assert(!prop_builds_load(&got, path)); // both damaged originals survive
    assert(!remove(bad) && !remove(path) && !rmdir(dir));
    puts("test_prop_builds: PASS (5 x 12, atomic replacement, rollback, quarantine)");
}
