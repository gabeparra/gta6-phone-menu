#define _POSIX_C_SOURCE 200809L
#include "garage.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(void)
{
    Garage g = {0}, got = {0};
    char buf[GARAGE_JSON_MAX], dir[] = "build/garage-XXXXXX", path[100], tmp[110];
    assert(mkdtemp(dir));
    snprintf(path, sizeof(path), "%s/garage.json", dir);
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    assert(garage_load(&got, path) && !garage_vehicle(&got, 1));
    GarageCar car = {vehicle_by_id(1)->hash, UINT32_MAX, 0x12345678};
    assert(!garage_set(&g, 0, car) && !garage_set(&g, 11, car));
    assert(!garage_set(&g, 1, (GarageCar){UINT64_MAX, 0, 0}));
    for (unsigned i = 1; i <= GARAGE_SLOTS; ++i) {
        car.model = vehicle_by_id(i)->hash;
        assert(garage_set(&g, i, car) && garage_vehicle(&g, i)->id == i);
    }
    size_t n = garage_format(&g, buf, sizeof(buf));
    assert(n && n == strlen(buf) && garage_parse(&got, buf, n) && !memcmp(&g, &got, sizeof(g)));
    assert(!garage_format(&g, buf, n) && garage_format(&g, buf, n + 1) == n);
    for (size_t i = 0; i < n - 1; ++i) assert(!garage_parse(&got, buf, i));
    assert(!garage_parse(&got, buf, n + 1));
    char *p = strstr(buf, "\"slot\":1");
    assert(p);
    p += 7;
    *p = '2';
    assert(!garage_parse(&got, buf, n)); // duplicate
    *p = '0';
    assert(!garage_parse(&got, buf, n));
    *p = '1';
    p = strstr(buf, "\"paint\":");
    assert(p);
    p += 9;
    *p = 'g';
    assert(!garage_parse(&got, buf, n) && !memcmp(&g, &got, sizeof(g)));
    assert(garage_save(&g, path) && access(tmp, F_OK) != 0 && garage_load(&got, path));
    assert(!memcmp(&g, &got, sizeof(g)));
    assert(garage_set(&g, 1, car) && garage_save(&g, path) && garage_load(&got, path));
    assert(garage_vehicle(&got, 1)->id == GARAGE_SLOTS);
    g.cars[0].model = UINT64_MAX;
    assert(!garage_save(&g, path) && garage_load(&got, path) && garage_vehicle(&got, 1)->id == GARAGE_SLOTS);
    FILE *fp = fopen(path, "wb");
    assert(fp && fputs("{", fp) >= 0 && fclose(fp) == 0);
    assert(!garage_load(&got, path) && garage_vehicle(&got, 1)->id == GARAGE_SLOTS);
    assert(remove(path) == 0 && rmdir(dir) == 0);
    printf("garage: 10 slots, %zu bytes, malformed files and atomic replacement passed\n", n);
    return 0;
}
