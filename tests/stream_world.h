#ifndef TEST_STREAM_WORLD_H
#define TEST_STREAM_WORLD_H
#include "stream_effects.h"

enum { TEST_CARS = 12 };
typedef struct {
    StreamWorld host;
    ScenePlayer player;
    SceneAvatar avatar;
    uint32_t current, next;
    float height, shore_x;
    ScenePoint last_sample;
    SceneVehicle cars[TEST_CARS];
    ScenePoint velocities[TEST_CARS];
    bool controlled[TEST_CARS];
    bool unavailable, unloaded, no_water, ignore_weather, ignore_model, ignore_water, deny_motion;
    unsigned weather_writes, water_writes, reads, preparations, model_writes, releases;
    unsigned moves, released, lights, searches, max_continuous, planes;
    float peak_speed;
} TestWorld;

void world_init(TestWorld *world);
bool world_restored(const TestWorld *world);
bool world_plane(void *ctx);
void world_advance(TestWorld *world, float seconds);
#endif
