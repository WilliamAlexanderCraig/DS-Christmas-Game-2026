#ifndef LEVELS_H
#define LEVELS_H
/* Levels made in the web editor (docs/editor/) and baked into the ROM by scripts/bake_levels.py (source/levels_data.c).
   Everything is in world units: x east, z south; yaw is a libnds angle (32768 = 360 degrees, 0 faces +x, 8192 faces +z). */
#include <nds.h>

typedef struct { float x, z, w, d, top, bottom; u8 r, g, b, solid; } LvlBlock;
typedef struct { float x, z; } LvlPoint;
typedef struct { float x, z, y; } LvlCoin;           /* y: the surface the coin lies on (the game lifts it by half a coin) */

typedef struct {
    const char *name;
    int theme;                 /* 0 meadow, 1 snow */
    float w, d;                /* the floor, centred on the origin */
    float spawnX, spawnZ; int spawnYaw;
    int hasExit; float exitX, exitZ;
    int nblocks, ntrees, ncoins;
    const LvlBlock *blocks; const LvlPoint *trees; const LvlCoin *coins;
} LevelDef;

#define MAX_LEVELS 8
extern const int levelCount;
extern const LevelDef levelDefs[];

#endif
