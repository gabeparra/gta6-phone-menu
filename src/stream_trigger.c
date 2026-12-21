#include "stream_trigger.h"
#include "stream_internal.h"
#include "ps5_stream_world.h"
#include "prop_builds.h"
#include "teleports.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const stream_animals[ANIMAL_COUNT] = {
    "dog", "cat", "pig", "chicken", "alligator", "flamingo", "pelican", "deer"
};
const char *const stream_stances[STANCE_COUNT] = {"low", "high", "stock"};
const char *const stream_wraps[WRAP_COUNT] = {"chrome", "gold", "stock"};
const char *const stream_grades[GRADE_COUNT] = {"noir", "film", "reset"};

const char *const stream_banners[BANNER_COUNT] = {"help", "ticker", "update"};
const char *const stream_cues[CUE_COUNT] = {"positive", "neutral", "negative", "objective"};

// Only the remote subset has an ID. Captures, disk deletes and permission
// changes never enter the HTTP catalog or the dispatch loop.
static const StreamPowerSpec creator_specs[CREATOR_REMOTE_COUNT] = {
    [CREATOR_SPAWN] = {"spawn_prop", "Spawn prop", "Criar objeto", "[\"prop\"]", PG_PROPS, 0},
    [CREATOR_DELETE_LAST] = {"delete_last_prop", "Delete last prop", "Remover último objeto", "[]", PG_PROPS, 0},
    [CREATOR_CLEAR] = {"clear_props", "Clear props", "Remover objetos", "[]", PG_PROPS, 0},
    [CREATOR_LOAD] = {"load_prop_build", "Load prop build", "Carregar construção", "[\"slot\"]", PG_PROPS, 0},
    [CREATOR_PRESET] = {"tp_preset", "Teleport to place", "Ir ao destino", "[\"place\"]", PG_TELEPORTS, 0},
    [CREATOR_SAVED] = {"tp_saved_slot", "Teleport to slot", "Ir ao local salvo", "[\"slot\"]", PG_TELEPORTS, 0},
    [CREATOR_BANNER] = {"banner_alert", "HUD alert", "Alerta na tela", "[\"text\",\"style\"]", PG_MODULES, 0},
    [CREATOR_CUE] = {"play_cue", "Play sound", "Tocar som", "[\"cue\"]", PG_MODULES, 0}
};

const StreamPowerSpec stream_power_specs[SP_COUNT] = {
    [SP_RANDOM_OUTFIT] = {"random_outfit", "Random outfit", "Roupa aleatória", "[]", PG_SELF, 0u},
    [SP_RAGDOLL_NOW] = {"ragdoll_now", "Faceplant", "Cair no chão", "[]", PG_SELF, 0u},
    [SP_DRUNK_MODE] = {"drunk_mode", "Drunk mode", "Modo bêbado", "[]", PG_SELF, 15000u},
    [SP_SLOW_MOTION] = {"slow_motion", "Slow motion", "Câmera lenta", "[\"scale\"]", PG_SELF, 10000u},
    [SP_SUPER_RUN] = {"super_run", "Super run", "Supercorrida", "[]", PG_SELF, 20000u},
    [SP_FAST_SWIM] = {"fast_swim", "Fast swim", "Nado rápido", "[]", PG_SELF, 20000u},
    [SP_INFINITE_STAMINA] = {"infinite_stamina", "Infinite stamina", "Fôlego infinito", "[]", PG_SELF, 20000u},
    [SP_INVISIBLE_PLAYER] = {"invisible_player", "Invisible player", "Jogador invisível", "[]", PG_SELF, 15000u},
    [SP_SUICIDE] = {"suicide", "Kill player", "Matar jogador", "[]", PG_SELF, 0u},
    [SP_REPAIR_VEHICLE] = {"repair_vehicle", "Repair vehicle", "Reparar veículo", "[]", PG_VEH, 0u},
    [SP_CLEAN_VEHICLE] = {"clean_vehicle", "Wash vehicle", "Lavar veículo", "[]", PG_VEH, 0u},
    [SP_FLIP_VEHICLE] = {"flip_vehicle", "Flip upright", "Desvirar veículo", "[]", PG_VEH, 0u},
    [SP_KILL_ENGINE] = {"kill_engine", "Disable engine", "Desligar motor", "[]", PG_VEH, 8000u},
    [SP_BURST_TYRES] = {"burst_tyres", "Burst tyres", "Furar pneus", "[]", PG_VEH, 0u},
    [SP_EXPLODE_VEHICLE] = {"explode_vehicle", "Explode vehicle", "Explodir veículo", "[]", PG_VEH, 0u},
    [SP_VEHICLE_GOD] = {"vehicle_god", "Vehicle god mode", "Veículo invencível", "[]", PG_VEH, 20000u},
    [SP_SEATBELT] = {"seatbelt", "Seatbelt", "Cinto de segurança", "[]", PG_VEH, 20000u},
    [SP_CAR_TRICK] = {"car_trick", "Car trick", "Manobra de carro", "[\"trick\"]", PG_VEH, 0u},
    [SP_NEON_UNDERGLOW] = {"neon_underglow", "Neon underglow", "Neon no assoalho", "[]", PG_VEH, 15000u},
    [SP_RAINBOW_NEON] = {"rainbow_neon", "Rainbow neon", "Neon arco-íris", "[]", PG_VEH, 15000u},
    [SP_INFINITE_AMMO] = {"infinite_ammo", "Infinite ammo", "Munição infinita", "[]", PG_COMBAT, 20000u},
    [SP_FORCEFIELD] = {"forcefield", "Forcefield", "Campo de força", "[]", PG_COMBAT, 10000u},
    [SP_BLACK_HOLE] = {"black_hole", "Gravity pull", "Atração gravitacional", "[]", PG_COMBAT, 10000u},
    [SP_NO_GRAVITY_NEARBY] = {"no_gravity_nearby", "Zero gravity", "Gravidade zero", "[]", PG_COMBAT, 10000u},
    [SP_EVERYONE_FLEES] = {"everyone_flees", "Everyone flees", "Todos fogem", "[]", PG_WORLD, 12000u},
    [SP_GHOST_TOWN] = {"ghost_town", "Ghost town", "Cidade fantasma", "[]", PG_WORLD, 15000u},
    [SP_BLACKOUT] = {"blackout", "Blackout", "Apagão", "[]", PG_WORLD, 15000u},
    [SP_FIREWORKS] = {"fireworks", "Fireworks", "Fogos de artifício", "[]", PG_CHAOS, 5000u},
    [SP_RAINING_ANIMALS] = {"raining_animals", "Raining dogs", "Chuva de cachorros", "[\"count\"]", PG_CHAOS, 15000u},
    [SP_SWAP_ANIMAL] = {"swap_animal", "Swap animal", "Virar animal", "[\"animal\"]", PG_MODELS, 12000u},
    [SP_POSSESS_NEAREST] = {"possess_nearest", "Possess nearest", "Controlar pedestre", "[]", PG_MODELS, 15000u},
    [SP_RESTORE_PROTAGONIST] = {"restore_protagonist", "Restore hero", "Voltar ao protagonista", "[]", PG_MODELS, 0u},
    [SP_VEHICLE_WRAP] = {"vehicle_wrap", "Vehicle wrap", "Envelopar veículo", "[\"style\"]", PG_GARAGE, 0u},
    [SP_VEHICLE_STANCE] = {"vehicle_stance", "Ride height", "Altura da suspensão", "[\"mode\"]", PG_GARAGE, 20000u},
    [SP_TOP_SPEED_BOOST] = {"top_speed_boost", "Top speed", "Velocidade máxima", "[\"percent\"]", PG_GARAGE, 20000u},
    [SP_SPAWN_GARAGE_CAR] = {"spawn_garage_car", "Spawn slot", "Criar carro da garagem", "[\"slot\"]", PG_GARAGE, 0u},
    [SP_NIGHT_VISION] = {"night_vision", "Night vision", "Visão noturna", "[]", PG_CAMERA, 15000u},
    [SP_TOP_DOWN_CAM] = {"top_down_cam", "Top-down cam", "Câmera aérea", "[]", PG_CAMERA, 15000u},
    [SP_ORBIT_CAM] = {"orbit_cam", "Orbit cam", "Câmera orbital", "[]", PG_CAMERA, 12000u},
    [SP_FREE_CAM] = {"free_cam", "Free cam", "Câmera livre", "[]", PG_CAMERA, 60000u},
    [SP_SCREEN_GRADING] = {"screen_grading", "Color grading", "Filtro de cor", "[\"preset\"]", PG_CAMERA, 15000u},
    [SP_GRAVITY_GUN] = {"gravity_gun", "Gravity gun", "Arma gravitacional", "[]", PG_GUNS, 20000u},
    [SP_TELEPORT_GUN] = {"teleport_gun", "Teleport gun", "Arma de teleporte", "[]", PG_GUNS, 20000u},
    [SP_LIGHTNING_GUN] = {"lightning_gun", "Lightning gun", "Arma de raios", "[]", PG_GUNS, 20000u},
    [SP_VEHICLE_GUN] = {"vehicle_gun", "Vehicle gun", "Lançar veículos", "[]", PG_GUNS, 20000u},
    [SP_PAINT_GUN] = {"paint_gun", "Paint gun", "Arma de pintura", "[]", PG_GUNS, 20000u},
    [SP_POLICE_IGNORE] = {"police_ignore", "Police ignore", "Polícia ignora você", "[]", PG_SQUAD, 20000u},
    [SP_PED_GOD_MODE] = {"ped_god_mode", "Guard god mode", "Guardas invencíveis", "[]", PG_SQUAD, 20000u},
    [SP_SYNC_CLOCK] = {"sync_clock", "Sync clock", "Sincronizar relógio", "[]", PG_SQUAD, 0u},
};

static bool ascii_ieq(const char *a, const char *b)
{
    if (!a || !b) return false;
    while (*a && *b) {
        unsigned char ca = (unsigned char)*a++;
        unsigned char cb = (unsigned char)*b++;
        if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca + ('a' - 'A'));
        if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb + ('a' - 'A'));
        if (ca != cb) return false;
    }
    return *a == '\0' && *b == '\0';
}

static const char *skip_ws(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    return p;
}

static const char *parse_string_ex(const char *p, char *out, size_t cap, bool keep_newlines)
{
    if (*p != '"') return NULL;
    ++p;
    size_t n = 0;
    while (*p && *p != '"') {
        unsigned char c = (unsigned char)*p++;
        if (c < 0x20u) return NULL;
        if (c == '\\') {
            unsigned char e = (unsigned char)*p++;
            if (!e) return NULL;
            switch (e) {
            case '"': case '\\': case '/': c = e; break;
            case 'b': c = '\b'; break;
            case 'f': c = '\f'; break;
            case 'n': c = keep_newlines ? '\n' : ' '; break;
            case 'r': c = ' '; break;
            case 't': c = ' '; break;
            case 'u': {
                unsigned code = 0;
                for (int i = 0; i < 4; ++i) {
                    unsigned char h = (unsigned char)*p++;
                    if (h >= '0' && h <= '9') code = (code << 4) | (unsigned)(h - '0');
                    else if (h >= 'a' && h <= 'f') code = (code << 4) | (unsigned)(h - 'a' + 10);
                    else if (h >= 'A' && h <= 'F') code = (code << 4) | (unsigned)(h - 'A' + 10);
                    else return NULL;
                }
                if (keep_newlines && code == '\n') c = '\n';
                else c = (code >= 0x20u && code < 0x7Fu) ? (unsigned char)code : (unsigned char)' ';
                break;
            }
            default:
                return NULL;
            }
        }
        if (out && cap > 0u && n + 1u < cap)
            out[n++] = (char)c;
    }
    if (*p != '"') return NULL;
    if (out && cap > 0u) out[n] = '\0';
    return p + 1;
}

static const char *parse_string(const char *p, char *out, size_t cap)
{
    return parse_string_ex(p, out, cap, false);
}

static const char *skip_value(const char *p, int depth);

static const char *skip_number(const char *p)
{
    if (*p == '-') ++p;
    if (!isdigit((unsigned char)*p)) return NULL;
    while (isdigit((unsigned char)*p)) ++p;
    if (*p == '.') {
        ++p;
        if (!isdigit((unsigned char)*p)) return NULL;
        while (isdigit((unsigned char)*p)) ++p;
    }
    if (*p == 'e' || *p == 'E') {
        ++p;
        if (*p == '+' || *p == '-') ++p;
        if (!isdigit((unsigned char)*p)) return NULL;
        while (isdigit((unsigned char)*p)) ++p;
    }
    return p;
}

static const char *skip_value(const char *p, int depth)
{
    if (depth > 8) return NULL;
    p = skip_ws(p);
    if (*p == '"') return parse_string(p, NULL, 0u);
    if (*p == '{') {
        p = skip_ws(p + 1);
        if (*p == '}') return p + 1;
        for (;;) {
            p = parse_string(p, NULL, 0u);
            if (!p) return NULL;
            p = skip_ws(p);
            if (*p != ':') return NULL;
            p = skip_value(p + 1, depth + 1);
            if (!p) return NULL;
            p = skip_ws(p);
            if (*p == '}') return p + 1;
            if (*p != ',') return NULL;
            p = skip_ws(p + 1);
        }
    }
    if (*p == '[') {
        p = skip_ws(p + 1);
        if (*p == ']') return p + 1;
        for (;;) {
            p = skip_value(p, depth + 1);
            if (!p) return NULL;
            p = skip_ws(p);
            if (*p == ']') return p + 1;
            if (*p != ',') return NULL;
            p = skip_ws(p + 1);
        }
    }
    if (!strncmp(p, "true", 4)) return p + 4;
    if (!strncmp(p, "false", 5)) return p + 5;
    if (!strncmp(p, "null", 4)) return p + 4;
    return skip_number(p);
}

static const char *parse_int_val(const char *p, int *out, bool *ok)
{
    const char *end = skip_number(p);
    if (!end) return NULL;
    char buf[32];
    size_t len = (size_t)(end - p);
    if (len < sizeof(buf)) {
        memcpy(buf, p, len);
        buf[len] = '\0';
        char *ep = NULL;
        long v = strtol(buf, &ep, 10);
        if (ep && *ep == '\0' && v >= -1000000L && v <= 10000000L) {
            *out = (int)v;
            *ok = true;
        }
    }
    return end;
}

static const char *parse_float_val(const char *p, float *out, bool *ok)
{
    const char *end = skip_number(p);
    if (!end) return NULL;
    char buf[32];
    size_t len = (size_t)(end - p);
    if (len < sizeof(buf)) {
        memcpy(buf, p, len);
        buf[len] = '\0';
        char *ep = NULL;
        float v = strtof(buf, &ep);
        if (ep && *ep == '\0') {
            *out = v;
            *ok = true;
        }
    }
    return end;
}

static const char *parse_choice(const char *p, const char *const *names, unsigned count, uint32_t *out)
{
    char name[24];
    p = parse_string(p, name, sizeof(name));
    if (!p) return NULL;
    if (names == stream_animals && ascii_ieq(name, "bird")) {
        *out = ANIMAL_PELICAN;
        return p;
    }
    for (unsigned i = 0; i < count; ++i) {
        if (ascii_ieq(name, names[i])) {
            *out = i;
            return p;
        }
    }
    return NULL;
}

static const char *parse_params_obj(const char *p, StreamTriggerReq *req)
{
    p = skip_ws(p);
    if (*p != '{') return skip_value(p, 1);
    p = skip_ws(p + 1);
    if (*p == '}') return p + 1;
    for (;;) {
        char key[32];
        p = parse_string(p, key, sizeof(key));
        if (!p) return NULL;
        p = skip_ws(p);
        if (*p != ':') return NULL;
        p = skip_ws(p + 1);
        if (!strcmp(key, "enabled") && (!strncmp(p, "true", 4) || !strncmp(p, "false", 5))) {
            req->has_enabled = true;
            req->param_enabled = *p == 't';
            p += req->param_enabled ? 4 : 5;
        } else if (!strcmp(key, "weather") && *p == '"') {
            p = parse_string(p, req->param_weather, sizeof(req->param_weather));
        } else if (!strcmp(key, "text") && *p == '"') {
            p = parse_string(p, req->param_text, sizeof(req->param_text));
        } else if ((!strcmp(key, "color") || !strcmp(key, "paint")) && (*p == '-' || isdigit((unsigned char)*p))) {
            bool ok = false;
            int v = -1;
            p = parse_int_val(p, &v, &ok);
            if (ok && v >= 0) req->param_color = v;
        } else if ((!strcmp(key, "vehicle") || !strcmp(key, "vehicleId")) && isdigit((unsigned char)*p)) {
            bool ok = false;
            int v = 0;
            p = parse_int_val(p, &v, &ok);
            if (ok && v > 0) req->param_vehicle = v;
        } else if (!strcmp(key, "animal")) {
            p = parse_choice(p, stream_animals, ANIMAL_COUNT, &req->animal);
        } else if (!strcmp(key, "prop")) {
            p = parse_choice(p, prop_keys, PROP_COUNT, &req->prop);
        } else if (!strcmp(key, "place")) {
            p = parse_choice(p, place_keys, PLACE_COUNT, &req->place);
        } else if (!strcmp(key, "cue")) {
            p = parse_choice(p, stream_cues, CUE_COUNT, &req->cue);
        } else if (!strcmp(key, "style")) {
            // JSON keys can precede "action". Resolve the two disjoint
            // vocabularies here and validate the selected action at the end.
            req->style = WRAP_COUNT;
            req->banner = BANNER_COUNT;
            const char *next = parse_choice(p, stream_wraps, WRAP_COUNT, &req->style);
            p = next ? next : parse_choice(p, stream_banners, BANNER_COUNT, &req->banner);
        } else if (!strcmp(key, "mode")) {
            p = parse_choice(p, stream_stances, STANCE_COUNT, &req->mode);
        } else if (!strcmp(key, "preset")) {
            p = parse_choice(p, stream_grades, GRADE_COUNT, &req->preset);
        } else if (!strcmp(key, "percent") || !strcmp(key, "slot")) {
            if (*p < '1' || *p > '9') return NULL;
            bool ok = false;
            int v = 0;
            p = parse_int_val(p, &v, &ok);
            if (!ok || v < 1) return NULL;
            if (!strcmp(key, "slot")) {
                if (v > GARAGE_SLOTS) return NULL;
                req->has_slot = true;
                req->slot = (uint32_t)v;
            } else {
                if (v > 100) return NULL;
                req->percent = (uint32_t)v;
            }
        } else if (!strcmp(key, "scale")) {
            bool ok = false;
            p = parse_float_val(p, &req->param_scale, &ok);
            if (!ok || !(req->param_scale >= 0.1f && req->param_scale <= 1.0f)) return NULL;
        } else if (!strcmp(key, "strength") || !strcmp(key, "radius")) {
            bool ok = false;
            float value = 0.0f;
            p = parse_float_val(p, &value, &ok);
            if (!ok || !isfinite(value)) return NULL;
            if (!strcmp(key, "strength")) req->param_strength = value;
            else req->param_radius = value;
        } else if (!strcmp(key, "count")) {
            bool ok = false;
            int count = 0;
            p = parse_int_val(p, &count, &ok);
            if (!ok || count < 1 || count > 4) return NULL;
            req->param_count = (uint32_t)count;
        } else if (!strcmp(key, "trick")) {
            if (*p == '"') {
                p = parse_string(p, req->param_trick, sizeof(req->param_trick));
                if (!p || !req->param_trick[0]) return NULL;
            } else {
                bool ok = false;
                int trick = 0;
                p = parse_int_val(p, &trick, &ok);
                if (!ok || trick != 360) return NULL;
                memcpy(req->param_trick, "360", 4);
            }
        } else if (!strcmp(key, "height") && (*p == '-' || isdigit((unsigned char)*p))) {
            bool ok = false;
            float v = 0.0f;
            p = parse_float_val(p, &v, &ok);
            if (ok && v > 0.0f) req->param_height = v;
        } else if (!strcmp(key, "speed") && (*p == '-' || isdigit((unsigned char)*p))) {
            bool ok = false;
            float v = 0.0f;
            p = parse_float_val(p, &v, &ok);
            if (ok && v > 0.0f) req->param_speed = v;
        } else if (!strcmp(key, "stars") && (*p == '-' || isdigit((unsigned char)*p))) {
            bool ok = false;
            int v = -1;
            p = parse_int_val(p, &v, &ok);
            if (ok && v >= 0 && v <= 5) req->param_stars = v;
        } else if (!strcmp(key, "hour") && (*p == '-' || isdigit((unsigned char)*p))) {
            bool ok = false;
            int v = -1;
            p = parse_int_val(p, &v, &ok);
            if (ok && v >= 0 && v <= 23) req->param_hour = v;
        } else if (!strcmp(key, "minute") && (*p == '-' || isdigit((unsigned char)*p))) {
            bool ok = false;
            int v = -1;
            p = parse_int_val(p, &v, &ok);
            if (ok && v >= 0 && v <= 59) req->param_minute = v;
        } else if (!strcmp(key, "freeze") && !strncmp(p, "true", 4)) {
            req->param_freeze = true;
            p += 4;
        } else if (!strcmp(key, "freeze") && !strncmp(p, "false", 5)) {
            req->param_freeze = false;
            p += 5;
        } else if (!strcmp(key, "instant") && !strncmp(p, "true", 4)) {
            req->param_instant = true;
            p += 4;
        } else if (!strcmp(key, "instant") && !strncmp(p, "false", 5)) {
            req->param_instant = false;
            p += 5;
        } else {
            p = skip_value(p, 2);
        }
        if (!p) return NULL;
        p = skip_ws(p);
        if (*p == '}') return p + 1;
        if (*p != ',') return NULL;
        p = skip_ws(p + 1);
    }
}

static uint32_t overlay_position(char *name)
{
    static const char *const positions[HUD_POS_COUNT] = {
        "top", "center", "bottom", "topleft", "topright", "bottomleft", "bottomright"
    };
    char *dst = name;
    for (const char *p = name; *p; ++p)
        if (*p != ' ' && *p != '-' && *p != '_') *dst++ = *p;
    *dst = 0;
    for (unsigned i = 0; i < HUD_POS_COUNT; ++i)
        if (ascii_ieq(name, positions[i])) return i;
    if (ascii_ieq(name, "bottomcenter")) return HUD_POS_BOTTOM;
    return HUD_POS_TOP;
}

static const char *parse_overlay_obj(const char *p, StreamTriggerReq *req)
{
    bool numeric_size = false;
    p = skip_ws(p);
    if (*p != '{') return skip_value(p, 1);
    p = skip_ws(p + 1);
    if (*p == '}') return p + 1;
    for (;;) {
        char key[32];
        p = parse_string(p, key, sizeof(key));
        if (!p) return NULL;
        p = skip_ws(p);
        if (*p != ':') return NULL;
        p = skip_ws(p + 1);
        if (!strcmp(key, "enabled") && !strncmp(p, "true", 4)) {
            req->overlay_enabled = true;
            p += 4;
        } else if (!strcmp(key, "enabled") && !strncmp(p, "false", 5)) {
            req->overlay_enabled = false;
            p += 5;
        } else if (!strcmp(key, "floatingNames") && !strncmp(p, "true", 4)) {
            req->has_floating_names = true;
            req->overlay_floating_names = true;
            p += 4;
        } else if (!strcmp(key, "floatingNames") && !strncmp(p, "false", 5)) {
            req->has_floating_names = true;
            req->overlay_floating_names = false;
            p += 5;
        } else if (!strcmp(key, "text") && *p == '"') {
            p = parse_string_ex(p, req->overlay_text, sizeof(req->overlay_text), true);
        } else if (!strcmp(key, "fontSize") && (*p == '-' || isdigit((unsigned char)*p))) {
            bool ok = false;
            float size = 0;
            p = parse_float_val(p, &size, &ok);
            if (ok) {
                req->overlay_font_size = size < 12 ? 12 : size > 88 ? 88 : (int)(size + 0.5f);
                numeric_size = true;
            }
        } else if (!strcmp(key, "size") && *p == '"' && !numeric_size) {
            char size[16];
            p = parse_string(p, size, sizeof(size));
            if (!p) return NULL;
            if (ascii_ieq(size, "small")) req->overlay_font_size = 24;
            if (ascii_ieq(size, "medium")) req->overlay_font_size = 36;
            if (ascii_ieq(size, "large")) req->overlay_font_size = 52;
        } else if (!strcmp(key, "position") && *p == '"') {
            char name[32];
            p = parse_string(p, name, sizeof(name));
            if (!p) return NULL;
            req->overlay_pos = overlay_position(name);
        } else if (!strcmp(key, "duration") && (*p == '-' || isdigit((unsigned char)*p))) {
            bool ok = false;
            float v = 0.0f;
            p = parse_float_val(p, &v, &ok);
            if (ok) req->overlay_duration = v;
        } else {
            p = skip_value(p, 2);
        }
        if (!p) return NULL;
        p = skip_ws(p);
        if (*p == '}') return p + 1;
        if (*p != ',') return NULL;
        p = skip_ws(p + 1);
    }
}

bool stream_trigger_parse(const char *json, StreamTriggerReq *req)
{
    if (!json || !req) return false;
    memset(req, 0, sizeof(*req));
    req->overlay_font_size = 32;
    req->param_scale = 0.35f;
    req->param_count = 3u;
    req->percent = 25;
    req->slot = 1;
    req->prop = PROP_COUNT;
    req->place = PLACE_COUNT;
    req->banner = BANNER_COUNT;
    req->cue = CUE_COUNT;
    req->param_color = -1;
    req->param_stars = -1;
    req->param_hour = -1;
    memcpy(req->phase, "start", 6);

    const char *p = skip_ws(json);
    if (*p != '{') return false;
    p = skip_ws(p + 1);
    if (*p == '}') return false;
    for (;;) {
        char key[32];
        p = parse_string(p, key, sizeof(key));
        if (!p) return false;
        p = skip_ws(p);
        if (*p != ':') return false;
        p = skip_ws(p + 1);
        if (!strcmp(key, "action") && *p == '"') {
            p = parse_string(p, req->action, sizeof(req->action));
        } else if (!strcmp(key, "value") && *p == '"') {
            p = parse_string(p, req->value, sizeof(req->value));
        } else if (!strcmp(key, "sender") && *p == '"') {
            p = parse_string(p, req->sender, sizeof(req->sender));
        } else if (!strcmp(key, "giftName") && *p == '"') {
            p = parse_string(p, req->gift_name, sizeof(req->gift_name));
        } else if (!strcmp(key, "phase") && *p == '"') {
            p = parse_string(p, req->phase, sizeof(req->phase));
        } else if (!strcmp(key, "durationMs") && isdigit((unsigned char)*p)) {
            bool ok = false;
            int v = 0;
            p = parse_int_val(p, &v, &ok);
            if (ok && v > 0) req->duration_ms = (uint32_t)v;
        } else if (!strcmp(key, "params")) {
            p = parse_params_obj(p, req);
        } else if (!strcmp(key, "overlay")) {
            p = parse_overlay_obj(p, req);
        } else {
            p = skip_value(p, 1);
        }
        if (!p) return false;
        p = skip_ws(p);
        if (*p == '}') {
            p = skip_ws(p + 1);
            req->param_strength = vortex_strength(req->param_strength);
            req->param_radius = vortex_radius(req->param_radius);
            return *p == '\0' && req->action[0] != '\0';
        }
        if (*p != ',') return false;
        p = skip_ws(p + 1);
    }
}

static StreamId resolve_effect(const char *action)
{
    if (ascii_ieq(action, "clear_all")) return FX_CLEAR;
    StreamId fx = stream_find(action);
    if (fx != FX_NONE) return fx;
    if (ascii_ieq(action, "meteors") || ascii_ieq(action, "meteor_traffic")) return FX_METEORS;
    if (ascii_ieq(action, "blackhole") || ascii_ieq(action, "black_hole")) return FX_VORTEX;
    if (ascii_ieq(action, "flood")) return FX_WATER;
    return FX_NONE;
}

static int parse_vehicle_id(const char *s)
{
    if (!s || !isdigit((unsigned char)*s)) return 0;
    char *ep = NULL;
    long v = strtol(s, &ep, 10);
    if (!ep || *ep != '\0' || v < 1L || v > 251L) return 0;
    return (int)v;
}

static bool dispatch_power(const StreamTriggerOps *ops, StreamPower id,
                           const StreamTriggerReq *req, bool end)
{
    const StreamPowerSpec *spec = &stream_power_specs[id];
    if (!ops->power) return false;
    // End notifications for one-shots must never repeat the action.
    if (end && !spec->duration_ms) return true;
    uint32_t duration = spec->duration_ms && !end ?
                        (req->duration_ms ? req->duration_ms : spec->duration_ms) : 0;
    if (duration > 120000u) duration = 120000u;
    uint32_t value = 0;
    if (id == SP_SLOW_MOTION) {
        memcpy(&value, &req->param_scale, sizeof(value));
    } else if (id == SP_CAR_TRICK) {
        const char *trick = req->param_trick[0] ? req->param_trick : req->value;
        if (!*trick || ascii_ieq(trick, "360")) value = TRICK_360;
        else if (ascii_ieq(trick, "frontflip")) value = TRICK_FRONTFLIP;
        else if (ascii_ieq(trick, "wheelie")) value = TRICK_WHEELIE;
        else return false;
    } else if (id == SP_RAINING_ANIMALS) {
        value = req->param_count;
    } else if (id == SP_SWAP_ANIMAL) value = req->animal;
    else if (id == SP_VEHICLE_STANCE) value = req->mode;
    else if (id == SP_VEHICLE_WRAP) {
        if (req->style >= WRAP_COUNT) return false;
        value = req->style;
    }
    else if (id == SP_SCREEN_GRADING) value = req->preset;
    else if (id == SP_TOP_SPEED_BOOST) value = req->percent;
    else if (id == SP_SPAWN_GARAGE_CAR) value = req->slot;
    return ops->power(ops->ctx, id, duration, value);
}

static bool creator_allowed(const StreamEffects *s, CreatorAction op)
{
    PowerGroup group = creator_specs[op].group;
    if (group == PG_PROPS) return s->allow_remote_props;
    if (group == PG_TELEPORTS) return s->allow_remote_teleports;
    return group == PG_MODULES;
}

static bool legacy_teleport(const char *action)
{
    return ascii_ieq(action, "skydive") || ascii_ieq(action, "tp_waypoint") ||
           ascii_ieq(action, "waypoint") || ascii_ieq(action, "teleport_gun");
}

static bool dispatch_creator(const StreamTriggerOps *ops, CreatorAction op,
                             const StreamTriggerReq *req, bool end)
{
    if (!ops->creator) return false;
    if (end) return true;
    unsigned value = 0;
    switch (op) {
    case CREATOR_SPAWN:
        if (req->prop >= PROP_COUNT) return false;
        value = req->prop;
        break;
    case CREATOR_LOAD:
    case CREATOR_SAVED:
        if (!req->has_slot || req->slot > (op == CREATOR_LOAD ? PROP_SLOTS : TELEPORT_SLOTS)) return false;
        value = req->slot;
        break;
    case CREATOR_PRESET:
        if (req->place >= PLACE_COUNT) return false;
        value = req->place;
        break;
    case CREATOR_BANNER:
        if (!req->param_text[0] || req->banner >= BANNER_COUNT) return false;
        value = req->banner;
        break;
    case CREATOR_CUE:
        if (req->cue >= CUE_COUNT) return false;
        value = req->cue;
        break;
    case CREATOR_DELETE_LAST: case CREATOR_CLEAR: break;
    default: return false;
    }
    return ops->creator(ops->ctx, op, value, req->param_text);
}

static bool show_overlay(const StreamTriggerOps *ops, const StreamTriggerReq *req, bool shoutout)
{
    char fallback[128];
    const char *text = req->overlay_text;
    float sec = req->overlay_duration;
    if (shoutout) {
        if (!*text) text = req->param_text;
        if (!*text) text = req->value;
        if (!*text) {
            if (req->sender[0]) snprintf(fallback, sizeof(fallback), "%s followed!", req->sender);
            text = req->sender[0] ? fallback : "Shoutout!";
        }
        if (sec <= 0 && req->duration_ms) sec = req->duration_ms / 1000.0f;
    } else if (!*text) {
        if (req->sender[0]) snprintf(fallback, sizeof(fallback), "%s: %s", req->sender, req->action);
        text = req->sender[0] ? fallback : req->action;
    }
    StreamOverlayBanner banner = {text, req->overlay_font_size, req->overlay_pos, sec > 0 ? sec : 4.0f};
    if (ops->hud_overlay_show) return ops->hud_overlay_show(ops->ctx, &banner);
    return ops->hud_toast && ops->hud_toast(ops->ctx, text, banner.duration_sec);
}

size_t stream_trigger_dispatch(StreamEffects *s, const StreamTriggerOps *ops, uint64_t now,
                               StreamPlaneFn plane, void *plane_ctx, const char *json_body,
                               char *out, size_t cap)
{
    if (!s || !s->remote || !ops || !json_body || cap < 64u) return 0u;
    StreamTriggerReq req;
    if (!stream_trigger_parse(json_body, &req)) return 0u;

    bool is_end = ascii_ieq(req.phase, "end");
    bool ok = false;
    bool is_toast = false;
    bool shoutout = ascii_ieq(req.action, "shoutout") || ascii_ieq(req.action, "overlay_banner");
    bool toggle = ascii_ieq(req.action, "hud_overlay") || ascii_ieq(req.action, "in_game_overlay");
    bool idle = !s->active;
    bool allow_tag = !req.has_floating_names || req.overlay_floating_names;

    StreamId fx = resolve_effect(req.action);
    StreamPower id = ascii_ieq(req.action, "random_clothes") ? SP_RANDOM_OUTFIT : SP_COUNT;
    for (unsigned i = 0; i < SP_COUNT; ++i) {
        if (ascii_ieq(req.action, stream_power_specs[i].id)) {
            id = (StreamPower)i;
            break;
        }
    }
    CreatorAction op = CREATOR_SPAWN;
    while (op < CREATOR_REMOTE_COUNT && !ascii_ieq(req.action, creator_specs[op].id)) ++op;
    if (!s->allow_remote_teleports && legacy_teleport(req.action) &&
        !(is_end && id == SP_TELEPORT_GUN)) return 0;
    if (op < CREATOR_REMOTE_COUNT) {
        if (!creator_allowed(s, op)) return 0;
        ok = dispatch_creator(ops, op, &req, is_end);
        is_toast = op == CREATOR_BANNER;
    } else if (id != SP_COUNT && ops->power) {
        ok = dispatch_power(ops, id, &req, is_end);
    } else if (fx != FX_NONE) {
        SceneOptions options = {.duration_ms = req.duration_ms,
                                .strength = req.param_strength, .radius = req.param_radius};
        ok = stream_run_with_options(s, fx, now, options, plane, plane_ctx);
    } else if (shoutout) {
        ok = is_end || show_overlay(ops, &req, true);
    } else if (toggle || ascii_ieq(req.action, "floating_nametags") || ascii_ieq(req.action, "nametags")) {
        bool enabled = req.param_enabled;
        if (!req.has_enabled) {
            if (ascii_ieq(req.value, "on")) enabled = true;
            else if (ascii_ieq(req.value, "off")) enabled = false;
            else return 0;
        }
        if (toggle) ok = ops->hud_overlay_toggle && ops->hud_overlay_toggle(ops->ctx, enabled);
        else ok = ops->nametags && ops->nametags(ops->ctx, enabled);
    } else if (ascii_ieq(req.action, "vehicle")) {
        int vid = parse_vehicle_id(req.value);
        if (!vid && req.param_vehicle >= 1 && req.param_vehicle <= 251)
            vid = req.param_vehicle;
        const char *tag = allow_tag && (req.sender[0] || req.overlay_floating_names) ? req.sender : NULL;
        ok = vid > 0 && ops->spawn_vehicle && ops->spawn_vehicle(ops->ctx, vid, tag);
    } else if (ascii_ieq(req.action, "random_color") ||
               ascii_ieq(req.action, "random_car_color") ||
               ascii_ieq(req.action, "paint_vehicle")) {
        uint32_t hash = req.param_color >= 0 ? ps5_stream_paint_hash(req.param_color) : 0u;
        ok = ops->paint_vehicle && ops->paint_vehicle(ops->ctx, hash);
    } else if (ascii_ieq(req.action, "weather")) {
        const char *wname = req.param_weather[0] ? req.param_weather : req.value;
        uint32_t wh = ps5_stream_weather_hash(wname);
        uint32_t ms = req.duration_ms > 300000u ? 300000u : req.duration_ms;
        ok = (is_end || wh) && ops->set_weather && ops->set_weather(ops->ctx, is_end ? 0 : wh, is_end ? 0 : ms);
    } else if (ascii_ieq(req.action, "despawn_vehicle")) {
        ok = ops->despawn_vehicle && ops->despawn_vehicle(ops->ctx);
    } else if (ascii_ieq(req.action, "super_jump")) {
        uint32_t dur = is_end ? 0u : (req.duration_ms ? req.duration_ms : 15000u);
        float h = req.param_height > 0.0f ? req.param_height : 12.0f;
        ok = ops->super_jump && ops->super_jump(ops->ctx, h, dur, req.param_instant);
    } else if (ascii_ieq(req.action, "spawn_bodyguard") || ascii_ieq(req.action, "bodyguard")) {
        ok = ops->spawn_bodyguard && ops->spawn_bodyguard(ops->ctx, allow_tag ? req.sender : NULL);
    } else if (ascii_ieq(req.action, "despawn_bodyguards") || ascii_ieq(req.action, "despawn_bodyguard")) {
        ok = ops->despawn_bodyguards && ops->despawn_bodyguards(ops->ctx);
    } else if (ascii_ieq(req.action, "wanted") || ascii_ieq(req.action, "wanted_level")) {
        int stars = req.param_stars;
        if (stars < 0 && req.value[0] >= '0' && req.value[0] <= '5' && req.value[1] == '\0')
            stars = req.value[0] - '0';
        if (stars < 0) stars = is_end ? 0 : 3;
        ok = ops->set_wanted && ops->set_wanted(ops->ctx, is_end ? 0 : stars);
    } else if (ascii_ieq(req.action, "clear_wanted")) {
        ok = ops->set_wanted && ops->set_wanted(ops->ctx, 0);
    } else if (ascii_ieq(req.action, "never_wanted")) {
        uint32_t dur = is_end ? 0u : (req.duration_ms ? req.duration_ms : 30000u);
        ok = ops->never_wanted && ops->never_wanted(ops->ctx, dur, false);
    } else if (ascii_ieq(req.action, "time") || ascii_ieq(req.action, "set_time")) {
        int hr = req.param_hour;
        if (hr < 0 && isdigit((unsigned char)req.value[0])) {
            char *ep = NULL;
            long v = strtol(req.value, &ep, 10);
            if (ep && *ep == '\0' && v >= 0L && v <= 23L) hr = (int)v;
        }
        if (is_end) {
            ok = ops->set_time && ops->set_time(ops->ctx, 12, 0, 2);
        } else {
            if (hr < 0) hr = 12;
            ok = ops->set_time && ops->set_time(ops->ctx, hr, req.param_minute, req.param_freeze ? 1 : 0);
        }
    } else if (ascii_ieq(req.action, "no_ragdoll")) {
        uint32_t dur = is_end ? 0u : (req.duration_ms ? req.duration_ms : 20000u);
        ok = ops->no_ragdoll && ops->no_ragdoll(ops->ctx, dur, false);
    } else if (ascii_ieq(req.action, "rainbow_car")) {
        uint32_t dur = is_end ? 0u : (req.duration_ms ? req.duration_ms : 20000u);
        ok = ops->rainbow_car && ops->rainbow_car(ops->ctx, dur, false);
    } else if (ascii_ieq(req.action, "vehicle_boost") || ascii_ieq(req.action, "nitro")) {
        float spd = req.param_speed > 0.0f ? req.param_speed : 45.0f;
        ok = ops->vehicle_impulse && ops->vehicle_impulse(ops->ctx, false, spd);
    } else if (ascii_ieq(req.action, "vehicle_jump") || ascii_ieq(req.action, "vehicle_hop")) {
        float h = req.param_height > 0.0f ? req.param_height : 10.0f;
        ok = ops->vehicle_impulse && ops->vehicle_impulse(ops->ctx, true, h);
    } else if (ascii_ieq(req.action, "launch_traffic")) {
        float vz = req.param_speed > 0.0f ? req.param_speed : 22.0f;
        ok = ops->launch_traffic && ops->launch_traffic(ops->ctx, vz);
    } else if (ascii_ieq(req.action, "skydive")) {
        float h = req.param_height > 0.0f ? req.param_height : 200.0f;
        ok = ops->skydive && ops->skydive(ops->ctx, h);
    } else if (ascii_ieq(req.action, "tp_waypoint") || ascii_ieq(req.action, "waypoint")) {
        ok = ops->tp_waypoint && ops->tp_waypoint(ops->ctx);
    } else if (ascii_ieq(req.action, "heal")) {
        ok = ops->heal_player && ops->heal_player(ops->ctx);
    } else if (ascii_ieq(req.action, "toast")) {
        const char *txt = req.param_text[0] ? req.param_text
                        : req.overlay_text[0] ? req.overlay_text
                        : req.value;
        float sec = req.overlay_duration > 0.0f ? req.overlay_duration
                  : req.duration_ms > 0u ? (float)req.duration_ms / 1000.0f : 4.0f;
        ok = txt[0] != '\0' && ops->hud_toast && ops->hud_toast(ops->ctx, txt, sec);
        is_toast = true;
    }

    if (!ok) return 0u;
    // Avatar powers can start a scene through the same callback as the phone.
    if (idle && s->active) s->remote_scene = true;

    if (req.overlay_enabled && fx != FX_CLEAR && !is_toast && !is_end && !shoutout)
        (void)show_overlay(ops, &req, false);

    int n = snprintf(out, cap, "{\"ok\":true,\"accepted\":\"%s\",\"phase\":\"%s\"}\n",
                     req.action, is_end ? "end" : "start");
    return (n > 0 && (size_t)n < cap) ? (size_t)n : 0u;
}

size_t stream_trigger_catalog_json(const StreamEffects *s, bool has_script_hook, char *out, size_t cap)
{
    static const struct { const char *id, *label, *pt, *params; bool need_script; } items[] = {
        {"hurricane", "Hurricane", "Furacao", "[]", true},
        {"meteor-traffic", "Meteors + traffic", "Meteoros e transito", "[]", true},
        {"vortex", "Black hole", "Buraco negro", "[\"strength\",\"radius\"]", true},
        {"plane", "Spawn Dodo", "Criar aviao Dodo", "[]", false},
        {"water", "Flood", "Inundar", "[]", false},
        {"dog", "Turn into a dog", "Vira cachorro", "[]", true},
        {"floating_nametags", "3D Donor Tags", "Nomes 3D de doadores", "[\"enabled\"]", true},
        {"hud_overlay", "In-Game Overlay", "Sobreposicao no jogo", "[\"enabled\"]", true},
        {"shoutout", "Shoutout", "Mensagem na tela", "[\"text\"]", true},
        {"vehicle", "Spawn vehicle", "Criar veiculo", "[\"vehicleId\"]", false},
        {"despawn_vehicle", "Despawn last vehicle", "Remover ultimo veiculo", "[]", true},
        {"random_color", "Random car paint", "Cor aleatoria do carro", "[\"color\"]", true},
        {"rainbow_car", "Rainbow car", "Carro arco-iris", "[]", true},
        {"vehicle_boost", "Vehicle nitro boost", "Nitro no veiculo", "[\"speed\"]", true},
        {"vehicle_jump", "Vehicle hop", "Pulo do veiculo", "[\"height\"]", true},
        {"super_jump", "Super jump", "Super pulo", "[\"height\",\"instant\"]", true},
        {"no_ragdoll", "No ragdoll", "Sem queda", "[]", true},
        {"heal", "Heal player", "Curar jogador", "[]", false},
        {"wanted", "Set wanted level", "Nivel de procurado", "[\"stars\"]", true},
        {"clear_wanted", "Clear wanted", "Limpar procurado", "[]", true},
        {"never_wanted", "Never wanted", "Nunca procurado", "[]", true},
        {"weather", "Set weather", "Mudar clima", "[\"weather\"]", true},
        {"time", "Set time of day", "Mudar horario", "[\"hour\",\"minute\",\"freeze\"]", true},
        {"launch_traffic", "Launch nearby traffic", "Lancar carros proximos", "[\"speed\"]", true},
        {"skydive", "Skydive drop", "Queda livre", "[\"height\"]", true},
        {"tp_waypoint", "Teleport to waypoint", "Teleportar ao marcador", "[]", true},
        {"spawn_bodyguard", "Spawn bodyguard", "Criar guarda-costas", "[]", true},
        {"despawn_bodyguards", "Despawn bodyguards", "Remover guarda-costas", "[]", true},
        {"toast", "In-game HUD banner", "Aviso na tela", "[\"text\"]", true},
        {"clear", "Clear active effect", "Encerrar efeito", "[]", false}
    };
    if (!s || !out || cap < 32u) return 0u;
    size_t len = (size_t)snprintf(out, cap, "{\"actions\":[");
    bool comma = false;
    for (size_t i = 0; s->remote && i < sizeof(items) / sizeof(*items); ++i) {
        if (items[i].need_script && !has_script_hook) continue;
        if (!s->allow_remote_teleports && legacy_teleport(items[i].id)) continue;
        if (!strcmp(items[i].id, "water") && !(s->supported & FX_BIT(FX_WATER))) continue;
        int n = snprintf(out + len, cap - len,
                         "%s{\"id\":\"%s\",\"label\":\"%s\",\"labelPt\":\"%s\",\"params\":%s}",
                         comma ? "," : "", items[i].id, items[i].label, items[i].pt, items[i].params);
        if (n < 0 || (size_t)n >= cap - len) return 0u;
        len += (size_t)n;
        comma = true;
    }
    _Static_assert(sizeof(items) / sizeof(*items) + SP_COUNT + CREATOR_REMOTE_COUNT <= 128,
                   "HTTP action catalog discovery limit");
    for (unsigned i = 0; s->remote && has_script_hook && i < (unsigned)SP_COUNT + CREATOR_REMOTE_COUNT; ++i) {
        const StreamPowerSpec *p;
        if (i < SP_COUNT) {
            p = &stream_power_specs[i];
            if (!s->allow_remote_teleports && legacy_teleport(p->id)) continue;
        } else {
            CreatorAction op = (CreatorAction)(i - SP_COUNT);
            if (!creator_allowed(s, op)) continue;
            p = &creator_specs[op];
        }
        int n = snprintf(out + len, cap - len,
                         "%s{\"id\":\"%s\",\"label\":\"%s\",\"labelPt\":\"%s\",\"params\":%s}",
                         comma ? "," : "", p->id, p->label, p->pt, p->params);
        if (n < 0 || (size_t)n >= cap - len) return 0u;
        len += (size_t)n;
        comma = true;
    }
    if (cap - len < 4u) return 0u;
    memcpy(out + len, "]}\n", 4u);
    return len + 3u;
}
