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

#ifdef __PROSPERO__

#include "boot_cave_blob.h"
#include "game_cave_blob.h"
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
        "libkernel_web.sprx", "libkernel.sprx", "libkernel_sys.sprx"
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

// Walks the GOT_scePadReadState hook chain and unlinks ONLY nodes with magic == target_magic.
// Leaves any other chained mod (e.g. "FLY6" Flying Cars) completely untouched!
static bool unlink_got_chain_node(const Ps5GameSession *s, uint32_t target_magic,
                                  uint64_t *out_prev_cave, uint32_t *out_prev_cave_size,
                                  uint64_t *out_prev_shared, uint64_t *out_prev_ui,
                                  bool *out_prev_mmap, uint64_t *out_orig_acq)
{
    uint64_t slot_va = s->eboot_base + GTA6_GOT_SCE_PAD_READ_STATE;
    for (int depth = 0; depth < 6; ++depth) {
        uint64_t fn = 0;
        if (!raw_read(s, slot_va, &fn, sizeof(fn)) || fn < UINT64_C(0x100010))
            return false;

        CaveBlobHeader bh;
        memset(&bh, 0, sizeof(bh));
        if (!raw_read(s, fn - GAME_CAVE_PAD_HOOK_OFF, &bh, sizeof(bh)))
            return false;
        if (bh.hdr_ver != CAVE_HDR_VERSION ||
            (bh.magic != PHONE_SHARED_MAGIC && bh.magic != FLIGHT_SHARED_MAGIC) ||
            bh.shared_addr < UINT64_C(0x100000))
            return false;

        CaveCommonHdr ch;
        memset(&ch, 0, sizeof(ch));
        if (!raw_read(s, bh.shared_addr, &ch, sizeof(ch)))
            return false;
        if (ch.magic != bh.magic || ch.eboot_base != s->eboot_base ||
            ch.orig_pad_read_state < UINT64_C(0x100000) || ch.orig_pad_read_state == fn)
            return false;

        if (ch.magic == target_magic) {
            ilog("Unlinking existing PHON node @ depth=%d cave=0x%llx shared=0x%llx",
                 depth, (unsigned long long)ch.cave_addr, (unsigned long long)bh.shared_addr);
            uint32_t zero = 0u;
            raw_write(s, bh.shared_addr + offsetof(CaveCommonHdr, ready), &zero, sizeof(zero));
            raw_write(s, slot_va, &ch.orig_pad_read_state, sizeof(uint64_t));
            if (ch.orig_on_acquire != 0u) {
                raw_write(s, s->eboot_base + GTA6_RVA_UI_ON_ACQUIRE_SLOT,
                          &ch.orig_on_acquire, sizeof(uint64_t));
                if (out_orig_acq) *out_orig_acq = ch.orig_on_acquire;
            }
            usleep(60000);

            PhoneShared prev_sh;
            memset(&prev_sh, 0, sizeof(prev_sh));
            raw_read(s, bh.shared_addr, &prev_sh, sizeof(prev_sh));
            if (out_prev_cave)      *out_prev_cave = ch.cave_addr;
            if (out_prev_cave_size) *out_prev_cave_size = ch.cave_size;
            if (out_prev_shared)    *out_prev_shared = bh.shared_addr;
            if (out_prev_ui)        *out_prev_ui = prev_sh.ui_block_addr;
            if (out_prev_mmap)      *out_prev_mmap = (prev_sh.is_mmap_cave != 0u);
            return true;
        }

        // Different chained mod (e.g. "FLY6"): walk past it without touching it!
        slot_va = bh.shared_addr + offsetof(CaveCommonHdr, orig_pad_read_state);
    }
    return false;
}

// Tier-2 allocator: when eboot .text padding or .bss slack is crowded (e.g. VI-Patch + Flying Cars),
// run our tiny 142-byte BootMmapHook ONCE on the pad thread to mmap a private 32 KiB RWX+RW block,
// then immediately unhook and wipe the temporary 142-byte stub back to zero.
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
    st.alloc_size = 0x8000u; // 32 KiB: [0..0x3000) cave, [0x3000..0x4000) PhoneShared, [0x4000..0x8000) CaveUiBlock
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
    if (!raw_write(s, got_slot, &boot_fn, sizeof(boot_fn)))
        return false;

    uint32_t done = 0u;
    for (int i = 0; i < 150; ++i) {
        usleep(10000);
        if (raw_read(s, boot_state_va + offsetof(BootMmapState, state), &done, 4) && done == 2u)
            break;
    }

    // Immediately restore GOT and wipe our 142-byte bootstrap stub + 40-byte state block!
    raw_write(s, got_slot, &cur_got, sizeof(cur_got));
    usleep(50000);

    uint64_t blk = 0u;
    if (done == 2u)
        raw_read(s, boot_state_va + offsetof(BootMmapState, result), &blk, 8);

    uint8_t zeros[BOOT_CAVE_BLOB_SIZE];
    memset(zeros, 0, sizeof(zeros));
    raw_write(s, boot_cave, zeros, BOOT_CAVE_BLOB_SIZE);
    memset(&st, 0, sizeof(st));
    raw_write(s, boot_state_va, &st, sizeof(st));

    if (blk < UINT64_C(0x100000)) {
        ilog("Tier-2 mmap failed (done=%u result=0x%llx)", done, (unsigned long long)blk);
        return false;
    }

    int mp = kernel_mprotect(s->pid, (intptr_t)blk, 0x4000u, PROT_READ | PROT_WRITE | PROT_EXEC);
    // Touch all 32 KiB once via kernel_proc_copyin so every page is faulted in for phys_rw!
    uint8_t *zpage = (uint8_t *)calloc(1, 0x4000u);
    int wr = 0;
    if (zpage) {
        wr |= kernel_proc_copyin(s->pid, zpage, (intptr_t)blk, 0x4000u);
        wr |= kernel_proc_copyin(s->pid, zpage, (intptr_t)(blk + 0x4000u), 0x4000u);
        free(zpage);
    }
    uint32_t chk = 1u;
    bool pr = phys_rw(s, blk + 0x7FFCu, &chk, 4, false);
    ilog("Tier-2 private 32 KiB RWX block @ 0x%llx (mprotect=%d touch=%d phys=%d)",
         (unsigned long long)blk, mp, wr, pr ? 1 : 0);
    if (mp != 0 || wr != 0 || !pr || chk != 0u)
        return false;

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

    uint64_t got_slot = s->eboot_base + GTA6_GOT_SCE_PAD_READ_STATE;
    uint64_t cur_got = 0;
    if (!raw_read(s, got_slot, &cur_got, sizeof(cur_got)) || cur_got < UINT64_C(0x100000)) {
        set_err(s, "GOT_scePadReadState not ready yet (0x%llx).", (unsigned long long)cur_got);
        return false;
    }

    uint64_t acq_slot = s->eboot_base + GTA6_RVA_UI_ON_ACQUIRE_SLOT;
    uint64_t orig_acq = 0;
    raw_read(s, acq_slot, &orig_acq, sizeof(orig_acq));

    uint64_t cave_addr = 0u, shared_addr = 0u, preset_ui_addr = 0u;
    uint32_t prev_cave_size = 0u;
    bool is_mmap_cave = false;

    // Cleanly unlink any previous PHON instance (leaving FLY6 or other hooks untouched!).
    if (unlink_got_chain_node(s, PHONE_SHARED_MAGIC, &cave_addr, &prev_cave_size, &shared_addr,
                              &preset_ui_addr, &is_mmap_cave, &orig_acq)) {
        // Re-read current GOT head (which is now either real scePadReadState or FLY6!)
        raw_read(s, got_slot, &cur_got, sizeof(cur_got));
        if (!is_mmap_cave) {
            // Zero ONLY the previous cave's exact byte size (never overrun an adjacent cave!).
            if (cave_addr && prev_cave_size > 0u && prev_cave_size <= 16384u) {
                uint8_t *z = (uint8_t *)calloc(1, prev_cave_size);
                if (z) { raw_write(s, cave_addr, z, prev_cave_size); free(z); }
            }
            cave_addr = 0u;
        } else {
            // Reusing our own private 32 KiB RWX block on hot-reload: zero old cave/shared cleanly.
            uint8_t *z = (uint8_t *)calloc(1, 0x4000u);
            if (z) { raw_write(s, cave_addr, z, 0x4000u); free(z); }
            // Leave preset_ui_addr untouched if non-zero (will be re-initialized cleanly)
        }
    }

    uint64_t orig_pad = cur_got;
    uint64_t fn_time = resolve_target_sym(s->pid, "sceKernelGetProcessTime");
    uint64_t fn_mmap = resolve_target_sym(s->pid, "mmap");

    // Tier-1 fast path: clean zero gap in eboot .text padding + EOF .bss slack.
    if (!cave_addr) {
        cave_addr = find_zero_text_gap(s, GAME_CAVE_BLOB_SIZE, 16u);
        if (cave_addr && !shared_addr)
            shared_addr = find_zero_rw_block_in_ranges(s, sizeof(PhoneShared), 0x100u);
        if (!cave_addr || !shared_addr) {
            // Tier-2 automatic fallback: private 32 KiB RWX+RW block via one-shot mmap stub!
            // Guarantees coexistence with VI-Patch + Flying Cars with ZERO .text/.bss collision!
            uint64_t blk = 0u;
            if (!alloc_private_rwx_block(s, fn_mmap, &blk)) {
                set_err(s, "No free cave in eboot.bin and Tier-2 mmap fallback failed.");
                return false;
            }
            cave_addr = blk;
            shared_addr = blk + 0x3000u;
            preset_ui_addr = blk + 0x4000u;
            is_mmap_cave = true;
            // Refresh orig_pad in case GOT changed during boot
            raw_read(s, got_slot, &orig_pad, sizeof(orig_pad));
        }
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
    init_sh.shared_size = (uint32_t)sizeof(PhoneShared);
    init_sh.is_mmap_cave = is_mmap_cave ? 1u : 0u;
    init_sh.c_32 = 32.0f;
    init_sh.c_inv32 = 0.03125f;
    init_sh.c_zero = 0.0f;
    init_sh.primary_pad_handle = -1;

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
    if (!raw_write(s, got_slot, &hook_addr, sizeof(hook_addr))) {
        set_err(s, "Failed patching GOT_scePadReadState.");
        return false;
    }

    // 4. Hook Scaleform OnAcquire slot if it matches expected PPSA38500 original value.
    uint64_t expected_acq = s->eboot_base + GTA6_RVA_UI_ON_ACQUIRE_ORIG;
    if (orig_acq == expected_acq) {
        uint64_t ui_hook = cave_addr + GAME_CAVE_UI_HOOK_OFF;
        if (raw_write(s, acq_slot, &ui_hook, sizeof(ui_hook))) {
            s->orig_on_acquire = orig_acq;
            ilog("Hooked OnAcquire slot -> 0x%llx", (unsigned long long)ui_hook);
        }
    }

    s->cave_addr = cave_addr;
    s->shared_addr = shared_addr;
    s->orig_pad_read_state = orig_pad;
    s->is_mmap_cave = is_mmap_cave;
    s->attached = true;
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
        bool phone_live = ps5_injector_find_phone_movie(s, &live_phone_obj, NULL);
        if (s->orig_on_acquire && s->ui_block_addr && phone_live) {
            ps5_injector_set_native_label_visible(s, true);
            uint32_t one = 1u;
            uint32_t hide_seq = UINT32_C(0x7FFFFFFF);
            raw_write(s, s->ui_block_addr + offsetof(CaveUiBlock, hide_all), &one, sizeof(one));
            raw_write(s, s->ui_block_addr + offsetof(CaveUiBlock, render_seq), &hide_seq, sizeof(hide_seq));
            usleep(60000);
        }

        // Unlink ONLY our own PHON node from the GOT chain so FLY6 (if chained above us) stays intact!
        if (!unlink_got_chain_node(s, PHONE_SHARED_MAGIC, NULL, NULL, NULL, NULL, NULL, NULL)) {
            uint32_t zero = 0u;
            raw_write(s, s->shared_addr + offsetof(PhoneShared, ready), &zero, sizeof(zero));
            uint64_t cur_got = 0u;
            if (raw_read(s, s->eboot_base + GTA6_GOT_SCE_PAD_READ_STATE, &cur_got, sizeof(cur_got)) &&
                cur_got == s->cave_addr + GAME_CAVE_PAD_HOOK_OFF) {
                raw_write(s, s->eboot_base + GTA6_GOT_SCE_PAD_READ_STATE,
                          &s->orig_pad_read_state, sizeof(uint64_t));
            }
            if (s->orig_on_acquire)
                raw_write(s, s->eboot_base + GTA6_RVA_UI_ON_ACQUIRE_SLOT,
                          &s->orig_on_acquire, sizeof(uint64_t));
            usleep(80000);
        }

        if (!s->is_mmap_cave) {
            uint8_t *zbuf = (uint8_t *)calloc(1, GAME_CAVE_BLOB_SIZE);
            if (zbuf && s->cave_addr)
                raw_write(s, s->cave_addr, zbuf, GAME_CAVE_BLOB_SIZE);
            free(zbuf);
            PhoneShared zsh;
            memset(&zsh, 0, sizeof(zsh));
            if (s->shared_addr)
                raw_write(s, s->shared_addr, &zsh, sizeof(zsh));
        }
        ilog("Detached PHON cleanly (phone_live=%u, mmap=%u)",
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

bool ps5_injector_find_phone_movie(const Ps5GameSession *s, uint64_t *out_obj, uint64_t *out_movie)
{
    if (out_obj) *out_obj = 0;
    if (out_movie) *out_movie = 0;
    if (!s || !s->attached)
        return false;

    uint64_t list = 0, entries = 0;
    uint32_t count = 0;
    if (!raw_read(s, s->eboot_base + GTA6_RVA_UI_MOVIE_LIST, &list, 8) || list < UINT64_C(0x100000))
        return false;
    if (!raw_read(s, list + 0x1Cu, &count, 4) || count == 0)
        return false;
    if (!raw_read(s, list + 0x20u, &entries, 8) || entries < UINT64_C(0x100000))
        return false;

    uint32_t lim = count < 64u ? count : 64u;
    for (uint32_t i = 0; i < lim; ++i) {
        uint64_t entry = 0, obj = 0, desc = 0, info = 0, name_ptr = 0;
        if (!raw_read(s, entries + (uint64_t)i * 8u, &entry, 8) || entry < UINT64_C(0x100000)) continue;
        if (!raw_read(s, entry + 0x1348u, &obj, 8) || obj < UINT64_C(0x100000)) continue;
        if (!raw_read(s, obj + 0xC0u, &desc, 8) || desc < UINT64_C(0x100000)) continue;
        if (!raw_read(s, desc + 0x48u, &info, 8) || info < UINT64_C(0x100000)) continue;
        if (!raw_read(s, info + 0x68u, &name_ptr, 8) || name_ptr < UINT64_C(0x100000)) continue;
        char name[96];
        memset(name, 0, sizeof(name));
        raw_read(s, name_ptr, name, sizeof(name) - 1);
        if (strstr(name, ",1379793,")) {
            uint64_t movie = 0;
            raw_read(s, desc + 0x18u, &movie, 8);
            if (out_obj) *out_obj = obj;
            if (out_movie) *out_movie = movie;
            return true;
        }
    }
    return false;
}

bool ps5_injector_init_ui_block(Ps5GameSession *s, uint64_t ui_block_addr)
{
    if (!s || !s->attached || ui_block_addr < UINT64_C(0x100000))
        return false;
    CaveUiBlock *init_ui = (CaveUiBlock *)calloc(1, sizeof(CaveUiBlock));
    if (!init_ui)
        return false;
    static const char *const kUiStrs[UI_STR_COUNT] = {
        "x", "y", "width", "height", "alpha", "backgroundColor", "scaleX",
        "root", "flash.text.TextField", "addChild", "removeChild",
        "visible", "background", "embedFonts", "htmlText",
        "multiline", "selectable", "mouseEnabled", "tabEnabled",
        "flash.display.Shape", "graphics", "clear", "beginFill", "drawEllipse", "endFill",
        "moveTo", "lineTo"
    };
    for (int i = 0; i < UI_STR_COUNT; ++i)
        strncpy(init_ui->str[i], kUiStrs[i], sizeof(init_ui->str[i]) - 1);
    init_ui->child0_children = -1;

    bool ok = raw_write(s, ui_block_addr, init_ui, sizeof(CaveUiBlock));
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

bool ps5_injector_read_phone_home_state(const Ps5GameSession *s,
                                        int32_t *out_child_count,
                                        int *out_selected_app,
                                        int *out_home_child_idx,
                                        int hijack_app_idx,
                                        float out_hijack_box[4])
{
    if (out_child_count) *out_child_count = -1;
    if (out_selected_app) *out_selected_app = -1;
    if (out_home_child_idx) *out_home_child_idx = -1;
    if (out_hijack_box) memset(out_hijack_box, 0, sizeof(float) * 4u);
    if (!s || !s->attached || !s->ui_block_addr)
        return false;

    uint64_t harr = 0, hcnt = 0;
    int home_idx = -1;
    if (!find_home_container(s, &harr, &hcnt, &home_idx))
        return false;

    if (out_child_count) *out_child_count = (int32_t)hcnt;
    if (out_home_child_idx) *out_home_child_idx = home_idx;
    if (hcnt < 24u || hcnt > 39u)
        return true;

    int na = (int)hcnt - 23;
    if (na > CAVE_UI_MAX_STOCK_APPS) na = CAVE_UI_MAX_STOCK_APPS;

    uint64_t ents[CAVE_UI_MAX_STOCK_APPS * 2];
    memset(ents, 0, sizeof(ents));
    if (!raw_read(s, harr + 23u * 16u, ents, (size_t)na * 16u))
        return true;

    const float twips_to_sx = (512.0f / 864.0f) / 20.0f;
    const float twips_to_sy = (1024.0f / 1536.0f) / 20.0f;
    int best_a = -1;
    float best_w = 0.0f, second_w = 0.0f;

    for (int a = 0; a < na; ++a) {
        uint64_t ap = ents[a * 2];
        if (ap < UINT64_C(0x100000)) continue;
        uint64_t rn = 0, nd = 0;
        float bb[4] = {0};
        if (!raw_read(s, ap + 0x48u, &rn, 8) || rn < UINT64_C(0x100000)) continue;
        if (!raw_read(s, rn + 0x28u, &nd, 8) || nd < UINT64_C(0x100000)) continue;
        if (!raw_read(s, nd + 0x50u, bb, sizeof(bb))) continue;

        float w_px = (bb[2] - bb[0]) * 0.05f;
        float h_px = (bb[3] - bb[1]) * 0.05f;
        if (w_px > 144.3f && w_px < 170.0f && h_px > 144.3f && h_px < 170.0f) {
            if (w_px > best_w) {
                second_w = best_w;
                best_w = w_px;
                best_a = a;
            } else if (w_px > second_w) {
                second_w = w_px;
            }
        }
        if (a == hijack_app_idx && out_hijack_box && w_px > 100.0f && h_px > 100.0f) {
            out_hijack_box[0] = bb[0] * twips_to_sx;
            out_hijack_box[1] = bb[1] * twips_to_sy;
            out_hijack_box[2] = bb[2] * twips_to_sx;
            out_hijack_box[3] = bb[3] * twips_to_sy;
        }
    }

    if (out_selected_app && best_a >= 0 && best_w > second_w + 0.25f)
        *out_selected_app = best_a;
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

#endif
