#ifndef STREAM_INTERNAL_H
#define STREAM_INTERNAL_H
#include "stream_effects.h"

typedef struct {
    uint32_t duration_ms;
    float strength, radius;
} SceneOptions;

bool stream_run_with_options(StreamEffects *s, StreamId id, uint64_t now, SceneOptions options,
                             StreamPlaneFn plane, void *ctx);
bool scene_begin(StreamEffects *s, StreamId id, uint64_t now, SceneAvatar target, SceneOptions options);
uint32_t scene_duration_ms(const StreamEffects *s);
void scene_finish(StreamEffects *s, uint64_t now);
float vortex_strength(float value);
float vortex_radius(float value);
bool traffic_begin(SceneTraffic *traffic, const StreamWorld *world, const ScenePlayer *player);
bool traffic_step(SceneTraffic *traffic, const StreamWorld *world, const ScenePlayer *player,
                  StreamId id, float seconds, float remaining);
void traffic_draw(const SceneTraffic *traffic, const StreamWorld *world, StreamId id, float seconds);
void traffic_end(SceneTraffic *traffic, const StreamWorld *world);

#endif
