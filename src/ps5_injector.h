#ifndef PS5_INJECTOR_H
#define PS5_INJECTOR_H

#include "addons.h"
#include "cave_ipc.h"
#include "player_stats.h"
#include "phone_home.h"
#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

typedef struct {
    pid_t pid;
    uint64_t eboot_base;
    uint64_t cave_addr;
    uint64_t shared_addr;
    uint64_t ui_block_addr;
    uint64_t stream_block_addr;
    uint64_t orig_pad_read_state;
    uint64_t orig_on_acquire;
    uint64_t cr3;
    uint64_t dmap;
    PhoneUiOwner ui_owner;
    bool script_hook_installed;
    bool is_mmap_cave;
    bool attached;
    char last_error[160];
} Ps5GameSession;

// Reversible in-RAM 61-vanilla-cheat unlock cache (opt-in from Settings menu).
typedef struct {
    bool located;
    bool active;
    uint64_t ids_va;
    uint64_t states_va;
    uint32_t table_count;
    uint32_t entry_count;     // number of matched cheat indices (<= 62)
    uint32_t hashes[64];      // recheck table identity before every batch
    uint32_t indices[64];
    uint64_t changed;         // only undo bits we set ourselves
    bool restore_pending;
} CheatUnlockCache;

// Caller locates the table. This part also runs against a fake game image on the host.
bool ps5_update_unlock_states(const PlayerStatsMem *mem, CheatUnlockCache *cache, bool enable);

// Pure helper: finds an aligned run of zero bytes of length >= need_bytes
// with margin_bytes of leading/trailing zeroes inside buf[0..buf_len).
size_t ps5_find_zero_gap(const uint8_t *buf, size_t buf_len,
                         size_t need_bytes, size_t align, size_t margin_bytes);

// Pure helper: strictly validates a candidate (ids[], states[]) pair against the
// 61 vanilla cheat unlock hashes + STORY sentinel before any RAM write occurs.
bool ps5_validate_unlock_states(const uint32_t *ids,
                                const uint8_t *states,
                                size_t count,
                                const uint32_t *targets,
                                size_t target_count,
                                uint32_t story_hash,
                                uint32_t *out_indices,
                                uint32_t *out_entry_count);

bool ps5_cave_layout_valid(uint64_t cave, size_t size, uint64_t shared, bool is_private);
bool ps5_script_needs_trampoline(uint64_t site, uint64_t target);
// Validate the stock lock call. Near targets need no trampoline (tramp_va = 0).
// The hook itself preserves the displaced lock call in both cases.
bool ps5_build_script_trampoline(uint64_t eboot_base,
                                 uint64_t site_va,
                                 uint64_t tramp_va,
                                 uint64_t target_fn,
                                 const uint8_t orig_site[5],
                                 uint8_t out_site_call[5],
                                 uint8_t out_tramp[CAVE_TRAMP_SIZE]);

bool ps5_hud_candidate(const char *name);
// Reset the UI snapshot in place. True means the remote HUD slots must stay untouched.
bool ps5_prepare_ui_block(CaveUiBlock *ui, const HudCandidates *live);

#ifdef __PROSPERO__
void ps5_injector_set_log(void (*log_fn)(const char *fmt, ...));
void ps5_injector_terminate_previous(const char *comm_name);
bool ps5_injector_find_and_attach(Ps5GameSession *sess);
void ps5_injector_detach(Ps5GameSession *sess);
bool ps5_injector_process_alive(const Ps5GameSession *sess);

bool ps5_injector_read_shared(const Ps5GameSession *sess, PhoneShared *out);
bool ps5_injector_read_game_state(const Ps5GameSession *sess, uint32_t *out_flags);
size_t ps5_injector_dump_ui_movies(const Ps5GameSession *sess, char *out, size_t cap);

// Scaleform movie discovery and UI helpers
PhoneUiOwner ps5_injector_ui_owner(const Ps5GameSession *sess);
// The return value reports a complete HUD scan. A nonzero out_obj identifies the phone.
bool ps5_injector_find_movies(const Ps5GameSession *sess, uint64_t *out_obj,
                              uint64_t *out_movie, HudCandidates *hud);
bool ps5_injector_publish_hud(const Ps5GameSession *sess, const HudCandidates *hud, uint32_t seq);
bool ps5_injector_init_ui_block(Ps5GameSession *sess, uint64_t ui_block_addr);
bool ps5_injector_read_ui_telemetry(const Ps5GameSession *sess, CaveUiBlock *out);
bool ps5_injector_read_phone_home_state(const Ps5GameSession *sess, PhoneHomeSample *out);
bool ps5_injector_set_native_label_visible(const Ps5GameSession *sess, bool visible);
bool ps5_injector_write_phone_ui(const Ps5GameSession *sess,
                                 uint64_t target_obj,
                                 uint32_t phone_gen,
                                 int home_child_idx,
                                 bool hide_native_label,
                                 const CaveUiEllipse *circles,
                                 uint32_t circle_count,
                                 const CaveUiPoly *polys,
                                 uint32_t poly_count,
                                 const CaveUiSlot *slots,
                                 uint32_t slot_count,
                                 uint32_t next_render_seq);

// Opt-in XO-safe AutoSave Guard & reversible Cheat State Unlock
bool ps5_injector_clear_cheat_save_block(const Ps5GameSession *sess, uint32_t *out_cleared_mask);
bool ps5_injector_set_cheat_unlock(const Ps5GameSession *sess,
                                   CheatUnlockCache *cache,
                                   bool enable,
                                   char *out_msg, size_t out_cap);

// Direct XO-safe engine helpers (spawner, clock, seasons, timecycle filters)
bool ps5_injector_lookup_model(const Ps5GameSession *sess, uint64_t hash, uint32_t *out_model);
bool ps5_injector_prep_stream(const Ps5GameSession *sess, uint32_t model);
bool ps5_injector_read_last_cheat_veh(const Ps5GameSession *sess, uint32_t *out_handle);
bool ps5_injector_write_last_cheat_veh(const Ps5GameSession *sess, uint32_t handle);
bool ps5_injector_resolve_veh_handle(const Ps5GameSession *sess, uint32_t handle,
                                     uint64_t *out_ptr, float out_xform[12], float out_pos[3]);
bool ps5_injector_read_entity_pos(const Ps5GameSession *sess, uint64_t ent_ptr, float out_pos[3]);
bool ps5_injector_read_game_clock(const Ps5GameSession *sess, int *out_hour, int *out_min, int *out_sec);
bool ps5_injector_read_cheat_rva(const Ps5GameSession *sess, uint8_t table_idx, uint64_t *out_rva);
bool ps5_injector_unlock_weather(const Ps5GameSession *sess);
bool ps5_injector_set_season(const Ps5GameSession *sess, uint32_t season_hash);

// Direct built-in Timecycle Color Filter (zero patches/unlocks needed)
bool ps5_injector_find_tc_modifier(const Ps5GameSession *sess, uint32_t hash, int32_t *out_idx);
bool ps5_injector_read_tc_slot(const Ps5GameSession *sess, uint8_t *out_on, int32_t *out_idx, float *out_str);
bool ps5_injector_write_tc_slot(const Ps5GameSession *sess, uint8_t on, int32_t idx, float strength);

// Optional add-on detection & live control (VI-Patch & EizoVoid GTA VI Patches)
bool ps5_injector_probe_vipatch(const Ps5GameSession *sess, ViPatchAddon *out);
bool ps5_injector_apply_vipatch_cmd(const Ps5GameSession *sess, ViPatchAddon *vp,
                                    ViPatchItemId item, int delta,
                                    uint32_t *out_chord_mask,
                                    char *out_msg, size_t out_cap);
bool ps5_injector_probe_ps5patches(const Ps5GameSession *sess, const ViPatchAddon *vip, Ps5PatchesAddon *out);
bool ps5_injector_toggle_fps_counter(const Ps5GameSession *sess, bool *out_visible);

// Vanilla Max Muscle & Stamina for Jason and Lucia (layers 1-3 of player_stats.h)
bool ps5_injector_read_player_stats(const Ps5GameSession *sess, PlayerStatsSnapshot *out);
bool ps5_injector_apply_max_stats(const Ps5GameSession *sess, PlayerMaxStatsResult *out);

// Live Stream Effects IPC & memory helpers
bool ps5_injector_init_stream_block(Ps5GameSession *sess, uint64_t stream_block_addr);
bool ps5_injector_read_stream_ipc(const Ps5GameSession *sess, StreamIpcBlock *out);
bool ps5_injector_write_stream_ipc_range(const Ps5GameSession *sess, size_t offset,
                                         const void *src, size_t len);
// Heap scans only consider resident pages. Never fault untouched regions into the game.
bool ps5_read_resident(const Ps5GameSession *sess, uint64_t va, void *dst, size_t len);
bool ps5_injector_read_mem(const Ps5GameSession *sess, uint64_t va, void *dst, size_t len);
bool ps5_injector_write_mem(const Ps5GameSession *sess, uint64_t va, const void *src, size_t len);

// Command writer to PhoneShared
bool ps5_injector_write_command(const Ps5GameSession *sess,
                                uint32_t pad_block_mask,
                                uint32_t pad_inject_mask,
                                const PhoneCmdBlock *cmd,
                                const CaveRpcBlock *rpc,
                                uint32_t next_cmd_seq);
#endif

#endif
