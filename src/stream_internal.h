#ifndef STREAM_INTERNAL_H
#define STREAM_INTERNAL_H
#include "stream_effects.h"

bool scene_begin(StreamEffects *s, StreamId id, uint64_t now, SceneAvatar target);
void scene_finish(StreamEffects *s, uint64_t now);
bool traffic_begin(SceneTraffic *traffic, const StreamWorld *world, const ScenePlayer *player);
bool traffic_step(SceneTraffic *traffic, const StreamWorld *world, const ScenePlayer *player,
                  StreamId id, float seconds);
void traffic_draw(const SceneTraffic *traffic, const StreamWorld *world, StreamId id, float seconds);
void traffic_end(SceneTraffic *traffic, const StreamWorld *world);

#endif
