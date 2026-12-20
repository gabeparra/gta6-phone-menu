#include "creator_host.h"
#include "gta6_offsets.h"
#include <stddef.h>
#include <string.h>

void creator_init(CreatorHost *h, const char *build_path, const char *location_path)
{
    *h = (CreatorHost){.build_path = build_path, .location_path = location_path};
    // A successful quarantine leaves a missing (empty) book. A read error
    // or failed quarantine keeps that book read-only without disabling the other.
    h->builds_ok = prop_builds_load(&h->builds, build_path);
    h->locations_ok = teleports_load(&h->locations, location_path);
}

static bool publish(Ps5StreamWorld *w, size_t offset, size_t len, volatile uint32_t *seq)
{
    if (!w->ops.write_ipc_range) return false;
    if (len && !w->ops.write_ipc_range(w->ops.ctx, offset, (const uint8_t *)&w->snap + offset, len))
        return false;
    uint32_t next = *seq + 1;
    if (!next) next = 1;
    if (!w->ops.write_ipc_range(w->ops.ctx, offset + len, &next, sizeof(next))) return false;
    *seq = next;
    return true;
}

static bool alert(Ps5StreamWorld *w, CreatorAction op, unsigned value, const char *text)
{
    AlertJob *j = &w->snap.alert;
    if (j->seq != j->ack) return false;
    memset(j->text, 0, sizeof(j->text));
    if (op == CREATOR_BANNER) {
        if (value >= BANNER_COUNT || !text) return false;
        size_t len = 0;
        // Remote text is plain. Strip HUD formatting delimiters and controls.
        for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
            if (len == sizeof(j->text) - 1) break;
            if (*p == '~' || *p == 127 || *p <= ' ') {
                if (len && j->text[len-1] != ' ') j->text[len++] = ' ';
            } else j->text[len++] = (char)*p;
        }
        while (len && j->text[len-1] == ' ') j->text[--len] = 0;
        if (!len) return false;
    } else if (op != CREATOR_CUE || value >= CUE_COUNT) return false;
    j->op = op;
    j->value = value;
    return publish(w, offsetof(StreamIpcBlock, alert), offsetof(AlertJob, seq), &j->seq);
}

static bool prop_op(CreatorAction op)
{
    return op == CREATOR_SPAWN || op == CREATOR_DELETE_LAST ||
           op == CREATOR_LOAD || op == CREATOR_SAVE_BUILD;
}

bool creator_submit(CreatorHost *h, Ps5StreamWorld *w, CreatorAction op,
                    unsigned value, const char *text, bool remote)
{
    if (!h || !w || (remote && (unsigned)op >= CREATOR_REMOTE_COUNT)) return false;
    if (op == CREATOR_DELETE_BUILD)
        return !h->pending && h->builds_ok && prop_builds_update(&h->builds, h->build_path, value, NULL);
    if (op == CREATOR_DELETE_POINT)
        return !h->pending && h->locations_ok && teleports_update(&h->locations, h->location_path, value, NULL);
    if (!ps5_stream_refresh(w) || w->snap.clear_seq != w->snap.clear_ack) return false;
    StreamIpcBlock *b = &w->snap;
    if (op == CREATOR_BANNER || op == CREATOR_CUE) return alert(w, op, value, text);
    PropJob *props = &b->props;
    if (op == CREATOR_CLEAR) {
        if (props->clear_seq != props->clear_ack ||
            !publish(w, offsetof(StreamIpcBlock, props.clear_seq), 0, &props->clear_seq)) return false;
        if (h->pending && prop_op(h->op)) h->pending = false;
        return true;
    }
    if (h->pending || props->seq != props->ack || props->clear_seq != props->clear_ack ||
        b->visit.seq != b->visit.ack || b->dog_state || b->dog_swapped || !b->player_on_foot || !b->player_dry ||
        !(b->player_guid[0] | b->player_guid[1]) ||
        (b->player_model != GTA6_STORY_MODEL_A && b->player_model != GTA6_STORY_MODEL_B)) return false;
    if (prop_op(op)) {
        if (props->count > PROP_LIMIT) return false;
        props->build = (PropBuild){0};
        if (op == CREATOR_SPAWN && (value >= PROP_COUNT || props->count >= PROP_LIMIT)) return false;
        if (op == CREATOR_DELETE_LAST && !props->count) return false;
        if (op == CREATOR_LOAD || op == CREATOR_SAVE_BUILD) {
            if (!h->builds_ok || !value || value > PROP_SLOTS) return false;
            if (op == CREATOR_LOAD) {
                const PropBuild *build = &h->builds.slots[value - 1];
                if (!prop_build_valid(build) || build->count > PROP_LIMIT - props->count) return false;
                props->build = *build;
            } else if (!props->count) return false;
        }
        props->cancel = 0;
        props->op = op;
        props->value = value;
        memcpy(props->owner, b->player_guid, sizeof(props->owner));
        if (!publish(w, offsetof(StreamIpcBlock, props), offsetof(PropJob, seq), &props->seq)) return false;
        h->seq = props->seq;
    } else {
        TeleportJob *j = &b->visit;
        j->point = (Location){0};
        if (op == CREATOR_PRESET) {
            if (value >= PLACE_COUNT) return false;
            if (value != PLACE_SPACE_DROP) j->point = landmarks[value];
        } else if (op == CREATOR_SAVED || op == CREATOR_SAVE_POINT) {
            if (!h->locations_ok || !value || value > TELEPORT_SLOTS) return false;
            if (op == CREATOR_SAVED) {
                if (!h->locations.used[value-1]) return false;
                j->point = h->locations.points[value-1];
            }
        } else return false;
        j->cancel = 0;
        j->op = op;
        j->value = value;
        memcpy(j->owner, b->player_guid, sizeof(j->owner));
        if (!publish(w, offsetof(StreamIpcBlock, visit), offsetof(TeleportJob, seq), &j->seq)) return false;
        h->seq = j->seq;
    }
    h->op = op;
    h->slot = value;
    h->from_remote = remote;
    h->pending = true;
    return true;
}

bool creator_gate(CreatorHost *h, Ps5StreamWorld *w, StreamEffects *effects,
                  CreatorAction gate, bool enabled)
{
    if (!h || !w || !effects) return false;
    bool props = gate == CREATOR_ALLOW_PROPS;
    if (props) effects->allow_remote_props = enabled;
    else if (gate == CREATOR_ALLOW_TP) effects->allow_remote_teleports = enabled;
    else return false;
    if (enabled || !h->pending || !h->from_remote || props != prop_op(h->op)) return true;
    size_t offset = props ? offsetof(StreamIpcBlock, props.cancel) : offsetof(StreamIpcBlock, visit.cancel);
    return w->ops.write_ipc_range && w->ops.write_ipc_range(w->ops.ctx, offset, &h->seq, sizeof(h->seq));
}

const char *creator_poll(CreatorHost *h, Ps5StreamWorld *w)
{
    if (!h->pending || !ps5_stream_refresh(w)) return NULL;
    const StreamIpcBlock *b = &w->snap;
    bool prop = prop_op(h->op);
    if ((prop ? b->props.ack : b->visit.ack) != h->seq) return NULL;
    // The first copy might span the frame that published the acknowledgement.
    if (!ps5_stream_refresh(w)) return NULL;
    h->pending = false;
    if (b->clear_seq != b->clear_ack) return "Creator request stopped";
    if ((prop ? b->props.cancel : b->visit.cancel) == h->seq &&
        !(prop ? b->props.ok : b->visit.ok)) return "Remote request stopped";
    if (prop) {
        if (b->props.seq != h->seq || b->props.ack != h->seq || !b->props.ok)
            return "Prop unavailable. Try open ground";
        if (h->op == CREATOR_SAVE_BUILD)
            return prop_builds_update(&h->builds, h->build_path, h->slot, &b->props.build) ?
                   "Build saved" : "Could not save build";
        return "Props updated";
    }
    if (b->visit.seq != h->seq || b->visit.ack != h->seq || !b->visit.ok)
        return "No safe landing. Stay on dry ground";
    if (h->op == CREATOR_SAVE_POINT)
        return teleports_update(&h->locations, h->location_path, h->slot, &b->visit.point) ?
               "Location saved" : "Could not save location";
    return "Teleported";
}
