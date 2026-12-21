#ifndef STREAM_EFFECTS_H
#define STREAM_EFFECTS_H

#include "stream_scene.h"

#ifdef __cplusplus
extern "C" {
#endif

// Keep the established action IDs and mask values for desktop clients.
typedef enum {
    FX_NONE, FX_HURRICANE, FX_METEORS, FX_VORTEX, FX_PLANE, FX_WATER, FX_DOG, FX_CLEAR, FX_COUNT
} StreamId;
#define FX_BIT(id) (1u << (unsigned)(id))
#define FX_TIMED_MASK (FX_BIT(FX_HURRICANE) | FX_BIT(FX_METEORS) | FX_BIT(FX_VORTEX) | FX_BIT(FX_WATER) | FX_BIT(FX_DOG))
enum { FX_PLANE_ID = 242 };

typedef struct {
    const char *id;
    const char *label;
    const char *pt;
} StreamLabel;
extern const StreamLabel stream_labels[FX_COUNT];

typedef enum { FX_IDLE, FX_STARTING, FX_RUNNING, FX_RESTORING } StreamPhase;

typedef struct {
    bool remote, remote_scene;
    bool allow_remote_props, allow_remote_teleports;
    char pairing_pin[8]; // Empty unless remote access is enabled.
    uint16_t last_pin_prefix;
#ifndef __PROSPERO__
    uint32_t (*pin_uniform)(uint32_t bound); // Optional deterministic draws for host tests.
#endif
    uint32_t supported;
    StreamId active;
    StreamPhase phase;
    unsigned seconds;
    uint64_t next_request_ms;
    uint64_t next_plane_ms;
    const StreamWorld *world;
    StreamScene scene;
} StreamEffects;

typedef bool (*StreamPlaneFn)(void *ctx);
// A zero-initialized menu has the vehicle queue only. The host must outlive the
// binding. Never replace it during a session with access enabled or work pending.
bool stream_bind(StreamEffects *s, const StreamWorld *world);
void stream_tick(StreamEffects *s, uint64_t now);
bool stream_run(StreamEffects *s, StreamId id, uint64_t now, StreamPlaneFn plane, void *ctx);
bool stream_run_timed(StreamEffects *s, StreamId id, uint64_t now, uint32_t duration_ms,
                      StreamPlaneFn plane, void *ctx);
bool stream_start_avatar(StreamEffects *s, SceneAvatar target, uint64_t now, uint32_t ms);
bool stream_restore_avatar(StreamEffects *s, uint64_t now);
bool stream_set_remote(StreamEffects *s, bool enabled, uint64_t now);
size_t stream_request(StreamEffects *s, const char *id, uint64_t now, StreamPlaneFn plane,
                      void *ctx, char *out, size_t cap);
bool stream_available(const StreamEffects *s, StreamId id);
size_t stream_catalog(const StreamEffects *s, char *out, size_t cap);
StreamId stream_find(const char *id);
size_t stream_status_json(const StreamEffects *s, char *out, size_t cap);

#ifdef __cplusplus
}
#endif
#endif
