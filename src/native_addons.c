#include "native_addons.h"
#include "gta6_offsets.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(PHYS_BODY_COUNT == PHYS_SLIDER_COUNT, "phone and physique controls must agree");

static void reset_flight(NativeAddons *n)
{
    game_flight_init(&n->flight);
    n->flight.async_pipeline = true;
    n->prev_us = 0;
}

void native_addons_init(NativeAddons *n, AddonState *menu, PhysApp *phys, AddonRequest request)
{
    *n = (NativeAddons){.menu = menu, .phys = phys, .request = request};
    reset_flight(n);
    native_flight_sync(n);
    native_physique_sync(n);
}

void native_flight_sync(NativeAddons *n)
{
    const GameFlightState *s = &n->flight;
    FlyingCarsAddon *a = &n->menu->fly;
    if (n->external_flight) return;
    *a = (FlyingCarsAddon){
        .detected = true, .builtin = true, .attached = n->flight_ready,
        .in_gameplay = s->in_gameplay, .in_vehicle = s->in_vehicle,
        .enabled = s->flight.enabled, .on_wheels = s->car.on_wheels,
        .cruise_active = s->cruise_active, .soft_landing = s->soft_landing,
        .npc_float = s->npc_float, .npc_floating_count = s->npc_floating_count,
        .speed_mps = s->forward_mps, .altitude_m = s->position.z,
        .lift = s->tuning.lift, .thrust = s->tuning.thrust, .drag = s->tuning.drag
    };
    snprintf(a->phase, sizeof(a->phase), "%s", flight_phase_name(s->flight.phase));
}

// The free-roam flag also appears during the startup logos. The wardrobe
// and its preset pool are usable only after the story player exists.
bool native_physique_ready(const StreamIpcBlock *snap)
{
    return snap && snap->script_ticks && snap->in_gameplay && snap->player_ped_ptr &&
           (snap->player_model == GTA6_STORY_MODEL_A || snap->player_model == GTA6_STORY_MODEL_B);
}

void native_physique_sync(NativeAddons *n)
{
    if (n->external_phys) return;
    PhysiqueAddon *a = &n->menu->phys;
    const PhysApp *p = n->phys;
    *a = (PhysiqueAddon){0};
    if (!p) return;
    a->builtin = a->detected = true;
    a->attached = p->attached;
    a->heap_scanned = p->heap.scanned;
    a->verified_clusters = p->heap.verified_clusters;
    a->float_slots = p->heap.slot_count;
    a->modified_entries = phys_journal_active(&p->journal, PHYS_JK_ALL);
    snprintf(a->preset_mode, sizeof(a->preset_mode), "%s", phys_app_preset_mode(p));
    snprintf(a->muscle_tier, sizeof(a->muscle_tier), "%s", p->active_tier);
    snprintf(a->fat_tier, sizeof(a->fat_tier), "%s", p->fat_tier);
    for (unsigned i = 0; i < PHYS_BODY_COUNT; ++i) {
        const PhysiqueSlider *slider = addons_phys_slider_by_idx(i);
        int c = phys_body_find(slider->key);
        if (c < 0) continue;
        a->body_set[i] = p->body_set[c];
        a->body_cur[i] = p->body_cur[c];
    }
}

// A timeout can be a busy standalone scanner. Only a refused connection
// counts toward releasing an owner. A live standalone pad hook always wins.
void native_flight_poll(NativeAddons *n, bool hook_present)
{
    char body[2048];
    FlyingCarsAddon next;
    PhoneReply reply = n->request(FLYING_CARS_HTTP_PORT, "GET", "/status", 35, body, sizeof(body));
    bool found = reply == PHONE_REPLY_OK && addons_parse_flying_cars_json(body, &next);
    if (found || hook_present || reply == PHONE_REPLY_TIMEOUT) {
        n->fly_misses = 0;
        if (!n->external_flight) reset_flight(n);
        n->external_flight = true;
        if (found) n->menu->fly = next;
        else if (n->menu->fly.builtin) n->menu->fly = (FlyingCarsAddon){0};
    } else if (n->external_flight && reply == PHONE_REPLY_UNREACHABLE &&
               addons_poll_expired(&n->fly_misses, false)) {
        n->external_flight = false;
        reset_flight(n);
    }
    native_flight_sync(n);
}

void native_physique_poll(NativeAddons *n)
{
    char body[8192];
    PhysiqueAddon next;
    PhoneReply reply = n->request(PHYSIQUE_HTTP_PORT, "GET", "/status", 45, body, sizeof(body));
    if (reply == PHONE_REPLY_OK && addons_parse_physique_json(body, &next)) {
        n->phys_misses = 0;
        if (!n->external_phys && n->phys && n->phys->attached)
            phys_app_detach(n->phys, true, NULL);
        n->external_phys = true;
        n->menu->phys = next;
    } else if (reply == PHONE_REPLY_TIMEOUT && (!n->phys || !n->phys->attached)) {
        n->external_phys = true;
        n->phys_misses = 0;
        if (n->menu->phys.builtin) n->menu->phys = (PhysiqueAddon){0};
    } else if (n->external_phys && reply == PHONE_REPLY_UNREACHABLE &&
               addons_poll_expired(&n->phys_misses, false)) {
        n->external_phys = false;
    }
    native_physique_sync(n);
}

static int apply_tuning_route(const char *path, Tuning *tuning)
{
    // PUT /tuning/{lift|thrust|drag}/<float>
    const char *key = path + 8;
    const char *slash = strchr(key, '/');
    if (!slash)
        return 400;
    size_t key_len = (size_t)(slash - key);
    const char *value = slash + 1;
    char *tail = NULL;
    float setting = strtof(value, &tail);
    if (tail == value || *tail)
        return 400;
    Tuning next = *tuning;
    if (key_len == 4 && strncmp(key, "lift", 4) == 0)
        next.lift = setting;
    else if (key_len == 6 && strncmp(key, "thrust", 6) == 0)
        next.thrust = setting;
    else if (key_len == 4 && strncmp(key, "drag", 4) == 0)
        next.drag = setting;
    else
        return 404;
    if (!flight_tuning_valid(next))
        return 400;
    *tuning = next;
    return 200;
}

static int flight_put(GameFlightState *st, const char *path)
{
    if (!strncmp(path, "/tuning/", 8)) return apply_tuning_route(path, &st->tuning);
    if (strncmp(path, "/toggle/", 8)) return 404;
    const char *key = path + 8;
    const char *slash = strchr(key, '/');
    if (!slash)
        return 400;
    size_t key_len = (size_t)(slash - key);
    const char *val = slash + 1;
    bool on;
    if (!strcmp(val, "1") || !strcmp(val, "true"))
        on = true;
    else if (!strcmp(val, "0") || !strcmp(val, "false"))
        on = false;
    else
        return 400;

    if (key_len == 6 && strncmp(key, "flight", 6) == 0) {
        game_flight_set_enabled(st, on);
        return 200;
    }
    if (key_len == 6 && strncmp(key, "cruise", 6) == 0) {
        bool next_on = on && st->flight.enabled && !st->car.on_wheels;
        if (st->cruise_active != next_on) {
            st->cruise_active = next_on;
            if (next_on) {
                float spd = st->forward_mps;
                if (spd < 24.0f) spd = 24.0f;
                if (spd > 65.0f) spd = 65.0f;
                st->cruise_speed_mps = spd;
                st->cruise_alt_m = st->position.z;
            }
            st->cruise_seq++;
        }
        return 200;
    }
    if (key_len == 12 && strncmp(key, "soft_landing", 12) == 0) {
        if (st->soft_landing != on) {
            st->soft_landing = on;
            st->soft_landing_seq++;
        }
        return 200;
    }
    if (key_len == 15 && strncmp(key, "airport_flyover", 15) == 0) {
        st->airport_flyover = on;
        return 200;
    }
    if (key_len == 16 && strncmp(key, "quiet_passengers", 16) == 0) {
        st->quiet_passengers = on;
        return 200;
    }
    if (key_len == 9 && strncmp(key, "npc_float", 9) == 0) {
        game_flight_set_npc_float(st, on);
        return 200;
    }
    return 404;
}

static int flight_json(const GameFlightState *st, bool attached, uint64_t hook_calls,
                       char *body, size_t cap)
{
    int size = snprintf(body, cap,
             "{\"source\":\"gta6-ps5\",\"attached\":%s,\"in_gameplay\":%s,\"in_vehicle\":%s,"
             "\"enabled\":%s,\"phase\":\"%s\",\"on_wheels\":%s,"
             "\"cruise\":%s,\"cruise_speed_mps\":%.2f,"
             "\"soft_landing\":%s,\"npc_float\":%s,\"npc_floating_count\":%" PRIu32 ","
             "\"altitude_m\":%.3f,\"forward_mps\":%.3f,\"vertical_mps\":%.3f,"
             "\"pitch_rad\":%.4f,\"bank_rad\":%.4f,\"heading_rad\":%.4f,"
             "\"lift\":%.4f,\"thrust\":%.4f,\"drag\":%.4f,"
             "\"airport_flyover\":%s,\"quiet_passengers\":%s,"
             "\"landing_ready\":%s,\"clearance_m\":%.3f,\"wheel_handoffs\":%" PRIu32 ","
             "\"airport_ready\":%s,\"passengers_ready\":%s,"
             "\"flyover_requests\":%" PRIu32 ",\"flyover_calls\":%" PRIu32 ","
             "\"last_passenger_context\":\"0x%08" PRIx32 "\","
             "\"hook_calls\":%" PRIu64 ",\"flight_ticks\":%" PRIu64 "}\n",
             attached ? "true" : "false",
             st->in_gameplay ? "true" : "false",
             st->in_vehicle ? "true" : "false",
             st->flight.enabled ? "true" : "false",
             flight_phase_name(st->flight.phase),
             st->car.on_wheels ? "true" : "false",
             st->cruise_active ? "true" : "false",
             st->cruise_speed_mps,
             st->soft_landing ? "true" : "false",
             st->npc_float ? "true" : "false",
             st->npc_floating_count,
             st->position.z,
             st->forward_mps,
             st->vertical_mps,
             st->car.pitch,
             st->car.bank,
             st->car.heading,
             st->tuning.lift,
             st->tuning.thrust,
             st->tuning.drag,
             st->airport_flyover ? "true" : "false",
             st->quiet_passengers ? "true" : "false",
             (st->verified_effects & CAVE_CHECK_LANDING) ? "true" : "false",
             st->clearance_m, st->wheel_handoffs,
             (st->verified_effects & CAVE_AIRPORT_FLYOVER) ? "true" : "false",
             (st->verified_effects & CAVE_QUIET_PASSENGERS) ? "true" : "false",
             st->flyover_requests, st->flyover_calls, st->last_passenger_context,
             hook_calls,
             st->flight_ticks);
    return size > 0 && (size_t)size < cap ? 200 : 500;
}

static int flight_request(NativeAddons *n, const char *method, const char *path, char *out, size_t cap)
{
    bool status = !strcmp(method, "GET") && !strcmp(path, "/status");
    if (!status && strcmp(method, "PUT")) return 404;
    if (!status && !strncmp(path, "/preset/", 8)) {
        if (path[8] < '0' || path[8] >= '0' + FLY_PRESET_COUNT || path[9]) return 400;
        const FlyingCarsPreset *p = addons_flying_preset(path[8] - '0');
        if (n->external_flight) {
            const char *keys[] = {"lift", "thrust", "drag"};
            float values[] = {p->lift, p->thrust, p->drag};
            for (unsigned i = 0; i < 3; ++i) {
                char part[48];
                snprintf(part, sizeof(part), "/tuning/%s/%.2f", keys[i], values[i]);
                int code = flight_request(n, method, part, out, cap);
                if (code != 200) return code;
            }
            return 200;
        }
        n->flight.tuning = (Tuning){p->lift, p->thrust, p->drag};
    } else if (!status) {
        // Validate the same allowlist before forwarding to an older daemon.
        GameFlightState scratch = n->flight;
        int code = flight_put(&scratch, path);
        if (code != 200) return code;
        if (!n->external_flight) {
            if (scratch.flight.enabled && !n->flight_ready) return 409;
            n->flight = scratch;
        }
    }
    if (n->external_flight) {
        FlyingCarsAddon next;
        if (n->request(FLYING_CARS_HTTP_PORT, method, path, 60, out, cap) != PHONE_REPLY_OK ||
            !addons_parse_flying_cars_json(out, &next)) return 503;
        n->menu->fly = next;
        n->fly_misses = 0;
        return 200;
    }
    native_flight_sync(n);
    return flight_json(&n->flight, n->flight_ready, n->hook_calls, out, cap);
}

static int physique_request(NativeAddons *n, const char *method, const char *path, char *out, size_t cap)
{
    char route[32];
    size_t len = strcspn(path, "?");
    if (len >= sizeof(route)) return 404;
    memcpy(route, path, len);
    route[len] = 0;
    const char *query = path[len] ? path + len + 1 : "";
    bool read = !strcmp(route, "/status") || !strcmp(route, "/controls");
    if (!read && strcmp(route, "/fat") && strcmp(route, "/muscle") &&
        strcmp(route, "/body") && strcmp(route, "/preset") && strcmp(route, "/reset")) return 404;
    if (strcmp(method, read ? "GET" : "POST")) return 405;
    if (n->external_phys) {
        if (n->request(PHYSIQUE_HTTP_PORT, method, path, 500, out, cap) != PHONE_REPLY_OK)
            return 503;
        if (!read) {
            native_physique_poll(n);
            if (!addons_physique_write_ok(out)) return 409;
        }
        return 200;
    }
    if (!n->phys) return 503;
    PhysHttpReply reply = {.status = 200, .body = out, .cap = cap};
    phys_app_handle(n->phys, method, route, query, &reply);
    if (!read) native_physique_sync(n);
    if (reply.overflow) return 500;
    if (!read && reply.status == 200 && !addons_physique_write_ok(out)) return 409;
    return reply.status;
}

int native_addon_request(NativeAddons *n, const char *method, const char *path, char *out, size_t cap)
{
    if (!n || !method || !path || !out || !cap) return 500;
    out[0] = 0;
    if (strlen(path) >= 192u || strpbrk(path, "\r\n\t ")) return 400;
    if (!strncmp(path, "/flight/", 8)) return flight_request(n, method, path + 7, out, cap);
    if (!strncmp(path, "/physique/", 10)) return physique_request(n, method, path + 9, out, cap);
    return 404;
}
