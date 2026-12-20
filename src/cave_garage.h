// Vehicle appearance and speed are always tied to a live vehicle, never to
// the player's last vehicle when a queued garage job finally runs.
#ifndef CAVE_GARAGE_H
#define CAVE_GARAGE_H

static __attribute__((noinline))
bool vehicle_items(PhoneShared *s, const uint8_t *car, GarageCar *out, uint32_t *stance)
{
    uint64_t base = s->eboot_base;
    uint8_t *comp = ((GetCompFn)(base + GTA6_RVA_VEH_APPEARANCE))(handle_of(car));
    if (!comp || !vma_r(s, (uintptr_t)comp, 0x310)) return false;
    uint32_t count = *(const uint32_t *)(comp + 0x304);
    const uintptr_t *items = *(const uintptr_t **)(comp + 0x308);
    if (count >= 1024 || (count && (!items || !vma_r(s, (uintptr_t)items, count * 8u)))) return false;
    out->model = entity_model(s, car);
    out->paint = out->wrap = 0;
    if (stance) *stance = 0;
    for (uint32_t i = 0; i < count; ++i) {
        uintptr_t item = items[i];
        if (!item) continue;
        if (!vma_r(s, item, 0x20)) return false;
        uintptr_t category = *(uintptr_t *)(item + 0x10);
        if (!category) continue;
        if (!vma_r(s, category, 0x10)) return false;
        uint32_t key = *(uint32_t *)(category + 0xc);
        if (stance && key == GTA6_VEH_STANCE_CATEGORY) *stance = *(uint32_t *)(item + 0x1c);
        if (key == GTA6_VEH_PAINT_CATEGORY) out->paint = *(uint32_t *)(item + 0x1c);
        if (key == GTA6_VEH_WRAP_CATEGORY) out->wrap = *(uint32_t *)(item + 0x1c);
    }
    // A model is required to save a car. A live wrap lookup (6403a)
    // only needs the appearance component and the installed category.
    return true;
}

// Revalidate saved identifiers against this game's item index and category.
// Neither the file nor a request can supply arbitrary native arguments.
static __attribute__((noinline))
uint32_t item_error(PhoneShared *s, uint32_t hash, uint32_t category)
{
    if (!hash) return 0;
    uintptr_t base = s->eboot_base;
    uintptr_t index = *(uintptr_t *)(base + GTA6_RVA_ITEM_INDEX_PTR);
    uintptr_t pool = *(uintptr_t *)(base + GTA6_RVA_ITEM_BASE_PTR);
    if (!pool || !index || !vma_r(s, index, 0x20)) return 0x10;
    const uint32_t *offsets = *(const uint32_t **)(index + 0x18);
    uint32_t lo = 0, hi = *(uint32_t *)(index + 0x14);
    if (!offsets || !hi || hi > 1000000 || !vma_r(s, (uintptr_t)offsets, hi * 4u)) return 0x20;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        uintptr_t item = pool + offsets[mid];
        if (offsets[mid] && (item < pool || (item & 7) || !vma_r(s, item, 0x20))) return 0x40;
        uint32_t key = offsets[mid] ? *(uint32_t *)(item + 0x1c) : 0;
        if (key == hash) {
            uintptr_t cat = *(uintptr_t *)(item + 0x10);
            if (*(uintptr_t *)item != base + GTA6_RVA_ITEM_VTABLE) return 0x80;
            if (!cat || !vma_r(s, cat, 0x10)) return 0x100;
            return *(uint32_t *)(cat + 0xc) == category ? 0 : 0x200;
        }
        if (key < hash) lo = mid + 1;
        else hi = mid;
    }
    return 0x400;
}

static bool valid_item(PhoneShared *s, uint32_t hash, uint32_t category)
{
    return item_error(s, hash, category) == 0;
}

static void replace_item(uint64_t base, const uint64_t guid[2], uint32_t old, uint32_t item)
{
    if (old == item) return;
    if (old) entity_call(base, GTA6_NAT_REMOVE_VEH_ITEM, guid, 3, old, 0);
    if (item) entity_call(base, GTA6_NAT_SET_VEH_PAINT, guid, 3, item, 0);
}

// Only change the combined ride height category. Front and rear items
// are independent. Restore only while our own replacement is still fitted.
static __attribute__((noinline))
void ride_height(PhoneShared *s, PowerState *p, uint8_t *car, bool start)
{
    GarageCar appearance;
    uint32_t current;
    if (!live_entity(s, car, GTA6_HANDLE_TYPE_VEHICLE) || p->value >= STANCE_COUNT ||
        !vehicle_items(s, car, &appearance, &current)) {
        p->deadline_us = 0;
        return;
    }
    if (start) {
        p->saved = current;
        p->applied = p->value == STANCE_LOW ? GTA6_STANCE_LOW :
                     p->value == STANCE_HIGH ? GTA6_STANCE_HIGH : 0;
        if (!valid_item(s, current, GTA6_VEH_STANCE_CATEGORY) ||
            !valid_item(s, p->applied, GTA6_VEH_STANCE_CATEGORY)) {
            p->deadline_us = 0;
            return;
        }
        replace_item(s->eboot_base, p->owner, current, p->applied);
    } else if (current == p->applied && valid_item(s, p->saved, GTA6_VEH_STANCE_CATEGORY)) {
        replace_item(s->eboot_base, p->owner, current, p->saved);
    }
}

static __attribute__((noinline))
void wrap_vehicle(PhoneShared *s, StreamIpcBlock *st, const uint64_t guid[2], const uint8_t *car)
{
    PowerState *p = &st->powers[SP_VEHICLE_WRAP];
    GarageCar current;
    if (p->value >= WRAP_COUNT) { st->dbg[DBG_PAINT] |= 2; return; }
    if (!vehicle_items(s, car, &current, 0)) { st->dbg[DBG_PAINT] |= 4; return; }
    // Factory stripes share the wrap slot. Keep the first original item for this vehicle.
    uint32_t original = current.wrap != GTA6_WRAP_CHROME && current.wrap != GTA6_WRAP_GOLD ? current.wrap : 0;
    if (!same_owner(guid, p->owner)) {
        p->owner[0] = guid[0];
        p->owner[1] = guid[1];
        p->saved = original;
    } else if (!p->saved && original) {
        p->saved = original;
    }
    uint32_t item = 0;
    if (p->value == WRAP_GOLD) item = GTA6_WRAP_GOLD;
    else if (p->value == WRAP_CHROME) item = GTA6_WRAP_CHROME;
    else if (same_owner(guid, p->owner) && p->saved && valid_item(s, p->saved, GTA6_VEH_WRAP_CATEGORY))
        item = p->saved;
    uint32_t why = item_error(s, item, GTA6_VEH_WRAP_CATEGORY);
    if (why) { st->dbg[DBG_PAINT] |= why; return; }
    replace_item(s->eboot_base, guid, current.wrap, item);
    // Count an issued change, not a confirmed visual result. Flag factory restores separately.
    st->dbg[DBG_PAINT] |= current.wrap == item ? 0x800 : 0x1000;
    if (p->value == WRAP_STOCK && item && current.wrap != item) st->dbg[DBG_PAINT] |= 0x4000;
    p->applied = 1;
}

static __attribute__((noinline))
bool garage_job(PhoneShared *s, StreamIpcBlock *st)
{
    GarageJob *job = &st->garage;
    uint8_t *car = (uint8_t *)job->ptr;
    if (!live_entity(s, car, GTA6_HANDLE_TYPE_VEHICLE) || handle_of(car) != job->handle) return false;
    uint64_t base = s->eboot_base;
    if (job->op == GARAGE_CAPTURE) {
        uint64_t args[3] = {st->legacy_owner[0], st->legacy_owner[1], 0}, ret[4];
        native_call(base, GTA6_NAT_GET_VEH_PED_IS_IN, args, 3, ret);
        return s->veh_valid && s->veh_ptr == job->ptr && resolve_guid(base, ret) == car &&
               vehicle_items(s, car, &job->car, 0) && job->car.model != 0;
    }
    if (job->handle != *(volatile uint32_t *)(base + GTA6_RVA_LAST_CHEAT_VEH) ||
        !job->car.model || entity_model(s, car) != job->car.model) return false;
    StreamVehSnap target;
    target.id = (uint64_t)job->handle << 32;
    target.ptr = job->ptr;
    cave_zero_u64(target.guid, 2);
    ((GetGuidFn)(base + GTA6_RVA_GET_ENTITY_GUID))(car, target.guid, 0);
    if (resolve_guid(base, target.guid) != car) return false;
    if (job->op == GARAGE_LAUNCH) {
        const PowerState *gun = &st->powers[SP_VEHICLE_GUN];
        if (gun->deadline_us <= st->script_us || gun->ack != st->requests[SP_VEHICLE_GUN].seq ||
            !st->aim.shots || job->launch_seq != st->aim.launch_seq || !empty_car(s, &target) ||
            (s->veh_valid && s->veh_ptr == job->ptr)) return false;
        float speed = scalar(32);
        entity_call(base, GTA6_NAT_ACTIVATE_PHYSICS, target.guid, 2, 0, 0);
        set_velocity(base, target.guid, st->aim.direction[0]*speed, st->aim.direction[1]*speed,
                     st->aim.direction[2]*speed + scalar(2));
        return true;
    }
    GarageCar current;
    if (job->op != GARAGE_APPLY || !vehicle_items(s, car, &current, 0) ||
        !valid_item(s, job->car.paint, GTA6_VEH_PAINT_CATEGORY) ||
        !valid_item(s, job->car.wrap, GTA6_VEH_WRAP_CATEGORY)) return false;
    replace_item(base, target.guid, current.paint, job->car.paint);
    replace_item(base, target.guid, current.wrap, job->car.wrap);
    return true;
}

static void garage_tick(PhoneShared *s, StreamIpcBlock *st, bool clearing)
{
    GarageJob *job = &st->garage;
    uint32_t seq = __atomic_load_n(&job->seq, __ATOMIC_ACQUIRE);
    if (seq == job->ack) return;
    job->ok = !clearing && garage_job(s, st);
    __atomic_store_n(&job->ack, seq, __ATOMIC_RELEASE);
}

// 0xa7df8 checks the embedded component identity before using its speed cap.
static __attribute__((noinline))
void speed_cap(PhoneShared *s, StreamIpcBlock *st, PowerState *p, uint8_t *car, bool start)
{
    if (start) p->deadline_us = 0;
    if (!live_entity(s, car, GTA6_HANDLE_TYPE_VEHICLE)) return;
    uintptr_t data = *(uintptr_t *)(car + 0x38);
    if (!data || (data & 7) || !vma_r(s, data, 16)) return;
    uintptr_t component = *(uintptr_t *)(data + 8);
    if (component != data + 0x1d0 || !vma_ok(s, component + 0x64, 4,
        SCE_KERNEL_PROT_CPU_READ | SCE_KERNEL_PROT_CPU_WRITE)) return;
    volatile float *limit = (volatile float *)(component + 0x64);
    float previous = *limit;
    if (start) {
        if (!(previous >= scalar(100) && previous <= scalar(300)) || !p->value || p->value > 100) return;
        st->speed_component = component;
        p->saved = f32_bits(previous);
        float raised = previous * scalar(100 + (int)p->value) / scalar(100);
        p->applied = f32_bits(raised);
        *limit = raised;
        p->deadline_us = st->script_us + (uint64_t)st->requests[SP_TOP_SPEED_BOOST].duration_ms * 1000;
    } else if (st->speed_component == component && f32_bits(previous) == p->applied) {
        *limit = power_float(p->saved);
    }
}
#endif
