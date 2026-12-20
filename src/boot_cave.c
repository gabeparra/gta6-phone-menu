// Tiny one-shot XO-safe bootstrap stub for Tier-2 private RWX cave allocation.
// Runs ONCE on GTA VI's pad thread via GOT_scePadReadState, calls mmap(0, alloc_size,
// PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANON, -1, 0), records the address, and returns
// cleanly. The daemon immediately unhooks and zeroes this stub.

#include "cave_ipc.h"
#include <stddef.h>
#include <stdint.h>

typedef int32_t (*PadReadStateFn)(int32_t handle, void *data);
typedef void   *(*MmapFn)(void *addr, size_t len, int prot, int flags, int fd, int64_t offset);

static __attribute__((noinline)) BootMmapState *get_boot_state(void)
{
    uint64_t addr;
    __asm__("movabsq $0x424f4f5450484f4e, %0" : "=r"(addr));
    return (BootMmapState *)addr;
}

__attribute__((section(".cave.entry"), used))
int32_t BootMmapHook(int32_t handle, void *data)
{
    BootMmapState *b = get_boot_state();
    uint64_t orig = b->orig_pad_read_state;
    int32_t ret = orig ? ((PadReadStateFn)orig)(handle, data) : -1;

    // A second pad call must not turn a completed allocation back into pending.
    uint32_t expected = 0;
    if (__atomic_compare_exchange_n(&b->state, &expected, 1u, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        if (b->fn_mmap && b->alloc_size) {
            void *p = ((MmapFn)b->fn_mmap)(0, (size_t)b->alloc_size, 3, 0x1002, -1, 0);
            if (p && p != (void *)(intptr_t)-1)
                b->result = (uint64_t)(uintptr_t)p;
        }
        __atomic_store_n(&b->state, 2u, __ATOMIC_RELEASE);
    }
    return ret;
}
