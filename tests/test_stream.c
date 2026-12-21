#include "stream_world.h"
#include "stream_internal.h"
#include "stream_trigger.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned checks;
#define CHECK(cond) do { ++checks; if (!(cond)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); exit(1); \
} } while (0)

static TestWorld w;
static StreamEffects s;

static void fresh(void)
{
    world_init(&w);
    s = (StreamEffects){0};
    CHECK(stream_bind(&s, &w.host));
    CHECK(!s.remote && s.phase == FX_IDLE && s.supported == FX_TIMED_MASK);
}

static bool start(StreamId id, uint64_t now)
{
    return stream_run(&s, id, now, world_plane, &w);
}

static bool timed(StreamId id, uint64_t now, uint32_t ms)
{
    return stream_run_timed(&s, id, now, ms, world_plane, &w);
}

static unsigned pin_draws;

static uint32_t draw_pin(uint32_t bound)
{
    static const uint32_t draws[] = {0, 0, 899999};
    CHECK(bound == 900000 && pin_draws < sizeof(draws) / sizeof(draws[0]));
    return draws[pin_draws++];
}

static void pairing(void)
{
    fresh();
    const char empty[sizeof(s.pairing_pin)] = {0};
    CHECK(!memcmp(s.pairing_pin, empty, sizeof(empty)));
    s.pin_uniform = draw_pin;
    CHECK(stream_set_remote(&s, true, 1) && !strcmp(s.pairing_pin, "100000"));
    CHECK(stream_set_remote(&s, true, 2) && pin_draws == 1 && !strcmp(s.pairing_pin, "100000"));
    CHECK(stream_set_remote(&s, false, 3) && !memcmp(s.pairing_pin, empty, sizeof(empty)));
    // A repeated draw must not revive the previous pairing, even within a single tick.
    CHECK(stream_set_remote(&s, true, 3) && pin_draws == 3 && !strcmp(s.pairing_pin, "999999"));
    CHECK(stream_set_remote(&s, false, 4) && !memcmp(s.pairing_pin, empty, sizeof(empty)));

    fresh();
    char previous[sizeof(s.pairing_pin)] = "";
    for (unsigned i = 0; i < 32; ++i) {
        CHECK(stream_set_remote(&s, true, i));
        CHECK(strlen(s.pairing_pin) == 6 && strspn(s.pairing_pin, "0123456789") == 6);
        CHECK(s.pairing_pin[0] != '0' && strcmp(s.pairing_pin, previous));
        memcpy(previous, s.pairing_pin, sizeof(previous));
        CHECK(stream_set_remote(&s, false, i) && !memcmp(s.pairing_pin, empty, sizeof(empty)));
    }
}

static void discovery(void)
{
    char json[1024];
    fresh();
    CHECK(stream_bind(&s, NULL) && !s.supported);
    CHECK(!start(FX_DOG, 0) && !start(FX_CLEAR, 0) && !start(FX_NONE, 0));
    CHECK(!start(FX_COUNT, 0) && !start((StreamId)-1, 0));
    CHECK(!stream_run(&s, FX_PLANE, 0, NULL, NULL));
    CHECK(start(FX_PLANE, 0) && w.planes == 1 && !start(FX_PLANE, 29999));
    CHECK(stream_bind(&s, &w.host) && !start(FX_HURRICANE, 999));
    CHECK(start(FX_PLANE, 30000) && w.planes == 2);

    fresh();
    w.host.player = NULL;
    CHECK(stream_bind(&s, &w.host) && !s.supported);
    fresh();
    w.host.set_weather = NULL;
    w.host.water = NULL;
    w.host.prepare = NULL;
    CHECK(stream_bind(&s, &w.host));
    CHECK(s.supported == (FX_BIT(FX_METEORS) | FX_BIT(FX_VORTEX)));
    w.host.release_motion = NULL;
    CHECK(stream_bind(&s, &w.host) && !s.supported);
    CHECK(!start(FX_METEORS, 0) && !start(FX_DOG, 0) && !start(FX_WATER, 0));

    fresh();
    w.host.release_models = NULL;
    w.host.set_water = NULL;
    w.host.vehicles = NULL;
    w.host.nearest = NULL;
    CHECK(stream_bind(&s, &w.host) && s.supported == FX_BIT(FX_HURRICANE));
    CHECK(!stream_request(&s, "hurricane", 0, world_plane, &w, json, sizeof(json)));
    CHECK(stream_set_remote(&s, true, 1) && !stream_bind(&s, NULL));
    CHECK(stream_request(&s, "", 2, world_plane, &w, json, sizeof(json)));
    CHECK(strstr(json, "Furacão") && strstr(json, "plane") && strstr(json, "clear") &&
          !strstr(json, "water") && !strstr(json, "meteor") && !strstr(json, "dog"));
    CHECK(!stream_request(&s, "hurricane", 3, world_plane, &w, json, 10) && !w.weather_writes);
    CHECK(!stream_request(&s, "water", 3, world_plane, &w, json, sizeof(json)));
    CHECK(stream_request(&s, "hurricane", 4, world_plane, &w, json, sizeof(json)));
    stream_tick(&s, 5);
    CHECK(stream_set_remote(&s, false, 10) && !s.remote && s.phase == FX_RESTORING);
    CHECK(!stream_set_remote(&s, true, 11) && !stream_bind(&s, NULL));
    CHECK(!s.remote && !s.pairing_pin[0]);
    CHECK(!start(FX_PLANE, 30000));
    CHECK(stream_status_json(&s, json, 224) && strstr(json, "\"unconfirmed\":true"));
    stream_tick(&s, 510);
    CHECK(!s.active && world_restored(&w));
    fresh();
    CHECK(start(FX_HURRICANE, 0));
    stream_tick(&s, 5);
    CHECK(stream_set_remote(&s, true, 6));
    s.allow_remote_props = s.allow_remote_teleports = true;
    CHECK(stream_set_remote(&s, false, 7));
    CHECK(!s.remote && !s.allow_remote_props && !s.allow_remote_teleports && !s.remote_scene);
    CHECK(s.active == FX_HURRICANE && s.phase == FX_RUNNING && w.weather_writes == 1);
    CHECK(!stream_request(&s, "clear", 8, world_plane, &w, json, sizeof(json)));
    CHECK(start(FX_CLEAR, 9) && s.phase == FX_RESTORING);
    stream_tick(&s, 510);
    CHECK(!s.active && world_restored(&w));
    fresh();
    w.unavailable = true;
    for (int id = 1; id < FX_CLEAR; ++id)
        if (id != FX_PLANE) CHECK(!start((StreamId)id, 100));
    CHECK(!w.weather_writes && !w.moves && !w.preparations && !w.water_writes);
}

static void hurricane(void)
{
    fresh();
    w.next = 2;
    CHECK(!start(FX_HURRICANE, 0));
    w.current = 2;
    CHECK(!start(FX_HURRICANE, 0));
    w.current = w.next = 1;
    CHECK(start(FX_HURRICANE, 100) && s.phase == FX_STARTING && w.current == 2);
    CHECK(!stream_bind(&s, NULL));
    stream_tick(&s, 101);
    CHECK(s.phase == FX_RUNNING && s.seconds == 15);
    CHECK(!start(FX_VORTEX, 2500) && !start(FX_PLANE, 2500) && !start(FX_HURRICANE, 2500));
    stream_tick(&s, 15100);
    CHECK(s.seconds == 1 && w.weather_writes == 1);
    stream_tick(&s, 15101);
    CHECK(s.active == FX_HURRICANE && !s.seconds && w.current == 1 && w.weather_writes == 2);
    CHECK(!start(FX_CLEAR, 15102));
    stream_tick(&s, 15601);
    CHECK(!s.active && world_restored(&w));
    CHECK(start(FX_HURRICANE, 16000));
    stream_tick(&s, 16001);
    w.current = w.next = 3;
    stream_tick(&s, 16100);
    CHECK(!s.active && w.current == 3 && w.weather_writes == 3);
    CHECK(!start(FX_PLANE, 16999) && start(FX_PLANE, 17000));

    fresh();
    w.ignore_weather = true;
    CHECK(start(FX_HURRICANE, 0));
    stream_tick(&s, 1499);
    CHECK(s.phase == FX_STARTING);
    stream_tick(&s, 1500);
    CHECK(!s.active && world_restored(&w));
    CHECK(start(FX_HURRICANE, 1600) && start(FX_CLEAR, 1601));
    CHECK(s.phase == FX_RESTORING);
    w.ignore_weather = false;
    w.current = w.next = 2;
    stream_tick(&s, 2200);
    stream_tick(&s, 3100);
    CHECK(!s.active && world_restored(&w));
}

static void flood(void)
{
    fresh();
    w.player.dry = false;
    CHECK(!start(FX_WATER, 0));
    w.player.dry = true;
    w.shore_x = 19;
    CHECK(!start(FX_WATER, 0) && w.reads == 9);
    w.shore_x = 0;
    w.height = 5;
    CHECK(!start(FX_WATER, 1));
    w.height = NAN;
    CHECK(!start(FX_WATER, 2) && !w.water_writes);
    w.height = 0.03f;
    w.shore_x = 8;
    CHECK(start(FX_WATER, 100) && w.last_sample.x == 8 && w.water_writes == 1);
    w.player.position.x = -50;
    stream_tick(&s, 110);
    CHECK(s.seconds == 10 && s.phase == FX_RUNNING);
    stream_tick(&s, 10109);
    CHECK(s.seconds == 1 && w.height > 2 && w.last_sample.x == 8);
    stream_tick(&s, 10110);
    CHECK(!s.seconds && w.height == 0.03f && w.water_writes == 2);
    stream_tick(&s, 10610);
    CHECK(!s.active);

    fresh();
    w.ignore_water = true;
    CHECK(start(FX_WATER, 0) && start(FX_CLEAR, 1));
    stream_tick(&s, 501);
    CHECK(s.active && !s.seconds);
    w.height = 2;
    w.ignore_water = false;
    stream_tick(&s, 1001);
    stream_tick(&s, 1501);
    CHECK(!s.active && world_restored(&w) && w.water_writes == 2);

    fresh();
    CHECK(start(FX_WATER, 0));
    stream_tick(&s, 10);
    w.no_water = true;
    stream_tick(&s, 30);
    CHECK(s.phase == FX_RESTORING && w.water_writes == 1);
    stream_tick(&s, 600);
    CHECK(s.active && !start(FX_DOG, 1000));
    w.no_water = false;
    w.unavailable = true;
    stream_tick(&s, 1100);
    stream_tick(&s, 1600);
    CHECK(!s.active && world_restored(&w));

    fresh();
    CHECK(start(FX_WATER, 0));
    stream_tick(&s, 20);
    w.ignore_water = true;
    CHECK(start(FX_CLEAR, 30));
    for (unsigned t = 30; t < 9000; t += 10) stream_tick(&s, t);
    CHECK(s.phase == FX_RESTORING && w.water_writes == 4 && !start(FX_PLANE, 9100));
    w.height = 0;
    stream_tick(&s, 9500);
    CHECK(!s.active && world_restored(&w));
}

static void dog(void)
{
    fresh();
    w.player.on_foot = false;
    CHECK(!start(FX_DOG, 0) && !start(FX_METEORS, 0));
    w.player.on_foot = true;
    w.unloaded = true;
    CHECK(start(FX_DOG, 0) && s.seconds == 5);
    stream_tick(&s, 100);
    stream_tick(&s, 5000);
    CHECK(world_restored(&w) && !w.model_writes && w.releases == 1 && !s.active);
    w.unloaded = false;
    CHECK(start(FX_DOG, 6000));
    stream_tick(&s, 6010);
    CHECK(w.avatar.model == w.host.dog.model && s.phase == FX_STARTING);
    stream_tick(&s, 6020);
    CHECK(s.phase == FX_RUNNING && s.seconds == 12);
    stream_tick(&s, 18019);
    CHECK(s.seconds == 1 && w.model_writes == 1);
    w.player.dry = false;
    stream_tick(&s, 18020);
    CHECK(!s.seconds && s.active == FX_DOG && !start(FX_HURRICANE, 18100));
    w.player.dry = true;
    w.unloaded = true;
    stream_tick(&s, 18520);
    CHECK(w.model_writes == 1);
    w.unloaded = false;
    stream_tick(&s, 19020);
    stream_tick(&s, 19520);
    CHECK(!s.active && w.model_writes == 2 && w.releases == 2 && world_restored(&w));

    fresh();
    w.ignore_model = true;
    CHECK(start(FX_DOG, 0));
    stream_tick(&s, 1);
    CHECK(start(FX_CLEAR, 10) && s.active == FX_DOG && s.phase == FX_RESTORING);
    w.ignore_model = false;
    w.avatar = w.host.dog;
    stream_tick(&s, 510);
    stream_tick(&s, 1010);
    stream_tick(&s, 1510);
    CHECK(!s.active && world_restored(&w));
    CHECK(start(FX_DOG, 2000));
    stream_tick(&s, 2010);
    stream_tick(&s, 2020);
    ++w.player.actor;
    stream_tick(&s, 2100);
    CHECK(s.active && !s.seconds && w.model_writes == 3);
    --w.player.actor;
    w.avatar.model = 999;
    stream_tick(&s, 2600);
    CHECK(!s.active && w.avatar.model == 999 && w.model_writes == 3);

    // Finishing model preparation at the last moment still leaves a whole
    // application window. A clear cannot release the original model early.
    fresh();
    w.unloaded = true;
    CHECK(start(FX_DOG, 0));
    stream_tick(&s, 4998);
    w.unloaded = false;
    w.ignore_model = true;
    stream_tick(&s, 4999);
    CHECK(start(FX_CLEAR, 5000));
    stream_tick(&s, 5500);
    CHECK(s.phase == FX_RESTORING && !w.releases);
    w.avatar = w.host.dog;
    w.ignore_model = false;
    stream_tick(&s, 6000);
    stream_tick(&s, 6500);
    CHECK(!s.active && world_restored(&w));
}

static void traffic(StreamId id)
{
    fresh();
    // Check visuals independently from car control.
    SceneTraffic t = {0};
    CHECK(traffic_begin(&t, &w.host, &w.player));
    CHECK(t.strength == 1.0f && t.radius == 26.0f);
    traffic_draw(&t, &w.host, id, 0.3f);
    CHECK(w.lights >= 8 && w.moves == 0);
    unsigned previous = w.lights;
    CHECK(traffic_step(&t, &w.host, &w.player, id, 0.5f, 7.5f));
    CHECK(w.moves == 6 && w.lights == previous);
    CHECK(traffic_step(&t, &w.host, &w.player, id, 31.0f, -1.0f));
    CHECK(!w.velocities[4].x && !w.velocities[4].y && !w.velocities[4].z);
    traffic_end(&t, &w.host);
    CHECK(world_restored(&w));

    fresh();
    w.player.forward.x = NAN;
    CHECK(!start(id, 0));
    w.player.forward.x = 1;
    for (unsigned i = 4; i < TEST_CARS; ++i) w.cars[i].speed = 30;
    CHECK(!start(id, 0) && !w.moves);
    fresh();
    CHECK(start(id, 0) && s.seconds == 8);
    stream_tick(&s, 100);
    CHECK(w.moves == 6 && w.lights >= 8 && w.max_continuous == 6);
    for (int i = 0; i < 4; ++i) CHECK(!w.controlled[i]);
    unsigned lights = w.lights;
    stream_tick(&s, 110);
    CHECK(w.moves == 6 && w.lights == lights);
    w.cars[4].occupied_by_player = true;
    stream_tick(&s, 116);
    CHECK(!w.controlled[4] && w.moves == 11 && w.released == 1);
    for (unsigned ms = 120; ms < 8000; ms += 10) {
        world_advance(&w, 0.01f);
        stream_tick(&s, ms);
    }
    CHECK(w.peak_speed > 1 && w.peak_speed < 22 && w.searches == 1);
    stream_tick(&s, 8000);
    CHECK(!s.active && w.released == 6 && world_restored(&w));
    unsigned moves = w.moves;
    stream_tick(&s, 10000);
    CHECK(w.moves == moves);

    fresh();
    w.host.vehicles = NULL;
    CHECK(stream_bind(&s, &w.host) && start(id, 0));
    stream_tick(&s, 100);
    CHECK(w.searches == 9 && w.moves && w.moves <= 6);
    w.player.position.x = 11;
    stream_tick(&s, 200);
    CHECK(!s.active && w.searches == 9 && world_restored(&w));

    fresh();
    w.deny_motion = true;
    CHECK(start(id, 0));
    stream_tick(&s, 100);
    CHECK(!s.active && world_restored(&w) && !w.moves && !w.lights);
}

static void long_scenes(uint32_t ms)
{
    fresh();
    CHECK(timed(FX_HURRICANE, 100, ms) && s.phase == FX_STARTING);
    stream_tick(&s, 200);
    CHECK(s.phase == FX_RUNNING && s.seconds == ms / 1000 && s.scene.deadline == 200 + ms);
    stream_tick(&s, 15200);
    CHECK(w.current == w.host.storm && s.seconds == ms / 1000 - 15);
    stream_tick(&s, 200 + ms - 1);
    CHECK(w.weather_writes == 1 && s.seconds == 1 && s.phase == FX_RUNNING);
    stream_tick(&s, 200 + ms);
    CHECK(s.phase == FX_RESTORING && w.weather_writes == 2 && w.current == 1);
    stream_tick(&s, 700 + ms);
    CHECK(s.phase == FX_IDLE && world_restored(&w));

    fresh();
    CHECK(timed(FX_VORTEX, 100, ms) && s.scene.deadline == 100 + ms);
    for (unsigned elapsed = 20; elapsed < ms; elapsed += 20) {
        world_advance(&w, 0.02f);
        stream_tick(&s, 100 + elapsed);
        if (elapsed == 200 || elapsed == 15000 || elapsed == 29000 || elapsed >= ms - 1000) {
            CHECK(s.phase == FX_RUNNING && w.controlled[4] && w.moves == SCENE_CARS * (elapsed / 20));
            // Signed tangential speed detects reversed motion even if the host accepts it.
            ScenePoint pos = w.cars[4].position, v = w.velocities[4];
            float dx = s.scene.initial.traffic.center.x - pos.x;
            float dy = s.scene.initial.traffic.center.y - pos.y;
            float tangent = (dx * v.y - dy * v.x) / hypotf(dx, dy);
            float expected = elapsed == 200 ? 3.2f : elapsed <= ms - 1000 ? 8.0f : 8.0f * (ms - elapsed) / 1000;
            CHECK(tangent > 0 && fabsf(tangent - expected) < 0.001f && isfinite(v.z));
        }
    }
    stream_tick(&s, 100 + ms);
    CHECK(!s.active && w.searches == 1 && w.released == SCENE_CARS && world_restored(&w));

    fresh();
    CHECK(timed(FX_METEORS, 0, ms));
    stream_tick(&s, 15000);
    CHECK(w.controlled[4] && w.velocities[4].z >= 6.5f && w.velocities[4].z <= 9.5f);
    stream_tick(&s, ms - 1000);
    CHECK(w.velocities[4].z >= 6.5f && w.velocities[4].z <= 9.5f);
    stream_tick(&s, ms - 500);
    CHECK(w.velocities[4].z >= 3.25f && w.velocities[4].z <= 4.75f);
    stream_tick(&s, ms);
    CHECK(!s.active && world_restored(&w));
}

static void duration_limits(void)
{
    fresh();
    CHECK(timed(FX_VORTEX, 0, 1) && s.scene.deadline == 2000 && s.seconds == 2);
    CHECK(timed(FX_VORTEX, 100, 1) && s.scene.deadline == 3000 && s.seconds == 3);
    CHECK(!timed(FX_VORTEX, 3000, 5000));
    stream_tick(&s, 3000);
    CHECK(!s.active && world_restored(&w));

    fresh();
    CHECK(timed(FX_VORTEX, 0, UINT32_MAX) && s.seconds == 300 && s.scene.deadline == 300000);
    stream_tick(&s, 15000);
    CHECK(timed(FX_VORTEX, 15000, UINT32_MAX) && s.scene.deadline == 420000 && s.seconds == 405);
    CHECK(timed(FX_VORTEX, 15000, 120000) && s.seconds == 525);
    CHECK(timed(FX_VORTEX, 15000, 120000) && s.seconds == 600);
    CHECK(timed(FX_VORTEX, 15000, 1000) && s.seconds == 600 && s.scene.deadline == 615000);
    stream_tick(&s, 614500);
    CHECK(w.searches == 1 && w.controlled[4] && w.velocities[4].y == 4.0f);
    stream_tick(&s, 615000);
    CHECK(!s.active && world_restored(&w));

    fresh();
    CHECK(timed(FX_HURRICANE, 0, 0));
    CHECK(timed(FX_HURRICANE, 10, 5000) && s.scene.duration_override_ms == 20000);
    for (int i = 0; i < 5; ++i) CHECK(timed(FX_HURRICANE, 20, UINT32_MAX));
    CHECK(s.phase == FX_STARTING && s.scene.deadline == 1500 && s.scene.duration_override_ms == 600000);
    stream_tick(&s, 100);
    CHECK(s.seconds == 600 && s.scene.deadline == 600100 && w.weather_writes == 1);
    stream_tick(&s, 600100);
    stream_tick(&s, 600600);
    CHECK(!s.active && world_restored(&w));
}

static void vortex_options(void)
{
    StreamTriggerReq req;
    CHECK(stream_trigger_parse("{\"action\":\"vortex\"}", &req));
    CHECK(req.param_strength == 1.0f && req.param_radius == 26.0f);
    CHECK(stream_trigger_parse("{\"action\":\"vortex\",\"params\":{\"strength\":0,\"radius\":0}}", &req));
    CHECK(req.param_strength == 1.0f && req.param_radius == 26.0f);
    CHECK(stream_trigger_parse("{\"params\":{\"strength\":1.75,\"radius\":4.25e1},\"action\":\"vortex\"}", &req));
    CHECK(req.param_strength == 1.75f && req.param_radius == 42.5f);
    CHECK(stream_trigger_parse("{\"action\":\"vortex\",\"params\":{\"strength\":0.1,\"radius\":-5}}", &req));
    CHECK(req.param_strength == 0.25f && req.param_radius == 10.0f);
    CHECK(stream_trigger_parse("{\"action\":\"vortex\",\"params\":{\"strength\":5,\"radius\":100}}", &req));
    CHECK(req.param_strength == 3.0f && req.param_radius == 80.0f);
    CHECK(!stream_trigger_parse("{\"action\":\"vortex\",\"params\":{\"strength\":1e99}}", &req));
    CHECK(!stream_trigger_parse("{\"action\":\"vortex\",\"params\":{\"radius\":-1e99}}", &req));
    CHECK(!stream_trigger_parse("{\"action\":\"vortex\",\"params\":{\"strength\":\"3\"}}", &req));
    CHECK(!stream_trigger_parse("{\"action\":\"vortex\",\"params\":{\"radius\":null}}", &req));

    fresh();
    w.cars[4].position.x = 23;
    SceneTraffic t = {0};
    CHECK(traffic_begin(&t, &w.host, &w.player));
    CHECK(traffic_step(&t, &w.host, &w.player, FX_VORTEX, 1, 7));
    ScenePoint base = w.velocities[4];
    CHECK(base.x < 0 && base.y < 0 && base.z > 0);
    traffic_end(&t, &w.host);
    t = (SceneTraffic){.strength = 2};
    CHECK(traffic_begin(&t, &w.host, &w.player) && t.radius == 26);
    CHECK(traffic_step(&t, &w.host, &w.player, FX_VORTEX, 1, 7));
    ScenePoint strong = w.velocities[4];
    CHECK(strong.x == 2 * base.x && strong.y == 2 * base.y && strong.z == 2 * base.z);
    traffic_end(&t, &w.host);

    fresh();
    for (unsigned i = 0; i < TEST_CARS; ++i) w.cars[i].position.x = 200;
    w.cars[4].position.x = 95; // Exactly 80 m from the center.
    CHECK(!start(FX_VORTEX, 0));
    CHECK(stream_set_remote(&s, true, 0));
    StreamTriggerOps ops = {0};
    char out[128];
    CHECK(stream_trigger_dispatch(&s, &ops, 0, NULL, NULL,
        "{\"action\":\"vortex\",\"params\":{\"strength\":3,\"radius\":80}}", out, sizeof(out)));
    CHECK(s.seconds == 8 && s.remote_scene && s.scene.initial.traffic.count == 1);
    stream_tick(&s, 1000);
    ScenePoint v = w.velocities[4];
    CHECK(v.x < 0 && v.y < 0 && v.z > 0 && fabsf(hypotf(hypotf(v.x, v.y), v.z) - 50.0f) < 0.001f);
    CHECK(stream_trigger_dispatch(&s, &ops, 1000, NULL, NULL,
        "{\"action\":\"vortex\",\"durationMs\":30000}", out, sizeof(out)));
    CHECK(s.scene.initial.traffic.strength == 3 && s.scene.initial.traffic.radius == 80 && s.seconds == 37);
    w.cars[4].grounded = false;
    w.cars[4].speed = 50;
    w.cars[4].position.x = 155;
    stream_tick(&s, 15000);
    CHECK(w.controlled[4] && w.velocities[4].x < 0 && w.searches == 2);
    w.cars[4].position.x += 0.1f;
    stream_tick(&s, 15020);
    CHECK(!s.active && world_restored(&w));
}

typedef struct {
    bool enabled;
    unsigned toggles, shows, toasts, outfits;
    char text[128];
    int size;
    uint32_t pos;
    float sec;
} OverlayMock;

static bool show(void *ctx, const StreamOverlayBanner *b)
{
    OverlayMock *m = ctx;
    if (!m->enabled) return false;
    ++m->shows;
    snprintf(m->text, sizeof(m->text), "%s", b->text);
    m->size = b->font_size;
    m->pos = b->pos;
    m->sec = b->duration_sec;
    return true;
}

static bool toggle(void *ctx, bool enabled)
{
    OverlayMock *m = ctx;
    ++m->toggles;
    m->enabled = enabled;
    return true;
}

static bool toast(void *ctx, const char *text, float sec)
{
    OverlayMock *m = ctx;
    ++m->toasts;
    snprintf(m->text, sizeof(m->text), "%s", text);
    m->sec = sec;
    return true;
}

static bool outfit(void *ctx, StreamPower id, uint32_t ms, uint32_t value)
{
    CHECK(id == SP_RANDOM_OUTFIT && !ms && !value);
    ++((OverlayMock *)ctx)->outfits;
    return true;
}

static void overlays(void)
{
    fresh();
    CHECK(stream_set_remote(&s, true, 0));
    OverlayMock m = {.enabled = true};
    StreamTriggerOps ops = {.ctx = &m, .hud_overlay_show = show, .hud_overlay_toggle = toggle,
                            .hud_toast = toast, .power = outfit};
    char out[256], catalog[16384], body[256];
    CHECK(stream_trigger_catalog_json(&s, true, catalog, sizeof(catalog)));
    CHECK(strstr(catalog, "\"id\":\"hud_overlay\"") && strstr(catalog, "\"id\":\"shoutout\""));
    CHECK(stream_trigger_catalog_json(&s, false, catalog, sizeof(catalog)));
    CHECK(!strstr(catalog, "\"hud_overlay\"") && !strstr(catalog, "\"shoutout\""));
    StreamTriggerReq req;
    CHECK(stream_trigger_parse("{\"action\":\"shoutout\",\"params\":{\"text\":\"line\\ntwo\"},"
                               "\"sender\":\"A\\nB\",\"overlay\":{\"text\":\"first\\nsecond\","
                               "\"fontSize\":42.5,\"size\":\"small\",\"position\":\"BoTToM Left\"}}", &req));
    CHECK(!strcmp(req.param_text, "line two") && !strcmp(req.sender, "A B"));
    CHECK(!strcmp(req.overlay_text, "first\nsecond") && req.overlay_font_size == 43);
    CHECK(req.overlay_pos == HUD_POS_BOTTOM_LEFT);
    const char *const names[] = {"Top", "CENTER", "Bottom", "top-left", "Top Right", "Bottom Left",
                                 "BOTTOM-RIGHT", "top-center", "bottom-center"};
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        snprintf(body, sizeof(body), "{\"action\":\"shoutout\",\"overlay\":{\"position\":\"%s\"}}", names[i]);
        CHECK(stream_trigger_parse(body, &req));
        CHECK(req.overlay_pos == (i < HUD_POS_COUNT ? i : i == HUD_POS_COUNT ? HUD_POS_TOP : HUD_POS_BOTTOM));
        CHECK(req.overlay_font_size == 32);
    }
#define SEND(json) stream_trigger_dispatch(&s, &ops, 1000, world_plane, &w, json, out, sizeof(out))
    CHECK(SEND("{\"action\":\"RaNdOm_ClOtHeS\",\"sender\":\"Zoë\",\"overlay\":{\"enabled\":true,"
               "\"text\":\"Hi\\nZoë\",\"fontSize\":48,\"position\":\"Top Right\",\"duration\":3.5}}"));
    CHECK(m.outfits == 1 && m.shows == 1 && !m.toasts && m.size == 48 && m.pos == HUD_POS_TOP_RIGHT);
    CHECK(!strcmp(m.text, "Hi\nZoë") && m.sec == 3.5f);
    CHECK(SEND("{\"action\":\"shoutout\",\"value\":\"value\",\"params\":{\"text\":\"param\"},"
               "\"overlay\":{\"enabled\":true,\"text\":\"overlay\",\"size\":\"Small\"}}"));
    CHECK(m.shows == 2 && m.size == 24 && m.pos == HUD_POS_TOP && !strcmp(m.text, "overlay"));
    CHECK(SEND("{\"action\":\"overlay_banner\",\"value\":\"value\",\"params\":{\"text\":\"param\"},"
               "\"durationMs\":6500,\"overlay\":{\"size\":\"Medium\"}}"));
    CHECK(m.shows == 3 && m.size == 36 && m.sec == 6.5f && !strcmp(m.text, "param"));
    CHECK(SEND("{\"action\":\"SHOUTOUT\",\"value\":\"value\",\"overlay\":{\"size\":\"LARGE\"}}"));
    CHECK(m.shows == 4 && m.size == 52 && !strcmp(m.text, "value"));
    CHECK(SEND("{\"action\":\"shoutout\",\"sender\":\"Max\"}"));
    CHECK(m.shows == 5 && !strcmp(m.text, "Max followed!"));
    CHECK(SEND("{\"action\":\"shoutout\"}"));
    CHECK(m.shows == 6 && m.size == 32 && m.sec == 4 && !strcmp(m.text, "Shoutout!"));
    CHECK(SEND("{\"action\":\"shoutout\",\"phase\":\"end\",\"overlay\":{\"enabled\":true}}"));
    CHECK(SEND("{\"action\":\"random_clothes\",\"phase\":\"end\",\"overlay\":{\"enabled\":true}}"));
    CHECK(SEND("{\"action\":\"toast\",\"value\":\"Hi\",\"overlay\":{\"enabled\":true}}"));
    CHECK(m.shows == 6 && m.toasts == 1 && m.outfits == 1);
    CHECK(!SEND("{\"action\":\"hud_overlay\",\"value\":\"maybe\"}"));
    CHECK(SEND("{\"action\":\"hud_overlay\",\"params\":{\"enabled\":false}}"));
    CHECK(!m.enabled && m.toggles == 1);
    CHECK(!SEND("{\"action\":\"shoutout\",\"value\":\"blocked\"}"));
    CHECK(SEND("{\"action\":\"random_outfit\",\"overlay\":{\"enabled\":true}}"));
    CHECK(m.outfits == 2 && m.shows == 6 && m.toasts == 1);
    CHECK(SEND("{\"action\":\"in_game_overlay\",\"value\":\"ON\"}"));
    CHECK(m.enabled && m.toggles == 2);
    CHECK(SEND("{\"action\":\"hud_overlay\",\"value\":\"off\"}"));
    CHECK(!m.enabled && m.toggles == 3);
    ops.hud_overlay_show = NULL;
    CHECK(SEND("{\"action\":\"overlay_banner\",\"value\":\"fallback\"}"));
    CHECK(m.toasts == 2 && !strcmp(m.text, "fallback"));
    CHECK(SEND("{\"action\":\"random_clothes\",\"sender\":\"Mia\",\"overlay\":{\"enabled\":true}}"));
    CHECK(m.toasts == 3 && m.outfits == 3 && !strcmp(m.text, "Mia: random_clothes"));
    CHECK(!SEND("{\"action\":\"unknown\",\"overlay\":{\"enabled\":true}}"));
    CHECK(m.toasts == 3 && m.shows == 6);
#undef SEND
}

int main(void)
{
    pairing();
    discovery();
    overlays();
    hurricane();
    flood();
    dog();
    traffic(FX_METEORS);
    traffic(FX_VORTEX);
    long_scenes(30000);
    long_scenes(300000);
    duration_limits();
    vortex_options();
    printf("test_stream: PASS (%u checks, local timing, discovery, overlays, cancellation, restoration, traffic)\n", checks);
    return 0;
}
