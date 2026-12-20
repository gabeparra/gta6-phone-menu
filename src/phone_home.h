#ifndef PHONE_HOME_H
#define PHONE_HOME_H

#include "cave_ipc.h"
#include <stdbool.h>
#include <stdint.h>

// The grid follows 23 fixed children. News is A09 on PPSA38500 01.002.001.
enum {
    PHONE_FIRST_ICON = 23,
    PHONE_HIJACK_APP_IDX = 9,
    PHONE_HOME_MAX_ITEMS = CAVE_UI_MAX_STOCK_APPS + 1 // includes the pause map's empty child
};
#define PHONE_SCALE_X (512.0f / 864.0f)
#define PHONE_SCALE_Y (1024.0f / 1536.0f)
#define PHONE_HOME_GRACE_US UINT64_C(120000)

// Only the stock UI is available for a new menu. A failed read is never a match.
typedef enum {
    PHONE_UI_UNKNOWN,
    PHONE_UI_STOCK,
    PHONE_UI_OURS,
    PHONE_UI_OTHER
} PhoneUiOwner;

PhoneUiOwner phone_ui_owner(uint64_t live, uint64_t stock, uint64_t ours);
bool phone_ui_can_restore(uint64_t live, uint64_t stock, uint64_t ours, uint64_t saved);

typedef struct {
    int child_count;
    int home_index;
    // A measured zero-size object and a failed read have different meanings.
    bool measured[PHONE_HOME_MAX_ITEMS];
    float bounds[PHONE_HOME_MAX_ITEMS][4]; // Scaleform twips
} PhoneHomeSample;

typedef struct {
    int app_count;
    int home_index;
    int selected;
    float box[4]; // News tile in phone coordinates
    uint64_t valid_until_us;
} PhoneHome;

void phone_home_reset(PhoneHome *home);
// A missing sample is a read gap. Reset separately on phone close or replacement.
bool phone_home_update(PhoneHome *home, const PhoneHomeSample *sample, uint64_t now_us);

#endif
