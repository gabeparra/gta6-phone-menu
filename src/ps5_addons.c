#include "ps5_addons.h"
#include "gta6_offsets.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include <sys/user.h>
#include <time.h>

// An unrecognized handler disables only the dependent feature, never flight.
static bool matches_word(const Ps5GameSession *s, uint64_t rva, uint64_t expected)
{
    uint64_t value;
    return ps5_injector_read_mem(s, s->eboot_base + rva, &value, sizeof(value)) && value == expected;
}

static uint32_t verified_effects(const Ps5GameSession *s)
{
    if (!matches_word(s, GTA6_RVA_GET_ENTITY_GUID, UINT64_C(0x56415741E5894855)) ||
        !matches_word(s, GTA6_RVA_PED_IN_SEAT + 0x138, UINT64_C(0x8F49AC9944BF22DD)) ||
        !matches_word(s, GTA6_RVA_IN_AIR + 0x1FE, UINT64_C(0xB68DFF497791C813)))
        return 0;
    uint32_t mask = 0;
    if (matches_word(s, GTA6_RVA_HEIGHT_ABOVE_GROUND + 0x19A, UINT64_C(0x5F709C16F2C4A451)) &&
        matches_word(s, GTA6_RVA_ON_ALL_WHEELS + 0x17B, UINT64_C(0xD69AB11FF2A2EE6A)))
        mask |= CAVE_CHECK_LANDING;
    if (matches_word(s, GTA6_RVA_SUPPRESS_CRIME_FRAME + 0x2F0, UINT64_C(0x2A828C7687AE881B)))
        mask |= CAVE_AIRPORT_FLYOVER;
    if (matches_word(s, GTA6_RVA_VEH_GET_SEATS, UINT64_C(0x0D8D4800000511B8)) &&
        matches_word(s, GTA6_RVA_SPEECH_CONTEXT + 0x1AD, UINT64_C(0x56C92433B5671DD7)) &&
        matches_word(s, GTA6_RVA_IS_AMBIENT_SPEECH + 0x183, UINT64_C(0x66F840526F8D374B)) &&
        matches_word(s, GTA6_RVA_IS_SCRIPTED_SPEECH + 0x183, UINT64_C(0x338F7B0B33655E72)) &&
        matches_word(s, GTA6_RVA_STOP_AMBIENT_SPEECH + 0x42, UINT64_C(0x90F124F047413F35)))
        mask |= CAVE_QUIET_PASSENGERS | CAVE_TAKEOFF_REACTION;
    return mask;
}

#define FLIGHT_ADDR(session, member) ((session)->shared_addr + offsetof(PhoneShared, flight.member))

bool ps5_flight_owned_elsewhere(const Ps5GameSession *s)
{
    // Flying Cars can turn off its own HTTP server. Check both launch
    // orders using the existing shared add-on header, even when it is quiet.
    uint64_t fn;
    if (!ps5_injector_read_mem(s, s->eboot_base + GTA6_GOT_SCE_PAD_READ_STATE, &fn, sizeof(fn)))
        return true;
    if (fn == s->cave_addr + sizeof(CaveBlobHeader) &&
        !ps5_injector_read_mem(s, s->shared_addr + offsetof(PhoneShared, orig_pad_read_state),
                               &fn, sizeof(fn))) return true;
    CaveBlobHeader hdr;
    return fn > sizeof(hdr) && ps5_injector_read_mem(s, fn - sizeof(hdr), &hdr, sizeof(hdr)) &&
           hdr.magic == FLIGHT_SHARED_MAGIC && hdr.hdr_ver == CAVE_HDR_VERSION;
}

bool ps5_flight_attach(const Ps5GameSession *s, NativeAddons *n)
{
    uint32_t effects = verified_effects(s);
    n->flight.verified_effects = effects;
    return s->script_hook_installed &&
           ps5_injector_write_mem(s, FLIGHT_ADDR(s, verified_effects), &effects, sizeof(effects));
}

void ps5_flight_release(const Ps5GameSession *s)
{
    uint32_t clear = 0;
    if (s && s->attached) {
        uint64_t cancel = 0;
        ps5_injector_write_mem(s, FLIGHT_ADDR(s, sampled_us), &cancel, sizeof(cancel));
        ps5_injector_write_mem(s, FLIGHT_ADDR(s, pad_block_mask), &clear, sizeof(clear));
    }
}

static bool land_vehicle(const Ps5GameSession *s, uint64_t ptr)
{
    uint64_t table;
    if (!ptr || !ps5_injector_read_mem(s, ptr, &table, sizeof(table))) return false;
    uint64_t rva = table - s->eboot_base;
    return rva < GTA6_IMAGE_SIZE && rva != GTA6_VTBL_VEH_PLANE &&
           rva != GTA6_VTBL_VEH_BOAT && rva != GTA6_VTBL_VEH_HELI;
}

static int nearby_cars(const Ps5GameSession *s, const StreamIpcBlock *snap,
                       const GameVehicleSnapshot *car, GameNpcVehicle *out)
{
    int count = 0;
    if (!snap || !car->valid) return 0;
    for (unsigned i = 0; i < snap->veh_count && i < STREAM_IPC_MAX_VEHS; ++i) {
        const StreamVehSnap *v = &snap->vehs[i];
        if (v->ptr == car->ptr || v->occupied_by_player || v->protected_vehicle ||
            !land_vehicle(s, v->ptr)) continue;
        float dx = v->pos[0] - car->x, dy = v->pos[1] - car->y, dz = v->pos[2] - car->z;
        float dist = dx * dx + dy * dy + dz * dz;
        if (dist <= 85.f * 85.f)
            out[count++] = (GameNpcVehicle){v->ptr, (uint32_t)(v->id >> 32),
                                            v->pos[0], v->pos[1], v->pos[2], dist};
    }
    return count;
}

void ps5_flight_frame(const Ps5GameSession *s, NativeAddons *n, const PhoneShared *p,
                      const StreamIpcBlock *traffic, bool playing, bool menu_open)
{
    if (n->external_flight || !n->flight_ready) return;
    const FlightShared *f = &p->flight;
    GameFlightState *st = &n->flight;
    st->verified_effects = f->verified_effects;
    st->flyover_calls = f->flyover_calls;
    st->last_passenger_context = f->last_passenger_context;
    n->hook_calls = p->hook_calls;
    uint64_t dt_us = p->now_us - n->prev_us;
    float dt = n->prev_us && dt_us >= 4000u && dt_us <= 100000u ? dt_us * 1e-6f : FLIGHT_DT;
    n->prev_us = p->now_us;
    const float *m = f->veh_xform;
    GameVehicleSnapshot car = {
        .valid = playing && p->veh_valid && land_vehicle(s, p->veh_ptr),
        .ptr = p->veh_ptr, .handle = p->veh_handle,
        .x = f->veh_pos[0], .y = f->veh_pos[1], .z = f->veh_pos[2],
        .basis = {.right = {m[0], m[1], m[2]}, .forward = {m[4], m[5], m[6]}, .up = {m[8], m[9], m[10]}},
        .clearance_m = f->clearance_m, .wheel_contact = f->wheel_contact != 0
    };
    GameNpcVehicle nearby[STREAM_IPC_MAX_VEHS];
    int count = st->npc_float ? nearby_cars(s, traffic, &car, nearby) : 0;
    CavePadSample pad = p->pad;
    if (menu_open) pad.buttons = 0;
    GameFlightCommand cmd = game_flight_tick(st, &pad, playing, &car, nearby, count, dt, p->now_us);
    native_flight_sync(n);
    if (cmd.pad_block_mask != f->pad_block_mask)
        ps5_injector_write_mem(s, FLIGHT_ADDR(s, pad_block_mask), &cmd.pad_block_mask, sizeof(uint32_t));
    // A single outstanding message prevents a partial physics update.
    if (!playing && f->cmd_seq != f->applied_seq) ps5_flight_release(s);
    if (!cmd.apply_flags || f->cmd_seq != f->applied_seq) return;
    CaveCmdBlock payload = {.flags = cmd.apply_flags, .veh_handle = cmd.veh_handle,
                            .veh_ptr = cmd.veh_ptr, .z_nudge = cmd.z_nudge, .npc_count = cmd.npc_count};
    memcpy(payload.xform, cmd.xform, sizeof(payload.xform));
    memcpy(payload.vel, cmd.vel, sizeof(payload.vel));
    memcpy(payload.npcs, cmd.npcs, sizeof(payload.npcs));
    uint32_t next = f->cmd_seq + 1u;
    if (ps5_injector_write_mem(s, FLIGHT_ADDR(s, sampled_us), &p->now_us, sizeof(p->now_us)) &&
        ps5_injector_write_mem(s, FLIGHT_ADDR(s, cmd), &payload, sizeof(payload)))
        ps5_injector_write_mem(s, FLIGHT_ADDR(s, cmd_seq), &next, sizeof(next));
}

// Physique uses the phone's verified game session and its existing read/write
// callbacks. No second listener, process lookup or game-side code is needed.
// The read-only catalogue walk revisits the same item pages thousands of
// times. Cache only inside its bulk callback, never during edits or reset.
static struct {
    bool enabled;
    uint64_t addresses[32];
    uint8_t pages[32][4096];
} catalogue;

static void physique_bulk(void *ctx, bool begin)
{
    (void)ctx;
    catalogue.enabled = begin;
    memset(catalogue.addresses, 0, sizeof(catalogue.addresses));
}

static bool physique_read(void *ctx, uint64_t addr, void *dst, size_t len)
{
    size_t off = addr & 4095u;
    if (catalogue.enabled && len <= 4096u - off) {
        uint64_t page = addr - off;
        unsigned slot = (page >> 12) % 32u;
        if (catalogue.addresses[slot] != page) {
            catalogue.addresses[slot] = 0;
            if (!ps5_read_resident(ctx, page, catalogue.pages[slot], 4096))
                return ps5_injector_read_mem(ctx, addr, dst, len);
            catalogue.addresses[slot] = page;
        }
        memcpy(dst, catalogue.pages[slot] + off, len);
        return true;
    }
    return ps5_injector_read_mem(ctx, addr, dst, len);
}

static bool physique_write(void *ctx, uint64_t addr, const void *src, size_t len)
{
    return ps5_injector_write_mem(ctx, addr, src, len);
}

static size_t scan_read_chunk(void *ctx, uint64_t addr, uint8_t *buf, size_t len, uint64_t *next)
{
    (void)next;
    size_t copied = 0;
    for (size_t off = 0; off < len; off += 4096u) {
        size_t n = len - off < 4096u ? len - off : 4096u;
        if (ps5_read_resident(ctx, addr + off, buf + off, n)) copied += n;
        else memset(buf + off, 0, n);
    }
    return copied;
}

static uint64_t scan_now_ms(void *ctx)
{
    (void)ctx;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + ts.tv_nsec / 1000000u;
}

static bool host_heap_scan(void *ctx, PhysHeap *heap, const PhysHeapScanOpts *opts,
                           char *err, size_t err_cap)
{
    PhysApp *app = ctx;
    Ps5GameSession *s = app->mem.ctx;
    if (!s->cr3 || !s->dmap) {
        snprintf(err, err_cap, "Resident game pages unavailable");
        return false;
    }

    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_VMMAP, s->pid};
    size_t vm_sz = 0;
    if (sysctl(mib, 4, NULL, &vm_sz, NULL, 0) != 0 || vm_sz == 0) {
        snprintf(err, err_cap, "KERN_PROC_VMMAP size query failed (errno=%d)", errno);
        return false;
    }
    vm_sz = vm_sz * 4u / 3u + 4096u; // the map can grow between the two calls
    uint8_t *vm_buf = (uint8_t *)malloc(vm_sz);
    uint8_t *chunk = (uint8_t *)malloc(PHYS_SCAN_CHUNK);
    if (!vm_buf || !chunk || sysctl(mib, 4, vm_buf, &vm_sz, NULL, 0) != 0) {
        snprintf(err, err_cap, "KERN_PROC_VMMAP read failed (errno=%d)", errno);
        free(vm_buf);
        free(chunk);
        return false;
    }

    size_t entries = 0, kept = 0;
    for (size_t off = 0; off < vm_sz;) {
        struct kinfo_vmentry *vm = (struct kinfo_vmentry *)(vm_buf + off);
        if (vm->kve_structsize <= 0)
            break;
        off += (size_t)vm->kve_structsize;
        entries++;
    }
    PhysRegion *regions = (PhysRegion *)malloc((entries ? entries : 1u) * sizeof(PhysRegion));
    if (!regions) {
        snprintf(err, err_cap, "out of memory for %zu regions", entries);
        free(vm_buf);
        free(chunk);
        return false;
    }
    for (size_t off = 0; off < vm_sz && kept < entries;) {
        struct kinfo_vmentry *vm = (struct kinfo_vmentry *)(vm_buf + off);
        if (vm->kve_structsize <= 0)
            break;
        off += (size_t)vm->kve_structsize;
        // Readable and writable data only: no code, no stacks, no dead entries,
        // and no file-backed mappings unless asked for.
        if ((vm->kve_protection & (KVME_PROT_READ | KVME_PROT_WRITE)) !=
            (KVME_PROT_READ | KVME_PROT_WRITE))
            continue;
        if (vm->kve_protection & KVME_PROT_EXEC)
            continue;
        if (vm->kve_type == KVME_TYPE_DEAD || (vm->kve_flags & KVME_FLAG_GROWS_DOWN))
            continue;
        if (vm->kve_type == KVME_TYPE_VNODE && !opts->include_files)
            continue;
        if (vm->kve_end <= vm->kve_start || !phys_valid_range(vm->kve_start, vm->kve_end - vm->kve_start))
            continue;
        regions[kept].start = vm->kve_start;
        regions[kept].end = vm->kve_end;
        kept++;
    }

    PhysScanIo io = {s, scan_read_chunk, scan_now_ms, NULL};
    phys_heap_scan(heap, regions, kept, &io, &app->mem, chunk,
                   opts->start_addr, opts->max_bytes, opts->max_ms);
    free(regions);
    free(vm_buf);
    free(chunk);
    return true;
}

void ps5_physique_attach(Ps5GameSession *s, PhysApp *app)
{
    app->host_ctx = app;
    app->mem = (PhysMem){s, physique_read, physique_write, physique_bulk};
    app->heap_scan = host_heap_scan;
    phys_app_attach(app, s->pid, s->eboot_base);
}
