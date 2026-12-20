#ifndef CREATOR_TYPES_H
#define CREATOR_TYPES_H

#include <stdint.h>

// Public keys are stable. The host never accepts an object hash, coordinates,
// engine pointers or sound names supplied by a remote request.
enum { PROP_LIMIT = 12, PROP_SLOTS = 5, TELEPORT_SLOTS = 10 };
typedef enum {
    PROP_RAMP, PROP_BOWLING_RAMP, PROP_CONE, PROP_BALL, PROP_DUMPSTER,
    PROP_SOFA, PROP_TOILET, PROP_HAY, PROP_FLAMINGO, PROP_COUNT
} PropKind;
typedef enum {
    PLACE_MANSION, PLACE_CENTER, PLACE_COURTHOUSE, PLACE_OPERA, PLACE_POLICE,
    PLACE_LIMIT, PLACE_KENSINGER, PLACE_PRISON, PLACE_SPACE_DROP, PLACE_COUNT
} Place;
typedef enum { BANNER_HELP, BANNER_TICKER, BANNER_UPDATE, BANNER_COUNT } BannerStyle;
typedef enum { CUE_POSITIVE, CUE_NEUTRAL, CUE_NEGATIVE, CUE_OBJECTIVE, CUE_COUNT } Cue;
typedef enum {
    CREATOR_SPAWN, CREATOR_DELETE_LAST, CREATOR_CLEAR, CREATOR_LOAD,
    CREATOR_PRESET, CREATOR_SAVED, CREATOR_BANNER, CREATOR_CUE,
    CREATOR_REMOTE_COUNT,
    CREATOR_SAVE_BUILD = CREATOR_REMOTE_COUNT, CREATOR_DELETE_BUILD,
    CREATOR_SAVE_POINT, CREATOR_DELETE_POINT, CREATOR_ALLOW_PROPS, CREATOR_ALLOW_TP
} CreatorAction;

typedef struct { float xyz[3]; } Location;
typedef struct {
    uint32_t kind;
    Location point;
    float forward[2];
} PropPlacement;
typedef struct {
    uint32_t count;
    PropPlacement items[PROP_LIMIT];
} PropBuild;

#endif
