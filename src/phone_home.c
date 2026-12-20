#include "phone_home.h"

PhoneUiOwner phone_ui_owner(uint64_t live, uint64_t stock, uint64_t ours)
{
    if (!live || !stock)
        return PHONE_UI_UNKNOWN;
    if (live == stock)
        return PHONE_UI_STOCK;
    return live == ours ? PHONE_UI_OURS : PHONE_UI_OTHER;
}

bool phone_ui_can_restore(uint64_t live, uint64_t stock, uint64_t ours, uint64_t saved)
{
    return saved == stock && phone_ui_owner(live, stock, ours) == PHONE_UI_OURS;
}

void phone_home_reset(PhoneHome *home)
{
    *home = (PhoneHome){.home_index = -1, .selected = -1};
}

static bool missing_grid(PhoneHome *home, uint64_t now_us)
{
    home->selected = -1;
    if (home->app_count && now_us < home->valid_until_us)
        return true;
    phone_home_reset(home);
    return false;
}

bool phone_home_update(PhoneHome *home, const PhoneHomeSample *sample, uint64_t now_us)
{
    if (!sample)
        return missing_grid(home, now_us);

    // The number of installed tiles can change within the same phone movie.
    // Check the live grid each time. A stock app can also append a child, but
    // its full-screen panel must never be mistaken for another app icon.
    if (sample->child_count <= PHONE_FIRST_ICON + PHONE_HIJACK_APP_IDX ||
        sample->child_count > PHONE_FIRST_ICON + PHONE_HOME_MAX_ITEMS) {
        phone_home_reset(home);
        return false;
    }

    int n = sample->child_count - PHONE_FIRST_ICON;
    // Returning from the pause map leaves a child with [0,0,0,0] bounds
    // after the icons for the rest of this phone session. Trim only a
    // confirmed empty suffix. Never renumber the actual app slots.
    while (n > PHONE_HIJACK_APP_IDX + 1 && sample->measured[n - 1]) {
        const float *bb = sample->bounds[n - 1];
        if (bb[0] != 0 || bb[1] != 0 || bb[2] != 0 || bb[3] != 0)
            break;
        --n;
    }
    if (n > CAVE_UI_MAX_STOCK_APPS) {
        phone_home_reset(home);
        return false;
    }
    int best = -1;
    float largest = 0.0f, runner_up = 0.0f;
    bool news = false, last = false;
    for (int i = 0; i < n; ++i) {
        if (!sample->measured[i])
            continue;
        const float *bb = sample->bounds[i];
        float w = (bb[2] - bb[0]) * 0.05f;
        float h = (bb[3] - bb[1]) * 0.05f;
        if (i == n - 1 && (w >= 200.0f || h >= 200.0f)) {
            phone_home_reset(home);
            return false;
        }
        if (!(w > 100.0f && w < 200.0f && h > 100.0f && h < 200.0f))
            continue;
        if (i == PHONE_HIJACK_APP_IDX) news = true;
        if (i == n - 1) last = true;
        // A focused icon grows from 144px. During animation two can be tied.
        if (w > 144.3f && w < 170.0f && h > 144.3f && h < 170.0f) {
            if (w > largest) {
                runner_up = largest;
                largest = w;
                best = i;
            } else if (w > runner_up) {
                runner_up = w;
            }
        }
    }
    int selected = largest > runner_up + 0.25f ? best : -1;
    if (!news || !last) {
        if (!missing_grid(home, now_us))
            return false;
        // A partially read grid can still show that the player moved away.
        if (selected >= 0 && selected != PHONE_HIJACK_APP_IDX)
            home->selected = selected;
        return true;
    }

    home->app_count = n;
    home->home_index = sample->home_index;
    home->selected = selected;
    home->valid_until_us = now_us + PHONE_HOME_GRACE_US;
    const float *bb = sample->bounds[PHONE_HIJACK_APP_IDX];
    for (int i = 0; i < 4; ++i)
        home->box[i] = bb[i] * ((i % 2 ? PHONE_SCALE_Y : PHONE_SCALE_X) / 20.0f);
    return true;
}
