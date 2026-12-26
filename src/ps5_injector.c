#include "ps5_injector.h"
#include "gta6_offsets.h"
#include "vanilla_cheats.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>

size_t ps5_find_zero_gap(const uint8_t *buf, size_t buf_len,
                         size_t need_bytes, size_t align, size_t margin_bytes)
{
    if (!buf || need_bytes == 0 || align == 0 || (align & (align - 1u)) != 0)
        return (size_t)-1;

    size_t i = 0;
    while (i < buf_len) {
        if (buf[i] != 0u) {
            i++;
            continue;
        }
        size_t run_start = i;
        while (i < buf_len && buf[i] == 0u)
            i++;
        size_t run_end = i;

        if (margin_bytes > (run_end - run_start) / 2u)
            continue;
        size_t cand = run_start + margin_bytes;
        if (cand > SIZE_MAX - (align - 1u))
            continue;
        cand = (cand + align - 1u) & ~(align - 1u);
        if (cand <= run_end - margin_bytes && need_bytes <= run_end - margin_bytes - cand)
            return cand;
    }
    return (size_t)-1;
}

bool ps5_validate_unlock_states(const uint32_t *ids,
                                const uint8_t *states,
                                size_t count,
                                const uint32_t *targets,
                                size_t target_count,
                                uint32_t story_hash,
                                uint32_t *out_indices,
                                uint32_t *out_entry_count)
{
    if (out_entry_count)
        *out_entry_count = 0u;
    if (!ids || !states || !targets || target_count == 0u || target_count > 63u ||
        count < target_count || count > 16384u)
        return false;

    // Every byte in GTA VI's unlock states[] array is a small bitmask (0x00..0x0F).
    bool any_nonzero = false;
    for (size_t i = 0; i < count; ++i) {
        if ((states[i] & 0xF0u) != 0u)
            return false;
        if (states[i] != 0u)
            any_nonzero = true;
    }
    if (!any_nonzero)
        return false;

    bool seen[64];
    memset(seen, 0, sizeof(seen));
    int story_idx = -1;
    uint32_t matched = 0u;
    uint32_t local_idx[64];

    for (size_t i = 0; i < count; ++i) {
        uint32_t h = ids[i];
        if (h == story_hash) {
            if (story_idx >= 0)
                return false; // duplicate story sentinel -> not a clean ids[] array
            story_idx = (int)i;
            continue;
        }
        for (size_t t = 0; t < target_count; ++t) {
            if (h == targets[t]) {
                if (seen[t])
                    return false; // duplicate unlock hash
                seen[t] = true;
                if (matched < 63u)
                    local_idx[matched++] = (uint32_t)i;
                break;
            }
        }
    }

    // Require STORY hash present with unlock bit (0x02) already active + >=55/61 cheat hashes matched.
    if (story_idx < 0 || (states[story_idx] & VANILLA_UNLOCK_BIT) == 0u)
        return false;
    size_t min_need = (target_count >= 55u) ? 55u : target_count;
    if (matched < min_need)
        return false;

    if (out_indices) {
        for (uint32_t k = 0; k < matched; ++k)
            out_indices[k] = local_idx[k];
    }
    if (out_entry_count)
        *out_entry_count = matched;
    return true;
}

bool ps5_update_unlock_states(const PlayerStatsMem *mem, CheatUnlockCache *cache, bool enable)
{
    if (!cache || !mem || !mem->read || !mem->write)
        return false;
    if (!enable && !cache->active)
        return true;
    if (!cache->located || cache->entry_count == 0 || cache->entry_count > VANILLA_UNLOCK_COUNT ||
        !cache->ids_va || !cache->states_va || cache->table_count > 16384u)
        return false;

    // Check every cached ID before touching a save that may have been reloaded.
    uint8_t states[64];
    for (uint32_t k = 0; k < cache->entry_count; k++) {
        uint32_t id;
        uint32_t i = cache->indices[k];
        if (i >= cache->table_count ||
            !mem->read(mem->ctx, cache->ids_va + 4u * i, &id, sizeof(id)) ||
            id != cache->hashes[k] ||
            !mem->read(mem->ctx, cache->states_va + i, &states[k], 1) ||
            (states[k] & 0xf0u))
            return false;
    }

    if (enable) {
        if (cache->restore_pending)
            return false;
        // Repeated PUTs must never replace the journal with already-unlocked bytes.
        if (cache->active)
            return true;
        cache->active = true;
        for (uint32_t k = 0; k < cache->entry_count; k++) {
            if (states[k] & VANILLA_UNLOCK_BIT)
                continue;
            uint8_t next = states[k] | VANILLA_UNLOCK_BIT;
            if (!mem->write(mem->ctx, cache->states_va + cache->indices[k], &next, 1)) {
                // Undo only successful writes. Retain the journal if rollback also fails.
                cache->restore_pending = true;
                (void)ps5_update_unlock_states(mem, cache, false);
                return false;
            }
            cache->changed |= UINT64_C(1) << k;
        }
        return true;
    }

    // The other bits belong to the game and may have changed since enable.
    for (uint32_t k = 0; k < cache->entry_count; k++) {
        uint64_t bit = UINT64_C(1) << k;
        if (!(cache->changed & bit))
            continue;
        uint8_t next = states[k] & ~VANILLA_UNLOCK_BIT;
        if (states[k] == next || mem->write(mem->ctx, cache->states_va + cache->indices[k], &next, 1))
            cache->changed &= ~bit;
    }
    if (cache->changed) {
        cache->restore_pending = true;
        return false;
    }
    memset(cache, 0, sizeof(*cache));
    return true;
}

bool ps5_cave_layout_valid(uint64_t cave, size_t size, uint64_t shared, bool is_private)
{
    if (!cave || !shared || !size || size > CAVE_MAX_SIZE ||
        cave > UINT64_MAX - size || shared > UINT64_MAX - sizeof(PhoneShared))
        return false;
    if (is_private)
        return cave % CAVE_PAGE_SIZE == 0u && cave <= UINT64_MAX - CAVE_PRIVATE_SIZE &&
               shared == cave + CAVE_SHARED_OFFSET;
    return cave + size <= shared || shared + sizeof(PhoneShared) <= cave;
}

bool ps5_script_needs_trampoline(uint64_t site, uint64_t target)
{
    return (target >= site ? target - site : site - target) >= UINT64_C(0x7FFF0000);
}

static void stock_script_call(uint8_t call[5])
{
    const int32_t delta = -(int32_t)(GTA6_RVA_SCRIPT_TICK_CALL_SITE + 5u - GTA6_RVA_PHYSICS_LOCK);
    call[0] = 0xE8u;
    memcpy(call + 1, &delta, sizeof(delta));
}

bool ps5_build_script_trampoline(uint64_t eboot_base,
                                 uint64_t site_va,
                                 uint64_t tramp_va,
                                 uint64_t target_fn,
                                 const uint8_t orig_site[5],
                                 uint8_t out_site_call[5],
                                 uint8_t out_tramp[CAVE_TRAMP_SIZE])
{
    uint8_t stock[5];
    stock_script_call(stock);
    if (!eboot_base || eboot_base > UINT64_MAX - GTA6_IMAGE_SIZE ||
        site_va != eboot_base + GTA6_RVA_SCRIPT_TICK_CALL_SITE || !target_fn ||
        !orig_site || !out_site_call || !out_tramp || memcmp(orig_site, stock, sizeof(stock)))
        return false;

    bool far = ps5_script_needs_trampoline(site_va, target_fn);
    if (far && (tramp_va < eboot_base + GTA6_CAVE_SCAN_START ||
                tramp_va > eboot_base + GTA6_CAVE_SCAN_END - CAVE_TRAMP_SIZE ||
                ps5_script_needs_trampoline(site_va, tramp_va)))
        return false;
    uint64_t dest = far ? tramp_va : target_fn;
    uint32_t rel32 = (uint32_t)(dest - (site_va + 5u));
    out_site_call[0] = 0xE8u;
    memcpy(out_site_call + 1, &rel32, sizeof(rel32));
    memset(out_tramp, 0, CAVE_TRAMP_SIZE);
    if (far) {
        // movabs rax, ScriptTickHook; jmp rax. No stack or data access.
        out_tramp[0] = 0x48u;
        out_tramp[1] = 0xB8u;
        memcpy(out_tramp + 2, &target_fn, sizeof(target_fn));
        out_tramp[10] = 0xFFu;
        out_tramp[11] = 0xE0u;
        memset(out_tramp + 12, 0xCC, CAVE_TRAMP_SIZE - 12);
    }
    return true;
}

// The stream numbers in parentheses are shared with loading-screen movies.
bool ps5_hud_candidate(const char *name)
{
    return name && !strstr(name, ",1379793,") &&
           (strstr(name, ",824569,") || strstr(name, "hud_modular"));
}

bool ps5_prepare_ui_block(CaveUiBlock *ui, const HudCandidates *live)
{
    uint64_t object = ui->hud_target_obj, movie = ui->hud_movie;
    bool keep = ui->hud_root_ok == 1 && object && movie && hud_has_movie(live, object, movie);
    if (keep) {
        uint32_t gen = ui->hud_gen, frame = ui->hud_last_frame;
        size_t tail = offsetof(CaveUiBlock, tag_prefix);
        size_t banner = offsetof(CaveUiBlock, hud_banner_val);
        size_t after = banner + sizeof(CaveUiVal);
        memset(ui, 0, offsetof(CaveUiBlock, _retired_before_hud));
        memset((uint8_t *)ui + tail, 0, banner - tail);
        memset((uint8_t *)ui + after, 0, sizeof(*ui) - after);
        ui->hud_target_obj = object;
        ui->hud_movie = movie;
        ui->hud_root_ok = 1;
        ui->hud_gen = gen;
        ui->hud_last_frame = frame;
    } else {
        memset(ui, 0, sizeof(*ui));
    }
    static const char *const kUiStrs[UI_STR_COUNT] = {
        "x", "y", "width", "height", "alpha", "backgroundColor", "scaleX",
        "root", "flash.text.TextField", "addChild", "removeChild",
        "visible", "background", "embedFonts", "htmlText",
        "multiline", "selectable", "mouseEnabled", "tabEnabled",
        "flash.display.Shape", "graphics", "clear", "beginFill", "drawEllipse", "endFill",
        "moveTo", "lineTo", "drawRoundRect"
    };
    for (int i = 0; i < UI_STR_COUNT; ++i)
        strncpy(ui->str[i], kUiStrs[i], sizeof(ui->str[i]) - 1);
    strcpy(ui->tag_prefix, TAG_HTML_PREFIX);
    strcpy(ui->tag_suffix, TAG_HTML_SUFFIX);
    ui->child0_children = -1;

    return keep;
}

#ifdef __PROSPERO__

#include "boot_cave_blob.h"
#include "game_cave_blob.h"

// Flight shares the existing four code pages. Keep a 2 KiB growth budget
// without increasing the allocation or moving any of the RW blocks.
_Static_assert(GAME_CAVE_BLOB_SIZE + 2048u <= CAVE_MAX_SIZE, "game cave must leave 2 KiB headroom");
_Static_assert(GAME_CAVE_SCRIPT_HOOK_OFF < GAME_CAVE_BLOB_SIZE &&
               GAME_CAVE_UI_HOOK_OFF < GAME_CAVE_BLOB_SIZE &&
               GAME_CAVE_SHARED_IMM_OFF + 8 <= GAME_CAVE_BLOB_SIZE &&
               GAME_CAVE_HDR_SHARED_OFF + 8 <= GAME_CAVE_BLOB_SIZE, "invalid hook offsets");

#include <errno.h>
#include <ps5/kernel.h>
#include <ps5/klog.h>
#include <ps5/mdbg.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/sysctl.h>
#include <sys/user.h>
#include <unistd.h>

int sceKernelGetAppInfo(pid_t pid, void *info);

static void (*g_log_fn)(const char *fmt, ...) = NULL;

static void ilog(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (g_log_fn)
        g_log_fn("%s", buf);
    else
        klog_printf("[gta6-phone-menu] %s\n", buf);
}

void ps5_injector_set_log(void (*log_fn)(const char *fmt, ...))
{
    g_log_fn = log_fn;
}

static void set_err(Ps5GameSession *s, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s->last_error, sizeof(s->last_error), fmt, ap);
    va_end(ap);
    ilog("ERROR: %s", s->last_error);
}

void ps5_injector_terminate_previous(const char *comm_name)
{
    pid_t self = getpid();
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0};
    size_t sz = 0;
    if (sysctl(mib, 4, NULL, &sz, NULL, 0) != 0 || sz == 0)
        return;
    uint8_t *buf = (uint8_t *)malloc(sz);
    if (!buf)
        return;
    if (sysctl(mib, 4, buf, &sz, NULL, 0) == 0) {
        for (size_t off = 0; off < sz;) {
            struct kinfo_proc *ki = (struct kinfo_proc *)(buf + off);
            if (ki->ki_structsize <= 0)
                break;
            off += (size_t)ki->ki_structsize;
            if (ki->ki_pid <= 1 || ki->ki_pid == self)
                continue;
            if (strcmp(ki->ki_comm, comm_name) != 0)
                continue;
            ilog("Stopping previous instance pid=%d (%s)", ki->ki_pid, ki->ki_comm);
            kill(ki->ki_pid, SIGTERM);
            for (int w = 0; w < 30; ++w) {
                usleep(20000);
                if (kill(ki->ki_pid, 0) != 0 && errno == ESRCH)
                    break;
            }
            if (kill(ki->ki_pid, 0) == 0) {
                kill(ki->ki_pid, SIGKILL);
                usleep(50000);
            }
        }
    }
    free(buf);
}

static bool init_phys_map(Ps5GameSession *s)
{
    s->cr3 = 0;
    s->dmap = 0;
    intptr_t proc = kernel_get_proc(s->pid);
    if (!proc || !KERNEL_OFFSET_VMSPACE_VM_PMAP)
        return false;
    uint64_t vms = (uint64_t)kernel_getlong(proc + KERNEL_OFFSET_PROC_P_VMSPACE);
    uint64_t d[2] = {0, 0};
    if (!vms || kernel_copyout((intptr_t)(vms + KERNEL_OFFSET_VMSPACE_VM_PMAP + 32), d, sizeof(d)) != 0)
        return false;
    if (d[0] <= d[1] || d[1] == 0)
        return false;
    s->dmap = d[0] - d[1];
    s->cr3 = d[1];
    return true;
}

static uint64_t v2p(const Ps5GameSession *s, uint64_t va, uint64_t *lim)
{
    if (!s->cr3 || !s->dmap)
        return UINT64_MAX;
    uint64_t e = s->cr3 & UINT64_C(0x000ffffffffff000);
    for (int sh = 39; sh >= 12; sh -= 9) {
        e = (uint64_t)kernel_getlong((intptr_t)(s->dmap + e + ((va >> sh) & 0x1ffu) * 8u));
        if (!(e & 1u))
            return UINT64_MAX;
        if ((e & 0x80u) || sh == 12) {
            e &= (UINT64_C(1) << 52) - (UINT64_C(1) << sh);
            e |= va & ((UINT64_C(1) << sh) - 1u);
            if (lim)
                *lim = (e | ((UINT64_C(1) << sh) - 1u)) + 1u;
            return e;
        }
        e &= UINT64_C(0x000ffffffffff000);
    }
    return UINT64_MAX;
}

static bool phys_rw(const Ps5GameSession *s, uint64_t va, void *buf, size_t len, bool wr)
{
    if (!s->cr3 || !s->dmap)
        return false;
    uint8_t *p = (uint8_t *)buf;
    while (len > 0) {
        uint64_t lim = 0;
        uint64_t pa = v2p(s, va, &lim);
        if (pa == UINT64_MAX)
            return false;
        size_t chunk = (size_t)(lim - pa);
        if (chunk > len)
            chunk = len;
        int rc = wr
                     ? kernel_copyin(p, (intptr_t)(s->dmap + pa), chunk)
                     : kernel_copyout((intptr_t)(s->dmap + pa), p, chunk);
        if (rc != 0)
            return false;
        va += chunk;
        p += chunk;
        len -= chunk;
    }
    return true;
}

static bool raw_read(const Ps5GameSession *s, uint64_t addr, void *dst, size_t len)
{
    if (s->pid <= 0 || !addr || !dst || len == 0)
        return false;
    if (phys_rw(s, addr, dst, len, false))
        return true;
    if (mdbg_copyout(s->pid, (intptr_t)addr, dst, len) == 0)
        return true;
    return kernel_proc_copyout(s->pid, (intptr_t)addr, dst, len) == 0;
}

static bool raw_write(const Ps5GameSession *s, uint64_t addr, const void *src, size_t len)
{
    if (s->pid <= 0 || !addr || !src || len == 0)
        return false;
    if (phys_rw(s, addr, (void *)src, len, true))
        return true;
    if (mdbg_copyin(s->pid, src, (intptr_t)addr, len) == 0)
        return true;
    return kernel_proc_copyin(s->pid, src, (intptr_t)addr, len) == 0;
}

static bool title_of_pid(pid_t pid, char out[16])
{
    uint8_t info[0x100];
    memset(info, 0, sizeof(info));
    if (sceKernelGetAppInfo(pid, info) != 0)
        return false;
    for (size_t i = 0; i + 9 <= sizeof(info); ++i) {
        size_t k = 0;
        for (; k < 9; ++k) {
            uint8_t c = info[i + k];
            if (k < 4 ? (c < 'A' || c > 'Z') : (c < '0' || c > '9'))
                break;
        }
        if (k == 9) {
            memcpy(out, info + i, 9);
            out[9] = '\0';
            return true;
        }
    }
    return false;
}

static bool verify_game_version(const Ps5GameSession *s)
{
    uint64_t table[16];
    memset(table, 0, sizeof(table));
    if (!raw_read(s, s->eboot_base + GTA6_RVA_CHEAT_TABLE, table, sizeof(table)))
        return false;
    bool ok = (table[2] == s->eboot_base + GTA6_RVA_CHEAT_HEAL_REPAIR) &&
              (table[3] == s->eboot_base + GTA6_RVA_CHEAT_WANTED_UP) &&
              (table[4] == s->eboot_base + GTA6_RVA_CHEAT_WANTED_DOWN) &&
              (table[6] == s->eboot_base + GTA6_RVA_CHEAT_WEATHER);
    ilog("CheatTable check pid=%d base=0x%llx -> %s",
         s->pid, (unsigned long long)s->eboot_base, ok ? "OK (01.002.001)" : "MISMATCH");
    return ok;
}

static bool find_gta_process(Ps5GameSession *s)
{
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0};
    size_t sz = 0;
    if (sysctl(mib, 4, NULL, &sz, NULL, 0) != 0 || sz == 0)
        return false;
    uint8_t *buf = (uint8_t *)malloc(sz);
    if (!buf)
        return false;
    if (sysctl(mib, 4, buf, &sz, NULL, 0) != 0) {
        free(buf);
        return false;
    }

    bool found = false;
    for (size_t off = 0; off < sz;) {
        struct kinfo_proc *ki = (struct kinfo_proc *)(buf + off);
        if (ki->ki_structsize <= 0)
            break;
        off += (size_t)ki->ki_structsize;
        if (ki->ki_pid <= 1 || strncmp(ki->ki_comm, "eboot.bin", 9) != 0)
            continue;

        char tid[16] = {0};
        if (!title_of_pid(ki->ki_pid, tid) || strcmp(tid, GTA6_TITLE_ID) != 0)
            continue;

        uint32_t h = 0;
        uint64_t base = 0;
        if (kernel_dynlib_handle(ki->ki_pid, "eboot.bin", &h) == 0) {
            intptr_t mb = kernel_dynlib_mapbase_addr(ki->ki_pid, h);
            if (mb > 0)
                base = (uint64_t)mb;
        }
        if (!base)
            continue;

        Ps5GameSession probe;
        memset(&probe, 0, sizeof(probe));
        probe.pid = ki->ki_pid;
        probe.eboot_base = base;
        init_phys_map(&probe);
        if (verify_game_version(&probe)) {
            *s = probe;
            found = true;
            break;
        }
    }
    free(buf);
    return found;
}

static uint64_t find_zero_rw_block_in_ranges(const Ps5GameSession *s, size_t need_bytes, size_t step)
{
    // Verified beyond-EOF .bss tail padding ranges disjoint from VI-Patch state slots.
    static const uint64_t kSlackRanges[][2] = {
        { UINT64_C(0x0E7C5700), UINT64_C(0x0E7C6000) }, // 2,304 B free even with full VI-Patch 1.9.5!
        { UINT64_C(0x0E7C7450), UINT64_C(0x0E7C7500) }, // 176 B free even with VI-Patch
        { UINT64_C(0x0E7C7600), UINT64_C(0x0E7C7D00) }, // free when VI-Patch Unlock hidden settings off
        { UINT64_C(0x0E7C5520), UINT64_C(0x0E7C5600) }  // 224 B free even with VI-Patch
    };
    uint8_t *probe = (uint8_t *)malloc(need_bytes);
    if (!probe)
        return 0;

    for (size_t r = 0; r < sizeof(kSlackRanges) / sizeof(kSlackRanges[0]); ++r) {
        uint64_t lo = s->eboot_base + kSlackRanges[r][0];
        uint64_t hi = s->eboot_base + kSlackRanges[r][1];
        for (uint64_t addr = lo; addr + need_bytes <= hi; addr += step) {
            if (!raw_read(s, addr, probe, need_bytes))
                continue;
            bool all_zero = true;
            for (size_t k = 0; k < need_bytes; ++k) {
                if (probe[k] != 0u) {
                    all_zero = false;
                    break;
                }
            }
            if (all_zero) {
                free(probe);
                return addr;
            }
        }
    }
    free(probe);
    return 0;
}

static uint64_t find_zero_text_gap(const Ps5GameSession *s, size_t need_bytes, size_t margin)
{
    static const uint64_t kTextRanges[][2] = {
        { GTA6_CAVE_PREF_START, GTA6_CAVE_PREF_END },
        { GTA6_CAVE_SCAN_START, GTA6_CAVE_PREF_START }
    };
    for (size_t r = 0; r < 2; ++r) {
        size_t scan_len = (size_t)(kTextRanges[r][1] - kTextRanges[r][0]);
        uint8_t *buf = (uint8_t *)malloc(scan_len);
        if (!buf)
            continue;
        if (raw_read(s, s->eboot_base + kTextRanges[r][0], buf, scan_len)) {
            size_t gap = ps5_find_zero_gap(buf, scan_len, need_bytes, 16u, margin);
            if (gap != (size_t)-1) {
                free(buf);
                return s->eboot_base + kTextRanges[r][0] + (uint64_t)gap;
            }
        }
        free(buf);
    }
    return 0;
}

static uint64_t resolve_target_sym(pid_t pid, const char *sym)
{
    static const char *const libs[] = {
        "libkernel_web.sprx", "libkernel.sprx", "libkernel_sys.sprx", "libScePad.sprx"
    };
    for (size_t i = 0; i < sizeof(libs) / sizeof(libs[0]); ++i) {
        uint32_t h = 0;
        if (kernel_dynlib_handle(pid, libs[i], &h) == 0) {
            intptr_t fn = kernel_dynlib_dlsym(pid, h, sym);
            if (fn > 0)
                return (uint64_t)fn;
        }
    }
    return 0;
}

static uint64_t current_ui(const Ps5GameSession *s)
{
    uint64_t live = 0;
    if (!raw_read(s, s->eboot_base + GTA6_RVA_UI_ON_ACQUIRE_SLOT, &live, sizeof(live)))
        return 0;
    return live;
}

PhoneUiOwner ps5_injector_ui_owner(const Ps5GameSession *s)
{
    return phone_ui_owner(current_ui(s), s->eboot_base + GTA6_RVA_UI_ON_ACQUIRE_ORIG,
                          s->cave_addr ? s->cave_addr + GAME_CAVE_UI_HOOK_OFF : 0);
}

static bool ui_available(Ps5GameSession *s)
{
    s->ui_owner = ps5_injector_ui_owner(s);
    if (s->ui_owner == PHONE_UI_STOCK)
        return true;
    snprintf(s->last_error, sizeof(s->last_error), "%s",
             s->ui_owner == PHONE_UI_OTHER ? "Another menu owns the game UI." : "Game UI unavailable.");
    return false;
}

static bool zero_region(const Ps5GameSession *s, uint64_t addr, size_t size)
{
    uint8_t *zero = calloc(1, CAVE_PAGE_SIZE);
    if (!zero) return false;
    bool ok = true;
    while (size && ok) {
        size_t chunk = size < CAVE_PAGE_SIZE ? size : CAVE_PAGE_SIZE;
        ok = raw_write(s, addr, zero, chunk);
        addr += chunk;
        size -= chunk;
    }
    free(zero);
    return ok;
}

static bool inside_cave(const PhoneShared *sh, uint64_t addr)
{
    return addr >= sh->cave_addr && addr - sh->cave_addr < sh->cave_size;
}

// Recognize direct calls, v2 far jumps and the v1 call/lock stubs by their
// destinations. Never wipe the destination while the site might still call it.
static bool release_script(const Ps5GameSession *s, const PhoneShared *sh)
{
    uint64_t site = s->eboot_base + GTA6_RVA_SCRIPT_TICK_CALL_SITE;
    uint8_t live[5], stock[5], check[5];
    stock_script_call(stock);
    if (!raw_read(s, site, live, sizeof(live))) return false;
    if (!memcmp(live, stock, sizeof(live)) || live[0] != 0xE8u) return true;
    int32_t rel;
    memcpy(&rel, live + 1, sizeof(rel));
    uint64_t dst = site + 5u + (uint64_t)(int64_t)rel;
    size_t stub_size = 0;
    uint8_t stub[24], verify[24];
    if (!inside_cave(sh, dst)) {
        stub_size = sh->version == 1u ? 24u : CAVE_TRAMP_SIZE;
        if (dst < s->eboot_base + GTA6_CAVE_SCAN_START ||
            dst > s->eboot_base + GTA6_CAVE_SCAN_END - stub_size)
            return true;
        if (!raw_read(s, dst, stub, stub_size)) return false;
        uint64_t target;
        if (sh->version == 1u) {
            if (stub[0] != 0x57 || stub[1] != 0x48 || stub[2] != 0xB8 ||
                stub[11] != 0xFF || stub[12] != 0xD0 || stub[13] != 0x5F || stub[14] != 0xE9)
                return true;
            memcpy(&target, stub + 3, sizeof(target));
            memcpy(&rel, stub + 15, sizeof(rel));
            if (dst + 19u + (uint64_t)(int64_t)rel != s->eboot_base + GTA6_RVA_PHYSICS_LOCK)
                return false;
        } else {
            uint8_t expected[5];
            memcpy(&target, stub + 2, sizeof(target));
            if (!ps5_build_script_trampoline(s->eboot_base, site, dst, target, stock, expected, verify) ||
                memcmp(live, expected, sizeof(live)) || memcmp(stub, verify, stub_size))
                return !inside_cave(sh, target);
        }
        if (!inside_cave(sh, target)) return true;
    }
    if (!raw_read(s, site, check, sizeof(check)) || memcmp(live, check, sizeof(check)) ||
        !raw_write(s, site, stock, sizeof(stock)) || !raw_read(s, site, check, sizeof(check)) ||
        memcmp(stock, check, sizeof(check)))
        return false;
    usleep(60000);
    return !stub_size || (raw_read(s, dst, verify, stub_size) && !memcmp(stub, verify, stub_size) &&
                          zero_region(s, dst, stub_size));
}

// A daemon can disappear while an effect is live. Give the script thread
// the same Stop request as the phone before retiring its restore code.
static bool drain_stream(const Ps5GameSession *s, const PhoneShared *sh)
{
    uint64_t addr = sh->stream_block_addr;
    if (sh->version < 2u || !sh->script_hook_active || !addr) return true;
    if (addr < UINT64_C(0x100000) || addr > UINT64_MAX - sizeof(StreamIpcBlock) ||
        (sh->is_mmap_cave && addr != sh->cave_addr + CAVE_STREAM_OFFSET)) return false;
    StreamIpcBlock b;
    if (!raw_read(s, addr, &b, sizeof(b))) return false;
    if (!b.ready) return true;
    if (b.magic != STREAM_IPC_MAGIC || b.version != STREAM_IPC_VERSION || b.dog_swapped)
        return false;
    bool active = b.sjump_nofall_on || b.no_ragdoll_on || b.weather_pinned ||
                  b.sjump_deadline_us || b.never_wanted_deadline_us || b.no_ragdoll_deadline_us ||
                  b.rainbow_deadline_us || b.banner.deadline_us || b.banner_req.seq != b.banner_req.ack ||
                  b.guard_count || b.dog_state || b.cmd_ack != b.cmd_seq || b.clear_ack != b.clear_seq ||
                  b.garage.seq != b.garage.ack || b.props.count || b.props.seq != b.props.ack ||
                  b.props.clear_seq != b.props.clear_ack || b.visit.seq != b.visit.ack ||
                  b.alert.seq != b.alert.ack || b.drop_until || b.wp_active || b.guard_pending ||
                  b.vehicle_tag.seq != b.vehicle_tag.ack || b.toast_seq != b.toast_ack;
    for (unsigned i = 0; i < STREAM_IPC_MAX_TAGS; ++i)
        active |= b.tags[i].entity_type != 0;
    for (unsigned i = 0; i < SP_MAILBOX_COUNT; ++i)
        active |= b.powers[i].deadline_us != 0 || b.requests[i].seq != b.powers[i].ack;
    for (StreamPower id = SP_VEHICLE_CATAPULT; id < SP_COUNT; ++id) {
        const ChaosSlot *q = &CHAOS_SLOT(&b, id);
        active |= q->deadline_us != 0 || q->seq != q->ack;
    }
    if (!active) return true;
    uint32_t stop = b.clear_seq + 1u;
    if (!raw_write(s, addr + offsetof(StreamIpcBlock, clear_seq), &stop, sizeof(stop))) return false;
    for (unsigned i = 0; i < 100; ++i) {
        uint32_t ack;
        usleep(10000);
        if (raw_read(s, addr + offsetof(StreamIpcBlock, clear_ack), &ack, sizeof(ack)) && ack == stop)
            return true;
    }
    return false;
}

// Walk past FLY6 and unlink only our PHON node. An identified node that
// cannot be released is an error, not permission to install another copy.
typedef enum { NODE_ABSENT, NODE_RELEASED, NODE_BUSY } UnlinkResult;

static UnlinkResult unlink_got_chain_node(const Ps5GameSession *s, PhoneShared *previous)
{
    uint64_t slot = s->eboot_base + GTA6_GOT_SCE_PAD_READ_STATE;
    for (int depth = 0; depth < 6; ++depth) {
        uint64_t fn;
        CaveBlobHeader bh;
        CaveCommonHdr ch;
        if (!raw_read(s, slot, &fn, sizeof(fn)) || fn < UINT64_C(0x100010) ||
            !raw_read(s, fn - GAME_CAVE_PAD_HOOK_OFF, &bh, sizeof(bh)) ||
            bh.hdr_ver != CAVE_HDR_VERSION ||
            (bh.magic != PHONE_SHARED_MAGIC && bh.magic != FLIGHT_SHARED_MAGIC))
            return NODE_ABSENT;
        if (bh.shared_addr < UINT64_C(0x100000) || !raw_read(s, bh.shared_addr, &ch, sizeof(ch)) ||
            ch.magic != bh.magic || ch.eboot_base != s->eboot_base ||
            ch.orig_pad_read_state < UINT64_C(0x100000) || ch.orig_pad_read_state == fn)
            return NODE_BUSY;
        if (ch.magic != PHONE_SHARED_MAGIC) {
            slot = bh.shared_addr + offsetof(CaveCommonHdr, orig_pad_read_state);
            continue;
        }

        PhoneShared sh;
        if (ch.cave_addr != fn - GAME_CAVE_PAD_HOOK_OFF || (s->attached && s->cave_addr != ch.cave_addr) ||
            !raw_read(s, bh.shared_addr, &sh, sizeof(sh)) ||
            sh.cave_addr != ch.cave_addr || sh.cave_size != ch.cave_size ||
            (sh.version < 1u || sh.version > PHONE_CAVE_VERSION) ||
            sh.shared_size != (sh.version < 3u ? offsetof(PhoneShared, flight) : sizeof(sh)) ||
            !sh.cave_size || sh.cave_size > CAVE_MAX_SIZE)
            return NODE_BUSY;
        if (sh.is_mmap_cave && sh.version == 1u) {
            // The old image can overlap its own metadata. Never reuse or
            // extend that mapping. Only retire it if the header is intact.
            if (bh.shared_addr != ch.cave_addr + 0x3000u || ch.cave_size > CAVE_PAGE_SIZE)
                return NODE_BUSY;
        } else if (!ps5_cave_layout_valid(ch.cave_addr, ch.cave_size, bh.shared_addr, sh.is_mmap_cave))
            return NODE_BUSY;
        if (!sh.is_mmap_cave && (ch.cave_addr < s->eboot_base + GTA6_CAVE_SCAN_START ||
            ch.cave_addr + ch.cave_size > s->eboot_base + GTA6_CAVE_SCAN_END))
            return NODE_BUSY;

        if (!drain_stream(s, &sh)) return NODE_BUSY;
        uint32_t zero = 0;
        uint64_t live_ui = current_ui(s);
        if (live_ui != s->eboot_base + GTA6_RVA_UI_ON_ACQUIRE_ORIG &&
            (!inside_cave(&sh, live_ui) || ch.orig_on_acquire != s->eboot_base + GTA6_RVA_UI_ON_ACQUIRE_ORIG ||
             current_ui(s) != live_ui ||
             !raw_write(s, s->eboot_base + GTA6_RVA_UI_ON_ACQUIRE_SLOT, &ch.orig_on_acquire, sizeof(uint64_t))))
            return NODE_BUSY;
        if (!raw_write(s, bh.shared_addr + offsetof(PhoneShared, script_hook_active), &zero, sizeof(zero)) ||
            !release_script(s, &sh) ||
            !raw_write(s, bh.shared_addr + offsetof(PhoneShared, ready), &zero, sizeof(zero)))
            return NODE_BUSY;
        uint64_t live_fn;
        if (!raw_read(s, slot, &live_fn, sizeof(live_fn)) || live_fn != fn ||
            !raw_write(s, slot, &ch.orig_pad_read_state, sizeof(uint64_t)))
            return NODE_BUSY;
        usleep(60000);
        uint32_t busy;
        if (!raw_read(s, bh.shared_addr + offsetof(PhoneShared, script_busy), &busy, sizeof(busy)) || busy ||
            !raw_read(s, bh.shared_addr + offsetof(PhoneShared, in_tick), &busy, sizeof(busy)) || busy)
            return NODE_BUSY;

        if (previous) *previous = sh;
        if (sh.is_mmap_cave) {
            if (sh.version == 1u)
                return zero_region(s, sh.cave_addr, 0xC000u) ? NODE_RELEASED : NODE_BUSY;
            // Acquires must wait for the new daemon's live movie scan. The
            // movie can still unlink values in this page after we detach.
            return raw_write(s, sh.cave_addr + CAVE_UI_OFFSET + offsetof(CaveUiBlock, ready),
                             &zero, sizeof(zero)) &&
                   zero_region(s, sh.cave_addr, CAVE_UI_OFFSET) &&
                   zero_region(s, sh.cave_addr + CAVE_STREAM_OFFSET, CAVE_STREAM_SIZE)
                       ? NODE_RELEASED : NODE_BUSY;
        }
        return zero_region(s, ch.cave_addr, ch.cave_size) && zero_region(s, bh.shared_addr, sizeof(sh))
                   ? NODE_RELEASED : NODE_BUSY;
    }
    return NODE_BUSY;
}

// Tier-2 allocator: when eboot .text padding or .bss slack is crowded (e.g. VI-Patch + Flying Cars),
// run BootMmapHook ONCE on the pad thread to mmap a private 128 KiB block,
// then immediately unhook and wipe the temporary stub back to zero.
static bool alloc_private_rwx_block(const Ps5GameSession *s, uint64_t fn_mmap, uint64_t *out_blk)
{
    if (!fn_mmap || !out_blk)
        return false;
    *out_blk = 0u;

    uint64_t boot_cave = find_zero_text_gap(s, BOOT_CAVE_BLOB_SIZE, 8u);
    uint64_t boot_state_va = find_zero_rw_block_in_ranges(s, 64u, 0x20u);
    if (!boot_cave || !boot_state_va) {
        ilog("Tier-2 mmap boot unavailable (boot_cave=0x%llx boot_state=0x%llx)",
             (unsigned long long)boot_cave, (unsigned long long)boot_state_va);
        return false;
    }

    uint64_t got_slot = s->eboot_base + GTA6_GOT_SCE_PAD_READ_STATE;
    uint64_t cur_got = 0u;
    if (!raw_read(s, got_slot, &cur_got, sizeof(cur_got)) || cur_got < UINT64_C(0x100000))
        return false;

    BootMmapState st;
    memset(&st, 0, sizeof(st));
    st.orig_pad_read_state = cur_got;
    st.fn_mmap = fn_mmap;
    st.alloc_size = CAVE_PRIVATE_SIZE;
    st.state = 0u;
    st.result = 0u;

    uint8_t blob[BOOT_CAVE_BLOB_SIZE];
    memcpy(blob, kBootCaveBlob, BOOT_CAVE_BLOB_SIZE);
    uint64_t sent = BOOT_MMAP_SENTINEL;
    if (memcmp(blob + BOOT_CAVE_SHARED_IMM_OFF, &sent, 8) != 0)
        return false;
    memcpy(blob + BOOT_CAVE_SHARED_IMM_OFF, &boot_state_va, 8);

    if (!raw_write(s, boot_state_va, &st, sizeof(st)) ||
        !raw_write(s, boot_cave, blob, BOOT_CAVE_BLOB_SIZE))
        return false;

    uint64_t boot_fn = boot_cave + BOOT_CAVE_PAD_HOOK_OFF;
    uint64_t before_boot;
    if (!raw_read(s, got_slot, &before_boot, sizeof(before_boot)) || before_boot != cur_got ||
        !raw_write(s, got_slot, &boot_fn, sizeof(boot_fn)))
        return false;

    uint32_t done = 0u;
    for (int i = 0; i < 150; ++i) {
        usleep(10000);
        if (raw_read(s, boot_state_va + offsetof(BootMmapState, state), &done, 4) && done == 2u)
            break;
    }

    // Never erase executable storage while the GOT might still point to it.
    uint64_t live_fn = 0;
    if (!raw_read(s, got_slot, &live_fn, sizeof(live_fn)) || live_fn != boot_fn ||
        !raw_write(s, got_slot, &cur_got, sizeof(cur_got)) ||
        !raw_read(s, got_slot, &live_fn, sizeof(live_fn)) || live_fn != cur_got)
        return false;
    usleep(50000);
    if (!raw_read(s, boot_state_va + offsetof(BootMmapState, state), &done, 4) || done == 1u)
        return false;

    uint64_t blk = 0u;
    if (done == 2u)
        raw_read(s, boot_state_va + offsetof(BootMmapState, result), &blk, 8);

    if (!zero_region(s, boot_cave, BOOT_CAVE_BLOB_SIZE) || !zero_region(s, boot_state_va, sizeof(st)))
        return false;

    if (blk < UINT64_C(0x100000) ||
        !ps5_cave_layout_valid(blk, GAME_CAVE_BLOB_SIZE, blk + CAVE_SHARED_OFFSET, true))
        return false;
    if (kernel_mprotect(s->pid, (intptr_t)blk, CAVE_MAX_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC) != 0)
        return false;
    // Fault in every page, including both stream pages, before using phys_rw.
    uint8_t *page = calloc(1, CAVE_PAGE_SIZE);
    if (!page) return false;
    bool ok = true;
    for (size_t off = 0; ok && off < CAVE_PRIVATE_SIZE; off += CAVE_PAGE_SIZE) {
        uint32_t chk = 1u;
        ok = kernel_proc_copyin(s->pid, page, (intptr_t)(blk + off), CAVE_PAGE_SIZE) == 0 &&
             phys_rw(s, blk + off + CAVE_PAGE_SIZE - sizeof(chk), &chk, sizeof(chk), false) && !chk;
    }
    free(page);
    if (!ok) return false;

    *out_blk = blk;
    return true;
}

bool ps5_injector_find_and_attach(Ps5GameSession *s)
{
    memset(s, 0, sizeof(*s));
    s->pid = -1;

    if (!find_gta_process(s)) {
        snprintf(s->last_error, sizeof(s->last_error),
                 "Waiting for GTA VI (%s %s).", GTA6_TITLE_ID, GTA6_VERSION_STR);
        return false;
    }

    // Only a validated prior PHON node can release a non-stock UI slot.
    PhoneShared previous = {0};
    UnlinkResult unlink = unlink_got_chain_node(s, &previous);
    if (unlink == NODE_BUSY) {
        set_err(s, "Cannot safely release the previous Phone Menu.");
        return false;
    }
    if (!ui_available(s))
        return false;

    uint64_t got_slot = s->eboot_base + GTA6_GOT_SCE_PAD_READ_STATE;
    uint64_t cur_got = 0;
    if (!raw_read(s, got_slot, &cur_got, sizeof(cur_got)) || cur_got < UINT64_C(0x100000)) {
        set_err(s, "GOT_scePadReadState not ready yet (0x%llx).", (unsigned long long)cur_got);
        return false;
    }

    uint64_t acq_slot = s->eboot_base + GTA6_RVA_UI_ON_ACQUIRE_SLOT;
    const uint64_t orig_acq = s->eboot_base + GTA6_RVA_UI_ON_ACQUIRE_ORIG;

    uint64_t cave_addr = 0u, shared_addr = 0u, preset_ui_addr = 0u, preset_stream_addr = 0u;
    bool is_mmap_cave = unlink == NODE_RELEASED && previous.is_mmap_cave &&
                        previous.version == PHONE_CAVE_VERSION;
    if (is_mmap_cave)
        cave_addr = previous.cave_addr;

    uint64_t orig_pad = cur_got;
    uint64_t fn_time = resolve_target_sym(s->pid, "sceKernelGetProcessTime");
    uint64_t fn_mmap = resolve_target_sym(s->pid, "mmap");
    uint64_t fn_vib = resolve_target_sym(s->pid, "scePadSetVibration");

    // Tier-1 fast path: clean zero gap in eboot .text padding + EOF .bss slack.
    if (!cave_addr) {
        cave_addr = find_zero_text_gap(s, GAME_CAVE_BLOB_SIZE, 16u);
        if (cave_addr && !shared_addr)
            shared_addr = find_zero_rw_block_in_ranges(s, sizeof(PhoneShared), 0x100u);
        if (!cave_addr || !shared_addr) {
            // Tier-2 automatic fallback: private 128 KiB block via one-shot mmap stub!
            // Guarantees coexistence with VI-Patch + Flying Cars with ZERO .text/.bss collision!
            uint64_t blk = 0u;
            if (!alloc_private_rwx_block(s, fn_mmap, &blk)) {
                set_err(s, "No free cave in eboot.bin and Tier-2 mmap fallback failed.");
                return false;
            }
            cave_addr = blk;
            is_mmap_cave = true;
            if (!raw_read(s, got_slot, &orig_pad, sizeof(orig_pad)) || orig_pad < UINT64_C(0x100000))
                return false;
        }
    }

    if (is_mmap_cave) {
        shared_addr = cave_addr + CAVE_SHARED_OFFSET;
        preset_ui_addr = cave_addr + CAVE_UI_OFFSET;
        preset_stream_addr = cave_addr + CAVE_STREAM_OFFSET;
    }
    if (!ps5_cave_layout_valid(cave_addr, GAME_CAVE_BLOB_SIZE, shared_addr, is_mmap_cave)) {
        set_err(s, "Invalid cave or overlapping shared data.");
        return false;
    }

    ilog("Installing PHON cave @ 0x%llx (%u B, %s), shared @ 0x%llx (%zu B), nextPad=0x%llx",
         (unsigned long long)cave_addr, GAME_CAVE_BLOB_SIZE,
         is_mmap_cave ? "private-mmap" : "eboot-text",
         (unsigned long long)shared_addr, sizeof(PhoneShared),
         (unsigned long long)orig_pad);

    // 1. Write PhoneShared first.
    PhoneShared init_sh;
    memset(&init_sh, 0, sizeof(init_sh));
    init_sh.magic = PHONE_SHARED_MAGIC;
    init_sh.version = PHONE_CAVE_VERSION;
    init_sh.ready = 1u;
    init_sh.cave_size = GAME_CAVE_BLOB_SIZE;
    init_sh.cave_addr = cave_addr;
    init_sh.eboot_base = s->eboot_base;
    init_sh.orig_pad_read_state = orig_pad;
    init_sh.orig_on_acquire = orig_acq;
    init_sh.fn_get_process_time = fn_time;
    init_sh.fn_mmap = fn_mmap;
    init_sh.ui_block_addr = preset_ui_addr;
    init_sh.ui_alloc_tried = (preset_ui_addr != 0u) ? 1u : 0u;
    init_sh.stream_block_addr = preset_stream_addr;
    init_sh.stream_alloc_tried = (preset_stream_addr != 0u) ? 1u : 0u;
    init_sh.script_hook_active = 0u;
    init_sh.shared_size = (uint32_t)sizeof(PhoneShared);
    init_sh.is_mmap_cave = is_mmap_cave ? 1u : 0u;
    init_sh.c_9 = 9.0f;
    init_sh.c_32 = 32.0f;
    init_sh.c_inv32 = 0.03125f;
    init_sh.c_zero = 0.0f;
    init_sh.primary_pad_handle = -1;
    init_sh.fn_pad_set_vibration = fn_vib;

    if (!raw_write(s, shared_addr, &init_sh, sizeof(init_sh))) {
        set_err(s, "Failed writing PhoneShared at 0x%llx.", (unsigned long long)shared_addr);
        return false;
    }

    // 2. Patch both 64-bit shared_addr slots (header + movabs immediate) and write XO cave.
    uint8_t *blob = (uint8_t *)malloc(GAME_CAVE_BLOB_SIZE);
    if (!blob) {
        set_err(s, "Out of memory preparing cave image.");
        return false;
    }
    memcpy(blob, kGameCaveBlob, GAME_CAVE_BLOB_SIZE);
    uint64_t exp_imm = PHONE_SHARED_SENTINEL;
    uint64_t exp_hdr = PHONE_SHARED_HDR_SENTINEL;
    if (memcmp(blob + GAME_CAVE_SHARED_IMM_OFF, &exp_imm, 8) != 0 ||
        memcmp(blob + GAME_CAVE_HDR_SHARED_OFF, &exp_hdr, 8) != 0) {
        free(blob);
        set_err(s, "Internal error: cave sentinel mismatch.");
        return false;
    }
    memcpy(blob + GAME_CAVE_SHARED_IMM_OFF, &shared_addr, 8);
    memcpy(blob + GAME_CAVE_HDR_SHARED_OFF, &shared_addr, 8);

    if (!raw_write(s, cave_addr, blob, GAME_CAVE_BLOB_SIZE)) {
        free(blob);
        set_err(s, "Failed writing XO cave blob to 0x%llx.", (unsigned long long)cave_addr);
        return false;
    }

    uint8_t *verify = (uint8_t *)malloc(GAME_CAVE_BLOB_SIZE);
    bool match = verify && raw_read(s, cave_addr, verify, GAME_CAVE_BLOB_SIZE) &&
                 memcmp(verify, blob, GAME_CAVE_BLOB_SIZE) == 0;
    free(verify);
    free(blob);
    if (!match) {
        set_err(s, "XO cave read-back verification failed at 0x%llx.", (unsigned long long)cave_addr);
        return false;
    }

    // 3. Atomically push our hook onto the head of GOT_scePadReadState.
    uint64_t hook_addr = cave_addr + GAME_CAVE_PAD_HOOK_OFF;
    uint64_t live_pad;
    if (!raw_read(s, got_slot, &live_pad, sizeof(live_pad)) || live_pad != orig_pad ||
        !raw_write(s, got_slot, &hook_addr, sizeof(hook_addr))) {
        set_err(s, "Failed patching GOT_scePadReadState.");
        return false;
    }

    s->cave_addr = cave_addr;
    s->shared_addr = shared_addr;
    s->orig_pad_read_state = orig_pad;
    s->is_mmap_cave = is_mmap_cave;
    s->attached = true;

    // Setup may have taken several frames. Never use the earlier UI sample
    // here or tell the caller that a controller-only attachment succeeded.
    uint64_t ui_hook = cave_addr + GAME_CAVE_UI_HOOK_OFF;
    if (!ui_available(s)) {
        ps5_injector_detach(s);
        return false;
    }
    if (raw_write(s, acq_slot, &ui_hook, sizeof(ui_hook)))
        s->orig_on_acquire = orig_acq;
    s->ui_owner = ps5_injector_ui_owner(s);
    if (!s->orig_on_acquire || s->ui_owner != PHONE_UI_OURS) {
        snprintf(s->last_error, sizeof(s->last_error), "Could not confirm Phone Menu UI ownership.");
        ps5_injector_detach(s);
        return false;
    }
    ilog("Hooked OnAcquire slot -> 0x%llx", (unsigned long long)ui_hook);

    // Optional script-thread hook at GTA6_RVA_SCRIPT_TICK_CALL_SITE for live Stream Effects.
    // Only patches when the exact stock `call GTA6_RVA_PHYSICS_LOCK` bytes are verified.
    uint64_t site_va = s->eboot_base + GTA6_RVA_SCRIPT_TICK_CALL_SITE;
    uint8_t orig5[5] = {0};
    uint8_t patch5[5] = {0};
    uint8_t tramp[CAVE_TRAMP_SIZE], verify_stub[CAVE_TRAMP_SIZE], live[5];
    uint64_t target = cave_addr + GAME_CAVE_SCRIPT_HOOK_OFF;
    uint64_t tramp_va = ps5_script_needs_trampoline(site_va, target) ?
                        find_zero_text_gap(s, sizeof(tramp), 16u) : 0u;
    if (raw_read(s, site_va, orig5, sizeof(orig5)) &&
        ps5_build_script_trampoline(s->eboot_base, site_va, tramp_va, target, orig5, patch5, tramp)) {
        uint32_t one = 1u;
        bool stub_ok = !tramp_va || (raw_write(s, tramp_va, tramp, sizeof(tramp)) &&
                       raw_read(s, tramp_va, verify_stub, sizeof(tramp)) &&
                       !memcmp(verify_stub, tramp, sizeof(tramp)));
        if (stub_ok && raw_read(s, site_va, live, sizeof(live)) && !memcmp(live, orig5, sizeof(live)) &&
            raw_write(s, site_va, patch5, sizeof(patch5)) && raw_read(s, site_va, live, sizeof(live)) &&
            !memcmp(live, patch5, sizeof(live)) &&
            raw_write(s, shared_addr + offsetof(PhoneShared, script_hook_active), &one, sizeof(one))) {
            s->script_hook_installed = true;
            ilog("ScriptTick target 0x%llx, trampoline 0x%llx",
                 (unsigned long long)target, (unsigned long long)tramp_va);
        } else {
            // A failed readback may follow a successful call-site write.
            // Do not clear the stub until stock bytes have been confirmed.
            if (raw_read(s, site_va, live, sizeof(live)) && !memcmp(live, orig5, sizeof(live))) {
                if (tramp_va && stub_ok) zero_region(s, tramp_va, sizeof(tramp));
            } else if (!release_script(s, &init_sh)) {
                set_err(s, "Unable to verify ScriptTick rollback.");
                ps5_injector_detach(s);
                return false;
            }
        }
    }
    if (!s->script_hook_installed)
        ilog("ScriptTick unavailable, continuing with RW-only effects.");

    ilog("Attached cleanly! GOT_scePadReadState -> 0x%llx (chained -> 0x%llx)",
         (unsigned long long)hook_addr, (unsigned long long)orig_pad);
    return true;
}

void ps5_injector_detach(Ps5GameSession *s)
{
    if (!s || !s->attached)
        return;
    if (ps5_injector_process_alive(s)) {
        uint64_t live_phone_obj = 0u;
        ps5_injector_find_movies(s, &live_phone_obj, NULL, NULL);
        bool phone_live = live_phone_obj != 0;
        if (s->orig_on_acquire && s->ui_block_addr &&
            ps5_injector_ui_owner(s) == PHONE_UI_OURS) {
            if (phone_live) ps5_injector_set_native_label_visible(s, true);
            uint32_t one = 1u;
            uint32_t hide_seq = UINT32_C(0x7FFFFFFF);
            raw_write(s, s->ui_block_addr + offsetof(CaveUiBlock, hide_all), &one, sizeof(one));
            raw_write(s, s->ui_block_addr + offsetof(CaveUiBlock, render_seq), &hide_seq, sizeof(hide_seq));
            // Give both movies an acquire, including when the phone is closed.
            for (unsigned i = 0; i < 12; ++i) {
                usleep(10000);
                uint32_t hidden = 0;
                if (i >= 5 && raw_read(s, s->ui_block_addr + offsetof(CaveUiBlock, hud_hidden),
                                       &hidden, sizeof(hidden)) && hidden) break;
            }
        }

        if (s->shared_addr) {
            uint32_t stop_ticks = 4u;
            raw_write(s, s->shared_addr + offsetof(PhoneShared, rumble_stop_ticks),
                      &stop_ticks, sizeof(stop_ticks));
            usleep(20000);
        }

        // Unlink ONLY our own PHON node from the GOT chain so FLY6 (if chained above us) stays intact!
        if (unlink_got_chain_node(s, NULL) != NODE_RELEASED)
            ilog("Ownership changed or unreadable. Leaving Phone Menu storage intact.");
        s->script_hook_installed = false;
        ilog("Detached PHON (phone_live=%u, mmap=%u)",
             phone_live ? 1u : 0u, s->is_mmap_cave ? 1u : 0u);
    }
    s->attached = false;
}

bool ps5_injector_process_alive(const Ps5GameSession *s)
{
    if (!s || s->pid <= 0)
        return false;
    return kill(s->pid, 0) == 0 || errno == EPERM;
}

bool ps5_injector_read_shared(const Ps5GameSession *s, PhoneShared *out)
{
    if (!s || !s->attached || !out)
        return false;
    return raw_read(s, s->shared_addr, out, sizeof(*out));
}

bool ps5_injector_read_game_state(const Ps5GameSession *s, uint32_t *out_flags)
{
    if (!s || !s->attached || !out_flags)
        return false;
    return raw_read(s, s->eboot_base + GTA6_RVA_GAME_STATE_FLAGS, out_flags, sizeof(*out_flags));
}

size_t ps5_injector_dump_ui_movies(const Ps5GameSession *s, char *out, size_t cap)
{
    if (!out || cap == 0)
        return 0;
    if (!s || !s->attached)
        return (size_t)snprintf(out, cap, "not attached\n");

    size_t pos = 0;
    uint32_t gsf = 0;
    uint64_t acq = 0, list = 0, entries = 0;
    uint32_t count = 0;
    raw_read(s, s->eboot_base + GTA6_RVA_GAME_STATE_FLAGS, &gsf, sizeof(gsf));
    raw_read(s, s->eboot_base + GTA6_RVA_UI_ON_ACQUIRE_SLOT, &acq, sizeof(acq));
    raw_read(s, s->eboot_base + GTA6_RVA_UI_MOVIE_LIST, &list, sizeof(list));
    if (list > UINT64_C(0x100000)) {
        raw_read(s, list + 0x1Cu, &count, sizeof(count));
        raw_read(s, list + 0x20u, &entries, sizeof(entries));
    }

    int n = snprintf(out + pos, cap - pos,
                     "GameStateFlags=0x%08x OnAcquire=0x%llx list=0x%llx count=%u mmap=%u\n",
                     gsf, (unsigned long long)acq, (unsigned long long)list, count,
                     s->is_mmap_cave ? 1u : 0u);
    if (n > 0) pos += ((size_t)n < cap - pos) ? (size_t)n : (cap - pos - 1);

    if (!list || !entries || count == 0)
        return pos;

    uint32_t limit = count < 64u ? count : 64u;
    for (uint32_t i = 0; i < limit && pos + 96 < cap; ++i) {
        uint64_t entry = 0, obj = 0, desc = 0, movie = 0, info = 0, name_ptr = 0;
        if (!raw_read(s, entries + (uint64_t)i * 8u, &entry, 8) || entry < UINT64_C(0x100000)) continue;
        if (!raw_read(s, entry + 0x1348u, &obj, 8) || obj < UINT64_C(0x100000)) continue;
        if (!raw_read(s, obj + 0xC0u, &desc, 8) || desc < UINT64_C(0x100000)) continue;
        raw_read(s, desc + 0x18u, &movie, 8);
        raw_read(s, desc + 0x48u, &info, 8);
        char name[96];
        memset(name, 0, sizeof(name));
        if (info > UINT64_C(0x100000) && raw_read(s, info + 0x68u, &name_ptr, 8) &&
            name_ptr > UINT64_C(0x100000)) {
            raw_read(s, name_ptr, name, sizeof(name) - 1);
            for (size_t k = 0; k < sizeof(name) - 1 && name[k]; ++k) {
                if ((unsigned char)name[k] < 0x20 || (unsigned char)name[k] > 0x7E)
                    name[k] = '?';
            }
        }
        n = snprintf(out + pos, cap - pos, "[%02u] obj=0x%llx movie=0x%llx name=\"%s\"\n",
                     i, (unsigned long long)obj, (unsigned long long)movie, name);
        if (n > 0) pos += ((size_t)n < cap - pos) ? (size_t)n : (cap - pos - 1);
    }
    return pos;
}

static bool movie_pointer(const Ps5GameSession *s, uint64_t addr, uint64_t *out, bool *complete)
{
    if (!raw_read(s, addr, out, sizeof(*out))) {
        *complete = false;
        return false;
    }
    return *out >= UINT64_C(0x100000);
}

bool ps5_injector_find_movies(const Ps5GameSession *s, uint64_t *out_obj,
                              uint64_t *out_movie, HudCandidates *hud)
{
    if (out_obj) *out_obj = 0;
    if (out_movie) *out_movie = 0;
    if (hud) memset(hud, 0, sizeof(*hud));
    if (!s || !s->attached)
        return false;

    uint64_t list = 0, entries = 0;
    uint32_t count = 0;
    if (!raw_read(s, s->eboot_base + GTA6_RVA_UI_MOVIE_LIST, &list, 8) || list < UINT64_C(0x100000))
        return false;
    if (!raw_read(s, list + 0x1Cu, &count, 4))
        return false;
    if (!count) return true;
    if (!raw_read(s, list + 0x20u, &entries, 8) || entries < UINT64_C(0x100000))
        return false;

    bool found = false;
    uint32_t lim = count < 64u ? count : 64u;
    bool complete = count == lim;
    for (uint32_t i = 0; i < lim; ++i) {
        uint64_t entry = 0, obj = 0, desc = 0, info = 0, name_ptr = 0;
        if (!movie_pointer(s, entries + (uint64_t)i * 8u, &entry, &complete) ||
            !movie_pointer(s, entry + 0x1348u, &obj, &complete) ||
            !movie_pointer(s, obj + 0xC0u, &desc, &complete) ||
            !movie_pointer(s, desc + 0x48u, &info, &complete) ||
            !movie_pointer(s, info + 0x68u, &name_ptr, &complete)) continue;
        char name[96];
        memset(name, 0, sizeof(name));
        if (!raw_read(s, name_ptr, name, sizeof(name) - 1)) {
            complete = false;
            continue;
        }
        if (hud && strstr(name, ",777088,") && strstr(name, "(1063842)"))
            hud->hud_pause_hide = 1;
        bool phone = strstr(name, ",1379793,") != NULL;
        if (!phone && (!hud || !ps5_hud_candidate(name))) continue;
        uint64_t movie = 0;
        if (!movie_pointer(s, desc + 0x18u, &movie, &complete)) continue;
        if (phone) {
            if (found) continue;
            if (out_obj) *out_obj = obj;
            if (out_movie) *out_movie = movie;
            found = true;
            if (!hud) break;
        } else if (hud->count < HUD_MAX_MOVIES) {
            hud->movies[hud->count++] = (HudMovie){obj, movie};
        } else complete = false;
    }
    return complete;
}

bool ps5_injector_publish_hud(const Ps5GameSession *s, const HudCandidates *hud, uint32_t seq)
{
    if (!s || !s->attached || !s->ui_block_addr || !hud) return false;
    uint64_t addr = s->ui_block_addr + offsetof(CaveUiBlock, hud_candidates_seq);
    uint32_t writing = seq - 1;
    return raw_write(s, addr, &writing, sizeof(writing)) &&
           raw_write(s, s->ui_block_addr + offsetof(CaveUiBlock, hud_candidates), hud, sizeof(*hud)) &&
           raw_write(s, addr, &seq, sizeof(seq));
}

bool ps5_injector_init_ui_block(Ps5GameSession *s, uint64_t ui_block_addr)
{
    if (!s || !s->attached || ui_block_addr < UINT64_C(0x100000) ||
        (s->is_mmap_cave && ui_block_addr != s->cave_addr + CAVE_UI_OFFSET))
        return false;
    CaveUiBlock *old = malloc(sizeof(*old));
    if (!old) return false;
    if (!raw_read(s, ui_block_addr, old, sizeof(*old))) {
        free(old);
        return false;
    }
    HudCandidates live = {0};
    if (old->hud_root_ok == 1 && old->hud_target_obj && old->hud_movie &&
        !ps5_injector_find_movies(s, NULL, NULL, &live) &&
        !hud_has_movie(&live, old->hud_target_obj, old->hud_movie)) {
        // An incomplete scan cannot establish that the movie unloaded.
        free(old);
        return false;
    }

    // Reuse the heap snapshot. Never write stale linkage over a live list,
    // even at the same address: the engine may have linked another value.
    CaveUiBlock *init_ui = old;
    bool keep = ps5_prepare_ui_block(init_ui, &live);
    size_t tail = offsetof(CaveUiBlock, tag_prefix);
    size_t banner = offsetof(CaveUiBlock, hud_banner_val);
    size_t after = banner + sizeof(CaveUiVal);
    bool ok = raw_write(s, ui_block_addr, init_ui, offsetof(CaveUiBlock, _retired_before_hud)) &&
              raw_write(s, ui_block_addr + tail, (uint8_t *)init_ui + tail,
                        (keep ? banner : sizeof(*init_ui)) - tail);
    if (ok && keep)
        ok = raw_write(s, ui_block_addr + after, (uint8_t *)init_ui + after, sizeof(*init_ui) - after);
    if (ok && !keep)
        ok = raw_write(s, ui_block_addr + offsetof(CaveUiBlock, hud_vals),
                       init_ui->hud_vals, sizeof(init_ui->hud_vals));
    free(init_ui);
    if (!ok)
        return false;

    uint32_t one = 1u;
    if (!raw_write(s, ui_block_addr + offsetof(CaveUiBlock, ready), &one, sizeof(one)))
        return false;
    s->ui_block_addr = ui_block_addr;
    ilog("Initialized CaveUiBlock @ 0x%llx (%zu B)",
         (unsigned long long)ui_block_addr, sizeof(CaveUiBlock));
    return true;
}

bool ps5_injector_read_ui_telemetry(const Ps5GameSession *s, CaveUiBlock *out)
{
    if (!s || !s->attached || !s->ui_block_addr || !out)
        return false;
    return raw_read(s, s->ui_block_addr, out, offsetof(CaveUiBlock, str));
}

static bool find_home_container(const Ps5GameSession *s,
                                uint64_t *out_harr, uint64_t *out_hcnt, int *out_home_idx)
{
    CaveUiVal rval;
    memset(&rval, 0, sizeof(rval));
    if (!raw_read(s, s->ui_block_addr + offsetof(CaveUiBlock, vals) +
                         (size_t)UI_VAL_ROOT * sizeof(CaveUiVal),
                  &rval, sizeof(rval)))
        return false;
    if (!rval.type || rval.value < UINT64_C(0x100000))
        return false;

    uint64_t rdisp = 0, rarr = 0, rcnt = 0;
    if (!raw_read(s, rval.value + 0x88u, &rdisp, 8) || rdisp < UINT64_C(0x100000))
        return false;
    if (!raw_read(s, rdisp + 0xD8u, &rarr, 8) || !raw_read(s, rdisp + 0xE0u, &rcnt, 8))
        return false;
    if (rarr < UINT64_C(0x100000) || rcnt == 0u || rcnt > 128u)
        return false;

    uint64_t rents[128];
    uint64_t scan_n = rcnt < 64u ? rcnt : 64u;
    if (!raw_read(s, rarr, rents, (size_t)scan_n * 16u))
        return false;

    const uint64_t sprite_vtbl = s->eboot_base + UINT64_C(0x0A3E1258);
    for (uint64_t i = 0; i < scan_n; ++i) {
        uint64_t ch = rents[i * 2];
        if (ch < UINT64_C(0x100000))
            continue;
        uint64_t vt = 0, arr = 0, cnt = 0;
        if (!raw_read(s, ch, &vt, 8) || vt != sprite_vtbl)
            continue;
        if (!raw_read(s, ch + 0xD8u, &arr, 8) || !raw_read(s, ch + 0xE0u, &cnt, 8))
            continue;
        if (arr >= UINT64_C(0x100000) && cnt >= 24u && cnt <= 64u) {
            if (out_harr) *out_harr = arr;
            if (out_hcnt) *out_hcnt = cnt;
            if (out_home_idx) *out_home_idx = (int)i;
            return true;
        }
    }
    return false;
}

bool ps5_injector_set_native_label_visible(const Ps5GameSession *s, bool visible)
{
    if (!s || !s->attached || !s->ui_block_addr)
        return false;
    uint64_t harr = 0, hcnt = 0;
    if (!find_home_container(s, &harr, &hcnt, NULL) || hcnt < 24u || hcnt > 40u)
        return false;

    uint64_t h14 = 0, rn = 0, tc = 0;
    uint32_t fl = 0;
    if (!raw_read(s, harr + 14u * 16u, &h14, 8) || h14 < UINT64_C(0x100000)) return false;
    if (!raw_read(s, h14 + 0x48u, &rn, 8) || rn < UINT64_C(0x100000))       return false;
    if (!raw_read(s, rn + 0x28u, &tc, 8) || tc < UINT64_C(0x100000))        return false;
    if (!raw_read(s, tc + 0x40u, &fl, 4))                                   return false;

    uint32_t next_fl = visible ? (fl | UINT32_C(0x00010000)) : (fl & ~UINT32_C(0x00010000));
    if (next_fl == fl)
        return true;
    return raw_write(s, tc + 0x40u, &next_fl, 4);
}

bool ps5_injector_read_phone_home_state(const Ps5GameSession *s, PhoneHomeSample *out)
{
    if (!s || !s->attached || !s->ui_block_addr || !out)
        return false;

    uint64_t harr = 0, hcnt = 0;
    memset(out, 0, sizeof(*out));
    if (!find_home_container(s, &harr, &hcnt, &out->home_index))
        return false;
    out->child_count = (int)hcnt;
    int n = out->child_count - PHONE_FIRST_ICON;
    if (n <= PHONE_HIJACK_APP_IDX || n > PHONE_HOME_MAX_ITEMS)
        return true;

    uint64_t ents[PHONE_HOME_MAX_ITEMS * 2];
    if (!raw_read(s, harr + PHONE_FIRST_ICON * 16u, ents, (size_t)n * 16u))
        return false;

    for (int i = 0; i < n; ++i) {
        uint64_t ap = ents[i * 2];
        if (ap < UINT64_C(0x100000)) continue;
        uint64_t rn = 0, nd = 0;
        if (!raw_read(s, ap + 0x48u, &rn, 8) || rn < UINT64_C(0x100000)) continue;
        if (!raw_read(s, rn + 0x28u, &nd, 8) || nd < UINT64_C(0x100000)) continue;
        out->measured[i] = raw_read(s, nd + 0x50u, out->bounds[i], sizeof(out->bounds[i]));
    }
    return true;
}

bool ps5_injector_clear_cheat_save_block(const Ps5GameSession *s, uint32_t *out_cleared_mask)
{
    if (out_cleared_mask) *out_cleared_mask = 0u;
    if (!s || !s->attached)
        return false;

    uint32_t cleared = 0u;
    uint32_t sess_bits = 0u;
    if (raw_read(s, s->eboot_base + GTA6_RVA_CHEAT_SESSION_BITS, &sess_bits, sizeof(sess_bits))) {
        if ((sess_bits & GTA6_CHEAT_SESSION_BIT_USED) != 0u) {
            sess_bits &= ~GTA6_CHEAT_SESSION_BIT_USED;
            if (raw_write(s, s->eboot_base + GTA6_RVA_CHEAT_SESSION_BITS, &sess_bits, sizeof(sess_bits)))
                cleared |= 1u;
        }
    }

    uint64_t guard_ptr = 0u;
    if (raw_read(s, s->eboot_base + GTA6_RVA_CHEAT_SAVE_GUARD_PTR, &guard_ptr, sizeof(guard_ptr)) &&
        guard_ptr >= UINT64_C(0x100000) && guard_ptr < UINT64_C(0x100000000000)) {
        uint32_t flags = 0u;
        if (raw_read(s, guard_ptr + GTA6_CHEAT_SAVE_GUARD_OFF, &flags, sizeof(flags)) &&
            (flags & GTA6_CHEAT_SAVE_GUARD_BIT) != 0u) {
            flags &= ~GTA6_CHEAT_SAVE_GUARD_BIT;
            if (raw_write(s, guard_ptr + GTA6_CHEAT_SAVE_GUARD_OFF, &flags, sizeof(flags)))
                cleared |= 2u;
        }
    }

    if (out_cleared_mask) *out_cleared_mask = cleared;
    return true;
}

bool ps5_injector_write_phone_ui(const Ps5GameSession *s,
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
                                 uint32_t next_render_seq)
{
    if (!s || !s->attached || !s->ui_block_addr)
        return false;
    uint64_t ui_base = s->ui_block_addr;
    if (circle_count > CAVE_UI_MAX_CIRCLES) circle_count = CAVE_UI_MAX_CIRCLES;
    if (slot_count > CAVE_UI_MAX_SLOTS)     slot_count = CAVE_UI_MAX_SLOTS;
    if (!polys)                             poly_count = 0u;
    if (poly_count > CAVE_UI_MAX_POLYS)     poly_count = CAVE_UI_MAX_POLYS;

    if (poly_count > 0u) {
        if (!raw_write(s, ui_base + offsetof(CaveUiBlock, polys),
                       polys, (size_t)poly_count * sizeof(CaveUiPoly)))
            return false;
    }
    if (circles && circle_count > 0u) {
        if (!raw_write(s, ui_base + offsetof(CaveUiBlock, circles),
                       circles, (size_t)circle_count * sizeof(CaveUiEllipse)))
            return false;
    }
    if (slots && slot_count > 0u) {
        if (!raw_write(s, ui_base + offsetof(CaveUiBlock, slots),
                       slots, (size_t)slot_count * sizeof(CaveUiSlot)))
            return false;
    }
    uint32_t hide_lbl = hide_native_label ? 1u : 0u;
    if (!raw_write(s, ui_base + offsetof(CaveUiBlock, hide_native_label), &hide_lbl, sizeof(hide_lbl)))
        return false;
    if (home_child_idx >= 0) {
        float hidx = (float)home_child_idx;
        float lidx = 14.0f;
        if (!raw_write(s, ui_base + offsetof(CaveUiBlock, home_child_idx), &hidx, sizeof(hidx))) return false;
        if (!raw_write(s, ui_base + offsetof(CaveUiBlock, lbl_child_idx), &lidx, sizeof(lidx)))  return false;
    }
    if (!raw_write(s, ui_base + offsetof(CaveUiBlock, circle_count), &circle_count, sizeof(circle_count))) return false;
    if (!raw_write(s, ui_base + offsetof(CaveUiBlock, poly_count), &poly_count, sizeof(poly_count)))       return false;
    if (!raw_write(s, ui_base + offsetof(CaveUiBlock, slot_count), &slot_count, sizeof(slot_count)))       return false;
    if (!raw_write(s, ui_base + offsetof(CaveUiBlock, phone_gen), &phone_gen, sizeof(phone_gen)))          return false;
    if (!raw_write(s, ui_base + offsetof(CaveUiBlock, target_obj), &target_obj, sizeof(target_obj)))       return false;
    return raw_write(s, ui_base + offsetof(CaveUiBlock, render_seq), &next_render_seq, sizeof(next_render_seq));
}

bool ps5_injector_lookup_model(const Ps5GameSession *s, uint64_t hash, uint32_t *out_model)
{
    if (out_model) *out_model = 0u;
    if (!s || !s->attached || !out_model || hash == 0u)
        return false;

    uint64_t map = s->eboot_base + GTA6_RVA_ARCHETYPE_MAP;
    uint32_t buckets = 0u;
    if (!raw_read(s, map + 4u, &buckets, sizeof(buckets)) || buckets == 0u || buckets > 65536u)
        return false;

    uint64_t b_addr = map + 8u + (hash % (uint64_t)buckets) * 0x58u;
    uint8_t bb[0x58];
    if (!raw_read(s, b_addr, bb, sizeof(bb)))
        return false;

    uint32_t n = 0u, ex = 0u;
    uint64_t keys_p = 0u, vals_p = 0u, exl_p = 0u, arr_p = 0u;
    uint16_t cnt = 0u;
    memcpy(&n,      bb + 0x04, 4);
    memcpy(&keys_p, bb + 0x08, 8);
    memcpy(&vals_p, bb + 0x18, 8);
    memcpy(&ex,     bb + 0x24, 4);
    memcpy(&exl_p,  bb + 0x28, 8);
    memcpy(&arr_p,  bb + 0x48, 8);
    memcpy(&cnt,    bb + 0x50, 2);

    uint32_t v = 0u;
    bool found = false;
    if (n > 0u && n <= 4096u && keys_p >= UINT64_C(0x100000) && vals_p >= UINT64_C(0x100000)) {
        uint64_t *keys = (uint64_t *)malloc((size_t)n * 8u);
        uint32_t *vals = (uint32_t *)malloc((size_t)n * 4u);
        if (keys && vals &&
            raw_read(s, keys_p, keys, (size_t)n * 8u) &&
            raw_read(s, vals_p, vals, (size_t)n * 4u)) {
            for (uint32_t i = 0; i < n; ++i) {
                if (keys[i] == hash) { v = vals[i]; found = true; break; }
            }
        }
        free(keys);
        free(vals);
    }

    if (!found && cnt > 0u && cnt <= 4096u && arr_p >= UINT64_C(0x100000)) {
        uint8_t *arr = (uint8_t *)malloc((size_t)cnt * 16u);
        if (arr && raw_read(s, arr_p, arr, (size_t)cnt * 16u)) {
            for (uint32_t i = 0; i < cnt; ++i) {
                uint64_t k = 0u;
                memcpy(&k, arr + (size_t)i * 16u, 8);
                if (k == hash) { memcpy(&v, arr + (size_t)i * 16u + 8u, 4); found = true; break; }
            }
        }
        free(arr);
    }
    if (!found)
        return false;

    if (ex > 0u && ex <= 4096u && exl_p >= UINT64_C(0x100000)) {
        uint32_t *exl = (uint32_t *)malloc((size_t)ex * 4u);
        bool excluded = false;
        if (exl && raw_read(s, exl_p, exl, (size_t)ex * 4u)) {
            for (uint32_t i = 0; i < ex; ++i) {
                if (((v ^ exl[i]) & 0x3FFFFFu) == 0u) { excluded = true; break; }
            }
        }
        free(exl);
        if (excluded)
            return false;
    }

    *out_model = v;
    return true;
}

bool ps5_injector_prep_stream(const Ps5GameSession *s, uint32_t model)
{
    if (!s || !s->attached)
        return false;
    struct { uint16_t req, pad; uint32_t model; uint8_t aux[16]; } init_st;
    memset(&init_st, 0, sizeof(init_st));
    init_st.model = model;
    return raw_write(s, s->shared_addr + offsetof(PhoneShared, stream_req), &init_st, sizeof(init_st));
}

bool ps5_injector_read_last_cheat_veh(const Ps5GameSession *s, uint32_t *out_handle)
{
    if (out_handle) *out_handle = 0u;
    if (!s || !s->attached || !out_handle) return false;
    return raw_read(s, s->eboot_base + GTA6_RVA_LAST_CHEAT_VEH, out_handle, sizeof(*out_handle));
}

bool ps5_injector_write_last_cheat_veh(const Ps5GameSession *s, uint32_t handle)
{
    if (!s || !s->attached) return false;
    return raw_write(s, s->eboot_base + GTA6_RVA_LAST_CHEAT_VEH, &handle, sizeof(handle));
}

bool ps5_injector_read_entity_pos(const Ps5GameSession *s, uint64_t ent_ptr, float out_pos[3])
{
    if (out_pos) memset(out_pos, 0, sizeof(float) * 3u);
    if (!s || !s->attached || ent_ptr < UINT64_C(0x100000) || !out_pos) return false;
    uint8_t p[16];
    if (!raw_read(s, ent_ptr + 0x70u, p, sizeof(p))) return false;
    float lx, ly, lz; int16_t sx, sy;
    memcpy(&lx, p + 0, 4); memcpy(&ly, p + 4, 4); memcpy(&lz, p + 8, 4);
    memcpy(&sx, p + 12, 2); memcpy(&sy, p + 14, 2);
    out_pos[0] = (float)sx * 32.0f + lx;
    out_pos[1] = (float)sy * 32.0f + ly;
    out_pos[2] = lz;
    return true;
}

bool ps5_injector_resolve_veh_handle(const Ps5GameSession *s, uint32_t handle,
                                     uint64_t *out_ptr, float out_xform[12], float out_pos[3])
{
    if (out_ptr) *out_ptr = 0u;
    if (out_xform) memset(out_xform, 0, sizeof(float) * 12u);
    if (out_pos) memset(out_pos, 0, sizeof(float) * 3u);
    if (!s || !s->attached || !handle) return false;
    uint32_t slot = handle & 0x1FFFFu;
    if (slot == 0x1FFFFu || ((handle >> 17) & 0x1Fu) != GTA6_HANDLE_TYPE_VEHICLE) return false;

    uint64_t pool_ptr = 0u;
    if (!raw_read(s, s->eboot_base + GTA6_RVA_VEHICLE_POOL_PTR, &pool_ptr, 8) || pool_ptr < UINT64_C(0x100000))
        return false;
    uint8_t hdr[0x30];
    if (!raw_read(s, pool_ptr, hdr, sizeof(hdr))) return false;
    uint64_t pbase = 0u; uint32_t stride = 0u, cap = 0u;
    memcpy(&pbase, hdr + GTA6_POOL_BASE_OFF, 8);
    memcpy(&stride, hdr + GTA6_POOL_STRIDE_OFF, 4);
    memcpy(&cap, hdr + GTA6_POOL_CAP_OFF, 4);
    if (pbase < UINT64_C(0x100000) || !stride || slot >= cap) return false;

    uint64_t ent = pbase + (uint64_t)slot * stride;
    uint8_t body[0x60];
    if (!raw_read(s, ent + 0x40u, body, sizeof(body))) return false;
    uint32_t ent_h = 0u;
    memcpy(&ent_h, body + 0x5C, 4);
    if (ent_h != handle) return false;

    if (out_ptr) *out_ptr = ent;
    if (out_xform) memcpy(out_xform, body, sizeof(float) * 12u);
    if (out_pos) {
        float lx, ly, lz; int16_t sx, sy;
        memcpy(&lx, body + 0x30, 4); memcpy(&ly, body + 0x34, 4); memcpy(&lz, body + 0x38, 4);
        memcpy(&sx, body + 0x3C, 2); memcpy(&sy, body + 0x3E, 2);
        out_pos[0] = (float)sx * 32.0f + lx;
        out_pos[1] = (float)sy * 32.0f + ly;
        out_pos[2] = lz;
    }
    return true;
}

bool ps5_injector_read_game_clock(const Ps5GameSession *s, int *out_hour, int *out_min, int *out_sec)
{
    if (!s || !s->attached) return false;
    int32_t clk[8];
    memset(clk, 0, sizeof(clk));
    if (!raw_read(s, s->eboot_base + GTA6_RVA_GAME_CLOCK, clk, sizeof(clk))) return false;
    if (clk[4] < 0 || clk[4] > 23 || clk[5] < 0 || clk[5] > 59) return false;
    if (out_hour) *out_hour = (int)clk[4];
    if (out_min)  *out_min  = (int)clk[5];
    if (out_sec)  *out_sec  = (clk[6] >= 0 && clk[6] <= 59) ? (int)clk[6] : 0;
    return true;
}

bool ps5_injector_read_cheat_rva(const Ps5GameSession *s, uint8_t table_idx, uint64_t *out_rva)
{
    if (out_rva) *out_rva = 0u;
    if (!s || !s->attached || !out_rva || table_idx >= 16u) return false;
    uint64_t fn = 0u;
    if (!raw_read(s, s->eboot_base + GTA6_RVA_CHEAT_TABLE + (uint64_t)table_idx * 8u, &fn, 8)) return false;
    if (fn <= s->eboot_base || fn >= s->eboot_base + GTA6_IMAGE_SIZE) return false;
    *out_rva = fn - s->eboot_base;
    return true;
}

bool ps5_injector_unlock_weather(const Ps5GameSession *s)
{
    if (!s || !s->attached) return false;
    int32_t neg1 = -1;
    int32_t zero = 0;
    return raw_write(s, s->eboot_base + GTA6_RVA_WEATHER_PINNED, &neg1, 4) &&
           raw_write(s, s->eboot_base + GTA6_RVA_WEATHER_TARGET, &neg1, 4) &&
           raw_write(s, s->eboot_base + GTA6_RVA_WEATHER_FORCED, &zero, 4);
}

bool ps5_injector_set_season(const Ps5GameSession *s, uint32_t season_hash)
{
    if (!s || !s->attached || !season_hash) return false;
    uint16_t set_cnt = 0u;
    uint64_t sets_ptr = 0u;
    if (!raw_read(s, s->eboot_base + GTA6_RVA_WEATHER_SET_COUNT, &set_cnt, 2) || set_cnt != 4u)
        return false;
    if (!raw_read(s, s->eboot_base + GTA6_RVA_WEATHER_SETS, &sets_ptr, 8) || sets_ptr < UINT64_C(0x100000))
        return false;

    int want_set = -1;
    for (int i = 0; i < 4; ++i) {
        uint32_t h = 0u;
        if (raw_read(s, sets_ptr + (uint64_t)i * 0x18u, &h, 4) && h == season_hash) {
            want_set = i;
            break;
        }
    }
    if (want_set < 0)
        return false;

    if (!ps5_injector_unlock_weather(s)) return false;
    uint32_t active[2] = { (uint32_t)want_set, 0u };
    uint64_t zero64 = 0u;
    return raw_write(s, s->eboot_base + GTA6_RVA_WEATHER_ACTIVE, active, sizeof(active)) &&
           raw_write(s, s->eboot_base + GTA6_RVA_WEATHER_DAY_OFFSET, &zero64, 8);
}

bool ps5_injector_find_tc_modifier(const Ps5GameSession *s, uint32_t hash, int32_t *out_idx)
{
    if (out_idx) *out_idx = -1;
    if (!s || !s->attached || !out_idx || !hash) return false;

    uint64_t dp = 0u, mp = 0u, mod = 0u;
    uint16_t dn = 0u, mn = 0u;
    if (!raw_read(s, s->eboot_base + GTA6_RVA_TC_DICT_PTR, &dp, 8) ||
        !raw_read(s, s->eboot_base + GTA6_RVA_TC_DICT_COUNT, &dn, 2) ||
        !raw_read(s, s->eboot_base + GTA6_RVA_TC_MODS_PTR, &mp, 8) ||
        !raw_read(s, s->eboot_base + GTA6_RVA_TC_MODS_COUNT, &mn, 2) ||
        dp < UINT64_C(0x100000) || mp < UINT64_C(0x100000) || dn == 0u || mn == 0u)
        return false;

    uint32_t lo = 0u, hi = dn;
    uint32_t h = 0u;
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2u;
        if (!raw_read(s, dp + (uint64_t)mid * 16u, &h, 4)) return false;
        if (h < hash) lo = mid + 1u; else hi = mid;
    }
    if (lo >= dn || !raw_read(s, dp + (uint64_t)lo * 16u, &h, 4) || h != hash)
        return false;
    if (!raw_read(s, dp + (uint64_t)lo * 16u + 8u, &mod, 8) || !mod)
        return false;

    for (uint32_t i = 0; i < mn; i += 256u) {
        uint64_t buf[256];
        uint32_t k = (mn - i < 256u) ? (mn - i) : 256u;
        if (!raw_read(s, mp + (uint64_t)i * 8u, buf, (size_t)k * 8u)) return false;
        for (uint32_t j = 0; j < k; ++j) {
            if (buf[j] == mod) {
                *out_idx = (int32_t)(i + j);
                return true;
            }
        }
    }
    return false;
}

bool ps5_injector_read_tc_slot(const Ps5GameSession *s, uint8_t *out_on, int32_t *out_idx, float *out_str)
{
    if (!s || !s->attached) return false;
    uint8_t on = 0u; int32_t idx = -1; float str = 0.0f;
    if (!raw_read(s, s->eboot_base + GTA6_RVA_TC_OV_ON, &on, 1) ||
        !raw_read(s, s->eboot_base + GTA6_RVA_TC_OV_IDX, &idx, 4) ||
        !raw_read(s, s->eboot_base + GTA6_RVA_TC_OV_STR, &str, 4))
        return false;
    if (out_on) *out_on = on;
    if (out_idx) *out_idx = idx;
    if (out_str) *out_str = str;
    return true;
}

bool ps5_injector_write_tc_slot(const Ps5GameSession *s, uint8_t on, int32_t idx, float strength)
{
    if (!s || !s->attached) return false;
    if (!on) {
        uint8_t z = 0u; int32_t m1 = -1; float zf = 0.0f;
        return raw_write(s, s->eboot_base + GTA6_RVA_TC_OV_ON, &z, 1) &&
               raw_write(s, s->eboot_base + GTA6_RVA_TC_OV_IDX, &m1, 4) &&
               raw_write(s, s->eboot_base + GTA6_RVA_TC_OV_STR, &zf, 4);
    }
    return raw_write(s, s->eboot_base + GTA6_RVA_TC_OV_IDX, &idx, 4) &&
           raw_write(s, s->eboot_base + GTA6_RVA_TC_OV_STR, &strength, 4) &&
           raw_write(s, s->eboot_base + GTA6_RVA_TC_OV_ON, &on, 1);
}

// --- Optional Add-On Detection & Control ---

// Adapter for the portable byte-signature probes in addons.c.
static bool addon_read_rva(void *ctx, uint64_t rva, void *dst, size_t len)
{
    const Ps5GameSession *s = (const Ps5GameSession *)ctx;
    return raw_read(s, s->eboot_base + rva, dst, len);
}

static void sync_vipatch_fov_file(uint32_t tp_pct)
{
    // If VI-Patch's /data/vi-patch/fov.txt exists, keep it in sync so VI-Patch's 1s loop
    // never overwrites our live slider adjustment!
    FILE *chk = fopen("/data/vi-patch/fov.txt", "r");
    if (!chk) return;
    fclose(chk);
    FILE *f = fopen("/data/vi-patch/fov.txt", "w");
    if (f) {
        fprintf(f, "# Updated live by GTA VI Phone Menu\nfov=%u\n", tp_pct);
        fclose(f);
    }
}

bool ps5_injector_probe_vipatch(const Ps5GameSession *s, ViPatchAddon *out)
{
    if (!s || !s->attached || !out)
        return false;
    addons_probe_vipatch(addon_read_rva, (void *)(uintptr_t)s, s->eboot_base, out);
    return true;
}

bool ps5_injector_apply_vipatch_cmd(const Ps5GameSession *s, ViPatchAddon *vp,
                                    ViPatchItemId item, int delta,
                                    uint32_t *out_chord_mask,
                                    char *out_msg, size_t out_cap)
{
    if (out_chord_mask) *out_chord_mask = 0u;
    if (out_msg && out_cap > 0) out_msg[0] = '\0';
    if (!s || !s->attached || !vp || !vp->detected)
        return false;

    switch (item) {
    case VIP_ITEM_FIRST_PERSON:
        if (out_chord_mask) *out_chord_mask = GAME_PAD_R3 | GAME_PAD_RIGHT;
        snprintf(out_msg, out_cap, "VI-Patch: Toggled First Person");
        return true;

    case VIP_ITEM_FREECAM_TOG:
        if (out_chord_mask) *out_chord_mask = GAME_PAD_R3 | GAME_PAD_LEFT;
        snprintf(out_msg, out_cap, "VI-Patch: Toggled Freecam");
        return true;

    case VIP_ITEM_NO_CLOTHING:
        if (out_chord_mask) *out_chord_mask = GAME_PAD_R3 | GAME_PAD_DOWN;
        snprintf(out_msg, out_cap, "VI-Patch: Toggled No Clothing");
        return true;

    case VIP_ITEM_FREECAM_SPEED: {
        float spd = vp->freecam_speed;
        spd = (delta > 0) ? (spd * 1.5f) : (spd / 1.5f);
        if (spd < 0.5f) spd = 0.5f;
        if (spd > 64.0f) spd = 64.0f;
        if (!raw_write(s, s->eboot_base + VIPATCH_RVA_FREECAM_SPEED, &spd, 4))
            return false;
        vp->freecam_speed = spd;
        snprintf(out_msg, out_cap, "VI-Patch: Freecam Speed %.1f m/s", spd);
        return true;
    }

    case VIP_ITEM_FOV_TP: {
        int pct = (int)vp->fov_tp_pct + delta * 10;
        if (pct < 30) pct = 30;
        if (pct > 400) pct = 400;
        uint32_t v = (uint32_t)pct;
        if (!raw_write(s, s->eboot_base + VIPATCH_RVA_FOV_TP, &v, 4))
            return false;
        vp->fov_tp_pct = v;
        sync_vipatch_fov_file(v);
        snprintf(out_msg, out_cap, "VI-Patch: 3rd Person FOV %u%%", v);
        return true;
    }

    case VIP_ITEM_FOV_FP:
        if (!vp->has_owntog) return false;
        {
            int row = (int)vp->fov_fp_row + delta;
            if (row < 0) row = 0;
            if (row > 74) row = 74;
            uint32_t v = (uint32_t)row;
            if (!raw_write(s, s->eboot_base + VIPATCH_RVA_OWNTOG_VAL_FP_FOV, &v, 4))
                return false;
            vp->fov_fp_row = v;
            if (v == 0u) snprintf(out_msg, out_cap, "VI-Patch: 1st Person FOV Off");
            else snprintf(out_msg, out_cap, "VI-Patch: 1st Person FOV %u%%", 30u + 5u * v);
            return true;
        }

    case VIP_ITEM_ULTRAWIDE:
        if (!vp->has_owntog) {
            snprintf(out_msg, out_cap, "VI-Patch: Ultrawide (configured in vipatch.txt)");
            return false;
        }
        {
            uint32_t nv = (vp->ultrawide + (delta < 0 ? 2u : 1u)) % 3u;
            if (!raw_write(s, s->eboot_base + VIPATCH_RVA_OWNTOG_VAL_ULTRAWIDE, &nv, 4))
                return false;
            vp->ultrawide = nv;
            snprintf(out_msg, out_cap, "VI-Patch: Ultrawide %s", nv == 2u ? "32:9" : (nv == 1u ? "21:9" : "Off"));
            return true;
        }

    case VIP_ITEM_DISMEMBER:
        if (!vp->has_owntog_dism) return false;
        {
            int nv = (int)vp->dismember_pct + delta * 10;
            if (nv < 0) nv = 0;
            if (nv > 100) nv = 100;
            uint32_t v = (uint32_t)nv;
            if (!raw_write(s, s->eboot_base + VIPATCH_RVA_OWNTOG_VAL_DISMEMBER, &v, 4))
                return false;
            vp->dismember_pct = v;
            snprintf(out_msg, out_cap, "VI-Patch: Dismemberment %u%%", v);
            return true;
        }

    case VIP_ITEM_CF_PRESET:
        if (!vp->has_owntog_cf) return false;
        {
            uint32_t nv = (vp->cf_preset + (uint32_t)(delta < 0 ? (VIPATCH_CF_COUNT - 1) : 1)) % VIPATCH_CF_COUNT;
            if (!raw_write(s, s->eboot_base + VIPATCH_RVA_OWNTOG_VAL_CF_PRESET, &nv, 4))
                return false;
            vp->cf_preset = nv;
            snprintf(out_msg, out_cap, "VI-Patch Filter: %s", addons_vipatch_cf_name(nv));
            return true;
        }

    case VIP_ITEM_CF_STRENGTH:
        if (!vp->has_owntog_cf) return false;
        {
            int nv = (int)vp->cf_strength + delta;
            if (nv < 0) nv = 0;
            if (nv > 10) nv = 10;
            uint32_t v = (uint32_t)nv;
            if (!raw_write(s, s->eboot_base + VIPATCH_RVA_OWNTOG_VAL_CF_STR, &v, 4))
                return false;
            vp->cf_strength = v;
            if (v == 0u) snprintf(out_msg, out_cap, "VI-Patch Filter Strength: Auto");
            else snprintf(out_msg, out_cap, "VI-Patch Filter Strength: %u%%", v * 10u);
            return true;
        }

    default: {
        // Live OWNTOG boolean toggle (VI-Patch v1.9+ handles the live-safe byte flip itself!)
        uint64_t val_rva = 0u;
        uint32_t bit = 0u;
        const char *nm = NULL;
        if (item == VIP_ITEM_NO_VIGNETTE)        { val_rva = VIPATCH_RVA_OWNTOG_VAL_NO_VIG;   bit = VIPF_NO_VIGNETTE;   nm = "No Vignette"; }
        else if (item == VIP_ITEM_NO_DARK_EDGES) { val_rva = VIPATCH_RVA_OWNTOG_VAL_NO_DARK;  bit = VIPF_NO_DARK_EDGES; nm = "No Dark Edges"; }
        else if (item == VIP_ITEM_NO_DOF)        { val_rva = VIPATCH_RVA_OWNTOG_VAL_NO_DOF;   bit = VIPF_NO_DOF;        nm = "No Depth of Field"; }
        else if (item == VIP_ITEM_NO_LENS_FLARE) { val_rva = VIPATCH_RVA_OWNTOG_VAL_NO_FLARE; bit = VIPF_NO_LENS_FLARE; nm = "No Lens Flare"; }
        else if (item == VIP_ITEM_NO_MOTION_BLUR){ val_rva = VIPATCH_RVA_OWNTOG_VAL_NO_MB;    bit = VIPF_NO_MOTION_BLUR;nm = "No Motion Blur"; }
        else if (item == VIP_ITEM_NO_BLOOM)      { val_rva = VIPATCH_RVA_OWNTOG_VAL_NO_BLOOM; bit = VIPF_NO_BLOOM;      nm = "No Bloom"; }
        else if (item == VIP_ITEM_NO_CAM_SHAKE)  { val_rva = VIPATCH_RVA_OWNTOG_VAL_NO_SHAKE; bit = VIPF_NO_CAM_SHAKE;  nm = "No Camera Shake"; }
        else if (item == VIP_ITEM_GYRO)          { val_rva = VIPATCH_RVA_OWNTOG_VAL_GYRO;     bit = VIPF_GYRO;          nm = "Gyro Aim"; }
        else if (item == VIP_ITEM_GORE_DEAD)     { val_rva = VIPATCH_RVA_OWNTOG_VAL_GORE_DEAD;bit = VIPF_GORE_DEAD;     nm = "Gore Dead Bodies"; }
        else if (item == VIP_ITEM_UNCENSORED)    { val_rva = VIPATCH_RVA_OWNTOG_VAL_UNCENS;   bit = VIPF_UNCENSORED;    nm = "Uncensored"; }

        if (!val_rva || !nm)
            return false;
        if (!vp->has_owntog) {
            // VI-Patch v1.6 / XML fallback: safe live toggle for No Motion Blur RW strength / No DoF byte
            if (item == VIP_ITEM_NO_MOTION_BLUR) {
                bool next = (vp->active_mask & bit) == 0u;
                float f[2] = { next ? 0.0f : 0.2f, next ? 0.0f : 0.2f };
                uint8_t mb_u8 = next ? 0u : 1u;
                if (!raw_write(s, s->eboot_base + VIPATCH_RVA_MOTION_BLUR_STR, f, sizeof(f)) ||
                    !raw_write(s, s->eboot_base + VIPATCH_RVA_MOTION_BLUR_LIVE_U8, &mb_u8, 1)) {
                    snprintf(out_msg, out_cap, "Couldn't update motion blur");
                    return false;
                }
                if (next) vp->active_mask |= bit; else vp->active_mask &= ~bit;
                snprintf(out_msg, out_cap, "Motion Blur: %s", next ? "OFF" : "ON");
                return true;
            }
            if (item == VIP_ITEM_NO_DOF) {
                bool next = (vp->active_mask & bit) == 0u;
                uint8_t b = next ? 0x00u : 0x02u;
                if (raw_write(s, s->eboot_base + VIPATCH_RVA_NO_DOF, &b, 1)) {
                    if (next) vp->active_mask |= bit; else vp->active_mask &= ~bit;
                    snprintf(out_msg, out_cap, "No Depth of Field: %s", next ? "ON" : "OFF");
                    return true;
                }
            }
            snprintf(out_msg, out_cap, "VI-Patch: %s (configured in vipatch.txt)", nm);
            return false;
        }

        bool next = (vp->active_mask & bit) == 0u;
        uint8_t b = next ? 1u : 0u;
        if (!raw_write(s, s->eboot_base + val_rva, &b, 1))
            return false;
        if (next) vp->active_mask |= bit; else vp->active_mask &= ~bit;
        snprintf(out_msg, out_cap, "VI-Patch: %s %s", nm, next ? "ON" : "OFF");
        return true;
    }
    }
}

bool ps5_injector_probe_ps5patches(const Ps5GameSession *s, const ViPatchAddon *vip, Ps5PatchesAddon *out)
{
    if (!s || !s->attached || !out)
        return false;
    addons_probe_ps5patches(addon_read_rva, (void *)(uintptr_t)s, vip, out);
    return true;
}

bool ps5_injector_toggle_fps_counter(const Ps5GameSession *s, bool *out_visible)
{
    if (!s || !s->attached) return false;
    uint8_t fl = 0u;
    if (!raw_read(s, s->eboot_base + PS5PATCH_RVA_FPS_FLAGS, &fl, 1))
        return false;
    fl ^= PS5PATCH_FPS_FLAG_HIDDEN;
    if (!raw_write(s, s->eboot_base + PS5PATCH_RVA_FPS_FLAGS, &fl, 1))
        return false;
    if (out_visible) *out_visible = ((fl & PS5PATCH_FPS_FLAG_HIDDEN) == 0u);
    return true;
}

static bool try_candidate_states_va(const Ps5GameSession *s,
                                    uint64_t ids_va,
                                    const uint32_t *ids_buf,
                                    size_t count,
                                    uint64_t cand_states_va,
                                    const uint32_t *targets,
                                    size_t target_count,
                                    CheatUnlockCache *cache)
{
    if (cand_states_va < UINT64_C(0x100000) || count == 0u || count > 16384u)
        return false;
    uint8_t *st_buf = (uint8_t *)malloc(count);
    if (!st_buf)
        return false;
    bool ok = false;
    if (raw_read(s, cand_states_va, st_buf, count)) {
        uint32_t indices[64];
        uint32_t entry_count = 0u;
        if (ps5_validate_unlock_states(ids_buf, st_buf, count, targets, target_count,
                                       VANILLA_UNLOCK_STORY_HASH, indices, &entry_count)) {
            cache->located = true;
            cache->ids_va = ids_va;
            cache->states_va = cand_states_va;
            cache->table_count = (uint32_t)count;
            cache->entry_count = entry_count;
            for (uint32_t k = 0; k < entry_count && k < 64u; ++k) {
                cache->indices[k] = indices[k];
                cache->hashes[k] = ids_buf[indices[k]];
            }
            ok = true;
        }
    }
    free(st_buf);
    return ok;
}

static bool locate_cheat_unlock_table(const Ps5GameSession *s, CheatUnlockCache *cache)
{
    size_t target_count = 0u;
    const uint32_t *targets = vanilla_unlock_hashes(&target_count);
    if (!targets || target_count == 0u)
        return false;

    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_VMMAP, s->pid};
    size_t vm_sz = 0;
    if (sysctl(mib, 4, NULL, &vm_sz, NULL, 0) != 0 || vm_sz == 0)
        return false;
    uint8_t *vm_buf = (uint8_t *)malloc(vm_sz);
    uint8_t *chunk = (uint8_t *)malloc(256u * 1024u);
    if (!vm_buf || !chunk) {
        free(vm_buf);
        free(chunk);
        return false;
    }

    bool found = false;
    if (sysctl(mib, 4, vm_buf, &vm_sz, NULL, 0) == 0) {
        size_t total_scanned = 0u;
        for (size_t off = 0; off < vm_sz && !found && total_scanned < (size_t)768u * 1024u * 1024u;) {
            struct kinfo_vmentry *vm = (struct kinfo_vmentry *)(vm_buf + off);
            if (vm->kve_structsize <= 0)
                break;
            off += (size_t)vm->kve_structsize;
            if ((vm->kve_protection & (KVME_PROT_READ | KVME_PROT_WRITE)) !=
                (KVME_PROT_READ | KVME_PROT_WRITE))
                continue;
            if (vm->kve_protection & KVME_PROT_EXEC)
                continue;
            uint64_t span = vm->kve_end - vm->kve_start;
            if (span < 4096u || span > UINT64_C(256) * 1024u * 1024u)
                continue;

            for (uint64_t a = vm->kve_start; a < vm->kve_end && !found; a += 256u * 1024u) {
                size_t len = (vm->kve_end - a > 256u * 1024u) ? (256u * 1024u) : (size_t)(vm->kve_end - a);
                if (!raw_read(s, a, chunk, len))
                    continue;
                total_scanned += len;
                const uint32_t *w = (const uint32_t *)chunk;
                size_t nw = len / 4u;
                for (size_t i = 0; i < nw && !found; ++i) {
                    if (w[i] != UINT32_C(0x980126f2)) // Pixel Art anchor hash
                        continue;

                    // Inspect a 16384-entry (64 KiB) window around the anchor for STORY + cheat hashes
                    uint64_t anchor_va = a + (uint64_t)i * 4u;
                    uint64_t win_va = (anchor_va > 0x8000u && anchor_va - 0x8000u >= vm->kve_start)
                                          ? (anchor_va - 0x8000u)
                                          : vm->kve_start;
                    size_t win_bytes = 0x10000u;
                    if (win_va + win_bytes > vm->kve_end)
                        win_bytes = (size_t)(vm->kve_end - win_va);
                    size_t win_cnt = win_bytes / 4u;
                    if (win_cnt < target_count)
                        continue;

                    uint32_t *wbuf = (uint32_t *)malloc(win_cnt * 4u);
                    if (!wbuf)
                        continue;
                    if (raw_read(s, win_va, wbuf, win_cnt * 4u)) {
                        size_t first_hit = win_cnt, last_hit = 0u, hits = 0u;
                        bool has_story = false;
                        for (size_t j = 0; j < win_cnt; ++j) {
                            uint32_t v = wbuf[j];
                            bool m = (v == VANILLA_UNLOCK_STORY_HASH);
                            if (m) has_story = true;
                            for (size_t t = 0; !m && t < target_count; ++t)
                                if (v == targets[t]) m = true;
                            if (m) {
                                if (j < first_hit) first_hit = j;
                                if (j > last_hit) last_hit = j;
                                hits++;
                            }
                        }
                        if (has_story && hits >= 55u && last_hit > first_hit) {
                            // Try natural table starts aligned to 0x1000 / 0x100 / 0x10 / exact first_hit
                            size_t span_cnt = (last_hit - first_hit) + 1u;
                            uint64_t ids_va = win_va + (uint64_t)first_hit * 4u;
                            uint64_t cand_states[4] = {
                                win_va + (uint64_t)(last_hit + 1u) * 4u,
                                ((win_va + (uint64_t)(last_hit + 1u) * 4u) + 0xFu) & ~UINT64_C(0xF),
                                ((win_va + (uint64_t)(last_hit + 1u) * 4u) + 0xFFFu) & ~UINT64_C(0xFFF),
                                (ids_va > span_cnt) ? (ids_va - span_cnt) : 0u
                            };
                            for (size_t c = 0; c < sizeof(cand_states) / sizeof(cand_states[0]) && !found; ++c) {
                                found = try_candidate_states_va(s, ids_va, wbuf + first_hit, span_cnt,
                                                                cand_states[c], targets, target_count, cache);
                            }
                            if (!found) {
                                ilog("CheatUnlock: located ids[] near 0x%llx (span=%zu hits=%zu), awaiting verified states[] offset",
                                     (unsigned long long)ids_va, span_cnt, hits);
                            }
                        }
                    }
                    free(wbuf);
                }
            }
        }
    }

    free(chunk);
    free(vm_buf);
    return found;
}

// Adapters for portable game state access (absolute addresses).
static bool stats_read_va(void *ctx, uint64_t addr, void *dst, size_t len)
{
    return raw_read((const Ps5GameSession *)ctx, addr, dst, len);
}

static bool stats_write_va(void *ctx, uint64_t addr, const void *src, size_t len)
{
    return raw_write((const Ps5GameSession *)ctx, addr, src, len);
}

bool ps5_injector_set_cheat_unlock(const Ps5GameSession *s,
                                   CheatUnlockCache *cache,
                                   bool enable,
                                   char *out_msg, size_t out_cap)
{
    if (out_msg && out_cap > 0)
        out_msg[0] = '\0';
    if (!s || !s->attached || !cache) {
        if (out_msg && out_cap > 0) snprintf(out_msg, out_cap, "Game not attached");
        return false;
    }

    if (enable && !cache->active && !locate_cheat_unlock_table(s, cache)) {
        if (out_msg && out_cap) snprintf(out_msg, out_cap, "Unlock table unavailable. Load a save first.");
        return false;
    }

    PlayerStatsMem mem = { stats_read_va, stats_write_va, (void *)(uintptr_t)s, s->eboot_base };
    bool ok = ps5_update_unlock_states(&mem, cache, enable);
    if (out_msg && out_cap) {
        if (!ok)
            snprintf(out_msg, out_cap, "%s", cache->active ? "Unlock restore incomplete. Retry Off." :
                                                             "Unlock failed. Cheats unchanged.");
        else if (enable)
            snprintf(out_msg, out_cap, "Unlock All Cheats: ON (%u/61 RAM)", cache->entry_count);
        else
            snprintf(out_msg, out_cap, "Unlock All Cheats: OFF");
    }
    return ok;
}

bool ps5_injector_read_player_stats(const Ps5GameSession *s, PlayerStatsSnapshot *out)
{
    if (!s || !s->attached || !out)
        return false;
    // No write callback: this path cannot modify the game.
    PlayerStatsMem mem = { stats_read_va, NULL, (void *)(uintptr_t)s, s->eboot_base };
    (void)player_stats_read(&mem, out);
    return true;
}

bool ps5_injector_apply_max_stats(const Ps5GameSession *s, PlayerMaxStatsResult *out)
{
    if (!s || !s->attached || !out)
        return false;
    PlayerStatsMem mem = { stats_read_va, stats_write_va, (void *)(uintptr_t)s, s->eboot_base };
    return player_stats_apply_max_muscle_stamina(&mem, out);
}

bool ps5_injector_write_command(const Ps5GameSession *s,
                                uint32_t pad_block_mask,
                                uint32_t pad_inject_mask,
                                const PhoneCmdBlock *cmd,
                                const CaveRpcBlock *rpc,
                                uint32_t next_cmd_seq)
{
    if (!s || !s->attached)
        return false;

    if (!raw_write(s, s->shared_addr + offsetof(PhoneShared, pad_block_mask),
                   &pad_block_mask, sizeof(pad_block_mask)))
        return false;
    if (!raw_write(s, s->shared_addr + offsetof(PhoneShared, pad_inject_mask),
                   &pad_inject_mask, sizeof(pad_inject_mask)))
        return false;

    uint32_t flags = cmd ? cmd->flags : 0u;
    bool has_rpc = (rpc && rpc->rva != 0u && rpc->rva < GTA6_IMAGE_SIZE);
    if (has_rpc) {
        flags |= CAVE_APPLY_CALL;
        if (!raw_write(s, s->shared_addr + offsetof(PhoneShared, rpc), rpc, sizeof(*rpc)))
            return false;
    }
    if (flags == 0u)
        return true;

    PhoneCmdBlock payload;
    memset(&payload, 0, sizeof(payload));
    if (cmd) payload = *cmd;
    payload.flags = flags;
    if (!raw_write(s, s->shared_addr + offsetof(PhoneShared, cmd), &payload, sizeof(payload)))
        return false;
    return raw_write(s, s->shared_addr + offsetof(PhoneShared, cmd_seq), &next_cmd_seq, sizeof(next_cmd_seq));
}

bool ps5_injector_init_stream_block(Ps5GameSession *s, uint64_t stream_block_addr)
{
    if (!s || !s->attached || stream_block_addr < UINT64_C(0x100000) ||
        (s->is_mmap_cave && stream_block_addr != s->cave_addr + CAVE_STREAM_OFFSET))
        return false;
    StreamIpcBlock *init_st = (StreamIpcBlock *)calloc(1, sizeof(StreamIpcBlock));
    if (!init_st)
        return false;
    init_st->magic = STREAM_IPC_MAGIC;
    init_st->version = STREAM_IPC_VERSION;
    init_st->ready = 0u;
    init_st->c_32 = 32.0f;
    init_st->c_zero = 0.0f;
    init_st->c_light_intensity = 4.0f;
    init_st->c_spawn_offset = 0.75f;
    init_st->c_scan_r2 = 900.0f;
    init_st->nametags_enabled = 1;
    init_st->overlay_enabled = 1;

    bool ok = raw_write(s, stream_block_addr, init_st, sizeof(StreamIpcBlock));
    free(init_st);
    if (!ok)
        return false;
    uint32_t one = 1u;
    if (!raw_write(s, stream_block_addr + offsetof(StreamIpcBlock, ready), &one, sizeof(one)))
        return false;
    s->stream_block_addr = stream_block_addr;
    ilog("Initialized StreamIpcBlock @ 0x%llx (%zu B)",
         (unsigned long long)stream_block_addr, sizeof(StreamIpcBlock));
    return true;
}

bool ps5_injector_read_stream_ipc(const Ps5GameSession *s, StreamIpcBlock *out)
{
    if (!s || !s->attached || !s->stream_block_addr || !out)
        return false;
    return raw_read(s, s->stream_block_addr, out, sizeof(*out));
}

bool ps5_injector_write_stream_ipc_range(const Ps5GameSession *s, size_t offset,
                                         const void *src, size_t len)
{
    if (!s || !s->attached || !s->stream_block_addr || !src || len == 0u)
        return false;
    if (offset > sizeof(StreamIpcBlock) || len > sizeof(StreamIpcBlock) - offset)
        return false;
    return raw_write(s, s->stream_block_addr + offset, src, len);
}

bool ps5_read_resident(const Ps5GameSession *s, uint64_t va, void *dst, size_t len)
{
    return s && s->attached && va && dst && len && phys_rw(s, va, dst, len, false);
}

bool ps5_injector_read_mem(const Ps5GameSession *s, uint64_t va, void *dst, size_t len)
{
    if (!s || !s->attached)
        return false;
    return raw_read(s, va, dst, len);
}

bool ps5_injector_write_mem(const Ps5GameSession *s, uint64_t va, const void *src, size_t len)
{
    if (!s || !s->attached)
        return false;
    return raw_write(s, va, src, len);
}

#endif
