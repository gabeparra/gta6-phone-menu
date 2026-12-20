#ifndef CAVE_CAMERA_H
#define CAVE_CAMERA_H

static void camera_vector(uint64_t base, uint64_t native, float out[3])
{
    uint64_t order = 2, ret[4];
    native_call(base, native, &order, native == GTA6_NAT_GAME_CAM_ROT, ret);
    out[0] = power_float((uint32_t)ret[0]);
    out[1] = power_float((uint32_t)(ret[0] >> 32));
    out[2] = power_float((uint32_t)ret[1]);
}

static bool aim_vector(uint64_t base, float fwd[3])
{
    const volatile float *v = (const volatile float *)(base + GTA6_RVA_CAM_FORWARD);
    for (unsigned i = 0; i < 3; ++i) fwd[i] = v[i];
    float len2 = fwd[0]*fwd[0] + fwd[1]*fwd[1] + fwd[2]*fwd[2];
    return len2 > power_float(0x3f000000) && len2 < scalar(2);
}

static __attribute__((noinline))
bool camera_query(uint64_t base, uint64_t rva, uint32_t handle, uint32_t value)
{
    uint64_t args[2] = {(uint64_t)(int64_t)(int32_t)handle, value}, ret[4];
    native_call(base, rva, args, 2, ret);
    return (ret[0] & 1) != 0;
}

static __attribute__((noinline))
void camera_render(uint64_t base, bool enable)
{
    uint64_t args[6], ret[4];
    cave_zero_u64(args, 6);
    args[0] = enable;
    args[3] = 1;
    native_call(base, GTA6_NAT_RENDER_CAMS, args, 6, ret);
}

static __attribute__((noinline))
void camera_position(uint64_t base, uint32_t handle, const float v[3], bool rotate)
{
    uint64_t args[5], ret[4];
    args[0] = (uint64_t)(int64_t)(int32_t)handle;
    args[1] = pack_f32_pair(v[0], v[1]);
    args[2] = f32_bits(v[2]);
    args[3] = rotate ? 2 : 0;
    args[4] = 0;
    native_call(base, rotate ? GTA6_NAT_CAM_ROT : GTA6_NAT_CAM_COORD, args, rotate ? 5 : 4, ret);
}

static __attribute__((noinline))
void camera_stop(uint64_t base, SandboxCamera *c, PowerState *p)
{
    uint32_t handle = p->applied;
    if (!camera_query(base, GTA6_NAT_CAM_EXISTS, handle, 0)) return;
    // Don't switch off another camera if a cutscene has taken over.
    if (c->frames < 10 || camera_query(base, GTA6_NAT_CAM_RENDERING, handle, 0))
        camera_render(base, false);
    camera_query(base, GTA6_NAT_DESTROY_CAM, handle, 1);
}

static __attribute__((noinline))
void camera_step(PhoneShared *s, StreamIpcBlock *st, StreamPower id, const float pos[3])
{
    PowerState *p = &st->powers[id];
    SandboxCamera *c = &st->camera;
    uint64_t base = s->eboot_base;
    if (c->frames && (!camera_query(base, GTA6_NAT_CAM_EXISTS, p->applied, 0) ||
        (c->frames >= 10 && !camera_query(base, GTA6_NAT_CAM_RENDERING, p->applied, 0)))) {
        camera_stop(base, c, p);
        p->deadline_us = 0;
        return;
    }
    uint64_t us = st->script_us - c->last_us;
    c->last_us = st->script_us;
    float dt = scalar(us > 50000 ? 50000 : (int)us) / scalar(1000000);
    ++c->frames;
    if (id == SP_ORBIT_CAM) {
        // Rotate a unit vector at one revolution per 12 s, renormalizing
        // each step. No math-library calls or lookup tables in the cave.
        float step = dt * power_float(0x3f060a92);
        // Keep the two scalar updates separate so Clang cannot introduce
        // a vector sign mask from read-only memory.
        volatile float next_x = c->pos[0] - step*c->pos[1];
        float x = next_x, y = c->pos[1] + step*c->pos[0];
        float len = _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(x*x + y*y)));
        c->pos[0] = x / len;
        c->pos[1] = y / len;
        float eye[3] = {pos[0] + scalar(6)*c->pos[0], pos[1] + scalar(6)*c->pos[1],
                        pos[2] + power_float(0x3fc00000)};
        camera_position(base, p->applied, eye, false);
        return;
    }
    float rotation[3];
    camera_vector(base, GTA6_NAT_GAME_CAM_ROT, rotation);
    if (id == SP_TOP_DOWN_CAM) {
        rotation[0] = power_float(0xbfc66666);
        rotation[1] = 0;
    } else {
        uint32_t buttons = s->pad.buttons;
        const uint32_t keys = GAME_PAD_UP | GAME_PAD_DOWN | GAME_PAD_LEFT | GAME_PAD_RIGHT |
                              GAME_PAD_R1 | GAME_PAD_L1;
        if (!s->pad.connected || (s->pad_block_mask & GAME_PAD_CROSS) ||
            (s->pad_block_mask & keys) != keys) {
            c->exit_armed = 0;
            buttons = 0;
        } else if (!(buttons & GAME_PAD_CIRCLE)) {
            c->exit_armed = 1;
        } else if (c->exit_armed && (s->pad_block_mask & GAME_PAD_CIRCLE)) {
            // Wait for the release of the press that closed the phone.
            camera_stop(base, c, p);
            p->deadline_us = 0;
            return;
        }
        float f[3];
        if (aim_vector(base, f)) {
            int right = !!(buttons & GAME_PAD_RIGHT) - !!(buttons & GAME_PAD_LEFT);
            int ahead = !!(buttons & GAME_PAD_UP) - !!(buttons & GAME_PAD_DOWN);
            int up = !!(buttons & GAME_PAD_R1) - !!(buttons & GAME_PAD_L1);
            float v[3] = {f[0]*scalar(ahead) + f[1]*scalar(right),
                          f[1]*scalar(ahead) - f[0]*scalar(right), f[2]*scalar(ahead) + scalar(up)};
            for (unsigned i = 0; i < 3; ++i) {
                c->velocity[i] += (v[i]*scalar(8) - c->velocity[i]) * dt * scalar(10);
                float next = c->pos[i] + c->velocity[i]*dt;
                float delta = next - pos[i];
                if (delta*delta <= scalar(625)) c->pos[i] = next;
            }
        }
        camera_position(base, p->applied, c->pos, false);
    }
    camera_position(base, p->applied, rotation, true);
}

static __attribute__((noinline))
void camera_start(PhoneShared *s, StreamIpcBlock *st, StreamPower id, const float pos[3])
{
    uint64_t base = s->eboot_base, args[6], ret[4];
    PowerState *p = &st->powers[id];
    SandboxCamera *c = &st->camera;
    cave_zero_u8((uint8_t *)c, sizeof(*c));
    cave_zero_u64(args, 6);
    args[0] = 0x019286a9;
    native_call(base, GTA6_NAT_CREATE_CAM, args, 2, ret);
    p->applied = (uint32_t)ret[0];
    if (!camera_query(base, GTA6_NAT_CAM_EXISTS, p->applied, 0)) {
        p->deadline_us = 0;
        return;
    }
    if (id == SP_FREE_CAM) {
        camera_vector(base, GTA6_NAT_GAME_CAM_COORD, c->pos);
    } else {
        args[0] = (uint64_t)(int64_t)(int32_t)p->applied;
        args[1] = p->owner[0];
        args[2] = p->owner[1];
        args[4] = id == SP_TOP_DOWN_CAM ? 0x41a00000 : 0x3f000000;
        args[5] = id == SP_ORBIT_CAM;
        native_call(base, id == SP_TOP_DOWN_CAM ? GTA6_NAT_CAM_ATTACH : GTA6_NAT_CAM_POINT, args, 6, ret);
        c->pos[0] = scalar(1);
    }
    c->last_us = st->script_us;
    camera_step(s, st, id, pos);
    camera_query(base, GTA6_NAT_CAM_ACTIVE, p->applied, 1);
    camera_render(base, true);
}
#endif
