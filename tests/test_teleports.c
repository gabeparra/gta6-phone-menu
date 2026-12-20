#define _POSIX_C_SOURCE 200809L
#include "teleports.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(void)
{
    char dir[] = "build/teleports-XXXXXX", path[96], tmp[104], bad[104];
    assert(mkdtemp(dir));
    snprintf(path, sizeof(path), "%s/teleports.json", dir);
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    snprintf(bad, sizeof(bad), "%s.bad", path);
    Teleports saved = {0}, got;
    assert(teleports_load(&got, path) && !got.used[0]);
    for (unsigned slot = 1; slot <= TELEPORT_SLOTS; ++slot) {
        const Location *loc = &landmarks[(slot-1) % PLACE_SPACE_DROP];
        assert(teleports_update(&saved, path, slot, loc));
        assert(teleports_load(&got, path) && !memcmp(&got, &saved, sizeof(got)));
    }
    assert(access(tmp, F_OK) != 0);
    assert(!teleports_update(&saved, path, 0, NULL) && !teleports_update(&saved, path, 11, NULL));
    Location invalid = {{0, 0, INFINITY}};
    assert(!teleports_update(&saved, path, 1, &invalid));
    invalid.xyz[0] = NAN;
    invalid.xyz[2] = 0;
    assert(!teleports_update(&saved, path, 1, &invalid));
    assert(!teleports_update(&saved, dir, 1, NULL)); // rename onto directory fails
    assert(teleports_load(&got, path) && !memcmp(&got, &saved, sizeof(got)));
    assert(teleports_update(&saved, path, 10, NULL) && teleports_load(&got, path));
    assert(!got.used[9] && got.used[8] && !teleports_update(&saved, path, 10, NULL));
    const char *const cases[] = {"nan", "inf", "1e9999", "+1", "-.2", "0x10", "01", "3.", "3e", "32768"};
    for (unsigned i = 0; i < sizeof(cases)/sizeof(*cases); ++i) {
        FILE *fp = fopen(path, "wb");
        assert(fp && fprintf(fp, "{\"version\":1,\"slots\":[{\"slot\":1,\"position\":[%s,0,0]}]}", cases[i]) > 0);
        assert(!fclose(fp) && teleports_load(&got, path) && !got.used[0] && !remove(bad));
    }
    FILE *fp = fopen(path, "wb");
    assert(fp && fputs("{\"version\":1,\"slots\":[]}", fp) >= 0 && fputc(0, fp) == 0 && !fclose(fp));
    assert(teleports_load(&got, path) && !remove(bad));
    fp = fopen(path, "wb");
    assert(fp);
    for (unsigned i = 0; i < 8193; ++i) assert(fputc(' ', fp) == ' ');
    assert(!fclose(fp) && teleports_load(&got, path) && !remove(bad));
    assert(teleports_update(&got, path, 10, &landmarks[0]) && teleports_load(&saved, path));
    assert(saved.used[9] && !saved.used[0] && !remove(path) && !rmdir(dir));
    puts("test_teleports: PASS (10 slots, float round trips, malformed files, failed rename)");
}
