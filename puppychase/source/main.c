/*---------------------------------------------------------------------------------
    fieldtest — a vertical slice to feel out the gift game

    What is in here:
      * third-person chase camera over a small arena
      * run + jump onto blocks
      * pick a crate up, carry it, throw it (it bounces and settles)
      * an NPC you can talk to (B when close)
      * an enemy that chases you, hits you, and takes three hits to kill (X)

    Everything the DS cannot do is deliberately absent: no cloth, no blending
    tricks, no textures — the character is baked vertex animation and the world
    is per-face shaded boxes.

    Controls (hardware):  D-pad move · A jump · B use · X attack · Y hold to sprint
    Controls (emulator):  left half of the touch screen is a joystick,
                          right half is X / A / B buttons; Y is a latch (the touch screen is
                          single-touch, so it cannot be held while the stick is)
---------------------------------------------------------------------------------*/
#if __has_include("script_cfg.h")
#include "script_cfg.h"      /* test-only: deterministic scenario, never committed */
#endif
#include <nds.h>
#include <stdio.h>
#include "skeleton.h"
#include "anim.h"
#include "levels.h"
#include "npc.h"
#include "water.h"
#include "grass.h"
#include "tree.h"
#include "texstat.h"
#include "nav.h"
#include "net.h"
#include "peer.h"
#include "nifi.h"
#include "netlog.h"
#include "gait.h"
#include "bike.h"
#include "bikephys.h"
#include "chase.h"

/* part one: the puppy chase (source/chase.c). doUse() and promptText() ask this one, and it is
   defined with the rest of the chase, further down. */
static int chaseTryCatch(void);

/* ---- tuning ------------------------------------------------------------------*/
#define GRAVITY      0.0075f
#define JUMP_IMPULSE 0.130f
#define WALK_SPEED   0.030f  /* ~1.8 units/sec at 60fps */
#define SPRINT_SPEED 0.050f  /* ~3.0 units/sec: 1.67x. Ramps in/out over ~10 frames (SPRINT_RAMP) */
#define CAM_DIST     3.6f     /* camera distance behind the player, along the ground */
#define CAM_HEIGHT   4.6f     /* and height above their feet: looks down at ~45 degrees (was 2.05 high, ~13 degrees) */
#define CAM_FOLLOW_XZ 0.12f   /* how much of the gap to the player the camera closes each frame (a lerp: was 0.25) */
#define CAM_FOLLOW_Y  0.08f   /* vertical follow is softer still, so jumps do not bob the picture */
#define CAM_YAW_LERP_SHIFT 2  /* the view yaw closes 1/4 of the gap to the yaw you asked for each frame */
#ifndef TREE_LOD_DIST
#define TREE_LOD_DIST 9.5f    /* trees farther than this from the CAMERA are drawn as a sprite (units) */
#endif
#define TREE_FADE_R   1.7f    /* a crown this close to the camera->player line turns see-through (units) */
#ifndef ITEM_FRICTION
#define ITEM_FRICTION 0.90f   /* a crate on the ground keeps this fraction of its speed each frame */
#endif
#define CAM_TURN     300     /* camera orbit: 300 units/frame ~ 200 deg/s */
#define FACE_TURN    819     /* character turn: 819 units/frame ~ 540 deg/s (3x the old 180) */
/* the motorbike: A to jump still works, B gets on and off. Left/right steer, up is the throttle, down the brake (the walking
   scheme, where left/right orbit the camera, is replaced while riding: the camera follows the bike). */
#define BIKE_TURN_LO  170     /* steering, units per frame (32768 = 360 deg): at full speed ... */
#define BIKE_TURN_HI  560     /* ... and nearly standing still */
#define BIKE_LEAN_MAX 2400    /* lean into a corner, units (~26 deg) */
#define BIKE_REAR     0.70f   /* the rear wheel touches the ground this far behind the middle: the wheelie pivots about it */
#define BIKE_HALF     0.62f   /* the bike is 1.9 long: its nose and tail are tested against the world too, this far from the middle */
#define BIKE_REACH    1.25f   /* B gets you on from this far from the middle of the bike */
#define BIKE_RIDER_Y  0.30f   /* where the rider sits: up from the ground, and back from the middle (placeholder pose, see drawRider) */
#define BIKE_RIDER_Z  (-0.12f)
#define PLAYER_R     0.22f
#define PLAYER_H     1.5f     /* collision height (the head is wider than it is tall) */
#define STEP_UP      0.18f    /* walk up a lip this high without jumping */
#define AIR_STEP     0.12f    /* ledge assist: a jump that barely misses a top is lifted onto it */
#define EPS          0.001f
#define FALL_LIMIT   -8.0f
#define MAX_HP       5
#define ENEMY_HP     3
#define INTERACT_R   0.95f     /* shared by the prompt and the action */
/* where the crate's centre sits in the HAND's own axes (model units; the crate
   is 0.4 across, so half = 0.2). frame-0 axes: x = up/back, y = forward,
   z = outward. Inward by ~half a crate puts the glove on the crate's side face. */
#define HELD_OFF_X  (-0.10f)
#define HELD_OFF_Y  ( 0.14f)
#define HELD_OFF_Z  (-0.19f)
#define ITEM_HALF    0.16f     /* half the crate's size, for resting on ground */

/* ---- world -------------------------------------------------------------------
   Everything solid is an axis-aligned Box. x/z give the footprint, topY the top
   surface, h the thickness (so the box spans topY-h .. topY). Some are animated (the
   door, the moving platform) by changing cx / topY every frame. */
typedef struct {
    float cx, cz, w, d;      /* footprint */
    float topY, h;           /* top surface, thickness */
    u8 r, g, b;
    u8 flags;
} Box;
#define BF_HIDDEN 1          /* collides but is not drawn (an invisible collider) */
#define BF_DOOR   2          /* the hinged door: NOT axis-aligned, see overlapsDoor() */
#define BF_GRASS  4          /* the meadow floor: its top is one textured quad (grass.c) */
#define BF_TREE   8          /* a tree trunk: drawn by drawTrees() (3D up close, a sprite far away) */

#define NROCK 7              /* scattered boulders (solid) */
#define MAX_TREES 24         /* the most trunks any scene has */
#define NTREE 18             /* trees: a solid trunk here, a decorative crown in deco[] */

enum {
    BX_GROUND, BX_STEP1, BX_STEP2, BX_STEP3, BX_LEDGE, BX_WALL, BX_LOWCRATE,
    BX_FWALL_A, BX_FWALL_B, BX_LINTEL, BX_DOOR,                /* the fence and its door */
    BX_YARD_A, BX_YARD_B, BX_PLAT,                             /* beyond the door: a pit, a moving platform */
    BX_B1, BX_B2, BX_B3, BX_B4, BX_GOAL,                       /* the climb */
    BX_VILLAGER, BX_SHRINE,                                    /* invisible colliders for the two talkers */
    BX_HEDGE_N, BX_HEDGE_S, BX_HEDGE_W,                        /* the meadow's walls: too tall to jump */
    BX_HILL1, BX_HILL2, BX_HILL3, BX_HILL4,                    /* a terraced hill, each tier 0.7 high (one jump) */
    BX_ARCH_L, BX_ARCH_R, BX_ARCH_TOP, BX_ARCH_WL, BX_ARCH_WR,   /* the stone gateway to the snow yard */
    BX_ARENA_L, BX_ARENA_R, BX_ARENA_TOP,                     /* the dark gateway to the arena (north of the start) */
    BX_TOWER_L, BX_TOWER_R, BX_TOWER_TOP,                     /* the pale blue gateway to the tower (south-west) */
    BX_MANTLE, BX_MANTLE_CAP,                                 /* the stone mantle by the door, and its slab */
    BX_ROCK0,
    BX_TREE0 = BX_ROCK0 + NROCK,
    BX_COUNT = BX_TREE0 + NTREE
};

#define DOOR_X       5.0f
/* the quest's places (also used by the meadow's static box table, so they live up here) */
#define SWORD_X   (-4.0f)
#define SWORD_Z   ( 1.4f)
#define PIECE_X   (-13.4f)
#define PIECE_Z   (-6.2f)
#define PIECE_R     0.17f
#define MANTLE_X   3.9f
#define MANTLE_Z   2.4f
#define MANTLE_TOP  0.86f
#define MANTLE_REACH 1.6f
#define DOOR_LEN     1.56f      /* the door leaf is hinged at one end of the gap in the fence */
#define DOOR_THICK   0.30f
#define DOOR_H       2.1f
#define DOOR_HZ     (-0.78f)    /* the hinge: on the south edge of the gap */
#define DOOR_FRAMES  36         /* a swing takes 0.6 s */
static int   doorState;         /* 0 closed, 1 opening, 2 open, 3 closing */
static float doorT;             /* 0 closed .. 1 open */
static int   doorAng;           /* leaf angle in libnds units: 0 = closed (along +z), +-8192 = open (along +-x) */
static int   doorSign = 1;      /* which way it opens: +1 toward +x (the yard), -1 toward -x (the arena) */
static int   doorEverOpened;
#define WATER_X0     8.0f       /* the pool fills the gap between the two yard slabs */
#define WATER_X1    11.0f
#define WATER_Z0    (-3.5f)
#define WATER_Z1     3.5f
#define WATER_Y     (-0.12f)    /* just above the platform's underside (-0.3): it floats */
#define PLAT_X0      9.5f          /* the platform's path: centre +- 0.6 along x */
#define PLAT_SWING   0.6f

#define ARENA_GATE_Z (-9.0f)
#define TOWER_GATE_X (-3.0f)
#define TOWER_GATE_Z 13.0f
static Box boxesA[BX_COUNT] = {                  /* scene A (the meadow) */
    /* ground */
    [BX_GROUND]   = { -10.25f, 0.0f, 31.5f, 36.0f, 0.0f, 0.5f,  96, 112,  88, BF_GRASS },   /* the meadow: x -26..5.5, z -18..18 */
    /* stepping blocks up to a ledge */
    [BX_STEP1]    = {  2.2f,  1.6f,  1.2f, 1.2f,  0.35f, 0.35f, 150, 126,  96, 0 },
    [BX_STEP2]    = {  3.4f,  2.4f,  1.2f, 1.2f,  0.70f, 0.35f, 160, 136, 104, 0 },
    [BX_STEP3]    = {  2.0f,  3.2f,  1.2f, 1.2f,  1.05f, 0.35f, 150, 126,  96, 0 },
    /* raised ledge (throw target) */
    [BX_LEDGE]    = { -2.6f,  2.6f,  2.6f, 2.2f,  1.10f, 1.10f, 118, 128, 150, 0 },
    /* a wall to test blocking */
    [BX_WALL]     = { -3.6f, -2.0f,  0.6f, 3.4f,  1.60f, 1.60f, 128, 118, 110, 0 },
    /* low crate to jump over */
    [BX_LOWCRATE] = {  0.6f, -2.4f,  1.0f, 1.0f,  0.45f, 0.45f, 170, 146, 110, 0 },

    /* a fence across the east edge with a door in it: two wall pieces, a lintel over
       the gap, and the door itself (slides down into the floor when opened) */
    [BX_FWALL_A]  = {  DOOR_X, -9.4f, 0.4f, 17.2f, 2.2f, 2.2f, 124, 116, 108, 0 },   /* the fence now runs the whole east side */
    [BX_FWALL_B]  = {  DOOR_X,  9.4f, 0.4f, 17.2f, 2.2f, 2.2f, 124, 116, 108, 0 },
    [BX_LINTEL]   = {  DOOR_X,  0.0f,  0.4f, 1.6f, 2.6f, 0.5f, 108, 102,  98, 0 },
    [BX_DOOR]     = {  DOOR_X,  0.0f,  0.3f, 1.56f, DOOR_H, DOOR_H, 156, 100, 58, BF_DOOR },   /* = the leaf's bounding box, kept up to date by doorAabb() */

    /* the yard: ground, a pit, a moving platform that bridges it, ground again */
    [BX_YARD_A]   = {  6.75f, 0.0f, 2.5f, 7.0f, 0.0f, 0.5f,  92, 118,  90, 0 },
    [BX_YARD_B]   = { 12.75f, 0.0f, 3.5f, 7.0f, 0.0f, 0.5f,  92, 118,  90, 0 },
    [BX_PLAT]     = {  PLAT_X0, 0.0f, 1.6f, 1.8f, 0.0f, 0.3f, 222, 150,  64, 0 },

    /* the climb: four blocks 0.45 higher each (a single jump clears 1.1), then a goal ledge */
    [BX_B1]       = { 12.0f, -2.4f, 1.0f, 1.0f, 0.45f, 0.45f, 160, 136, 104, 0 },
    [BX_B2]       = { 12.0f, -1.0f, 1.0f, 1.0f, 0.90f, 0.45f, 168, 142, 108, 0 },
    [BX_B3]       = { 12.0f,  0.4f, 1.0f, 1.0f, 1.35f, 0.45f, 160, 136, 104, 0 },
    [BX_B4]       = { 12.0f,  1.8f, 1.0f, 1.0f, 1.80f, 0.45f, 168, 142, 108, 0 },
    [BX_GOAL]     = { 13.7f,  1.8f, 1.6f, 2.4f, 1.80f, 1.80f, 150, 116, 172, 0 },

    [BX_VILLAGER] = {  4.2f, -1.8f, 0.5f, 0.5f, 1.75f, 1.75f, 0, 0, 0, BF_HIDDEN },
    [BX_SHRINE]   = { -1.6f, -1.0f, 0.62f, 0.62f, 1.3f, 1.3f, 0, 0, 0, BF_HIDDEN },

    /* the meadow's boundary: dark hedges 2.4 high (a double jump reaches 2.0) */
    [BX_HEDGE_N]  = { -10.55f, -18.3f, 31.5f, 0.6f, 2.4f, 2.4f,  44,  84,  50, 0 },
    [BX_HEDGE_S]  = { -10.55f,  18.3f, 31.5f, 0.6f, 2.4f, 2.4f,  44,  84,  50, 0 },
    [BX_HEDGE_W]  = { -26.3f,    0.0f,  0.6f, 37.2f, 2.4f, 2.4f,  44,  84,  50, 0 },
    /* a terraced hill with a flag on top: each tier is one jump (0.7) above the last */
    [BX_HILL1]    = { -16.0f, -8.0f, 9.0f, 9.0f, 0.7f, 0.7f, 108, 134,  78, 0 },
    [BX_HILL2]    = { -16.0f, -8.0f, 6.4f, 6.4f, 1.4f, 0.7f, 118, 140,  80, 0 },
    [BX_HILL3]    = { -16.0f, -8.0f, 4.0f, 4.0f, 2.1f, 0.7f, 128, 146,  84, 0 },
    [BX_HILL4]    = { -16.0f, -8.0f, 2.0f, 2.0f, 2.8f, 0.7f, 138, 152,  90, 0 },
    /* a gateway in a low stone wall, south of the start (straight ahead once you turn left): walk through the gap to reach the snow yard */
    [BX_ARCH_L]   = { -0.95f, 7.0f, 0.5f, 0.5f, 2.4f, 2.4f, 112, 104,  94, 0 },
    [BX_ARCH_R]   = {  0.95f, 7.0f, 0.5f, 0.5f, 2.4f, 2.4f, 112, 104,  94, 0 },
    [BX_ARCH_TOP] = {  0.00f, 7.0f, 2.4f, 0.5f, 2.9f, 0.5f, 136, 126, 112, 0 },
    [BX_ARCH_WL]  = { -2.70f, 7.0f, 3.0f, 0.5f, 2.4f, 2.4f, 138, 130, 116, 0 },
    [BX_ARCH_WR]  = {  2.70f, 7.0f, 3.0f, 0.5f, 2.4f, 2.4f, 138, 130, 116, 0 },
    /* a second gateway, north of the start: dark violet stone, a magic portal in the gap. It leads to the arena. */
    [BX_ARENA_L]   = { -0.95f, ARENA_GATE_Z, 0.6f, 0.6f, 2.6f, 2.6f,  70,  56,  88, 0 },
    [BX_ARENA_R]   = {  0.95f, ARENA_GATE_Z, 0.6f, 0.6f, 2.6f, 2.6f,  70,  56,  88, 0 },
    [BX_ARENA_TOP] = {  0.00f, ARENA_GATE_Z, 2.5f, 0.6f, 3.2f, 0.6f,  88,  70, 108, 0 },
    [BX_TOWER_L]   = { TOWER_GATE_X - 0.95f, TOWER_GATE_Z, 0.6f, 0.6f, 2.6f, 2.6f,  56,  76,  96, 0 },
    [BX_TOWER_R]   = { TOWER_GATE_X + 0.95f, TOWER_GATE_Z, 0.6f, 0.6f, 2.6f, 2.6f,  56,  76,  96, 0 },
    [BX_TOWER_TOP] = { TOWER_GATE_X,         TOWER_GATE_Z, 2.5f, 0.6f, 3.2f, 0.6f,  70,  96, 120, 0 },
    /* the stone mantle by the door: a plinth and its slab. The rune stone's socket is on top */
    [BX_MANTLE]     = { MANTLE_X, MANTLE_Z, 0.95f, 0.95f, 0.72f, 0.72f, 142, 136, 124, 0 },
    [BX_MANTLE_CAP] = { MANTLE_X, MANTLE_Z, 1.15f, 1.15f, MANTLE_TOP, 0.14f, 168, 162, 150, 0 },
};
#define MAX_BOX  64          /* the biggest solid table of any scene */
#define MAX_DECO 64          /* ...and of decorative (non-solid) boxes */
static Box boxesB[MAX_BOX];                      /* scene B (the snow yard) is filled in by buildSnow() */
static Box *boxes = boxesA;                      /* the LIVE table: whichever scene is loaded */
static int nbox = BX_COUNT;
#define NBOX nbox

/* ---- fixed-point world boxes -----------------------------------------------------------------------
   The DS has no FPU: each float add/multiply/compare is a library call (30-100 cycles). Culling and
   drawing ~90 boxes in floats was ~50 such calls a box. Everything a world box needs per frame is
   therefore precomputed ONCE into integers:
     cx cz hw hd top bot : footprint and extent, 8.8 fixed (1/256 unit) - used by the culling tests
     tx ty tz sx sy sz   : the matrix translate/scale, 20.12 fixed (libnds f32)
     col[6]              : the six face colours, already shaded and packed to RGB15. */
static Box deco[MAX_DECO];           /* tree crowns, the flag, trims: no collision */
static int ndeco;
typedef struct { s32 cx, cz, hw, hd, top, bot, tx, ty, tz, sx, sy, sz; u16 col[6]; } BoxFx;
static BoxFx bfx[MAX_BOX], dfx[MAX_DECO];

static s32 q8(float v)  { return (s32)(v * 256.0f  + (v < 0.0f ? -0.5f : 0.5f)); }
static s32 q12(float v) { return (s32)(v * 4096.0f + (v < 0.0f ? -0.5f : 0.5f)); }
static void fxBuild(BoxFx *f, const Box *b) {
    static const int shade[6] = {255, 215, 180, 145, 115, 95};
    f->cx = q8(b->cx); f->cz = q8(b->cz); f->hw = q8(b->w * 0.5f); f->hd = q8(b->d * 0.5f);
    f->top = q8(b->topY); f->bot = q8(b->topY - b->h);
    f->tx = q12(b->cx); f->ty = q12(b->topY - b->h * 0.5f); f->tz = q12(b->cz);
    f->sx = q12(b->w);  f->sy = q12(b->h);                  f->sz = q12(b->d);
    for (int i = 0; i < 6; i++)
        f->col[i] = RGB15(((b->r * shade[i]) >> 8) >> 3, ((b->g * shade[i]) >> 8) >> 3, ((b->b * shade[i]) >> 8) >> 3);
}
static void fxBuildAll(void) {
    for (int i = 0; i < NBOX; i++) fxBuild(&bfx[i], &boxes[i]);
    for (int i = 0; i < ndeco; i++) fxBuild(&dfx[i], &deco[i]);
}


static int inside(Box *b, float x, float z, float pad) {
    return x > b->cx - b->w * 0.5f - pad && x < b->cx + b->w * 0.5f + pad &&
           z > b->cz - b->d * 0.5f - pad && z < b->cz + b->d * 0.5f + pad;
}

/* highest surface at or below feetY — used for things that only need "what is under
   me" (the crate, coins), NOT for the player, who collides with the boxes properly */
static float groundAt(float x, float z, float feetY) {
    float best = -100.0f;
    for (int i = 0; i < NBOX; i++)
        if (inside(&boxes[i], x, z, PLAYER_R) && boxes[i].topY <= feetY + STEP_UP)
            if (boxes[i].topY > best) best = boxes[i].topY;
    return best;
}

/* ---- player collision ----------------------------------------------------------
   The player is a box: PLAYER_R either side in x and z, PLAYER_H tall, feet at y.
   It is tested against every solid on every axis, in the air as well as on the
   ground. (The old rule only blocked boxes taller than "feet + step" sideways and only
   landed on a box if the feet had been above it the frame before, so near the top of a
   jump you could slide sideways into a ledge and then fall through its inside.) */
/* The door leaf is the one solid that is not axis-aligned: a rectangle DOOR_LEN long and
   DOOR_THICK thick, hinged at (DOOR_X, DOOR_HZ) and turned by doorAng (its length runs along
   (sin a, cos a), its normal is (cos a, -sin a)). The player is tested as a circle against it.
   boxes[BX_DOOR] holds its bounding box for everything that only needs a rough shape (the
   camera boom, a crate or coin resting on it, the landing height). */
static int overlapsDoor(float x, float y, float z) {
    if (y + PLAYER_H <= EPS || y >= DOOR_H - EPS) return 0;
    float s = (float)sinLerp(doorAng & 32767) / 4096.0f, c = (float)cosLerp(doorAng & 32767) / 4096.0f;
    float qx = x - DOOR_X, qz = z - DOOR_HZ;
    float u = qx * s + qz * c;                 /* distance along the leaf from the hinge */
    float v = qx * c - qz * s;                 /* distance across it */
    float cu = u < 0.0f ? 0.0f : (u > DOOR_LEN ? DOOR_LEN : u);
    float hv = DOOR_THICK * 0.5f;
    float cv = v < -hv ? -hv : (v > hv ? hv : v);
    float du = u - cu, dv = v - cv;
    return du * du + dv * dv < PLAYER_R * PLAYER_R;
}

static void doorAabb(void) {
    float s = (float)sinLerp(doorAng & 32767) / 4096.0f, c = (float)cosLerp(doorAng & 32767) / 4096.0f;
    float hv = DOOR_THICK * 0.5f, x0 = 1e9f, x1 = -1e9f, z0 = 1e9f, z1 = -1e9f;
    for (int i = 0; i < 4; i++) {
        float u = (i & 1) ? DOOR_LEN : 0.0f, v = (i & 2) ? hv : -hv;
        float x = DOOR_X + u * s + v * c, z = DOOR_HZ + u * c - v * s;
        if (x < x0) x0 = x;
        if (x > x1) x1 = x;
        if (z < z0) z0 = z;
        if (z > z1) z1 = z;
    }
    boxes[BX_DOOR].cx = (x0 + x1) * 0.5f; boxes[BX_DOOR].w = x1 - x0;
    boxes[BX_DOOR].cz = (z0 + z1) * 0.5f; boxes[BX_DOOR].d = z1 - z0;
    fxBuild(&bfx[BX_DOOR], &boxes[BX_DOOR]);
}

static int overlapsBox(const Box *b, float x, float y, float z) {
    if (b->flags & BF_DOOR) return overlapsDoor(x, y, z);
    return x + PLAYER_R > b->cx - b->w * 0.5f && x - PLAYER_R < b->cx + b->w * 0.5f &&
           z + PLAYER_R > b->cz - b->d * 0.5f && z - PLAYER_R < b->cz + b->d * 0.5f &&
           y + PLAYER_H > b->topY - b->h + EPS && y < b->topY - EPS;
}

/* The DS has no FPU: every float compare is a library call. With ~50 solids, testing every one
   at every probe (several per frame) was the dominant cost, so the boxes within reach of the player
   are listed once per frame (updateWorld) and the hit tests walk only that list. 2 units is more
   than any single frame can move the player (or a platform can carry them). */
static int nearIdx[MAX_BOX], nearN;
static void buildNear(float x, float z) {
    nearN = 0;
    const s32 X = q8(x), Z = q8(z), R = 2 * 256;
    for (int i = 0; i < NBOX; i++) {
        const BoxFx *f = &bfx[i];
        s32 dx = X - f->cx; if (dx < 0) dx = -dx;
        s32 dz = Z - f->cz; if (dz < 0) dz = -dz;
        if (dx - f->hw < R && dz - f->hd < R) nearIdx[nearN++] = i;
    }
}

static int hitAny(float x, float y, float z) {
    for (int k = 0; k < nearN; k++)
        if (overlapsBox(&boxes[nearIdx[k]], x, y, z)) return 1;
    return 0;
}

/* highest top / lowest underside among the boxes overlapping the player there */
static float hitsTop(float x, float y, float z, int *which) {
    float best = -1000.0f;
    for (int k = 0; k < nearN; k++) {
        int i = nearIdx[k];
        if (overlapsBox(&boxes[i], x, y, z) && boxes[i].topY > best) { best = boxes[i].topY; if (which) *which = i; }
    }
    return best;
}
static float hitsBottom(float x, float y, float z) {
    float best = 1000.0f;
    for (int k = 0; k < nearN; k++) {
        int i = nearIdx[k];
        if (overlapsBox(&boxes[i], x, y, z) && boxes[i].topY - boxes[i].h < best) best = boxes[i].topY - boxes[i].h;
    }
    return best;
}

/* ---- entities ----------------------------------------------------------------*/
static float px, py, pz, vy;
static int yawI, grounded, hp = MAX_HP, invuln;
static int standBox = -1;       /* the box we stood on at the end of last frame (-1: none) */
static int faceTarget;          /* where the character is turning to; persists so a turn finishes */
#ifdef SCRIPT_EFUZZ
static long efzSteps, efzBad, efzReach, efzTimeout, efzUnreach; static int efzTargetT = 1 << 20;
static float efzTX, efzTZ, efzTEX, efzTEZ; static int efzTHave, efzTI, efzTN, efzTSearch, efzTAggro, efzTAt, efzTAtk, efzTLos, efzTHit;
static float efzBadX, efzBadZ, efzBadEy, efzBoxX, efzBoxZ, efzBoxW, efzBoxD, efzBoxTop, efzBoxH; static int efzBadBox = -1, efzBadAt, efzBadEH, efzBadEstate;     /* enemy fuzz results, shown on the HUD */
#endif
#ifdef SCRIPT_FUZZ
static long fuzzFrames, fuzzBad;     /* collision fuzz results, shown on the HUD */
#endif
static int polyUsed, vtxUsed, polyMax;   /* polygon / vertex RAM used by the last rendered frame */
static int gameFps;            /* measured game frames per second, see fpsTick() */

/* ---- CPU time per stage, from the same hardware timers as the fps meter ------------------------
   profMark(k) charges the time since the previous mark to stage k. Published every 64 frames as
   the average (and the worst whole frame) in tenths of a millisecond. 16.7 ms is one frame. */
static u32 fpsTicks(void);
enum { PF_UPD, PF_CAM, PF_WORLD, PF_OTHER, PF_PLAYER, PF_FLUSH, PF_HUD, PF_EN, PF_N };
extern u32 skelProfBuild, skelProfSubmit;                 /* skeleton.c: the player's pose blend and vertex submit */
static u32 profAcc[PF_N], profShow[PF_N], profLast, profFrame, profWorst, profWorstShow, profBuildShow, profSubShow;
static int profCount;
static void profMark(int k) {
    u32 now = fpsTicks();
    u32 d = now - profLast; profLast = now;
    if (k < 0) return;                                   /* just restart the stopwatch */
    profAcc[k] += d; profFrame += d;
    if (k == PF_HUD) {                                   /* last stage of the frame */
        if (profFrame > profWorst) profWorst = profFrame;
        profFrame = 0;
        if (++profCount == 64) {
            for (int i = 0; i < PF_N; i++) { profShow[i] = (profAcc[i] >> 6) * 10000u / 32728u; profAcc[i] = 0; }
            profBuildShow = (skelProfBuild >> 6) * 10000u / 32728u; profSubShow = (skelProfSubmit >> 6) * 10000u / 32728u;
            skelProfBuild = skelProfSubmit = 0;
            profWorstShow = profWorst * 10000u / 32728u; profWorst = 0; profCount = 0;
        }
    }
}
static int jumpsLeft = 2;       /* double jump: ground + one mid-air */
static int sprintLatch;          /* touch: tapping [Y] latches sprint on/off (single-touch screen) */
static int stillFrames;          /* how long we have not been moving; clears the latch */
static int latchMoved;           /* the latch has been used to move: only then does stopping release it */
static int prevTouchY, touchYHeld;

/* ---- animation state ------------------------------------------------------------
   The state machine itself (gait phases, walk/sprint blends, the jump layer, the swing clock) is anim.c, shared with the
   remote player so both screens run the same clips at the same moment. This file only turns it into a pose.
   The pose is a layered mix (see skeleton.c): locomotion = idle <-> walk by walkBlend,
   and the air layer sits on top of it. Idle and the jump loop are time-driven, walk
   is distance-driven so the feet stay planted. */
#define FADE_FRAMES         5      /* cross-fade length when a clip is switched discretely */
static Anim pa;                    /* the local player's animation state */
static int  fadeW;

/* throw: the pack's overhand Throw, mirrored to the left (carrying) hand and played as
   an upper-body offset over walk/idle/jump. B starts it; the crate leaves the hand on
   THROW_RELEASE_FRAME, when the hand is swinging through (clip phase ~0.37). */
static int throwReleaseNow;
static int attackPending;        /* the current swing is an attack: it lands on the release frame */

static SkelMix curMix;
static const char *animName = "idle";

static float ix, iy, iz, ivx, ivy, ivz;
static float dbgX0, dbgZ0; static int dbgRelFrame, dbgStopFrame;      /* the crate's last throw, for the HUD (SCRIPT_DEBUG_ITEM) */
static int held, itemRest;

/* ---- scenes ------------------------------------------------------------------------------------------------
   A scene is: a solid table (boxes[]), decorative boxes, coins, a spawn point, one doorway to the other scene, and
   the textures it needs. Only ONE is resident. Walking through a doorway fades out, saves this scene's coins,
   frees ALL texture memory (glResetTextures), builds the other scene and uploads only its textures. */
enum { SC_MEADOW, SC_SNOW, SC_LEVEL, SC_ARENA, SC_TOWER, SC_COUNT };      /* SC_LEVEL: one of the levels baked from the level files in levels/ (levels.h); curLevel says which */
static int curLevel;
static int levelCoinsTotal;                       /* coins this level started with: the tally when you reach its exit */
static char levelMsg[40];                         /* shown in the meadow after leaving a level by its exit */
static int scene = SC_MEADOW;
static int towerDone;                            /* tower_scene.inc (included below) defines it too; needed earlier by hudKey/hudPrint */
static int sceneLive;                            /* 0 until the first loadScene(): nothing to save yet */
static int treeBase, treeCount;                  /* this scene's tree trunks: boxes[treeBase .. treeBase+treeCount) */
typedef struct { float x, z, hw, hd; int dest; float ax, az; int ayaw; u8 r, g, b, fx; } Portal;      /* fx: 1 = a magic one (embers rise from it) */
#define MAX_PORTAL 3
static Portal portals[MAX_PORTAL];               /* this scene's doorways: trigger rectangle + where each leads */
static int nportal;
static float spawnX, spawnZ; static int spawnYaw;
static float boundsX0, boundsX1, boundsZ0, boundsZ1;       /* the walkable rectangle (the fuzzer drops the player in it) */
static int itemScene = SC_MEADOW;                /* which scene the crate is in (carried = wherever you are) */

/* ---- the motorbike: parked somewhere in a scene, or ridden (then it IS the player's position) ---- */
static int   riding;                             /* 1 while on the bike */
static int   bikeScene = SC_MEADOW, bikePlaced;  /* which scene it is parked in; bikePlaced: its home spot has been chosen */
static float bkx, bkz, bky;                      /* parked position (feet height bky) */
static int   bkyaw;                              /* parked heading, game yaw units */
static BikePhys bp;                              /* speed, boost, wheelie (include/bikephys.h; bp.spd = units per frame along the heading) */
static int   bikeLodParked = BIKE_HI, bikeLodGuest = BIKE_HI;
static int   bikeLean;                           /* roll into the corner, units */
static int   bikeSteer;                          /* -1 left, 0, +1 right: for the lean */

/* Park the bike on the first clear spot at or near (hx, hz): the middle and both ends must be free of solids. */
static void bikePlaceNear(float hx, float hz, int yaw) {
    const float c = (float)cosLerp(yaw) / 4096.0f * BIKE_HALF, sn = (float)sinLerp(yaw) / 4096.0f * BIKE_HALF;
    for (int ring = 0; ring <= 8; ring++) {
        for (int k = 0; k < (ring ? 8 : 1); k++) {
            float x = hx + ring * 0.5f * (float)cosLerp(k * 4096) / 4096.0f, z = hz + ring * 0.5f * (float)sinLerp(k * 4096) / 4096.0f;
            buildNear(x, z);
            if (hitAny(x, 0.0f, z) || hitAny(x + c, STEP_UP + 0.02f, z + sn) || hitAny(x - c, STEP_UP + 0.02f, z - sn)) continue;
            bkx = x; bkz = z; bky = 0.0f; bkyaw = yaw; return;
        }
    }
    bkx = hx; bkz = hz; bky = 0.0f; bkyaw = yaw;
}
#define itemHere()  (held || itemScene == scene)

/* ---- the sword and the rune stone: the meadow's little quest -------------------------------------------
   The sword stands in the ground near the start: B takes it and X swings it (further and harder than the punch).
   The rune stone lies on the hill's second tier: B picks it up, and B at the stone mantle by the door sets it in
   the socket, which unlocks the door for good. One hand at a time: the crate, the sword or the stone. */
static int   swordState;                 /* 0 on the ground, 1 in the hand */
static int   swordStuck = 1;             /* 0 = lying where it fell, 1 = planted point-down (as it is found) */
static int   swordScene = SC_MEADOW;
static float swx = SWORD_X, swz = SWORD_Z, swy = 0.0f, svy = 0.0f;
static int   pieceState;                 /* 0 on the ground, 1 carried, 2 set in the mantle */
static int   pieceScene = SC_MEADOW;
static float pcx = PIECE_X, pcz = PIECE_Z, pcy = 1.4f + PIECE_R;
static int   mantleDone, doorUnlocked;
static int   attackIsSword;              /* the swing under way is a sword swing */

#define inMeadow()  (scene == SC_MEADOW)
static int trans, transT;                        /* 0 none, 1 fading out, 2 loading, 3 fading in */
#define TRANS_FRAMES 14
static u32 loadTicks;                            /* how long the last scene build took (32.7 kHz ticks) */
u32 texBytes;                                    /* texture VRAM resident, see texstat.h */

static float nx, nz;
static int   nyaw;
static int talkTimer, talkLine;
static const char *talkText = "";

/* the villager: a talkable placeholder (blocks, no skinning) who reacts to what you have done */
static float vnx = 4.2f, vnz = -1.8f;
static int   vnyaw;
static int   goalReached, everKilled;

/* coins */
#define MAX_COINS 48
#define COIN_H    0.20f          /* centre height above the surface it lies on */
typedef struct { float x, y, z, vx, vy, vz; u8 on, rest, age; } Coin;
static Coin coins[MAX_COINS];
static int coinCount;
/* ---- the other player --------------------------------------------------------*/
static Peer guest;                      /* drawn from the last state that arrived */
static Anim  ga;                        /* the remote player's animation state (same state machine as the local one) */
static int   guestSeq = -1, guestFlags, guestAnimLive;
static float guestOx, guestOz;          /* where the drawn body was last frame, so its feet follow what is on screen */
static Net  mpNet;                      /* the session (idle until a link exists) */
static int  mpOn;                       /* a multiplayer session is running */
static int  guestCoins;                 /* coins the other player picked up (they tell us; we never guess) */
static int  guestScene;                 /* which scene the other player is in (it rides in every STATE) */
static int  guestPalette = SKEL_PAL_TEAL;/* player 1 is always the original colours, player 2 always teal: on BOTH consoles */
enum { EV_COIN = 1, EV_HIT_ENEMY = 2, EV_ENEMY_DIED = 3, EV_HURT = 4 };   /* net events (net.h: id + one value byte + a position) */
static int  bootMenu = 1;               /* the A/X/B choice on boot */
static int  hudReset;                   /* ask hudUpdate to redraw the static text */


#ifndef ENEMY_HOME_X                    /* (tests override both to put him next to the spawn) */
#define ENEMY_HOME_X (-21.5f)           /* the far, west end of the meadow: the spawn at (0, 0) is 22 units from him, outside */
#define ENEMY_HOME_Z   5.0f             /* his 5.5 notice radius and the 9 leash, so a new game always starts safe */
#endif
static int erespawnT;

static float ex, ez, ey, evy;
static int ehp = ENEMY_HP, estate;      /* 0 alive, 1 dying, 2 dead */
static int eflash, eatkCool, edieTimer;

static int frame;
static float camX, camY, camZ;
static int camYawI;                  /* the yaw actually used (view AND movement): chases camYawGoal */
static int camYawGoal;               /* the yaw the L/R buttons ask for */
static float camDist = CAM_DIST;     /* the boom length actually used: shortened when a solid is in the way */

static char msg[40];
static int msgTimer;

static u32 msgSerial_;
static void say(const char *s, int frames) {
    snprintf(msg, sizeof(msg), "%s", s);
    msgSerial_++;
    msgTimer = frames;
}

static int spawnSide;                    /* multiplayer: the client stands 0.8 beside the host, not inside him */
static void gruntsPlayerDied(void);       /* (the arena's horde: the survivors go home and sleep) */
static void respawn(void) {
    if (scene == SC_ARENA) gruntsPlayerDied();
    if (riding) {                                       /* a fall or a defeat parks the bike near the start */
        riding = 0; bikeStop(&bp); bikeLean = 0; bikeScene = scene;
        bikePlaceNear(spawnX + 1.8f, spawnZ + 1.8f, 8192);
    }
    px = spawnX; py = 0.0f; pz = spawnZ + (spawnSide ? 0.8f : 0.0f);
    vy = 0.0f; yawI = spawnYaw; faceTarget = spawnYaw; grounded = 1; jumpsLeft = 2;    /* facing into the scene */
    hp = MAX_HP; invuln = 60; standBox = -1;
    camX = px; camY = py; camZ = pz; camYawI = camYawGoal = yawI; camDist = CAM_DIST;
    pa.walkPh = 0.0f; pa.walkBlend = 0; pa.runPh = 0.0f; pa.sprintBlend = 0; sprintLatch = 0; latchMoved = 0; stillFrames = 0;
    pa.airState = AIR_NONE; pa.airT = 0; pa.airBlend = 0; fadeW = 0; skelSetFade(0);
    pa.throwing = 0; pa.throwT = 0; throwReleaseNow = 0; attackPending = 0; skelSetOverlay(NULL, 0, 0);
}

static void resetItem(void) {
    ix = 0.2f; iy = 0.2f; iz = -1.2f;
    ivx = ivy = ivz = 0.0f;
    held = 0; itemRest = 0; itemScene = SC_MEADOW;      /* a lost crate comes back to its home in the meadow */
}

/* ---- input -------------------------------------------------------------------*/
static u32 keys;
static float tMoveX, tMoveZ;    /* touch-stick movement, in camera space */
static int   tMoving, tFaceOff; /* and the facing offset that goes with it */

static int touchIn(int x0, int y0, int x1, int y1, touchPosition *t) {
    return t->px >= x0 && t->px < x1 && t->py >= y0 && t->py < y1;
}

static int touchPx, touchPy;                 /* where the stylus is (valid while KEY_TOUCH is held): the boot menu reads it */
static void readInput(void) {
    scanKeys();
    keys = keysHeld();

    touchPosition t;
    touchRead(&t);
    tMoving = 0;
    int touchY = 0;
    if (keys & KEY_TOUCH) {
        touchPx = t.px; touchPy = t.py;
        if (t.px < 120) {                       /* left: movement stick */
            int dx = t.px - 60, dy = t.py - 96;
            if (abs(dx) > 14 || abs(dy) > 14) {
                /* move in camera space: up = forward, left/right = strafe.
                   The stick must NOT orbit the camera — a click near the edge
                   of the zone used to spin the view, which looked like the
                   character spinning. */
                float fx = (float)cosLerp(camYawI) / 4096.0f;
                float fz = (float)sinLerp(camYawI) / 4096.0f;
                /* camera-right on the DS: measured, not assumed. libnds
                   glRotateY rotates by -theta versus the maths convention, so
                   screen-right is (-sin, cos) — see projects/numprobe. */
                float rx = -fz, rz = fx;        /* camera-right */
                if (abs(dx) > abs(dy)) {
                    int s = (dx > 0) ? 1 : -1;
                    tMoveX = rx * s; tMoveZ = rz * s;
                    tFaceOff = (s > 0) ? 8192 : -8192;
                } else {
                    int s = (dy < 0) ? 1 : -1;
                    tMoveX = fx * s; tMoveZ = fz * s;
                    /* up keeps facing along the camera; down must turn around
                       to face the way it is now walking — leaving this at 0
                       made the character moonwalk toward the camera */
                    tFaceOff = (s > 0) ? 0 : 16384;
                }
                tMoving = 1;
            }
        } else {                                /* right: action buttons */
            /* four 32-pixel zones, centred on their labels (rows 2, 6, 10, 14) */
            if (touchIn(150, 4, 250, 36, &t))        keys |= KEY_X;
            else if (touchIn(150, 36, 250, 68, &t))  keys |= KEY_A;
            else if (touchIn(150, 68, 250, 100, &t)) keys |= KEY_B;
            else if (touchIn(150, 100, 250, 132, &t)) touchY = 1;
        }
    }
    touchYHeld = riding && touchY;
    if (touchY && !prevTouchY && !riding) { sprintLatch ^= 1; latchMoved = 0; }     /* a tap latches sprint on / off */
    prevTouchY = touchY;
}

/* ---- animation ---------------------------------------------------------------*/
/* Call once per game frame after physics. jumpedNow: a jump (or double jump) began
   this frame. airNow: the character is not standing on anything. */
/* the clips that make up a pose, from an Anim: used for the local player AND for the remote one */
static void animBuildMix(const Anim *a, SkelMix *m) {
    /* weights: air on top, the rest shared between walk and idle. They sum to 4096 */
    int wAir  = a->airBlend;
    int wLoco = 4096 - wAir;
    int wMove = (a->walkBlend * wLoco) >> 12;          /* any locomotion gait */
    int wRun  = (wMove * a->sprintBlend) >> 12;        /* ... of which the run */
    int wWalk = wMove - wRun;
    int wIdle = wLoco - wMove;

    m->n = 0;
    if (wWalk) skelClipPose(&m->p[m->n++], SKEL_CLIP_WALK, a->walkPh, wWalk);
    if (wRun)  skelClipPose(&m->p[m->n++], SKEL_CLIP_RUN, a->runPh, wRun);
    if (wIdle) skelClipPose(&m->p[m->n++], SKEL_CLIP_IDLE, a->idlePh, wIdle);
    if (wAir) {
        if (a->airState == AIR_LAND)
            skelClipPose(&m->p[m->n++], SKEL_CLIP_JUMPLAND, (float)a->airT / (float)JUMP_LAND_FRAMES, wAir);
        else if (a->airState == AIR_START)
            skelClipPose(&m->p[m->n++], SKEL_CLIP_JUMPSTART, (float)a->airT / (float)JUMP_START_FRAMES, wAir);
        else
            skelClipPose(&m->p[m->n++], SKEL_CLIP_JUMPAIR, a->airLoopPh, wAir);
    }
    if (m->n == 0) skelClipPose(&m->p[m->n++], SKEL_CLIP_IDLE, a->idlePh, 4096);
}

/* the swing as an upper-body overlay; returns its weight (0 = none) and fills *tp */
static int swingOverlay(const Anim *a, SkelPose *tp) {
    if (!a->throwing) return 0;
    int w = (a->throwT >= THROW_RAMP) ? 4096 : (a->throwT * 4096) / THROW_RAMP;
    skelClipPose(tp, SKEL_CLIP_THROW, (float)a->throwT / (float)THROW_FRAMES, 4096);
    return w;
}

/* time-driven clips advance this much per game frame */
static float idleStep(void)    { return 1.0f / (60.0f * skelClips[SKEL_CLIP_IDLE].seconds); }
static float airLoopStep(void) { return 1.0f / (60.0f * skelClips[SKEL_CLIP_JUMPAIR].seconds); }

/* Call once per game frame after physics. jumpedNow: a jump (or double jump) began
   this frame. airNow: the character is not standing on anything. */
static void animUpdate(int jumpedNow, int airNow) {
    int r = animStep(&pa, jumpedNow, airNow, idleStep(), airLoopStep());
    if (r & ANIM_FREEZE) { skelFreeze(); fadeW = 4096; }     /* a clip switched discretely: dissolve from the old pose */

    /* the dissolve from a frozen pose runs out over FADE_FRAMES */
    if (fadeW > 0) { fadeW -= 4096 / FADE_FRAMES; if (fadeW < 0) fadeW = 0; }
    skelSetFade(fadeW);

    SkelMix *m = &curMix;
    animBuildMix(&pa, m);

    animName = pa.airBlend > 2048 ? (pa.airState == AIR_LAND ? "land" : pa.airState == AIR_START ? "jump" : "air")
             : pa.airBlend > 0    ? "air>"
             : pa.walkBlend > 3000 ? (pa.sprintBlend > 3000 ? "sprint" : pa.sprintBlend > 0 ? "walk>run" : "walk")
             : pa.walkBlend > 0 ? "walk/idle" : "idle";

    /* the throw offset, added on top of everything above */
    throwReleaseNow = (r & ANIM_RELEASE) != 0;
    if (r & ANIM_SWING_END) attackPending = 0;
    if (pa.throwing) {
        SkelPose tp;
        int w = swingOverlay(&pa, &tp);
        skelSetOverlay(&tp, skelClips[SKEL_CLIP_THROWREF].first, w);
        animName = attackPending ? "attack" : "throw";
    } else {
        skelSetOverlay(NULL, 0, 0);
    }

    m4x3 keep;                              /* keeps the hand matrix in step for skelFreeze */
    skelHandMix(m, &keep);
}

/* ---- player ------------------------------------------------------------------*/

/* one horizontal step, on one axis, against every solid. If something is in the way and
   it is only a lip (<= STEP_UP when standing, <= AIR_STEP when a jump just misses a top),
   climb it; otherwise stop. Axes are done separately so you slide along walls. */
/* the bike is 1.9 long and the player only 0.44 wide: while riding, the nose and the tail must not poke into a wall either.
   Probed a step-height up, so a low lip (which the middle climbs) does not stop the ends. */
static int bikeEndsHit(float x, float z) {
    float hx = (float)cosLerp(yawI) / 4096.0f * BIKE_HALF, hz = (float)sinLerp(yawI) / 4096.0f * BIKE_HALF;
    return hitAny(x + hx, py + STEP_UP + 0.02f, z + hz) || hitAny(x - hx, py + STEP_UP + 0.02f, z - hz);
}

static void moveAxis(float dx, float dz) {
    float nx2 = px + dx, nz2 = pz + dz;
    if (!hitAny(nx2, py, nz2) && !(riding && bikeEndsHit(nx2, nz2))) { px = nx2; pz = nz2; return; }
    if (riding && !hitAny(nx2, py, nz2)) {
        /* The middle is free but the nose or the tail is not. Normally that is a wall and the bike
           stops. But steering rotates the 1.9-unit body, so an end can end up inside a solid with
           no move having been made — and then every move is refused for ever and the bike is
           wedged. If an end is ALREADY inside, let the move through: the middle is still tested,
           so it cannot go deeper, and this is what lets it back out. */
        if (bikeEndsHit(px, pz)) { px = nx2; pz = nz2; }
        return;
    }

#ifdef SCRIPT_MUTANT      /* test: the OLD behaviour, only ground-type boxes block you in the air */
    if (!grounded) { px = nx2; pz = nz2; return; }
#endif
    float lim = grounded ? STEP_UP : (vy <= 0.03f ? AIR_STEP : 0.0f);
    if (lim > 0.0f) {
        float lift = hitsTop(nx2, py, nz2, 0) - py;
        if (lift <= lim + EPS && !hitAny(nx2, py + lift + 2.0f * EPS, nz2)) {
            px = nx2; pz = nz2; py += lift;
        }
    }
}

static void pushPlayer(float dx, float dz) { moveAxis(dx, 0.0f); moveAxis(0.0f, dz); }

/* the door and the moving platform. Riders are carried by the amount the platform
   moved; anything it moves into is pushed along instead of ending up inside it. */
static void updateWorld(void) {
    buildNear(px, pz);
    if (!inMeadow()) return;                                   /* the door and the moving platform only exist in the meadow */
    if (doorState == 1 || doorState == 3) {
        /* swing, eased at both ends. If the leaf would sweep into the player it simply stalls
           where it is (like a door with someone in the way) instead of pushing or lifting them */
        float nt = doorT + (doorState == 1 ? 1.0f : -1.0f) / (float)DOOR_FRAMES;
        if (nt > 1.0f) nt = 1.0f;
        if (nt < 0.0f) nt = 0.0f;
        int oldAng = doorAng;
        doorAng = doorSign * (int)(8192.0f * nt * nt * (3.0f - 2.0f * nt));
        if (overlapsDoor(px, py, pz)) {
            doorAng = oldAng;
        } else {
            doorT = nt;
            if (nt >= 1.0f) doorState = 2;
            if (nt <= 0.0f) { doorState = 0; doorAng = 0; }
        }
        doorAabb();
    }

    float oldX = boxes[BX_PLAT].cx;
    float sv = (float)sinLerp((frame * 150) & 32767) / 4096.0f;      /* ~3.6 s per round trip */
    sv = sv * (1.5f - 0.5f * sv * sv);                               /* flatter at the ends: it dwells there */
    boxes[BX_PLAT].cx = PLAT_X0 + PLAT_SWING * sv;
    fxBuild(&bfx[BX_PLAT], &boxes[BX_PLAT]);
    float ddx = boxes[BX_PLAT].cx - oldX;
    if (itemRest && !held && inside(&boxes[BX_PLAT], ix, iz, 0.0f) &&
        iy < boxes[BX_PLAT].topY + ITEM_HALF + 0.05f && iy > boxes[BX_PLAT].topY)
        ix += ddx;                                                   /* a crate resting on it rides along */
    if (standBox == BX_PLAT) px += ddx;
    else if (overlapsBox(&boxes[BX_PLAT], px, py, pz)) px += ddx;
}

/* One frame of riding: input -> throttle and steering, then the move along the heading. The heading is yawI (the bike turns,
   the player does not strafe), the camera follows it, and a bike that hits something loses its speed. */
/* Y held = the wheelie (the touch Y zone counts as held while it is pressed). Walking keeps Y as sprint. */
static int wheelieHeld(void) { return (keys & KEY_Y) || touchYHeld; }

static void doBoost(void) {
    if (bikeBoostStart(&bp)) say("BOOST!", 40);
    else if (bp.boostCool > 0 && bp.boostT == 0) say("boost cooling down", 30);
}

static void rideStep(void) {
    int steer = 0, throttle = 0, brake = 0;
    if (tMoving) {                         /* touch stick: sideways steers (and keeps going), up is the throttle, down the brake */
        if (tFaceOff == 8192) steer = 1; else if (tFaceOff == -8192) steer = -1;
        if (tFaceOff == 16384) brake = 1; else throttle = 1;
    } else {
        if (keys & KEY_LEFT)  steer = -1;
        if (keys & KEY_RIGHT) steer = 1;
        if (keys & KEY_UP)    throttle = 1;
        if (keys & KEY_DOWN)  brake = 1;
    }
    bikeStep(&bp, throttle, brake, wheelieHeld(), grounded);

    /* steering: quick at a standstill, wider at speed; a bike cannot pivot on the spot, so it turns less when it is stopped */
    const float fr = bp.spd >= BIKE_SPEED ? 1.0f : bp.spd / BIKE_SPEED;   /* 0..1: a boost does not steer or lean any harder */
    const int rate = (int)((float)BIKE_TURN_HI - (float)(BIKE_TURN_HI - BIKE_TURN_LO) * fr);
    const float grip = bp.spd >= 0.03f ? 1.0f : 0.3f + 0.7f * (bp.spd / 0.03f);
    yawI = (yawI + steer * (int)((float)rate * grip)) & 32767;
    faceTarget = yawI;
    bikeSteer = steer;
    {   int want = (int)((float)(steer * BIKE_LEAN_MAX) * fr);
        bikeLean += (want - bikeLean) >> 2;
        if (steer == 0 && bikeLean > -40 && bikeLean < 40) bikeLean = 0;   /* >> 2 never quite reaches zero */
    }

    /* the camera swings in behind the bike (the walking scheme's left/right camera orbit is off while riding) */
    if (bp.spd > 0.01f) {
        int d = (int)((yawI - camYawGoal + 16384) & 32767) - 16384;
        camYawGoal = (camYawGoal + (d >> 4)) & 32767;
    }

    if (bp.spd > 0.0f) {
        const float ox = px, oz = pz;
        const float fx = (float)cosLerp(yawI) / 4096.0f * bp.spd, fz = (float)sinLerp(yawI) / 4096.0f * bp.spd;
        moveAxis(fx, 0.0f);
        moveAxis(0.0f, fz);
        const float got = (px - ox) * (px - ox) + (pz - oz) * (pz - oz), want = bp.spd * bp.spd;
        if (got < want * 0.16f)      bp.spd = 0.0f;               /* ran into it: stop dead */
        else if (got < want * 0.64f) bp.spd *= 0.6f;              /* glancing: scrub speed (the axes slid along it) */
    }
}

static void updatePlayer(void) {
    int jumpedNow = 0, landedNow = 0;
    float oldX = px, oldZ = pz;

    if (hitAny(px, py, pz)) {          /* something moved into us: stand on top of it */
        py = hitsTop(px, py, pz, 0); vy = 0.0f;
    }

    /* LEFT/RIGHT orbit the camera; the character turns to face its movement.
       Nothing spins the world unless you ask it to. */
    if (!riding) {
        if (keys & KEY_LEFT)  camYawGoal = (camYawGoal - CAM_TURN) & 32767;
        if (keys & KEY_RIGHT) camYawGoal = (camYawGoal + CAM_TURN) & 32767;
    }
    {   /* lerp the view yaw toward the goal along the SHORTER way round (units wrap at 32768) */
        int d = (int)((camYawGoal - camYawI + 16384) & 32767) - 16384;
        int step = d >> CAM_YAW_LERP_SHIFT;
        if (step == 0) step = d;                         /* the last few units: just arrive */
        camYawI = (camYawI + step) & 32767;
    }

    float fx = (float)cosLerp(camYawI) / 4096.0f;
    float fz = (float)sinLerp(camYawI) / 4096.0f;

    int moving = 0;
    float dirX = 0.0f, dirZ = 0.0f;

    if (riding) {
        rideStep();
    } else if (tMoving) {
        dirX = tMoveX; dirZ = tMoveZ; moving = 1;
        faceTarget = (camYawI + tFaceOff) & 32767;
    } else if (keys & KEY_UP) {
        dirX = fx; dirZ = fz; moving = 1;
        faceTarget = camYawI;
    } else if (keys & KEY_DOWN) {
        dirX = -fx; dirZ = -fz; moving = 1;
        faceTarget = (camYawI + 16384) & 32767;
    }

    /* sprint: hold Y (or the touch latch) while moving. Speed and the run cross-fade share
       sprintBlend, so they ease in and out together instead of snapping */
    animSprint(&pa, !riding && moving && ((keys & KEY_Y) || sprintLatch));
    if (riding) {
        stillFrames = 0;
    } else if (moving) {
        stillFrames = 0;
        if (sprintLatch) latchMoved = 1;
    } else if (++stillFrames > 40 && latchMoved) {     /* ran, then stopped: the latch lets go. (Tapping [Y] while */
        sprintLatch = 0; latchMoved = 0;               /* standing still must survive until you start moving.) */
    }
    const float spd = WALK_SPEED + (SPRINT_SPEED - WALK_SPEED) * (float)pa.sprintBlend / 4096.0f;

    if (moving && !riding) {
        moveAxis(dirX * spd, 0.0f);
        moveAxis(0.0f, dirZ * spd);
    }

    /* turn towards the movement direction at a FIXED rate (no proportional
       term, so it can neither whirl nor stall), and keep turning after the
       stick is released so the character never freezes half-way round */
    if (!riding) {
        int dy = (faceTarget - yawI + 32768) & 32767;
        if (dy > 16384) dy -= 32768;
        if (dy > FACE_TURN)       yawI += FACE_TURN;
        else if (dy < -FACE_TURN) yawI -= FACE_TURN;
        else                      yawI = faceTarget;
        yawI &= 32767;
    }

    /* double jump. Edge-triggered, otherwise holding A would burn both jumps
       in consecutive frames. */
    {
        static u32 prevA;
        int edge = (keys & KEY_A) && !(prevA & KEY_A);
        prevA = keys;
        if (edge && jumpsLeft > 0) {
            vy = JUMP_IMPULSE;
            grounded = 0;
            jumpsLeft--;
            jumpedNow = 1;
        }
    }

    /* vertical: gravity, then resolve against every solid. Falling onto something lands
       on the highest top that now overlaps; rising into something stops at its underside
       (you bump your head and start to fall). Both work no matter how you got there. */
    standBox = -1;
    vy -= GRAVITY;
    if (vy < -0.4f) vy = -0.4f;                 /* terminal speed: no tunnelling through thin boxes */
    py += vy;
    if (hitAny(px, py, pz)) {
        if (vy <= 0.0f) {
            py = hitsTop(px, py, pz, &standBox);
            vy = 0.0f; jumpsLeft = 2; landedNow = 1;
        } else {
            py = hitsBottom(px, py, pz) - PLAYER_H;
            vy = 0.0f;
        }
    }
    grounded = landedNow;

    /* into the pool: nothing to land on, so don't make you fall for seconds under the surface */
    if (py < WATER_Y - 0.9f && px > WATER_X0 && px < WATER_X1 && pz > WATER_Z0 && pz < WATER_Z1) {
        respawn();
        say("splash! back to the start", 90);
    }

    /* fell in a hole or off the edge */
    if (py < FALL_LIMIT) {
        respawn();
        say("careful...", 90);
    }

    /* walk cycle driven by ground actually covered */
    float dx = px - oldX, dz = pz - oldZ;
    float ax = dx < 0 ? -dx : dx, az = dz < 0 ? -dz : dz;
    float dist = (ax > az) ? ax + 0.4142f * az : az + 0.4142f * ax;
    if (riding) dist = 0.0f;                  /* the legs do not walk the bike along */
    animGait(&pa, dist, dist > 0.0002f, PLAYER_STRIDE_WORLD, PLAYER_RUN_STRIDE_WORLD);

    animUpdate(jumpedNow, !landedNow);

    if (inMeadow() && standBox == BX_GOAL) goalReached = 1;
    if (invuln) invuln--;
}

/* ---- item --------------------------------------------------------------------*/
/* the hand, in world space: take the baked handslot point for the current
   playback position and put it through the same translate -> rotate -> scale
   the character is drawn with */
static void handWorld(float *hx, float *hy, float *hz) {
    m4x3 hm;
    skelHandMix(&curMix, &hm);
    /* where the crate's CENTRE is: the hand origin plus the held offset taken along
       the hand's own axes (the same thing drawCharacter does with glMultMatrix4x3 and
       glTranslatef), so a crate that lets go does not jump */
    const float k = 1.0f / 4096.0f;
    float mx = (hm.m[9]  + (hm.m[0] * HELD_OFF_X + hm.m[3] * HELD_OFF_Y + hm.m[6] * HELD_OFF_Z)) * k;
    float my = (hm.m[10] + (hm.m[1] * HELD_OFF_X + hm.m[4] * HELD_OFF_Y + hm.m[7] * HELD_OFF_Z)) * k;
    float mz = (hm.m[11] + (hm.m[2] * HELD_OFF_X + hm.m[5] * HELD_OFF_Y + hm.m[8] * HELD_OFF_Z)) * k;

    int th = (8192 - yawI) & 32767;
    float c = (float)cosLerp(th) / 4096.0f;
    float sn = (float)sinLerp(th) / 4096.0f;
    float lx = mx * SKEL_SCALE, ly = my * SKEL_SCALE, lz = mz * SKEL_SCALE;
    /* glRotateYi: x' = c*x + s*z,  z' = -s*x + c*z */
    *hx = px + (c * lx + sn * lz);
    *hy = py + ly;
    *hz = pz + (-sn * lx + c * lz);
}

/* is the crate's centre inside a solid? (it may sit ON a top: that is not inside) */
static int itemBlocked(float x, float y, float z) {
    for (int i = 0; i < NBOX; i++)
        if (inside(&boxes[i], x, z, ITEM_HALF * 0.8f) &&
            y - ITEM_HALF < boxes[i].topY - 0.05f && y + ITEM_HALF > boxes[i].topY - boxes[i].h + 0.05f)
            return 1;
    return 0;
}

static void updateItem(void) {
    if (!itemHere()) return;                                   /* the crate is in the other scene */
    if (held) {
        /* ride the hand bone, so the crate swings with the walk instead of
           hovering at a fixed height */
        handWorld(&ix, &iy, &iz);
        return;
    }
    if (itemRest) {
        /* resting on something that has since moved away (the platform)? then fall */
        float g0 = groundAt(ix, iz, iy);
        if (iy > g0 + ITEM_HALF + 0.03f) { itemRest = 0; ivy = 0.0f; }
        else return;
    }

    float prevY = iy;
    ivy -= GRAVITY * 1.2f;
    ix += ivx; iz += ivz; iy += ivy;

    float g = groundAt(ix, iz, prevY);
    if (g > -90.0f && iy <= g + ITEM_HALF) {
        iy = g + ITEM_HALF;
        if (ivy < -0.02f) {
            ivy = -ivy * 0.35f;
            ivx *= 0.6f; ivz *= 0.6f;
        } else {
            ivy = 0.0f;
            ivx *= ITEM_FRICTION; ivz *= ITEM_FRICTION;       /* rolling/sliding on a surface: friction */
            if (ivx * ivx + ivz * ivz < 0.00002f) { ivx = ivz = 0.0f; itemRest = 1; dbgStopFrame = frame; }
        }
    }
    /* walls */
    if (itemBlocked(ix, iy, iz)) { ivx = -ivx * 0.4f; ivz = -ivz * 0.4f; ix -= ivx * 2.0f; iz -= ivz * 2.0f; }
    if (iy < FALL_LIMIT) resetItem();
}

/* ---- npc ---------------------------------------------------------------------*/
static const char *npcLines[] = {
    "A visitor. Mind the bones.",
    "Someone once. Now I keep watch.",
    "Bring the crate up, we talk.",
};

static float dist2(float ax, float az, float bx, float bz) {
    float dx = ax - bx, dz = az - bz;
    return dx * dx + dz * dz;
}

static void updateNpc(void) {
    /* face the player when close */
    if (talkTimer) talkTimer--;
}

/* angle (libnds units, 0 = +x, 8192 = +z) of a direction, no libm: a small polynomial
   for atan on 0..1 (error < 0.01 rad), then folded into the right quadrant */
static int angleOf(float dx, float dz) {
    float ax = dx < 0 ? -dx : dx, az = dz < 0 ? -dz : dz, a;
    if (ax < 1e-5f && az < 1e-5f) return 0;
    if (az <= ax) { float r = az / ax; a = r * (0.9724f - 0.1919f * r * r); }
    else          { float r = ax / az; a = 1.5708f - r * (0.9724f - 0.1919f * r * r); }
    if (dx < 0) a = 3.1416f - a;
    if (dz < 0) a = -a;
    return ((int)(a * 5215.19f)) & 32767;           /* 32768 / 2pi */
}

/* the villager turns to look at you when you are near, otherwise watches the door */
static void updateVillager(void) {
    int target = angleOf(DOOR_X - vnx, 0.0f - vnz);
    if (dist2(px, pz, vnx, vnz) < 20.0f) target = angleOf(px - vnx, pz - vnz);
    int d = (target - vnyaw + 32768) & 32767;
    if (d > 16384) d -= 32768;
    if (d > 700) vnyaw += 700; else if (d < -700) vnyaw -= 700; else vnyaw = target;
    vnyaw &= 32767;
}

/* what the villager says depends on what you have done so far */
static const char *villagerLine(int n) {
    static const char *a[] = { "Hi! That east door is stuck.", "Try B right up against it.", "The shard guards some coins.", "Coins lie all over the west.", "A stone gateway stands south of here." };
    static const char *b[] = { "It dropped coins! Grab them.", "Then try the east door." };
    static const char *c[] = { "Ride the orange platform.", "Then climb the blocks." };
    static const char *d[] = { "You made it up there!", "Quite the view, isn't it?" };
    if (goalReached)                       return d[n % 2];
    if (doorEverOpened)                    return c[n % 2];
    if (everKilled || coinCount > 0)       return b[n % 2];
    return a[n % 5];
}

/* ---- coins -------------------------------------------------------------------*/
static u32 rngState = 0x1234567u;
static int rnd16(void) { rngState = rngState * 1664525u + 1013904223u; return (int)(rngState >> 16); }

static void spawnCoin(float x, float y, float z, float vx, float vy, float vz, int rest) {
    for (int i = 0; i < MAX_COINS; i++)
        if (!coins[i].on) {
            coins[i].x = x; coins[i].y = y; coins[i].z = z;
            coins[i].vx = vx; coins[i].vy = vy; coins[i].vz = vz;
            coins[i].on = 1; coins[i].rest = (u8)rest; coins[i].age = rest ? 255 : 0;
            return;
        }
}

/* a burst: each coin leaves in its own direction (evenly spread, a little jitter) */
static void dropCoins(float x, float y, float z, int n) {
    for (int k = 0; k < n; k++) {
        int a = (k * 32768) / n + (rnd16() & 2047);
        float sp = 0.022f + (float)(rnd16() & 15) * 0.0016f;
        spawnCoin(x, y, z,
                  (float)cosLerp(a) / 4096.0f * sp, 0.075f + (float)(rnd16() & 7) * 0.006f,
                  (float)sinLerp(a) / 4096.0f * sp, 0);
    }
}

static void updateCoins(void) {
    for (int i = 0; i < MAX_COINS; i++) {
        Coin *c = &coins[i];
        if (!c->on) continue;
        if (!c->rest) {
            c->vy -= GRAVITY;
            c->x += c->vx; c->y += c->vy; c->z += c->vz;
            float g = groundAt(c->x, c->z, c->y);
            if (g > -90.0f && c->y <= g + COIN_H) {
                c->y = g + COIN_H;
                if (c->vy < -0.03f) { c->vy = -c->vy * 0.45f; c->vx *= 0.7f; c->vz *= 0.7f; }
                else { c->vy = 0.0f; c->vx = c->vz = 0.0f; c->rest = 1; }
            }
            if (c->y < FALL_LIMIT) { c->on = 0; continue; }
        }
        if (c->age < 255) c->age++;
        float dx = px - c->x, dz = pz - c->z;
        if (dx > 1.5f || dx < -1.5f || dz > 1.5f || dz < -1.5f) continue;     /* nowhere near me: skip the maths */
        float d2 = dx * dx + dz * dz;
        int level = c->y > py - 0.25f && c->y < py + PLAYER_H;       /* roughly at body height */
        if (c->rest && level && c->age > 30 && d2 < 0.9f * 0.9f && d2 > 0.0001f) {   /* a little magnet once it has settled */
            c->x += dx * 0.07f; c->z += dz * 0.07f;
        }
        /* Multiplayer: every console decides its OWN pickups (it knows its own height exactly) and tells the other, which
           removes the coin nearest to where it lay and counts it for that player (EV_COIN). The old rule also let the
           host award the guest's coins from a guessed position, and counted a pickup into the wrong player's total. */
        if (c->age > 22 && level && d2 < 0.5f * 0.5f) {
            c->on = 0; coinCount++; say("coin!", 25);
            if (mpOn) netSendEventAt(&mpNet, EV_COIN, scene, q8(c->x), q8(c->z));
        }
    }
}

/* ---- enemy -------------------------------------------------------------------
   A red copy of the player's skeleton. It chases you, but now it has a body: it cannot enter any solid taller than a
   step, it slides along walls, and when a wall is between you it plans a route round it.

   Three layers, cheapest first:
     1. line of sight on the navigation grid clear -> walk straight at you (the common case, no search at all);
     2. otherwise follow an A* path (nav.c) over a 0.5-unit grid built from the solids, inflated by its radius. The search
        is spread over frames (NAV_BUDGET cells each), is redone every 45 frames, and the path is "string-pulled": it walks
        at the farthest path cell it can see, so it cuts corners instead of tracing the grid;
     3. whatever the grid says, the real movement is tested against the real boxes (axis by axis, so it slides), so the
        grid can be wrong by a little without the enemy ever standing inside a wall. */
#define ENEMY_R       0.28f
#define ENEMY_H       1.4f
#define ENEMY_SPEED   0.020f           /* 1.2 units/s: slower than your walk (1.8), much slower than your sprint (3.0) */
#define ENEMY_AGGRO   5.5f             /* notices you inside this ... */
#define ENEMY_LEASH   9.0f             /* ... and gives up beyond this */
#define ENEMY_TURN    700              /* DS angle units per frame (~460 deg/s) */
#define ENEMY_REACH   1.15f            /* starts a swing inside this */
#define NAV_PAD       0.06f
#define NAV_BUDGET    100              /* A* cells expanded per frame */
#define ENEMY_REPATH  45               /* frames between route updates */
static int eyaw = 24576, eMove, eAtkT, eAggro, eHavePath, eSearching, ePathI, eRepathT, eStuckT;
static float eWalkPh, eAnchX, eAnchZ;
static int eIdleOff = 21;              /* his idle cycle is (frame + eIdleOff) & 63; a client takes the host's so he breathes in step */
static int eNear[MAX_BOX], eNearN;
static int eLastExp;                   /* cells the last search expanded (HUD) */

static float eDbgTX, eDbgTZ, eDbgRX, eDbgRZ, eDbgAX, eDbgAZ; static int eDbgMode, eDbgErr, eDbgTurnOnly;   /* where he is steering, and how: 0 idle, 1 straight, 2 path, 3 no path yet */
#ifdef SCRIPT_EFUZZ
static float eSpeed = ENEMY_SPEED * 2.5f;       /* the fuzzer is about collision and routing, not pace */
#else
#define eSpeed ENEMY_SPEED
#endif

/* the grid: every solid that is taller than a step and starts below head height, grown by the enemy's radius */
static void enemyBuildNav(void) {
    navClear();
    const s32 pad = q8(ENEMY_R + NAV_PAD);
    for (int i = 0; i < nbox; i++) {
        const Box *b = &boxes[i];
        if (b->topY <= STEP_UP + EPS) continue;                       /* floor-level: walkable */
        if (b->topY - b->h >= ENEMY_H) continue;                      /* overhead (a lintel): he walks under it */
        float cx = b->cx, cz = b->cz, hw = b->w * 0.5f, hd = b->d * 0.5f;
        if (b->flags & BF_DOOR) { cx = DOOR_X; cz = DOOR_HZ + DOOR_LEN * 0.5f; hw = DOOR_THICK * 0.5f; hd = DOOR_LEN * 0.5f; }   /* the door as shut: he cannot open it */
        navBlockRect(q8(cx - hw) - pad, q8(cz - hd) - pad, q8(cx + hw) + pad, q8(cz + hd) + pad);
    }
}

static void enemyBuildNear(void) {
    eNearN = 0;
    const s32 X = q8(ex), Z = q8(ez), R = 2 * 256;
    for (int i = 0; i < nbox; i++) {
        const BoxFx *f = &bfx[i];
        s32 dx = X - f->cx; if (dx < 0) dx = -dx;
        s32 dz = Z - f->cz; if (dz < 0) dz = -dz;
        if (dx - f->hw < R && dz - f->hd < R) eNear[eNearN++] = i;
    }
}

/* would a body of the enemy's size at (x, z) overlap a solid? A box he can step over, or one above his head, does not count. */
static int enemyHits(float x, float z) {
    for (int k = 0; k < eNearN; k++) {
        const Box *b = &boxes[eNear[k]];
        if (b->topY - EPS <= ey + STEP_UP) continue;
        if (b->topY - b->h >= ey + ENEMY_H - EPS) continue;
        if (x + ENEMY_R > b->cx - b->w * 0.5f && x - ENEMY_R < b->cx + b->w * 0.5f &&
            z + ENEMY_R > b->cz - b->d * 0.5f && z - ENEMY_R < b->cz + b->d * 0.5f) return 1;
    }
    return 0;
}

static int enemyBlocker(float x, float z) {                  /* debug: which box would stop a body at (x, z)? -1 = none */
    for (int k = 0; k < eNearN; k++) {
        const Box *b = &boxes[eNear[k]];
        if (b->topY - EPS <= ey + STEP_UP) continue;
        if (b->topY - b->h >= ey + ENEMY_H - EPS) continue;
        if (x + ENEMY_R > b->cx - b->w * 0.5f && x - ENEMY_R < b->cx + b->w * 0.5f &&
            z + ENEMY_R > b->cz - b->d * 0.5f && z - ENEMY_R < b->cz + b->d * 0.5f) return eNear[k];
    }
    return -1;
}

/* one move, each axis on its own so he slides along a wall; returns how far he actually got (0 = blocked) */
static float enemyMoveBy(float dx, float dz) {
    float ox = ex, oz = ez; eDbgRX = dx; eDbgRZ = dz;
#ifdef SCRIPT_EMUTANT                  /* test: the OLD enemy, straight through everything */
    ex += dx; ez += dz;
#else
    if (!enemyHits(ex + dx, ez + dz)) { ex += dx; ez += dz; }
    else {
        /* blocked: slide. The axis that is still free gets the WHOLE step (a heading that is almost along a wall would otherwise
           slide at a crawl, and he would stand pinned against a post corner), in the direction he wanted to go. */
        float sp = (dx < 0 ? -dx : dx) + (dz < 0 ? -dz : dz);
        float sx = dx < 0 ? -sp : (dx > 0 ? sp : 0.0f), sz = dz < 0 ? -sp : (dz > 0 ? sp : 0.0f);
        int bx = enemyHits(ex + dx, ez), bz = enemyHits(ex, ez + dz);
        if (!bx && bz)      { if (sx != 0.0f && !enemyHits(ex + sx, ez)) ex += sx; else if (!enemyHits(ex + dx, ez)) ex += dx; }
        else if (bx && !bz) { if (sz != 0.0f && !enemyHits(ex, ez + sz)) ez += sz; else if (!enemyHits(ex, ez + dz)) ez += dz; }
        else if (!bx && !bz) { ex += dx; if (!enemyHits(ex, ez + dz)) ez += dz; }       /* only the diagonal was blocked (a corner) */
        else {                                                                         /* both single axes blocked: full step along either */
            if (sx != 0.0f && !enemyHits(ex + sx, ez)) ex += sx;
            else if (sz != 0.0f && !enemyHits(ex, ez + sz)) ez += sz;
        }
    }
#endif
    float mx = ex - ox, mz = ez - oz; eDbgAX = mx; eDbgAZ = mz;
    return (mx < 0 ? -mx : mx) + (mz < 0 ? -mz : mz);
}

static float fsqrt(float v) { return v <= 0.0f ? 0.0f : (float)sqrtf32(floattof32(v)) / 4096.0f; }

/* The enemy hit ME (a swing that landed). From the enemy's position (fx, fz): one hit point, a shove away from him, a
   moment of invulnerability. Called for the local enemy, and on a client when the host says its enemy landed a blow. */
static void hurtPlayer(float fx, float fz) {
    if (invuln) return;
    float dxp = px - fx, dzp = pz - fz, d = fsqrt(dxp * dxp + dzp * dzp);
    hp--; invuln = 70;
    float inv = d > 0.001f ? 1.0f / d : 0.0f;
    pushPlayer(dxp * inv * 0.10f, dzp * inv * 0.10f);
    if (hp <= 0) { respawn(); say("he got you. try again.", 120); }
    else say("that hurt.", 60);
}

/* Who is he after? With a second player on the host he goes for whoever is nearer (the guest's position is the smoothed
   copy of what the other console sent). Everything below uses tgX/tgZ/tgY, never px/pz/py directly. */
static float tgX, tgZ, tgY; static int tgGuest;
static int guestInMeadow(void) { return mpOn && guest.live && guestScene == SC_MEADOW; }
static void enemyPickTarget(void) {
    tgX = px; tgZ = pz; tgY = py; tgGuest = 0;
#ifndef SCRIPT_EFUZZ
    if (guestInMeadow() && mpNet.role == NET_ROLE_HOST) {
        if (dist2(guest.x, guest.z, ex, ez) < dist2(px, pz, ex, ez)) { tgX = guest.x; tgZ = guest.z; tgY = guest.y; tgGuest = 1; }
    }
#endif
}
static int anyoneNear(float x, float z, float r) {                      /* is a player (in the meadow) within r of (x, z)? */
    if (inMeadow() && dist2(px, pz, x, z) < r * r) return 1;
    return guestInMeadow() && dist2(guest.x, guest.z, x, z) < r * r;
}

static void enemyStartSearch(void) {
    int sx, sz, gx, gz;
    navCellOf(q8(ex), q8(ez), &sx, &sz);
    if (navBlockedAt(q8(ex), q8(ez)) && !navNearestFree(q8(ex), q8(ez), 4, &sx, &sz)) { eHavePath = 0; eSearching = 0; return; }
    navCellOf(q8(tgX), q8(tgZ), &gx, &gz);
    if (navBlockedAt(q8(tgX), q8(tgZ)) && !navNearestFree(q8(tgX), q8(tgZ), 8, &gx, &gz)) { eHavePath = 0; eSearching = 0; return; }   /* you are on a hill or ledge: aim for the foot of it */
    navStart(sx, sz, gx, gz);
    eSearching = 1;
}

static void enemyAlive(void) {
    enemyPickTarget();
    float dxp = tgX - ex, dzp = tgZ - ez, d2 = dxp * dxp + dzp * dzp;
#ifdef SCRIPT_EFUZZ
    const float aggroR = 1000.0f;
#else
    const float aggroR = eAggro ? ENEMY_LEASH : ENEMY_AGGRO;
#endif
    eAggro = d2 < aggroR * aggroR;
    float dist = fsqrt(d2), moved = 0.0f;
    enemyBuildNear();
#ifndef SCRIPT_EMUTANT
    if (enemyHits(ex, ez)) {                                                 /* something moved onto him (the door): step out */
        int cx, cz; int32_t fx, fz;
        if (navNearestFree(q8(ex), q8(ez), 4, &cx, &cz)) { navCellCentre(cx, cz, &fx, &fz); ex = (float)fx / 256.0f; ez = (float)fz / 256.0f; }
    }
#endif

    if (eAtkT) {                                                             /* mid-swing: stand and face you */
        eyaw = angleOf(dxp, dzp);
        if (++eAtkT == THROW_RELEASE_FRAME) {
            float ady = tgY - ey; if (ady < 0) ady = -ady;
#ifndef SCRIPT_EFUZZ
            if (dist < ENEMY_REACH + 0.15f && ady < 0.9f) {
                if (tgGuest) netSendEventAt(&mpNet, EV_HURT, 1, q8(ex), q8(ez));      /* the other console applies the blow to its player */
                else hurtPlayer(ex, ez);
            }
#endif
        }
        if (eAtkT >= THROW_FRAMES) { eAtkT = 0; eatkCool = 40; }
    } else if (eAggro) {
        float ady = tgY - ey; if (ady < 0) ady = -ady;
        if (dist < ENEMY_REACH && ady < 0.9f && eatkCool == 0) { eAtkT = 1; eyaw = angleOf(dxp, dzp); }
        else if (dist > 0.62f) {
            float tx = tgX, tz = tgZ;                                          /* where to walk: straight at you ... */
#ifndef SCRIPT_EMUTANT
#ifndef SCRIPT_ENOPATH
            if (!navLos(q8(ex), q8(ez), q8(tgX), q8(tgZ))) {                   /* ... unless something is in the way */
                if (eSearching) {
                    int r = navStep(NAV_BUDGET);
                    if (r == 1) { eHavePath = 1; ePathI = 0; eSearching = 0; eLastExp = navExpanded(); }
                    else if (r == 2) { eHavePath = 0; eSearching = 0; eLastExp = navExpanded(); }
                }
                if (!eSearching && (eRepathT <= 0 || !eHavePath)) { enemyStartSearch(); eRepathT = ENEMY_REPATH; }
                eRepathT--;
                if (eHavePath) {
                    int n = navPathLen(), best = ePathI;
                    for (int k = ePathI; k < n && k <= ePathI + 10; k++) {   /* string-pull: the farthest path cell he can see */
                        int cx, cz; int32_t wx, wz;
                        navPathCell(k, &cx, &cz); navCellCentre(cx, cz, &wx, &wz);
                        if (navLos(q8(ex), q8(ez), wx, wz)) best = k;
                    }
                    ePathI = best;
                    int cx, cz; int32_t wx, wz;
                    navPathCell(ePathI, &cx, &cz); navCellCentre(cx, cz, &wx, &wz);
                    tx = (float)wx / 256.0f; tz = (float)wz / 256.0f;
                    float ax = tx - ex, az = tz - ez;
                    if (ePathI < n - 1 && ax * ax + az * az < 0.30f * 0.30f) ePathI++;   /* reached it: on to the next */
                }
            } else { eHavePath = 0; eRepathT = 0; }
#endif
#endif
            eDbgTX = tx; eDbgTZ = tz; eDbgMode = eHavePath ? 2 : (navLos(q8(ex), q8(ez), q8(tgX), q8(tgZ)) ? 1 : 3);
            float dx = tx - ex, dz = tz - ez, dl = fsqrt(dx * dx + dz * dz);
            if (dl > 0.001f) {
                int want = angleOf(dx, dz);
                int err = ((want - eyaw + 16384) & 32767) - 16384;
                eDbgErr = err; eDbgTurnOnly = 1;
                int step = err > ENEMY_TURN ? ENEMY_TURN : (err < -ENEMY_TURN ? -ENEMY_TURN : err);
                eyaw = (eyaw + step) & 32767;
                if ((err < 0 ? -err : err) < 8192) {                          /* roughly facing it: walk */
                    eDbgTurnOnly = 0;
                    float sp = dl < eSpeed ? dl : eSpeed;
                    moved = enemyMoveBy(dx / dl * sp, dz / dl * sp);
                }
            }
        } else eyaw = angleOf(dxp, dzp);
    }
    if (eatkCool) eatkCool--;
    /* if he has been trying to move and getting nowhere, throw the route away and plan again */
    if (++eStuckT >= 40) {
        float ax = ex - eAnchX, az = ez - eAnchZ;
        if (eAggro && !eAtkT && dist > 0.8f && ax * ax + az * az < 0.10f * 0.10f) { eHavePath = 0; eRepathT = 0; }
        eAnchX = ex; eAnchZ = ez; eStuckT = 0;
    }
    /* animation state */
    int target = moved > 0.0f ? 4096 : 0;
    if (eMove < target) { eMove += 600; if (eMove > target) eMove = target; }
    else if (eMove > target) { eMove -= 600; if (eMove < target) eMove = target; }
    if (moved > 0.0f) { eWalkPh += moved / SKEL_STRIDE_WORLD; eWalkPh -= (float)(int)eWalkPh; }
}

static void updateEnemy(void) {
    if (estate == 0) {
        enemyAlive();
    } else if (estate == 1) {
        eAtkT = 0;
        if (eMove > 0) eMove = eMove > 600 ? eMove - 600 : 0;
        if (--edieTimer <= 0) { estate = 2; erespawnT = 0; }
    } else if (estate == 2) {
        /* it comes back after a while, but not in your face: that is the coin source */
        if (++erespawnT > 900 && !anyoneNear(ENEMY_HOME_X, ENEMY_HOME_Z, 5.0f)) {
            estate = 0; ehp = ENEMY_HP; ex = ENEMY_HOME_X; ez = ENEMY_HOME_Z; eflash = 20; eatkCool = 60;
            eHavePath = 0; eSearching = 0; eAtkT = 0; eMove = 0; eRepathT = 0;
        }
    }
    if (eflash) eflash--;
}

/* ---- actions -----------------------------------------------------------------*/
/* the crate leaves the hand: from where the hand (and so the drawn crate) actually is,
   along the way the character faces */
static void releaseCrate(void) {
    float fx = (float)cosLerp(yawI) / 4096.0f;
    float fz = (float)sinLerp(yawI) / 4096.0f;
    held = 0; itemRest = 0;                 /* ix, iy, iz are already the hand-held position */
    dbgX0 = ix; dbgZ0 = iz; dbgRelFrame = frame; dbgStopFrame = 0;
    ivx = fx * 0.085f; ivz = fz * 0.085f; ivy = 0.055f;
    say("thrown", 50);
}

/* What would B do right now? The on-screen prompt and the action both ask this one
   function, so they can never disagree about the radius (a prompt that promises an
   action that then does nothing was an earlier bug). The nearest thing in range wins. */
enum { IT_NONE, IT_CRATE, IT_DOOR, IT_VILLAGER, IT_SHRINE, IT_SWORD, IT_PIECE, IT_MANTLE, IT_BIKE };
#define DOOR_REACH     1.5f      /* measured to a point just in front of the door */
#define VILLAGER_REACH 1.6f
static int nearMantle(void) { return inMeadow() && dist2(px, pz, MANTLE_X, MANTLE_Z) < MANTLE_REACH * MANTLE_REACH; }

static int interactTarget(void) {
    float best = 1e9f, d;
    int tgt = IT_NONE;
    if (riding) return IT_NONE;
    d = dist2(px, pz, ix, iz);
    if (itemHere() && d < INTERACT_R * INTERACT_R && d < best) { best = d; tgt = IT_CRATE; }
    if (swordState == 0 && swordScene == scene) {     /* the sword and the stone can be dropped in any scene */
        d = dist2(px, pz, swx, swz);
        if (d < INTERACT_R * INTERACT_R && d < best) { best = d; tgt = IT_SWORD; }
    }
    if (pieceState == 0 && pieceScene == scene) {
        d = dist2(px, pz, pcx, pcz);
        if (d < INTERACT_R * INTERACT_R && d < best) { best = d; tgt = IT_PIECE; }
    }
    if (bikeScene == scene) {                         /* the bike can be left anywhere */
        d = dist2(px, pz, bkx, bkz);
        if (d < BIKE_REACH * BIKE_REACH && d < best) { best = d; tgt = IT_BIKE; }
    }
    if (!inMeadow()) return tgt;                      /* the door, the villager, the shrine and the mantle are in the meadow */
    if (pieceState == 1 && nearMantle()) { d = dist2(px, pz, MANTLE_X, MANTLE_Z); if (d < best) { best = d; tgt = IT_MANTLE; } }
    if (doorState == 0 || doorState == 2) {          /* idle, so it can be used from either side */
        float d1 = dist2(px, pz, DOOR_X - 0.55f, 0.0f), d2 = dist2(px, pz, DOOR_X + 0.55f, 0.0f);
        d = d1 < d2 ? d1 : d2;
        if (d < DOOR_REACH * DOOR_REACH && d < best) { best = d; tgt = IT_DOOR; }
    }
    d = dist2(px, pz, vnx, vnz);
    if (d < VILLAGER_REACH * VILLAGER_REACH && d < best) { best = d; tgt = IT_VILLAGER; }
    d = dist2(px, pz, nx, nz);
    if (d < (INTERACT_R + 1.0f) * (INTERACT_R + 1.0f) && d < best) { best = d; tgt = IT_SHRINE; }
    return tgt;
}

/* put the sword down at your feet, standing the way it was found */
static void dropSword(void) {
    float fx = (float)cosLerp(yawI) / 4096.0f, fz = (float)sinLerp(yawI) / 4096.0f;
    swordState = 0; swordScene = scene; swordStuck = 0;
    swx = px + fx * 0.55f; swz = pz + fz * 0.55f;
    swy = py + 0.75f; svy = 0.0f;                    /* it leaves the hand at hand height and falls */
    say("sword down", 50);
}
static void dropPiece(void) {
    float fx = (float)cosLerp(yawI) / 4096.0f, fz = (float)sinLerp(yawI) / 4096.0f;
    pieceState = 0; pieceScene = scene;
    pcx = px + fx * 0.55f; pcz = pz + fz * 0.55f;
    pcy = groundAt(pcx, pcz, py) + PIECE_R;
    say("put the stone down", 60);
}
/* the rune stone goes into the mantle's socket: the door is unlocked for good and swings open */
static void setOnMantle(void) {
    if (pieceState != 1) { say("an empty socket in the stone", 80); return; }
    pieceState = 2; mantleDone = 1;
    if (!doorUnlocked) {
        doorUnlocked = 1;
        doorSign = (px < DOOR_X) ? 1 : -1;
        if (doorState == 2) doorState = 3;                  /* if it was open, let it swing shut and open again */
        else if (doorState == 0) { doorState = 1; doorEverOpened = 1; }
        say("the stone fits. the door swings open!", 150);
    } else say("the stone is already set", 60);
}

static void mountBike(void) {
    riding = 1; bikeScene = scene;
    px = bkx; pz = bkz; py = bky; vy = 0.0f; grounded = 1;
    yawI = faceTarget = bkyaw; bikeStop(&bp); bikeLean = 0; bikeSteer = 0;
    sprintLatch = 0; latchMoved = 0;
    say("up: go   X: boost   B: off", 130);
}

/* Get off to the side (the left first, then the right, behind, in front): the bike stays where it stopped. The player never
   ends up inside a solid; if all four spots are blocked, B does nothing. */
static void dismountBike(void) {
    if (!grounded) { say("land first", 40); return; }
    const float c = (float)cosLerp(yawI) / 4096.0f, sn = (float)sinLerp(yawI) / 4096.0f;
    const float cand[4][2] = { { sn * 0.95f, -c * 0.95f }, { -sn * 0.95f, c * 0.95f }, { -c * 1.4f, -sn * 1.4f }, { c * 1.4f, sn * 1.4f } };
    for (int i = 0; i < 4; i++) {
        float x = px + cand[i][0], z = pz + cand[i][1];
        if (hitAny(x, py, z)) continue;
        bkx = px; bkz = pz; bky = py; bkyaw = yawI; bikeScene = scene;
        riding = 0; bikeStop(&bp); bikeLean = 0; bikeSteer = 0;
        px = x; pz = z;
        faceTarget = yawI;
        return;
    }
    say("no room to get off", 60);
}

/* B. The chase has one verb — grab a dog — and the bike is how you get around, so B is also
   get on / get off. */
static void doUse(void) {
    if (riding) { dismountBike(); return; }
    if (dist2(px, pz, bkx, bkz) < BIKE_REACH * BIKE_REACH) { mountBike(); return; }
    say("nothing to pick up here", 50);
}

/* X plays the same swing as the throw; the hit is decided at the release frame, when the
   arm is passing through, using where you and the enemy are THEN. */
/* The enemy took a hit. Only the console that owns him (the host, or a single-player game) calls this. When it kills him
   both consoles drop the SAME coin burst: the position and a seed go over in EV_ENEMY_DIED, so no coin is ever "somewhere
   else" on the other screen. */
static void dropCoinsSeeded(int x8, int z8, int seed) {
    rngState = 0x2545F491u ^ ((u32)seed * 2654435761u);
    dropCoins((float)x8 / 256.0f, 0.6f, (float)z8 / 256.0f, 5);
}
static void enemyHurt(void) {
    ehp--; eflash = 14;
    if (ehp <= 0) {
        estate = 1; edieTimer = 50; everKilled = 1;
        int x8 = q8(ex), z8 = q8(ez), seed = rnd16() & 0xFF;
        dropCoinsSeeded(x8, z8, seed);
        if (mpOn) netSendEventAt(&mpNet, EV_ENEMY_DIED, seed, x8, z8);
        say("it falls apart. coins!", 100);
    }
    else say("hit!", 40);
}

static int isClient(void) { return mpOn && mpNet.role == NET_ROLE_CLIENT; }
static int enemyAway;                                        /* client: the host is out of the meadow, so the enemy is frozen */

/* ---- the arena's horde -----------------------------------------------------------------------------------------------------
   A walled hall (buildArena) with a ring of pillars, a dais and GR_MAX skeletons asleep where they stand. They are the meadow
   enemy's cousins: the same body, the same swing, the same red palette, but a lot cheaper to think about, because there are many:
     * no route finding. They walk straight at you, slide along what is in the way and, if that fails, sidestep (the hall is open
       ground and free-standing pillars; nothing is a maze). One float square-root and one angle per awake skeleton per frame.
     * asleep until you come within GR_AGGRO; waking one wakes the others standing within GR_PACK of it (they come as a pack);
       they lose interest beyond GR_LEASH and stand where they are.
     * slower than you walk, so you can run; two hits (the sword: one, and it sweeps all in front of you); a bike at speed runs
       them over.
     * 2048 polygons cannot hold 14 skeletons: the GR_FULL nearest on screen are the full model, the rest a two-block husk.
   Single-player rules only: in a link game each console runs its own horde (the other player is drawn, but nothing here is sent). */
#define GR_MAX     14
#define GR_HP      2
#define GR_R       0.28f
#define GR_H       1.4f
#define GR_SPEED   0.0155f      /* 0.93 units/s; you walk at 1.8, sprint at 3.0 */
#define GR_AGGRO   6.0f
#ifdef SCRIPT_GR_ALLAWAKE
#define GR_LEASH   99.0f           /* test: all of them come, from anywhere */
#else
#define GR_LEASH   13.0f
#endif
#define GR_PACK    3.4f
#define GR_REACH   1.0f
#define GR_TURN    650
#ifndef GR_FULL
#define GR_FULL    5                      /* the nearest on screen are drawn as the full skeleton. A full one costs ~2.2 ms and ~265 polygons; measured with all 14 awake:
                                             5 walking = 15.5 ms worst / 1654 polys, 4 = 13.7 ms / 1377. Chosen: 5 (the 16.7 ms frame is the hard limit) */
#endif
#ifndef GR_FULL_RIDE
#define GR_FULL_RIDE 4                    /* the bike costs ~500 polygons and some ms: riding with 5 full = 17.0 ms / 1912 polys (too much), 4 = 15.1 ms / 1635, 3 = 13.4 ms / 1366. Chosen: 4 */
#endif
typedef struct { float x, z, hx, hz; int yaw, hp, state, flash, atkT, atkCool, dieT, move, idleOff, side, full; float ph; } Grunt;   /* state: 0 asleep, 1 after you, 2 falling, 3 gone */
static Grunt gr[GR_MAX];
static int ngr, grAlive, grBuilt;
static int grStuck, grNear, grMeanD, grSwings, grLastNh, grLastD;                                  /* HUD / tests: awake and going nowhere; within 3 units; mean distance x10 */
static const float gruntHome[GR_MAX][2] = {
    {-11.0f, -5.0f}, {-9.8f, -7.4f}, {-12.0f, -8.2f},         /* the west corner */
    { 11.0f, -5.0f}, { 9.8f, -7.4f}, { 12.0f, -8.2f},         /* the east corner */
    { 0.0f, -11.5f}, {-2.6f, -12.3f}, { 2.6f, -12.3f}, { 0.0f, -8.6f},   /* the far end, behind the dais */
    {-4.8f,  0.0f}, { 4.8f,  0.0f},                           /* either side of the dais */
    {-9.0f,  8.0f}, { 9.0f,  8.0f}                            /* the flanks, nearer you */
};

/* would a skeleton's body at (x, z) be inside a solid? (integer: the arena has ~25 boxes, this runs a few times per awake skeleton per frame) */
static int gruntHits(float x, float z) {
    const s32 X = q8(x), Z = q8(z), R = q8(GR_R), STEP = q8(STEP_UP), H = q8(GR_H);
    for (int i = 0; i < nbox; i++) {
        const BoxFx *f = &bfx[i];
        if (f->top <= STEP || f->bot >= H) continue;                     /* a floor slab, or something overhead */
        if (X + R > f->cx - f->hw && X - R < f->cx + f->hw && Z + R > f->cz - f->hd && Z - R < f->cz + f->hd) return 1;
    }
    return 0;
}
/* straight, else slide along the wall, else turn 45 then 90 degrees to whichever side it last chose; 1 if it moved */
static int gruntMove(Grunt *g, float dx, float dz) {
    if (!gruntHits(g->x + dx, g->z + dz)) { g->x += dx; g->z += dz; return 1; }
    if (dx != 0.0f && !gruntHits(g->x + dx, g->z)) { g->x += dx; return 1; }
    if (dz != 0.0f && !gruntHits(g->x, g->z + dz)) { g->z += dz; return 1; }
    for (int k = 0; k < 2; k++) {
        const float c = k ? 0.0f : 0.7071f, sn = (k ? 1.0f : 0.7071f) * (float)g->side;
        const float rx = c * dx - sn * dz, rz = sn * dx + c * dz;
        if (!gruntHits(g->x + rx, g->z + rz)) { g->x += rx; g->z += rz; return 1; }
    }
    g->side = -g->side;
    return 0;
}

static void gruntsClear(int all) {
    for (int i = 0; i < ngr; i++) {
        Grunt *g = &gr[i];
        if (!all && g->state == 3) continue;
        g->x = g->hx; g->z = g->hz; g->hp = GR_HP; g->state = 0; g->flash = 0; g->atkT = 0; g->atkCool = 30; g->dieT = 0; g->move = 0;
        g->yaw = 24576 - 3000 + (i * 1237) % 6000;                       /* each asleep facing roughly toward the entrance's side, not in step */
        g->idleOff = (i * 13) & 63; g->side = (i & 1) ? 1 : -1; g->ph = 0.0f; g->full = 0;
#ifdef SCRIPT_GR_ALLAWAKE
        g->state = 1;
#endif
    }
}
static void gruntsPlayerDied(void) { gruntsClear(0); }
static void gruntsEnter(void) {                                          /* the arena was loaded: a new horde, or what is left of the old one */
    ngr = GR_MAX;
    if (!grBuilt) { for (int i = 0; i < GR_MAX; i++) { gr[i].hx = gruntHome[i][0]; gr[i].hz = gruntHome[i][1]; } grBuilt = 1; gruntsClear(1); }
    else gruntsClear(grAlive == 0);                                      /* all beaten last time: they come back; otherwise the living go home to sleep */
    grAlive = 0; for (int i = 0; i < ngr; i++) if (gr[i].state != 3) grAlive++;
}
static void gruntsWake(const Grunt *src) {
    for (int i = 0; i < ngr; i++) {
        Grunt *g = &gr[i];
        if (g->state == 0 && dist2(g->x, g->z, src->x, src->z) < GR_PACK * GR_PACK) { g->state = 1; g->atkCool = 40; }
    }
}
static void gruntHurt(Grunt *g, int dmg, float fromX, float fromZ) {
    g->hp -= dmg; g->flash = 14;
    if (g->state == 0) { g->state = 1; gruntsWake(g); }
    float dx = g->x - fromX, dz = g->z - fromZ, d = fsqrt(dx * dx + dz * dz);
    if (d > 0.001f) gruntMove(g, dx / d * 0.30f, dz / d * 0.30f);        /* a shove back */
    if (g->hp <= 0) {
        g->state = 2; g->dieT = 50; g->atkT = 0; grAlive--;
        dropCoins(g->x, 0.6f, g->z, 2);
        if (grAlive == 0) {
            dropCoins(0.0f, 1.6f, 0.0f, 12);
            say("the hall falls silent. coins!", 160);
        } else { char t[40]; snprintf(t, sizeof t, "%d left", grAlive); say(t, 50); }
    } else say("hit!", 30);
}

static void gruntsUpdate(void) {
    if (!ngr) return;
    int gx8[GR_MAX], gz8[GR_MAX], awake[GR_MAX], na = 0;
    int stuck = 0, near = 0, sumd = 0;
    const float ady = py < 0.0f ? -py : py;                              /* they are all on the floor; the player may be up a pillar */
    for (int i = 0; i < ngr; i++) {
        Grunt *g = &gr[i];
        if (g->state == 3) continue;
        if (g->flash) g->flash--;
        if (g->atkCool) g->atkCool--;
        if (g->state == 2) {                                             /* falling apart */
            if (g->move > 0) g->move = g->move > 600 ? g->move - 600 : 0;
            if (--g->dieT <= 0) g->state = 3;
            continue;
        }
        float dx = px - g->x, dz = pz - g->z, d2 = dx * dx + dz * dz;
        if (g->state == 0) {                                             /* asleep: nothing but the distance check */
            if (d2 < GR_AGGRO * GR_AGGRO) { g->state = 1; gruntsWake(g); say("they wake...", 70); }
            else { if (g->move > 0) g->move = g->move > 600 ? g->move - 600 : 0; continue; }
        } else if (d2 > GR_LEASH * GR_LEASH) { g->state = 0; g->atkT = 0; continue; }
        const float dist = fsqrt(d2);
        int moved = 0;
        if (riding && bp.spd > 0.06f && dist < 0.95f && ady < 0.8f) {    /* run over */
            gruntHurt(g, 2, px - dx * 2.0f, pz - dz * 2.0f);
            bp.spd *= 0.92f;
            if (g->state != 1) continue;
        }
        if (g->atkT) {                                                   /* mid-swing: stand and face you */
            g->yaw = angleOf(dx, dz);
            if (++g->atkT == THROW_RELEASE_FRAME && dist < GR_REACH + 0.15f && ady < 0.9f) hurtPlayer(g->x, g->z);
            if (g->atkT >= THROW_FRAMES) { g->atkT = 0; g->atkCool = 70; }
        } else if (dist < GR_REACH && ady < 0.9f && g->atkCool == 0) {
            g->atkT = 1; g->yaw = angleOf(dx, dz);
        } else if (dist > 0.62f) {
            const int want = angleOf(dx, dz), err = ((want - g->yaw + 16384) & 32767) - 16384;
            g->yaw = (g->yaw + (err > GR_TURN ? GR_TURN : err < -GR_TURN ? -GR_TURN : err)) & 32767;
            if ((err < 0 ? -err : err) < 8192) {
                const float sp = dist < GR_SPEED ? dist : GR_SPEED;
                moved = gruntMove(g, dx / dist * sp, dz / dist * sp);
            }
        } else g->yaw = angleOf(dx, dz);
        if (!moved && !g->atkT && dist > 1.5f) stuck++;
        if (dist < 3.0f) near++;
        sumd += (int)(dist * 10.0f);
        const int target = moved ? 4096 : 0;
        if (g->move < target) { g->move += 600; if (g->move > target) g->move = target; }
        else if (g->move > target) { g->move -= 600; if (g->move < target) g->move = target; }
        if (moved) { g->ph += GR_SPEED / SKEL_STRIDE_WORLD; g->ph -= (float)(int)g->ph; }
        gx8[na] = q8(g->x); gz8[na] = q8(g->z); awake[na++] = i;
    }
    grStuck = stuck; grNear = near; grMeanD = na ? sumd / na : 0;
    /* the pack keeps its elbows to itself: awake skeletons closer than 0.55 push each other apart (integers; 0.55 = 141 in 1/256) */
    for (int a = 0; a < na; a++)
        for (int b = a + 1; b < na; b++) {
            const s32 dx = gx8[a] - gx8[b], dz = gz8[a] - gz8[b];
            if (dx > 141 || dx < -141 || dz > 141 || dz < -141) continue;
            if (dx * dx + dz * dz >= 141 * 141) continue;
            Grunt *ga = &gr[awake[a]], *gb = &gr[awake[b]];
            float sx = (float)dx / 256.0f, sz = (float)dz / 256.0f, d = fsqrt(sx * sx + sz * sz);
            if (d < 0.01f) { sx = 0.01f; sz = 0.0f; d = 0.01f; }
            const float k = (0.55f - d) * 0.5f / d;
            gruntMove(ga, sx * k, sz * k); gruntMove(gb, -sx * k, -sz * k);
        }
}

/* The player's swing in the arena (the same rules as the meadow's single enemy): the blade sweeps everything in front of you and
   kills it, a fist hits the nearest one. */
static void gruntsAttack(void) {
    const float reach = attackIsSword ? 1.75f : 1.3f;
    const float fx = (float)cosLerp(yawI) / 4096.0f, fz = (float)sinLerp(yawI) / 4096.0f;
    int best = -1, anyNear = 0; float bd = 1e9f;
    int hit[GR_MAX], nh = 0;
    for (int i = 0; i < ngr; i++) {
        const Grunt *g = &gr[i];
        if (g->state >= 2) continue;
        const float ady = py < 0.0f ? -py : py, d2 = dist2(px, pz, g->x, g->z);
        if (d2 >= reach * reach || ady >= 1.2f) continue;
        anyNear = 1;
        float dx = g->x - px, dz = g->z - pz, m = dx < 0 ? -dx : dx;
        if ((dz < 0 ? -dz : dz) > m) m = dz < 0 ? -dz : dz;
        if (m > 0.001f) { dx /= m; dz /= m; }
        if (dx * fx + dz * fz > (attackIsSword ? -0.05f : 0.15f)) { hit[nh++] = i; if (d2 < bd) { bd = d2; best = i; } }
    }
    grSwings++; grLastNh = nh; grLastD = (int)(bd * 100.0f);
    if (!nh) { say(anyNear ? "you swing at air" : "nothing to fight", 40); return; }
    if (attackIsSword) { for (int k = 0; k < nh; k++) { gr[hit[k]].hp = 1; gruntHurt(&gr[hit[k]], 1, px, pz); } }
    else gruntHurt(&gr[best], 1, px, pz);
}

static void resolveAttack(void) {
    if (scene == SC_ARENA) { attackPending = 0; gruntsAttack(); return; }          /* the horde */
    if (!inMeadow()) { attackPending = 0; return; }           /* the only enemy lives in the meadow */
    if (estate != 0) { say("nothing to fight", 50); return; }
    float ady = py - ey; if (ady < 0) ady = -ady;
    float reach = attackIsSword ? 1.75f : 1.3f;                /* the blade is longer than the arm */
    if (dist2(px, pz, ex, ez) < reach * reach && ady < 1.2f) {
        float fx = (float)cosLerp(yawI) / 4096.0f;
        float fz = (float)sinLerp(yawI) / 4096.0f;
        float dx = ex - px, dz = ez - pz;
        float m = (dx < 0 ? -dx : dx);
        if ((dz < 0 ? -dz : dz) > m) m = (dz < 0 ? -dz : dz);
        if (m > 0.001f) { dx /= m; dz /= m; }
        if (dx * fx + dz * fz > (attackIsSword ? -0.05f : 0.15f)) {     /* a sword sweeps wide */
            if (!isClient()) { if (attackIsSword) ehp = 1; enemyHurt(); }   /* the blade cuts him down in one */
            else if (enemyAway) say("he sleeps: the host is away", 60);
            else { eflash = 14; say("hit!", 40); netSendEventAt(&mpNet, EV_HIT_ENEMY, 1, q8(px), q8(pz)); }   /* the host owns him: ask */
        } else say("you swing at air", 40);
    } else say("nothing to fight", 40);
}

static void doAttack(void) {
    if (riding || pa.throwing) return;                /* a swing or throw is already under way */
    animStartSwing(&pa); attackPending = 1; attackIsSword = (swordState == 1);
}

/* ---- drawing -----------------------------------------------------------------*/
/* Which faces are drawn: bit 0 top, 1 +z, 2 +x, 3 -z, 4 -x, 5 bottom. Everything uses all six
   except world boxes, which pass the faces that point toward the eye (see boxFaces). */
static int boxFaceMask = 0x3F;
static void drawBox(const Box *b) {
    static const s16 V[8][3] = {                   /* a unit box in 4.12: +-0.5 = +-2048 */
        {-2048,-2048, 2048},{ 2048,-2048, 2048},{ 2048,-2048,-2048},{-2048,-2048,-2048},
        {-2048, 2048, 2048},{ 2048, 2048, 2048},{ 2048, 2048,-2048},{-2048, 2048,-2048}
    };
    static const u8 F[6][4] = {
        {4,5,6,7},{0,1,5,4},{1,2,6,5},{2,3,7,6},{3,0,4,7},{0,3,2,1}
    };
    static const int shade[6] = {255, 215, 180, 145, 115, 95};

    glPushMatrix();
    glTranslatef(b->cx, b->topY - b->h * 0.5f, b->cz);
    glScalef(b->w, b->h, b->d);
    for (int f = 0; f < 6; f++) {
        if (!(boxFaceMask & (1 << f))) continue;
        glColor3b((u8)((b->r * shade[f]) >> 8),
                  (u8)((b->g * shade[f]) >> 8),
                  (u8)((b->b * shade[f]) >> 8));
        glBegin(GL_QUAD);
        for (int v = 0; v < 4; v++) {
            const s16 *p = V[F[f][v]];
            glVertex3v16(p[0], p[1], p[2]);
        }
        glEnd();
    }
    glPopMatrix(1);
}

/* a box with its base at y0, in the current matrix (the sword's parts, the stone) */
static void boxPart(float x, float y0, float z, float w, float h, float d, u8 R, u8 G, u8 B) {
    Box q = { x, z, w, d, y0 + h, h, R, G, B, 0 };
    drawBox(&q);
}

/* ---- the puppy chase -------------------------------------------------------------------------
   Part one of the gift game. Three dogs bolt across the park, Alice rides after them, B scoops one
   up and it trots along behind the bike. source/chase.c holds the behaviour (plain C, so it can be
   tested on a PC); this is the world glue and the drawing. */
#define PUP_R      0.26f
#define PUP_H      0.55f
#define PUP_REACH  1.60f        /* B works this close to a dog, and the prompt uses the same number */
#define PUP_MEADOW_X0 (-24.5f)
#define PUP_MEADOW_X1 (  4.5f)
#define PUP_MEADOW_Z0 (-16.5f)
#define PUP_MEADOW_Z1 ( 16.5f)
static int chaseCaughtCount;

/* A dog is small: only something taller than a step stops it. It does NOT use the near list —
   buildNear() holds the solids around the PLAYER, and the dogs are anywhere in the meadow. */
static int pupSolid(float x, float y, float z) {
    for (int i = 0; i < NBOX; i++) {
        const Box *b = &boxes[i];
        if (b->flags & BF_HIDDEN) continue;
        if (b->topY - y <= STEP_UP) continue;                    /* it steps over it */
        if (x + PUP_R > b->cx - b->w * 0.5f && x - PUP_R < b->cx + b->w * 0.5f &&
            z + PUP_R > b->cz - b->d * 0.5f && z - PUP_R < b->cz + b->d * 0.5f &&
            y + PUP_H > b->topY - b->h + EPS) return 1;
    }
    return 0;
}

static void chaseBegin(void) {
    chaseBind(pupSolid, groundAt);
    chaseSetBounds(PUP_MEADOW_X0, PUP_MEADOW_X1, PUP_MEADOW_Z0, PUP_MEADOW_Z1);
    chaseInit();
    chaseCaughtCount = 0;
}

static void chaseUpdate(void) {
    const float fx = (float)cosLerp(yawI) / 4096.0f, fz = (float)sinLerp(yawI) / 4096.0f;
    chaseStep(px, pz, py, fx, fz, riding);
    /* ride close and the dog hops on by itself. It was a B press, but the DS touch screen is
       single-touch: you cannot hold the throttle and press a button at the same time, and that is
       how the game is played in a browser. Riding up to it IS the verb. */
    chaseTryCatch();
    chaseCaughtCount = chaseCaught();
}

/* B: the nearest free dog in reach is caught and starts following. Returns 1 if one was. */
static int chaseTryCatch(void) {
    static const char *name[CH_NPUP] = { "Luna", "Daisy", "Dougal" };
    int i = chaseCatchNear(px, pz, PUP_REACH);
    if (i < 0) return 0;
    chaseCaughtCount = chaseCaught();
    char t[40];
    if (chaseDone()) snprintf(t, sizeof t, "all three safe!");
    else             snprintf(t, sizeof t, "got %s!  %d of 3", name[i], chaseCaughtCount);
    say(t, 130);
    return 1;
}

/* A dog out of boxes: body, head, snout, ears, four legs, tail. Luna is a big dark kelpie mix,
   the spaniels are small and golden. Local space is +z forward, the same as the characters. */
static void drawPup(ChPup *p) {
    static const float S[3][5] = {                 /* legH, bodyH, bodyW, bodyL, head */
        { 0.30f, 0.26f, 0.30f, 0.74f, 0.24f },     /* Luna */
        { 0.17f, 0.16f, 0.18f, 0.44f, 0.15f },     /* Daisy */
        { 0.17f, 0.16f, 0.18f, 0.44f, 0.15f }      /* Dougal */
    };
    static const u8 C[3][3] = { { 44, 38, 36 }, { 214, 172, 104 }, { 196, 146, 88 } };
    const int k = (p->kind < 0) ? 0 : (p->kind > 2 ? 2 : p->kind);
    const float legH = S[k][0], bodyH = S[k][1], bodyW = S[k][2], bodyL = S[k][3], hd = S[k][4];
    const u8 r = C[k][0], g = C[k][1], b = C[k][2];
    const float hop = (p->state == 0 && (p->vx || p->vz)) ? ((p->hop & 2) ? 0.035f : 0.0f) : 0.0f;

    if (p->vx * p->vx + p->vz * p->vz > 1e-9f) p->yaw = angleOf(p->vx, p->vz);

    boxFaceMask = 0x3F;
    glPushMatrix();
    glTranslatef(p->x, p->y + hop, p->z);
    glRotateYi((8192 - p->yaw) & 32767);
    for (int s = 0; s < 4; s++) {
        const float lx = (s & 1) ? bodyW * 0.34f : -bodyW * 0.34f;
        const float lz = (s & 2) ? bodyL * 0.30f : -bodyL * 0.30f;
        boxPart(lx, 0.0f, lz, bodyW * 0.26f, legH, bodyW * 0.26f, r, g, b);
    }
    boxPart(0.0f, legH, 0.0f, bodyW, bodyH, bodyL, r, g, b);                                     /* body */
    boxPart(0.0f, legH + bodyH * 0.55f, bodyL * 0.46f, hd, hd, hd, r, g, b);                     /* head */
    boxPart(0.0f, legH + bodyH * 0.38f, bodyL * 0.62f, hd * 0.62f, hd * 0.50f, hd * 0.70f,      /* snout */
            (u8)(r + 22), (u8)(g + 18), (u8)(b + 14));
    boxPart(-hd * 0.54f, legH + bodyH * 0.72f, bodyL * 0.44f, hd * 0.28f, hd * 0.55f, hd * 0.40f, r, g, b);   /* ears */
    boxPart( hd * 0.54f, legH + bodyH * 0.72f, bodyL * 0.44f, hd * 0.28f, hd * 0.55f, hd * 0.40f, r, g, b);
    boxPart(0.0f, legH + bodyH * 0.55f, -bodyL * 0.52f, bodyW * 0.16f, bodyW * 0.16f, bodyL * 0.28f, r, g, b); /* tail */
    glPopMatrix(1);
}

/* One of the others, alongside for the intro. A 300-triangle bike and a five-block rider: at the
   distance this is ever seen, the real 390-triangle mesh is not worth the polygons. */
static void drawHelper(const ChHelper *h) {
    boxFaceMask = 0x3F;
    glPushMatrix();
    glTranslatef(h->x, h->y, h->z);
    glRotateYi((8192 - angleOf(h->hx, h->hz)) & 32767);
    bikeDraw(BIKE_LO);
    boxPart(0.0f, 0.52f, 0.04f, 0.26f, 0.34f, 0.22f,  72, 86, 132);      /* torso */
    boxPart(0.0f, 0.86f, 0.04f, 0.20f, 0.20f, 0.20f, 208, 170, 138);      /* head */
    boxPart(-0.10f, 0.24f, 0.14f, 0.10f, 0.30f, 0.12f, 46, 52, 90);       /* legs, knees forward */
    boxPart( 0.10f, 0.24f, 0.14f, 0.10f, 0.30f, 0.12f, 46, 52, 90);
    boxPart(-0.19f, 0.58f, 0.22f, 0.09f, 0.09f, 0.26f, 72, 86, 132);      /* arms to the bars */
    boxPart( 0.19f, 0.58f, 0.22f, 0.09f, 0.09f, 0.26f, 72, 86, 132);
    glPopMatrix(1);
}

/* the sword: the middle of the grip at the origin, the blade along +y, in world units */
static void drawSwordMesh(void) {
    boxPart(0.0f, -0.16f, 0.0f, 0.10f, 0.06f, 0.10f, 198, 166,  66);   /* pommel */
    boxPart(0.0f, -0.10f, 0.0f, 0.06f, 0.22f, 0.06f,  92,  62,  40);   /* grip */
    boxPart(0.0f,  0.12f, 0.0f, 0.34f, 0.05f, 0.09f, 186, 156,  74);   /* guard */
    boxPart(0.0f,  0.17f, 0.0f, 0.10f, 0.58f, 0.03f, 222, 228, 236);   /* blade */
    boxPart(0.0f,  0.75f, 0.0f, 0.06f, 0.08f, 0.03f, 236, 242, 248);   /* point */
}

/* The sword where it is: planted point-down (as it is found) or lying flat where it fell. The mesh runs from the pommel
   (local -0.16) to the point (local +0.83), so the planted pose flips it over and lifts it by 0.73 to bury the point. */
#define SWORD_PLANT 0.73f
#define SWORD_REST  0.06f
static void drawSwordWorld(void) {
    glPushMatrix();
    if (swordStuck) {
        float g = groundAt(swx, swz, 99.0f);
        if (g < -90.0f) g = 0.0f;
        glTranslatef(swx, g + SWORD_PLANT, swz);
        glRotateYi(6000);
        glRotateXi(16384);                 /* the blade points down */
    } else {
        glTranslatef(swx, swy, swz);
        glRotateYi(6000);
        glRotateXi(8192);                  /* 90 degrees: the blade lies along the ground */
        glRotateZi(700);
    }
    drawSwordMesh();
    glPopMatrix(1);
}

/* gravity for the dropped sword: the same pull and bounce as the crate */
static void updateSword(void) {
    if (swordState != 0 || swordStuck) return;
    float g = groundAt(swx, swz, swy + 0.30f);
    if (g < -90.0f) g = 0.0f;
    if (swy <= g + SWORD_REST && svy <= 0.0f) { swy = g + SWORD_REST; svy = 0.0f; return; }
    svy -= GRAVITY * 1.2f;
    swy += svy;
    if (swy <= g + SWORD_REST) {
        swy = g + SWORD_REST;
        svy = (svy < -0.02f) ? -svy * 0.35f : 0.0f;
    }
}

/* the rune stone: a tilted crystal that turns where it lies */
static void drawCrystal(float x, float y, float z, int spin) {
    glPushMatrix();
    glTranslatef(x, y, z);
    glRotateYi(spin);
    glRotateZi(8000);
    glRotateXi(3600);
    boxPart(0.0f, -0.17f, 0.0f, 0.30f, 0.34f, 0.30f, 150, 222, 255);
    glRotateZi(16000);
    boxPart(0.0f, -0.09f, 0.0f, 0.17f, 0.18f, 0.17f, 248, 252, 255);   /* a bright core */
    glPopMatrix(1);
}

/* once the stone is set: the crystal on the mantle and a pale shaft of light above it */
static void drawMantleLight(void) {
    if (!mantleDone) return;
    float bob = 0.02f * (float)((frame >> 2) & 7);
    drawCrystal(MANTLE_X, MANTLE_TOP + 0.22f + bob, MANTLE_Z, frame * 160);
    boxPart(MANTLE_X, MANTLE_TOP + 0.02f, MANTLE_Z, 0.30f, 0.04f, 0.30f, 226, 244, 255);
    boxPart(MANTLE_X, MANTLE_TOP + 0.44f, MANTLE_Z, 0.14f, 0.50f, 0.14f, 176, 216, 240);
}

static void drawCharacter(float x, float y, float z, int yaw, const SkelMix *mix,
                          int tr, int tg, int tb) {
    glPushMatrix();
    glTranslatef(x, y, z);
    /* glRotateYi takes libnds units (32768 = 360 deg). glRotateY takes
       DEGREES as a float — passing it libnds units spun the model 91x too far
       (the "character spins" bug). glRotateYi(t) maps local +Z to
       (sin t, cos t); the game's facing vector is (cos yaw, sin yaw), so
       t = 8192 - yaw. */
    glRotateYi((8192 - yaw) & 32767);
    glScalef(SKEL_SCALE, SKEL_SCALE, SKEL_SCALE);
    skelDrawMix(mix, tr, tg, tb);

    if (held) {
        /* a child of the hand: same matrix stack, same lerp, same blend as the
           mesh, so it cannot lag. The offset hangs it from the fingers; it is
           expressed in the hand's own axes (frame-0 model-down = (-0.96,-0.28,0)). */
        m4x3 hm;
        skelHandMix(mix, &hm);
        glPushMatrix();
        glMultMatrix4x3(&hm);
        glTranslatef(HELD_OFF_X, HELD_OFF_Y, HELD_OFF_Z);
        glScalef(0.32f / SKEL_SCALE, 0.32f / SKEL_SCALE, 0.32f / SKEL_SCALE);
        Box cb = {0, 0, 1, 1, 0.5f, 1.0f, 226, 196, 96};
        drawBox(&cb);
        glPopMatrix(1);
    }
    if (pieceState == 1) {
        /* the rune stone, carried: a child of the same hand, so it swings with the walk */
        m4x3 hm;
        skelHandMix(mix, &hm);
        glPushMatrix();
        glMultMatrix4x3(&hm);
        glTranslatef(HELD_OFF_X, HELD_OFF_Y + 0.06f, HELD_OFF_Z);
        glScalef(1.0f / SKEL_SCALE, 1.0f / SKEL_SCALE, 1.0f / SKEL_SCALE);
        drawCrystal(0.0f, 0.0f, 0.0f, 0);
        glPopMatrix(1);
    }
    if (swordState == 1) {
        /* the sword is a child of the same hand: it follows every frame of the walk, and the swing */
        m4x3 hm;
        skelHandMix(mix, &hm);
        glPushMatrix();
        glMultMatrix4x3(&hm);
        glTranslatef(HELD_OFF_X, HELD_OFF_Y + 0.02f, HELD_OFF_Z);
#ifndef SWORD_HAND_RX
#define SWORD_HAND_RX (-2500)                   /* the blade hangs along the arm, tip toward the ground; the swing lifts it */
#endif
        glRotateXi(SWORD_HAND_RX);
        glScalef(1.0f / SKEL_SCALE, 1.0f / SKEL_SCALE, 1.0f / SKEL_SCALE);
        drawSwordMesh();
        glPopMatrix(1);
    }
    glPopMatrix(1);
}

/* the enemy placeholder: a floating dark shard with a burning eye. Keeps every
   behaviour (chases, hits, dies in three) but costs ~24 triangles instead of
   1,900 — two copies of the character halved the frame rate. */
static void drawEnemy(void) {
    if (estate == 2) return;
#ifdef SCRIPT_FORCE_EATK
    eAtkT = SCRIPT_FORCE_EATK;
#endif
    SkelMix m; m.n = 0;
    int wMove = eMove, wIdle = 4096 - eMove;
    if (wMove) skelClipPose(&m.p[m.n++], SKEL_CLIP_WALK, eWalkPh, wMove);
    if (wIdle) skelClipPose(&m.p[m.n++], SKEL_CLIP_IDLE, (float)((frame + eIdleOff) & 63) / 64.0f, wIdle);
    SkelPose tp; const SkelPose *op = NULL; int ow = 0;
    if (eAtkT) {                                                   /* the swing: the same throw clip the player attacks with */
        ow = eAtkT >= THROW_RAMP ? 4096 : (eAtkT * 4096) / THROW_RAMP;
        skelClipPose(&tp, SKEL_CLIP_THROW, (float)eAtkT / (float)THROW_FRAMES, 4096);
        op = &tp;
    }
    int tr = 256, tg = 256, tb = 256;
    if (eflash) { tr = 520; tg = 380; tb = 380; }                  /* a hit flash: brighter */
    glPushMatrix();
    glTranslatef(ex, ey, ez);
    glRotateYi((8192 - eyaw) & 32767);
    if (estate == 1) {                                             /* dying: topple backwards, then lie there */
        int t = 50 - edieTimer; if (t > 22) t = 22;
        glRotateXi(-(t * 15000) / 22);
    }
    glScalef(SKEL_SCALE, SKEL_SCALE, SKEL_SCALE);
    skelDrawEnemy(&m, tr, tg, tb, op, skelClips[SKEL_CLIP_THROWREF].first, ow);
    glPopMatrix(1);
}

/* ---- drawing the horde: the GR_FULL nearest are the real skeleton (a body with its walk / idle / swing, the same call the meadow enemy
   uses), the rest a husk of two blocks. `full` is sticky (a rank-5 skeleton does not flip to a husk the moment a rank-6 one is
   a hair nearer), and the cut-off also depends on distance: past 11 units everyone is a husk anyway. ---- */
static int inView(float x, float z, float r);
static void drawGruntFull(const Grunt *g) {
    SkelMix m; m.n = 0;
    const int wMove = g->move, wIdle = 4096 - g->move;
    if (wMove) skelClipPose(&m.p[m.n++], SKEL_CLIP_WALK, g->ph, wMove);
    if (wIdle) skelClipPose(&m.p[m.n++], SKEL_CLIP_IDLE, (float)((frame + g->idleOff) & 63) / 64.0f, wIdle);
    SkelPose tp; const SkelPose *op = NULL; int ow = 0;
    if (g->atkT) {
        ow = g->atkT >= THROW_RAMP ? 4096 : (g->atkT * 4096) / THROW_RAMP;
        skelClipPose(&tp, SKEL_CLIP_THROW, (float)g->atkT / (float)THROW_FRAMES, 4096);
        op = &tp;
    }
    int tr = 256, tg = 256, tb = 256;
    if (g->flash) { tr = 520; tg = 380; tb = 380; }
    glPushMatrix();
    glTranslatef(g->x, 0.0f, g->z);
    glRotateYi((8192 - g->yaw) & 32767);
    if (g->state == 2) { int t = 50 - g->dieT; if (t > 22) t = 22; glRotateXi(-(t * 15000) / 22); }
    glScalef(SKEL_SCALE, SKEL_SCALE, SKEL_SCALE);
    skelDrawEnemy(&m, tr, tg, tb, op, skelClips[SKEL_CLIP_THROWREF].first, ow);
    glPopMatrix(1);
}
static void drawGruntHusk(const Grunt *g) {
    /* five blocks: two legs that swing while it walks, a torso, a head. Boxes are not rotated, so it is a stick figure facing nobody; at the
       distances it is used for, that reads as "a skeleton, coming". */
    const u8 r = g->flash ? 230 : 160;
    const float sw = g->move ? (float)sinLerp((int)(g->ph * 32768.0f) & 32767) / 4096.0f * 0.12f : 0.0f;
    Box lleg = { g->x - 0.09f, g->z + sw, 0.12f, 0.12f, 0.58f, 0.58f, 120, 24, 30, 0 };
    Box rleg = { g->x + 0.09f, g->z - sw, 0.12f, 0.12f, 0.58f, 0.58f, 120, 24, 30, 0 };
    Box body = { g->x, g->z, 0.42f, 0.24f, 1.12f, 0.54f, r, 34, 38, 0 };
    Box head = { g->x, g->z, 0.26f, 0.26f, 1.44f, 0.30f, 214, 206, 190, 0 };
    if (g->state == 2) {                                                 /* down: one flat heap */
        body = (Box){ g->x, g->z, 0.8f, 0.4f, 0.30f, 0.30f, r, 34, 38, 0 };
        head.cx += 0.5f; head.topY = 0.26f; lleg.topY = rleg.topY = 0.12f; lleg.h = rleg.h = 0.12f; lleg.w = rleg.w = 0.5f;
    }
    drawBox(&lleg); drawBox(&rleg); drawBox(&body); drawBox(&head);
}
static int grDrawFull, grDrawHusk;                                       /* what the last frame drew (HUD, tests) */
static void drawGrunts(void) {
    int cand[GR_MAX], nc = 0;
    float dd[GR_MAX];
    for (int i = 0; i < ngr; i++) {
        const Grunt *g = &gr[i];
        if (g->state == 3 || !inView(g->x, g->z, 0.7f)) continue;
        cand[nc] = i; dd[nc++] = dist2(px, pz, g->x, g->z);
    }
    for (int a = 0; a < nc; a++) {                                       /* nearest first (n <= 14) */
        for (int b = a + 1; b < nc; b++) if (dd[b] < dd[a]) { float t = dd[a]; dd[a] = dd[b]; dd[b] = t; int u = cand[a]; cand[a] = cand[b]; cand[b] = u; }
    }
    /* at most nf full ones. Pass 1: a skeleton that was full keeps it while it is within rank nf+1 (hysteresis); pass 2: the nearest of
       the others fill what is left. (A per-skeleton rank rule with nf-1 / nf+1 limits gave only nf-1 full ones in a steady state.) */
    const int nf = riding ? GR_FULL_RIDE : GR_FULL;
    int nfull = 0;
    char keep[GR_MAX];
    for (int k = 0; k < nc; k++) {
        const Grunt *g = &gr[cand[k]];
        keep[k] = (g->full && k <= nf && dd[k] < 11.0f * 11.0f && nfull < nf);
        nfull += keep[k];
    }
    for (int k = 0; k < nc; k++) {
        Grunt *g = &gr[cand[k]];
        if (!keep[k] && nfull < nf && dd[k] < 11.0f * 11.0f) { keep[k] = 1; nfull++; }
        g->full = keep[k];
    }
    for (int i = 0; i < ngr; i++) if (gr[i].state != 3 && !inView(gr[i].x, gr[i].z, 0.7f)) gr[i].full = 0;
#ifdef SCRIPT_GR_NODRAW
    return;
#endif
    grDrawFull = grDrawHusk = 0;
    for (int k = 0; k < nc; k++) {
        const Grunt *g = &gr[cand[k]];
        if (g->full) { drawGruntFull(g); grDrawFull++; } else { drawGruntHusk(g); grDrawHusk++; }
    }
}

static void drawItem(void) {
    if (held) return;               /* drawn as a child of the hand in drawCharacter */
    glPushMatrix();
    glTranslatef(ix, iy, iz);
    glRotateYi((frame * 200) & 32767);
    glScalef(0.32f, 0.32f, 0.32f);
    Box b = {0, 0, 1, 1, 0.5f, 1.0f, 226, 196, 96};
    drawBox(&b);
    glPopMatrix(1);
}

/* the talker: three stone blocks and a glowing slit. A second copy of the
   character costs another 1,900 triangles against a per-frame polygon budget,
   and two of them on screen was eating into the frame rate for no gameplay. */
static void drawShrine(void) {
    Box base   = { nx, nz, 0.72f, 0.72f, 0.18f, 0.18f, 118, 116, 108 };
    Box pillar = { nx, nz, 0.36f, 0.36f, 1.02f, 0.84f, 136, 132, 120 };
    Box cap    = { nx, nz, 0.56f, 0.56f, 1.26f, 0.24f, 150, 146, 132 };
    Box slit   = { nx, nz, 0.22f, 0.05f, 0.94f, 0.06f,  70, 230, 190 };
    drawBox(&base); drawBox(&pillar); drawBox(&cap); drawBox(&slit);
}

/* The geometry engine stores at most 2048 polygons a frame and silently drops the rest.
   The character alone is ~1.9k, so the world must be cheap: back faces are culled in
   the geometry stage (they then never reach polygon RAM: 3 faces per box, not 6), and
   boxes far from the camera are not submitted at all. */
#define DRAW_RANGE 17.0f

/* The door: a leaf turned about the hinge, so it is drawn in its own rotated frame (local
   +z along the leaf, as for the characters), with two sunken panels, iron straps on the hinge
   side and a knob on each face. */
static void drawDoor(void) {
    glPushMatrix();
    glTranslatef(DOOR_X, 0.0f, DOOR_HZ);
    glRotateYi(doorAng & 32767);
    const float L = DOOR_LEN, T = DOOR_THICK;
    Box leaf  = { 0.0f, L * 0.5f,  T,         L,         DOOR_H, DOOR_H, 156, 100,  58, 0 };
    Box panA  = { 0.0f, L * 0.5f,  T + 0.05f, L * 0.68f, 1.95f,  0.78f,  124,  78,  42, 0 };
    Box panB  = { 0.0f, L * 0.5f,  T + 0.05f, L * 0.68f, 1.02f,  0.78f,  124,  78,  42, 0 };
    Box strap1 = { 0.0f, 0.26f,    T + 0.07f, 0.52f,     0.46f,  0.12f,   60,  60,  66, 0 };
    Box strap2 = { 0.0f, 0.26f,    T + 0.07f, 0.52f,     1.80f,  0.12f,   60,  60,  66, 0 };
    Box knob  = { 0.0f, L - 0.20f, T + 0.20f, 0.12f,     1.06f,  0.12f,  224, 184,  70, 0 };
    drawBox(&leaf); drawBox(&panA); drawBox(&panB); drawBox(&strap1); drawBox(&strap2); drawBox(&knob);
    glPopMatrix(1);
}

/* ---- the view frustum ----------------------------------------------------------------------
   With the camera looking down at ~45 degrees the visible ground is a TRAPEZOID (wide at the near edge, narrow
   far away), not the wedge a level camera sees, so the cull is a real frustum: five inward-pointing planes
   through the eye (left, right, top, bottom, near), built once per frame in float, used as integers.
   A box (or a sphere, as a cube of its radius) is outside if, for ANY plane, even its most-inside corner is
   behind that plane: dist(centre) + |n|.halfSize < -slack. That test is exact for an axis-aligned box. */
#define FR_TV 0.57735f                       /* tan(30 deg): the 60 deg vertical field of view */
#ifndef FR_TH_SCALE
#define FR_TH_SCALE 1.0f                     /* test mutant: <1 narrows the culled view so culling bites visibly */
#endif
#define FR_TH (FR_TV * 4.0f / 3.0f * FR_TH_SCALE)   /* horizontal: 4:3 */
#define FR_SLACK 77                          /* 0.3 units of safety, 8.8 */
static s32 vEx, vEy, vEz, vCx, vCz;          /* eye and look-at point, 8.8 */
static s32 fpl[5][3], fplAbs[5][3];          /* plane normals (4.12) and their absolute values */

static void setupFrustum(void) {
    const float fxh = (float)cosLerp(camYawI) / 4096.0f, fzh = (float)sinLerp(camYawI) / 4096.0f;
    const float dh = camDist, dy = 0.95f - CAM_HEIGHT;                 /* eye -> target, horizontal and vertical */
    const float L = (float)sqrtf32(floattof32(dh * dh + dy * dy)) / 4096.0f;
    const float Fx = fxh * dh / L, Fy = dy / L, Fz = fzh * dh / L;     /* forward (unit) */
    const float Rx = -fzh, Rz = fxh;                                   /* right = forward x up, horizontal */
    const float Ux = -fxh * Fy, Uy = fxh * Fx + fzh * Fz, Uz = -fzh * Fy;   /* up = right x forward */
    const float KH = 0.79245f, KV = 0.86603f;                          /* 1/sqrt(1+tan^2) normalisers */
    float n[5][3] = {
        { (FR_TH * Fx - Rx) * KH, (FR_TH * Fy) * KH,        (FR_TH * Fz - Rz) * KH },   /* right side */
        { (FR_TH * Fx + Rx) * KH, (FR_TH * Fy) * KH,        (FR_TH * Fz + Rz) * KH },   /* left side */
        { (FR_TV * Fx - Ux) * KV, (FR_TV * Fy - Uy) * KV,   (FR_TV * Fz - Uz) * KV },   /* top */
        { (FR_TV * Fx + Ux) * KV, (FR_TV * Fy + Uy) * KV,   (FR_TV * Fz + Uz) * KV },   /* bottom */
        { Fx, Fy, Fz }                                                                   /* near */
    };
    for (int i = 0; i < 5; i++)
        for (int k = 0; k < 3; k++) {
            fpl[i][k] = (s32)(n[i][k] * 4096.0f);
            fplAbs[i][k] = fpl[i][k] < 0 ? -fpl[i][k] : fpl[i][k];
        }
}

/* Is any part of the box (centre c, half sizes h; all 8.8) inside the frustum? */
static int fxAabbIn(s32 cx, s32 cy, s32 cz, s32 hx, s32 hy, s32 hz) {
#if defined(SCRIPT_EYE_X) || defined(NO_FRUSTUM)
    (void)cx; (void)cy; (void)cz; (void)hx; (void)hy; (void)hz; return 1;
#else
    const s32 dx = cx - vEx, dy = cy - vEy, dz = cz - vEz;
    for (int i = 0; i < 5; i++) {
        const s32 dist = (fpl[i][0] * dx + fpl[i][1] * dy + fpl[i][2] * dz) >> 12;
        const s32 ext  = (fplAbs[i][0] * hx + fplAbs[i][1] * hy + fplAbs[i][2] * hz) >> 12;
        if (dist + ext < -FR_SLACK) return 0;
    }
    return 1;
#endif
}

/* float-argument wrapper for the actors (door, pool, crate, NPCs, enemy): a tall box about 2 units high round (x, z) */
static int inView(float x, float z, float r) {
    const s32 rr = q8(r);
    return fxAabbIn(q8(x), 256, q8(z), rr, 512, rr);
}

static int fxBoxInView(const BoxFx *f) {
    return fxAabbIn(f->cx, (f->top + f->bot) >> 1, f->cz, f->hw, (f->top - f->bot) >> 1, f->hd);
}

/* Which faces point at the eye: bit 0 top, 1 +z, 2 +x, 3 -z, 4 -x, 5 bottom. The hardware would cull
   the rest anyway, but only after transforming their vertices. */
static int fxFaces(const BoxFx *f) {
#if defined(SCRIPT_EYE_X) || defined(SCRIPT_SIDEWAYS)
    (void)f; return 0x3F;                                 /* test cameras do not follow the player */
#else
    int m = 0;
    if (vEy > f->top)          m |= 1;
    if (vEy < f->bot)          m |= 32;
    if (vEz > f->cz + f->hd)   m |= 2;
    if (vEx > f->cx + f->hw)   m |= 4;
    if (vEz < f->cz - f->hd)   m |= 8;
    if (vEx < f->cx - f->hw)   m |= 16;
    return m;
#endif
}

static void drawBoxFx(const BoxFx *f, int mask) {
    static const s16 V[8][3] = {                   /* a unit box in 4.12: +-0.5 = +-2048 */
        {-2048,-2048, 2048},{ 2048,-2048, 2048},{ 2048,-2048,-2048},{-2048,-2048,-2048},
        {-2048, 2048, 2048},{ 2048, 2048, 2048},{ 2048, 2048,-2048},{-2048, 2048,-2048}
    };
    static const u8 F[6][4] = { {4,5,6,7},{0,1,5,4},{1,2,6,5},{2,3,7,6},{3,0,4,7},{0,3,2,1} };
    glPushMatrix();
    glTranslate3f32(f->tx, f->ty, f->tz);
    glScalef32(f->sx, f->sy, f->sz);
    glBegin(GL_QUAD);                              /* one batch for all the faces: only the colour changes between them */
    for (int i = 0; i < 6; i++) {
        if (!(mask & (1 << i))) continue;
        glColor(f->col[i]);
        for (int v = 0; v < 4; v++) { const s16 *p = V[F[i][v]]; glVertex3v16(p[0], p[1], p[2]); }
    }
    glEnd();
    glPopMatrix(1);
}

/* decorative solids that nothing collides with: the flag on the hill (tree crowns are drawn by drawTrees) */
static void drawDeco(void) {
    const s32 R = 17 * 256;
    for (int i = 2 * treeCount; i < ndeco; i++) {
        const BoxFx *f = &dfx[i];
        s32 dx = f->cx - vCx, dz = f->cz - vCz;
        if (dx * dx + dz * dz > R * R) continue;
        if (!fxBoxInView(f)) continue;
        int m = fxFaces(f);
        if (m) drawBoxFx(f, m);
    }
}

/* Trees. Close to the camera: the 3D tree (trunk + crown + top, up to 9 quads). Farther than TREE_LOD_DIST:
   one textured quad that always faces the camera (tree.c). A crown that sits between the camera and the
   player would hide them now the camera looks down, so those crowns are drawn see-through (alpha 9/31). */
static int xmasTree;                                         /* defined with the scene builders */
static void drawTrees(void) {
    const s32 R17 = 17 * 256, LOD = (s32)(TREE_LOD_DIST * 256.0f);
    const int sprites = treeOk();
    int farL[MAX_TREES], nFar = 0, nearL[MAX_TREES], nNear = 0, fadeL[MAX_TREES], nFade = 0;
    const s32 ux = vCx - vEx, uz = vCz - vEz;                     /* eye -> player, ground plane */
    const s64 L2 = (s64)ux * ux + (s64)uz * uz;
    const s32 dropToTarget = q8(CAM_HEIGHT - 0.95f), fadeR = q8(TREE_FADE_R);
    for (int i = 0; i < treeCount; i++) {
        const BoxFx *t = &bfx[treeBase + i];
        s32 dx = t->cx - vCx, dz = t->cz - vCz;
        if (dx * dx + dz * dz > R17 * R17) continue;
        if (!fxAabbIn(t->cx, 627, t->cz, 307, 627, 307)) continue;           /* the whole tree: 2.4 wide, 4.9 high */
        s32 ex = t->cx - vEx, ey = 627 - vEy, ez = t->cz - vEz;
        if (sprites && i != xmasTree && ex * ex + ey * ey + ez * ez > LOD * LOD) { farL[nFar++] = i; continue; }
        nearL[nNear++] = i;
        /* Does the line of sight (eye -> player) pass close to this tree at crown height? Take the point of the
           segment nearest the trunk (t = 0 at the eye .. 256 at the player); if it is within TREE_FADE_R of the trunk and
           higher than 2 units, the crown is in the way - or round the eye, which a short boom can put inside it. */
        s64 along = (s64)ex * ux + (s64)ez * uz;
        s32 t8 = (L2 <= 0 || along <= 0) ? 0 : (along >= L2 ? 256 : (s32)(along * 256 / L2));
        s32 qx = vEx + ((ux * t8) >> 8), qz = vEz + ((uz * t8) >> 8);
        s32 yc = vEy - ((dropToTarget * t8) >> 8);
        s32 fx_ = t->cx - qx, fz_ = t->cz - qz;
        if (fx_ * fx_ + fz_ * fz_ < fadeR * fadeR && yc > 512) fadeL[nFade++] = i;
    }
    for (int k = 0; k < nNear; k++) {                                          /* 3D trees */
        const int i = nearL[k];
        int fade = 0;
        for (int j = 0; j < nFade; j++) if (fadeL[j] == i) fade = 1;
        const BoxFx *t = &bfx[treeBase + i];
        int m = fxFaces(t);
        if (m) drawBoxFx(t, m);
        if (fade) continue;                                                    /* crowns of faded trees come last */
#ifndef DBG_NO_CROWN
        for (int c = 0; c < 2; c++) { const BoxFx *cf = &dfx[2 * i + c]; int mm = fxFaces(cf); if (mm) drawBoxFx(cf, mm); }
#endif
    }
    if (nFar) {                                                                /* sprites */
        treeBillboardsBegin(-sinLerp(camYawI), cosLerp(camYawI));
        for (int k = 0; k < nFar; k++) {
            const int i = farL[k];
            const int v = 27 + (i * 5) % 5;                                    /* a little brightness variety */
            treeBillboard(bfx[treeBase + i].tx, bfx[treeBase + i].tz, RGB15(v, v, v));
        }
        treeBillboardsEnd();
    }
#ifdef DBG_NO_FADE
    nFade = 0;
#endif
    if (nFade) {                                                               /* see-through crowns, after all the solid ones */
        glPolyFmt(POLY_ALPHA(9) | POLY_CULL_BACK | POLY_ID(1));
        for (int j = 0; j < nFade; j++)
            for (int c = 0; c < 2; c++) { const BoxFx *cf = &dfx[2 * fadeL[j] + c]; int mm = fxFaces(cf); if (mm) drawBoxFx(cf, mm); }
    }
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK | POLY_ID(0));
}

static void drawWorldBoxes(void) {
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK | POLY_ID(0));
    float cfx = (float)cosLerp(camYawI) / 4096.0f, cfz = (float)sinLerp(camYawI) / 4096.0f;
    vEx = q8(camX - cfx * camDist); vEz = q8(camZ - cfz * camDist); vEy = q8(camY + CAM_HEIGHT);
    vCx = q8(camX); vCz = q8(camZ);
    setupFrustum();
    for (int i = 0; i < NBOX; i++) {
        if (boxes[i].flags & (BF_HIDDEN | BF_DOOR | BF_TREE)) continue;   /* the door turns (drawDoor); trees have a LOD (drawTrees) */
        const BoxFx *f = &bfx[i];
        s32 dx = f->cx - vCx, dz = f->cz - vCz;
        s32 reach = 17 * 256 + f->hw + f->hd;                       /* a safe bound on the half-diagonal */
        if (dx * dx + dz * dz > reach * reach) continue;
        if (!fxBoxInView(f)) continue;
        int mask = fxFaces(f);
        if (!mask) continue;
        if ((boxes[i].flags & BF_GRASS) && grassOk()) {
            if (mask & ~1) drawBoxFx(f, mask & ~1);            /* its sides... */
            if (mask & 1) grassDraw(boxes[i].cx, boxes[i].cz, boxes[i].w, boxes[i].d, boxes[i].topY);   /* ...and the top is one textured quad */
            continue;
        }
        drawBoxFx(f, mask);
    }
    if (inMeadow() && inView(DOOR_X, 0.0f, 1.6f)) drawDoor();
    drawTrees();
    drawDeco();
}

/* the villager: the girl model (npc.c), the same height as the player. She is drawn like the
   player: local +Z is her front, and glRotateYi(8192 - yaw) turns it to face `yaw`. */
static void drawVillager(void) {
    glPushMatrix();
    glTranslatef(vnx, 0.0f, vnz);
    glRotateYi((8192 - vnyaw) & 32767);
    glScalef(NPC_SCALE, NPC_SCALE, NPC_SCALE);
    npcDraw(frame);
    glPopMatrix(1);
}

/* a coin: a spinning hexagon, two polygons, light on top and darker below. Both faces
   are drawn (no culling), so it reads from every side as it turns. */
static void drawCoins(void) {
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(0));
    for (int i = 0; i < MAX_COINS; i++) {
        const Coin *c = &coins[i];
        if (!c->on || !fxAabbIn(q8(c->x), q8(c->y), q8(c->z), 77, 77, 77)) continue;
        float bob = c->rest ? (float)sinLerp((frame * 420 + i * 5000) & 32767) / 4096.0f * 0.035f : 0.0f;
        glPushMatrix();
        glTranslatef(c->x, c->y + bob, c->z);
        glRotateYi((frame * 700 + i * 3000) & 32767);
        glBegin(GL_QUAD);                                        /* upper half */
        glColor3b(255, 236, 120);
        glVertex3v16(floattov16(-0.20f), floattov16(0.0f), 0);
        glVertex3v16(floattov16( 0.20f), floattov16(0.0f), 0);
        glColor3b(255, 215, 60);
        glVertex3v16(floattov16( 0.10f), floattov16(0.115f), 0);
        glVertex3v16(floattov16(-0.10f), floattov16(0.115f), 0);
        glEnd();
        glBegin(GL_QUAD);                                        /* lower half */
        glColor3b(255, 200, 40);
        glVertex3v16(floattov16(-0.20f), floattov16(0.0f), 0);
        glVertex3v16(floattov16(-0.10f), floattov16(-0.17f), 0);
        glColor3b(215, 150, 20);
        glVertex3v16(floattov16( 0.10f), floattov16(-0.17f), 0);
        glVertex3v16(floattov16( 0.20f), floattov16(0.0f), 0);
        glEnd();
        glPopMatrix(1);
    }
}

/* the doorway's curtain: a translucent, softly pulsing panel in the gap, so it reads as "a way through". A magic portal (fx) is
   redder, flickers faster, and throws embers up its curtain: four small bright blocks rising and fading round the gap. */
static void drawPortalOne(const Portal *p) {
    if (!inView(p->x, p->z, 1.6f)) return;
    const int fast = p->fx ? 3 : 1;
    int pulse = (int)sinLerp((frame * 400 * fast) & 32767) / 512;           /* -8 .. 8 */
    Box b = { p->x, p->z, p->hw * 2.0f, 0.08f, 2.4f, 2.4f,
              (u8)(p->r + pulse * 3), (u8)(p->g + pulse * 3), (u8)(p->b + pulse * 3), 0 };
    glPolyFmt(POLY_ALPHA(p->fx ? 22 : 13) | POLY_CULL_NONE | POLY_ID(2));
    drawBox(&b);
    if (p->fx) {
        glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(3));
        for (int k = 0; k < 5; k++) {
            const int t = (frame * 3 + k * 51) & 255;                          /* 0..255: one rise */
            Box e = { p->x + (float)sinLerp((frame * 190 + k * 6554) & 32767) / 4096.0f * 0.55f, p->z + 0.07f,
                      0.13f, 0.13f, 0.25f + (float)t * (2.0f / 255.0f), 0.13f,
                      (u8)(255 - (t >> 2)), (u8)(200 - (t >> 1)), (u8)(110 + (t >> 2)), 0 };
            drawBox(&e);
        }
    }
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK | POLY_ID(0));
}
static void drawPortal(void) { for (int i = 0; i < nportal; i++) drawPortalOne(&portals[i]); }

/* ---- multiplayer session ---------------------------------------------------------------------
   Host: owns the world (coins and, later, the door and the scene) and beacons. Client: owns only its own
   character and applies what the host sends. Both run the same code; the role decides who is allowed to
   change shared state. */
static void handleNetEvents(void) {
    NetEvent e;
    while (netPopEvent(&mpNet, &e)) {
        float x = (float)e.x / 256.0f, z = (float)e.z / 256.0f;
        switch (e.id) {
        case EV_COIN: {                      /* the other player took a coin: it counts for THEM, and it is gone for us too */
            guestCoins++;
            if (e.value != scene) break;     /* ... in the other scene: nothing of ours to remove */
            int best = -1; float bd = 1.0f * 1.0f;
            for (int i = 0; i < MAX_COINS; i++) {
                if (!coins[i].on) continue;
                float d2 = dist2(coins[i].x, coins[i].z, x, z);
                if (d2 < bd) { bd = d2; best = i; }
            }
            if (best >= 0) coins[best].on = 0;
            break;
        }
        case EV_HIT_ENEMY:                   /* (host) the guest swung and hit: he must be alive, in reach of where they stood */
            if (!isClient() && inMeadow() && estate == 0 && dist2(x, z, ex, ez) < 2.2f * 2.2f) enemyHurt();
            break;
        case EV_ENEMY_DIED:                  /* (client) the host killed him: the same burst of coins, from where he fell */
            everKilled = 1;
            if (inMeadow()) { dropCoinsSeeded(e.x, e.z, e.value); say("it falls apart. coins!", 100); }
            break;
        case EV_HURT:                        /* (client) the host's enemy landed a blow on me */
            if (inMeadow()) hurtPlayer(x, z);
            break;
        default: break;
        }
    }
}

/* ---- the enemy as a client sees it --------------------------------------------------------------------------------
   The host runs him; this console only draws what arrives: position, facing, walk cycle, swing, hit points and life
   state. His drawn position eases toward the last sample (the same smoothing as the other player), the swing frame
   counts on between packets so the arm moves smoothly, and a respawn teleports him instead of sliding him home. */
static Peer enemyPeer;
static int  enemyRemoteSeq = -1;
static void updateEnemyRemote(int nowMs) {
    const NetPkt *pk = netEnemyState(&mpNet, (uint32_t)nowMs);
    if (!pk) return;                                         /* nothing yet / the link is stale: he stays as he was */
    int f = pk->flags, st = NET_E_STATE(f);
    int fresh = (int)pk->seq != enemyRemoteSeq;
    if (!enemyPeer.have || (st == 0 && estate != 0)) { peerReset(&enemyPeer, pk->x, pk->z, 0); enemyPeer.have = 1; }   /* respawn: no glide */
    int swungNow = 0;
    if (fresh) {
        enemyRemoteSeq = pk->seq;
        peerSetTarget(&enemyPeer, pk->x, pk->z, 0, pk->yaw, pk->phase, 0, nowMs);
        /* his swing clock, kept the way the players' are: take the sender's (plus the radio's frame) only when ours is not
           running or has drifted more than 3 frames, so a steady stream does not make the arm stutter */
        if (f & NET_E_SWING) {
            int want = pk->aux + NET_ANIM_LAT_FRAMES, d = want - eAtkT;
            if (eAtkT == 0 ? want < THROW_FRAMES - 1 : (d > 3 || d < -3)) { eAtkT = want < 1 ? 1 : want; swungNow = 1; }
        }
        if (st == 1 && estate != 1) edieTimer = 50;           /* he starts to topple */
        { int want = (pk->idle + NET_ANIM_LAT_FRAMES) & 63, cur = (frame + eIdleOff) & 63, d = ((want - cur + 96) & 63) - 32;
          if (d > 1 || d < -1) eIdleOff += d; }                 /* breathe with the host */
    } else {
        enemyPeer.lastMs = nowMs;                            /* same sample, still current (the link check is netEnemyState's) */
    }
    if (eAtkT > 0 && !swungNow) { eAtkT++; if (eAtkT >= THROW_FRAMES) eAtkT = 0; }
    peerUpdate(&enemyPeer, nowMs, 16);
    ex = enemyPeer.x; ez = enemyPeer.z; ey = 0.0f;
    eyaw = ((int)(enemyPeer.yaw + 0.5f)) & 32767;
    eWalkPh = enemyPeer.phase; eMove = enemyPeer.blend;
    estate = st; ehp = NET_E_HP(f);
    eflash = (f & NET_E_FLASH) ? 1 : 0;
    enemyAway = (f & NET_E_AWAY) != 0;
    if (estate == 1 && edieTimer > 0) edieTimer--;
}

/* the host puts the enemy on the air once per frame (the session sends the latest one every state tick) */
static void publishEnemy(void) {
    int fl = estate & 3;
    if (eAtkT)      fl |= NET_E_SWING;
    if (eflash)     fl |= NET_E_FLASH;
    fl |= (ehp & 7) << NET_E_HP_SH;
    if (!inMeadow()) fl |= NET_E_AWAY;
    netSetEnemy(&mpNet, q8(ex), q8(ez), eyaw, (int)(eWalkPh * 4096.0f), fl, eAtkT, (frame + eIdleOff) & 63);
}

static void mpTick(void) {
    if (!mpOn) return;
    uint32_t now = (uint32_t)frame * 16u;
#ifdef NIFI_TRACE
#define PH(n) iprintf("\x1b[23;1H\x1b[37mph%d f%d   ", n, frame)
    PH(1);
#else
#define PH(n) ((void)0)
#endif
    nifiPoll();
    PH(2);
    netPoll(&mpNet, now);
    PH(3);
    {   /* publish the local player: this is exactly what the other console draws (and what the host tests coins with).
           Everything the far side needs to play the same clips at the same moment rides along: moving / sprint, the jump
           layer, the swing, the carried crate, the idle cycle. A change of any of them goes out at once (net.c). */
        int fl = 0;
        if (grounded)           fl |= NET_F_GROUND;
        if (pa.sprintDir > 0)   fl |= NET_F_SPRINT;
        if (pa.throwing && attackPending) fl |= NET_F_ATTACK;
        if (held)               fl |= NET_F_CARRY;
        if (hp <= 0)            fl |= NET_F_DEAD;
        if (riding)             fl |= NET_F_RIDE;
        if (pa.moved)           fl |= NET_F_MOVING;
        netSetMe(&mpNet, (int)(px * 256.0f), (int)(pz * 256.0f), (int)(py * 256.0f), yawI,
                 (int)(animGaitPhase(&pa) * 4096.0f) & 4095, fl, (int)(pa.idlePh * 64.0f) & 63);
        netSetAnim(&mpNet, scene, pa.airState, pa.airT, pa.throwing ? pa.throwT + 1 : 0);
        if (mpNet.role == NET_ROLE_HOST) publishEnemy();
    }
    netPump(&mpNet, now);
    PH(4);
    {   /* say what the link is doing, so a waiting host never looks like a dead screen */
        static int seenJoins, seenLeaves;
        if (mpNet.joins != seenJoins)       { seenJoins = mpNet.joins;   say(mpNet.role == NET_ROLE_HOST ? "player 2 joined!" : "joined player 1!", 120); }
        else if (mpNet.leaves != seenLeaves) { seenLeaves = mpNet.leaves; say("the other player left", 150); }
        else if (!netJoined(&mpNet) && !msgTimer && (frame & 63) == 0)
            say(mpNet.role == NET_ROLE_HOST ? "waiting for player 2..." : "looking for player 1...", 80);
    }
    handleNetEvents();
    PH(5);
    {   /* the flight recorder (netlog.h): SELECT puts a MARK in the file, "the problem was just now" */
        static u32 prevSel;
        u32 sel = keys & KEY_SELECT;
        nlogFrame(&mpNet, frame, sel && !prevSel);
        prevSel = sel;
    }
}

#ifdef SCRIPT_MPLOOP
/* A scripted second player with no radio at all: it walks to the nearest live coin and sends STATE packets at
   20 Hz, so the whole host path (link -> session -> peer -> coin award -> HUD) runs on a single console. */
static int fkX8, fkZ8, fkSeq; static uint32_t fkNext;
static int fkSend(const void *buf, int len, void *ctx) { (void)buf; (void)ctx; return len; }
static int fkRecv(void *buf, int cap, void *ctx) {
    (void)ctx;
    uint32_t now = (uint32_t)frame * 16u;
    if (!fkX8) { fkX8 = (int)(-2.0f * 256.0f); fkZ8 = (int)(6.0f * 256.0f); }
    if (now < fkNext) return 0;
    fkNext = now + 50;                                     /* 20 Hz, like a real peer */
    int best = -1;
    for (int i = 0; i < MAX_COINS; i++) if (coins[i].on) { best = i; break; }   /* a stable target, no oscillation */
    if (best >= 0) {
        float dx = coins[best].x - (float)fkX8 / 256.0f, dz = coins[best].z - (float)fkZ8 / 256.0f;
        float l = sqrtf32(floattof32(dx * dx + dz * dz)) / 4096.0f;
        if (l > 0.02f) { fkX8 += (int)(dx / l * 0.10f * 256.0f); fkZ8 += (int)(dz / l * 0.10f * 256.0f); }
    }
    NetPkt p; memset(&p, 0, sizeof p);
    p.type = NET_STATE; p.seq = (uint8_t)fkSeq++; p.player = 1;
    p.x = (int16_t)fkX8; p.z = (int16_t)fkZ8;
    p.phase = (uint16_t)((frame * 40) & 4095); p.flags = NET_F_GROUND;
    if (cap < NET_PKT_BYTES) return 0;
    netPack(&p, buf);
    return NET_PKT_BYTES;
}
static const NetLink fakeLink = { fkSend, fkRecv, 0 };
#endif

#ifdef SCRIPT_MPLOOPC
/* A scripted HOST for the client path: STATE packets from a fixed spot, then one "coin taken" EVENT
   aimed at a real coin, so handleNetEvents() and the client's coin removal are exercised on one console. */
static int fcSeq, fcEvent; static uint32_t fcNext;
static int fcSend(const void *buf, int len, void *ctx) { (void)buf; (void)ctx; return len; }
static int fcRecv(void *buf, int cap, void *ctx) {
    (void)ctx;
    uint32_t now = (uint32_t)frame * 16u;
    if (now < fcNext) return 0;
    fcNext = now + 50;
    NetPkt p; memset(&p, 0, sizeof p);
    if (frame > 150 && !fcEvent) {                       /* once: "I took that coin over there" */
        int t = -1;
        for (int i = 0; i < MAX_COINS; i++) if (coins[i].on) { t = i; break; }
        if (t >= 0 && coins[t].x < px - 1.0f) {          /* pick one away from the local player */
            p.type = NET_EVENT; p.seq = (uint8_t)fcSeq++; p.player = 0;
            p.x = (int16_t)(coins[t].x * 256.0f); p.z = (int16_t)(coins[t].z * 256.0f);
            p.aux = (uint16_t)(1 << 8);                  /* event id 1 = coin taken */
            fcEvent = 1;
            if (cap < NET_PKT_BYTES) return 0;
            netPack(&p, buf);
            return NET_PKT_BYTES;
        }
    }
    p.type = NET_STATE; p.seq = (uint8_t)fcSeq++; p.player = 0;
    p.x = (int16_t)(-2.0f * 256.0f); p.z = (int16_t)(6.0f * 256.0f);
    p.flags = NET_F_GROUND; p.phase = (uint16_t)((frame * 30) & 4095);
    if (cap < NET_PKT_BYTES) return 0;
    netPack(&p, buf);
    return NET_PKT_BYTES;
}
static const NetLink fakeHostLink = { fcSend, fcRecv, 0 };
#endif

static uint64_t nlogClockUs(void);                          /* defined with the frame-rate meter */
static void mpBegin(int role, const NetLink *link) {
    if (mpOn) return;
    guest.live = 0; guest.have = 0; guestScene = SC_MEADOW; guestSeq = -1; guestAnimLive = 0; guestFlags = 0;
    enemyPeer.have = 0; enemyRemoteSeq = -1;
    netInit(&mpNet, link, role, (uint32_t)frame * 16u);
    nlogOpen(role, nlogClockUs, frame);                   /* the SD-card log of this session (a no-op without a card / on devkitPro) */
    nlogAttach(&mpNet);
    /* player 1 (the host) is always the original colours and player 2 (the client) always teal, on BOTH consoles */
    skelSetPlayerPalette(role == NET_ROLE_HOST ? SKEL_PAL_ORIGINAL : SKEL_PAL_TEAL);
    guestPalette = role == NET_ROLE_HOST ? SKEL_PAL_TEAL : SKEL_PAL_ORIGINAL;
    mpOn = 1;                                             /* the session exists; the radio may still be joining */
    spawnSide = role == NET_ROLE_CLIENT;
    respawn();                                            /* step to the right place for this player */
    nifiStart(role);                                       /* a stub where there is no radio (devkitPro) */
}

/* The remote player: the same Anim state machine as the local one, fed from the other console's packets (anim.c). With no
   link it does nothing; SCRIPT_MPGHOST drives a scripted one so the co-op drawing can be checked without a second console. */

static void updateGuest(int nowMs) {
#ifdef SCRIPT_MPGHOST
    (void)mpNet; (void)mpOn;
    int a = (frame * 45) & 32767;
    int gx8 = (int)(px * 256.0f) + cosLerp(a) / 8;          /* a 2-unit circle around the player */
    int gz8 = (int)(pz * 256.0f) + sinLerp(a) / 8;
    peerSetTarget(&guest, gx8, gz8, 0, (a + 8192) & 32767, (frame * 40) & 4095, NET_F_GROUND | NET_F_MOVING, nowMs);
    guestFlags = NET_F_MOVING;
#ifdef SCRIPT_MPGHOST_RIDE
    guestFlags |= NET_F_RIDE;                               /* test: the guest is on a bike */
#endif
    if (!guestAnimLive) { animReset(&ga); guestAnimLive = 1; guestOx = guest.x; guestOz = guest.z; }
#else
    /* the other player is the OTHER slot: the host is player 0 and the client player 1. (This once read slot 1 on both
       consoles, so a client was looking at its own, empty slot and never drew the host at all.) */
    const NetPkt *pk = mpOn ? netPeerState(&mpNet, 1 - mpNet.player) : NULL;
    if (!pk) { guestSeq = -1; guestAnimLive = 0; peerUpdate(&guest, nowMs, 16); return; }
    int seq = mpNet.peer[1 - mpNet.player].lastSeq;
    if (seq != guestSeq || !guestAnimLive) {                  /* a NEW sample (the velocity needs their spacing) */
        guestSeq = seq;
        peerSetTarget(&guest, pk->x, pk->z, pk->y, pk->yaw, pk->phase, pk->flags, nowMs);
        guestScene = NET_AUX_SCENE(pk->aux);
        guestFlags = pk->flags;
        if (!guestAnimLive) {                                 /* first sample: start their animation where theirs is */
            animReset(&ga);
            ga.idlePh = (float)pk->idle / 64.0f;
            guestAnimLive = 1; guestOx = guest.x; guestOz = guest.z;
        }
        animRemoteApply(&ga, (pk->flags & NET_F_MOVING) != 0, (pk->flags & NET_F_SPRINT) != 0,
                        NET_AUX_AIR(pk->aux), NET_AUX_AIRT(pk->aux), NET_AUX_SWING(pk->aux), NET_ANIM_LAT_FRAMES,
                        (float)pk->phase / 4096.0f, pk->idle);
    }
#endif
    peerUpdate(&guest, nowMs, 16);
    if (guest.live && guestAnimLive) {
        float dx = guest.x - guestOx, dz = guest.z - guestOz; guestOx = guest.x; guestOz = guest.z;
        float ax = dx < 0 ? -dx : dx, az = dz < 0 ? -dz : dz;
        float dist = (ax > az) ? ax + 0.4142f * az : az + 0.4142f * ax;        /* the same cheap distance as the local player's */
        animRemoteFrame(&ga, dist, (guestFlags & NET_F_MOVING) != 0, (guestFlags & NET_F_SPRINT) != 0,
                        PLAYER_STRIDE_WORLD, PLAYER_RUN_STRIDE_WORLD, idleStep(), airLoopStep());
    }
}

/* ---- the bike, drawn ---------------------------------------------------------------------------------------------- */
/* Level of detail: the bike is drawn with 300 triangles instead of 600 when it is farther than BIKE_LOD_FAR from the player.
   `*state` remembers the level, so the little band between BIKE_LOD_NEAR and BIKE_LOD_FAR does not flicker. */
static int bikeLodAt(float x, float z, int *state) {
#ifdef SCRIPT_BIKE_LOD
    (void)x; (void)z; *state = SCRIPT_BIKE_LOD;                    /* test: force a level */
#else
    *state = bikeLod(dist2(px, pz, x, z), *state);
#endif
    return *state;
}

/* parked: side on the ground at its own heading */
static void drawBikeParked(void) {
    glPushMatrix();
    glTranslatef(bkx, bky, bkz);
    glRotateYi((8192 - bkyaw) & 32767);
    bikeDraw(bikeLodAt(bkx, bkz, &bikeLodParked));
    glPopMatrix(1);
}

/* ridden: the bike leans into the corner and the rider sits on it. Alice has her own riding pose (ALICE_RIDE_FRAME: one baked frame
   made in the web pose editor, docs/poser, and where she sits on the bike, ALICE_RIDE_X/Y/Z); the skeleton, if it is built back in as the
   player, keeps a placeholder: the crouch at the start of the jump clip. `pal` is the palette the rider is drawn in (-1 = the local player's). */
static void drawRiderOn(float x, float y, float z, int yaw, int lean, int pitch, int pal) {
    SkelMix rm; rm.n = 1;
#ifdef PLAYER_ALICE
    rm.p[0] = (SkelPose){ ALICE_RIDE_FRAME, ALICE_RIDE_FRAME, 0, 4096 };
    const float sx = ALICE_RIDE_X, sy = ALICE_RIDE_Y, sz = ALICE_RIDE_Z;
#else
    skelClipPose(&rm.p[0], SKEL_CLIP_JUMPSTART, 0.0f, 4096);
    const float sx = 0.0f, sy = BIKE_RIDER_Y, sz = BIKE_RIDER_Z;
#endif
    glPushMatrix();
    glTranslatef(x, y, z);
    glRotateYi((8192 - yaw) & 32767);
    glRotateZi(lean);                                   /* about the heading: the whole bike and rider roll together */
    if (pitch) {                                        /* the wheelie: nose up about the rear wheel's contact point, the rider goes with it */
        glTranslatef(0.0f, 0.0f, -BIKE_REAR);
        glRotateXi((-pitch) & 32767);
        glTranslatef(0.0f, 0.0f, BIKE_REAR);
    }
    bikeDraw(pal < 0 ? BIKE_HI : bikeLodAt(x, z, &bikeLodGuest));     /* your own bike is always at hand; the other player's may be far */
    glTranslatef(sx, sy, sz);
    glScalef(SKEL_SCALE, SKEL_SCALE, SKEL_SCALE);
    if (pal < 0) skelDrawMix(&rm, 256, 256, 256);
    else         skelDrawPlayerAs(&rm, 256, 256, 256, pal, NULL, 0, 0, NULL);
    glPopMatrix(1);
}

static void drawGuest(void) {
    if (!guest.live) return;
    if (guestFlags & NET_F_RIDE) { drawRiderOn(guest.x, guest.y, guest.z, (int)(guest.yaw + 0.5f), 0, 0, guestPalette); return; }
    SkelMix m;
    animBuildMix(&ga, &m);
    SkelPose tp; const SkelPose *op = NULL; int ow = 0;
    if (ga.throwing) { ow = swingOverlay(&ga, &tp); op = &tp; }          /* their swing, at the moment they swing */
    int carry = (guestFlags & NET_F_CARRY) != 0;
    m4x3 hm;
    glPushMatrix();
    glTranslatef(guest.x, guest.y, guest.z);
    glRotateYi((8192 - (int)(guest.yaw + 0.5f)) & 32767);
    glScalef(SKEL_SCALE, SKEL_SCALE, SKEL_SCALE);
    skelDrawPlayerAs(&m, 256, 256, 256, guestPalette, op, skelClips[SKEL_CLIP_THROWREF].first, ow, carry ? &hm : NULL);
    if (carry) {                                    /* the crate they carry, in their hand: same attachment as the local player's */
        glPushMatrix();
        glMultMatrix4x3(&hm);
        glTranslatef(HELD_OFF_X, HELD_OFF_Y, HELD_OFF_Z);
        glScalef(0.32f / SKEL_SCALE, 0.32f / SKEL_SCALE, 0.32f / SKEL_SCALE);
        Box cb = {0, 0, 1, 1, 0.5f, 1.0f, 226, 196, 96};
        drawBox(&cb);
        glPopMatrix(1);
    }
    glPopMatrix(1);
}

static void drawScene(void) {
    drawWorldBoxes();
    profMark(PF_WORLD);
    if (inMeadow()) {
        if (inView((WATER_X0 + WATER_X1) * 0.5f, 0.0f, 3.9f))
            waterDraw(WATER_X0, WATER_X1, WATER_Z0, WATER_Z1, WATER_Y, frame);
    }
    if (!riding && bikeScene == scene && inView(bkx, bkz, 1.4f)) drawBikeParked();

    /* the chase: the dogs first, then the three who ride alongside for the first ten seconds */
    for (int i = 0; i < CH_NPUP; i++) {
        ChPup *p = chasePup(i);
        if (p && inView(p->x, p->z, 0.9f)) drawPup(p);
    }
    for (int i = 0; i < CH_NHELP; i++) {
        const ChHelper *h = chaseHelper(i);
        if (h && h->mode != 2 && dist2(px, pz, h->x, h->z) < 196.0f && inView(h->x, h->z, 1.4f)) drawHelper(h);
    }

    profMark(PF_OTHER);
    if (riding) drawRiderOn(px, py, pz, yawI, bikeLean, bp.pitch, -1);
    else        drawCharacter(px, py, pz, yawI, &curMix, 256, 256, 256);
    profMark(PF_PLAYER);
}

static void applyCamera(void) {
    camX += (px - camX) * CAM_FOLLOW_XZ;
    camY += (py - camY) * CAM_FOLLOW_Y;
    camZ += (pz - camZ) * CAM_FOLLOW_XZ;

    float fx = (float)cosLerp(camYawI) / 4096.0f;
    float fz = (float)sinLerp(camYawI) / 4096.0f;
    /* Camera collision. Walk outward from the player along the camera boom and stop short of
       the first solid (a fence, a wall, a ledge) so the lens never ends up inside geometry.
       It retracts at once and eases back out, so it does not pump. */
    float hitLen = CAM_DIST;
    {
        const s32 CX = q8(camX), CZ = q8(camZ), CY0 = q8(camY + 0.95f), CY1 = q8(camY + CAM_HEIGHT);
        const s32 FX = cosLerp(camYawI), FZ = sinLerp(camYawI);                       /* 4.12 */
        const s32 REACH = q8(CAM_DIST + 0.5f), BOOM = q8(CAM_DIST), PAD = 64;          /* 0.25 */
        int camIdx[MAX_BOX], camN = 0;                   /* the solids the boom could possibly touch */
        for (int i = 0; i < NBOX; i++) {
            if (boxes[i].flags & BF_HIDDEN) continue;
            const BoxFx *f = &bfx[i];
            s32 ddx = CX - f->cx; if (ddx < 0) ddx = -ddx;
            s32 ddz = CZ - f->cz; if (ddz < 0) ddz = -ddz;
            if (ddx - f->hw < REACH && ddz - f->hd < REACH) camIdx[camN++] = i;
        }
        for (int k = 1; k <= 14; k++) {
            s32 len = BOOM * k / 14;
            s32 sx = CX - ((FX * len) >> 12), sz = CZ - ((FZ * len) >> 12), sy = CY0 + (CY1 - CY0) * k / 14;
            int blocked = 0;
            for (int j = 0; j < camN && !blocked; j++) {
                const BoxFx *f = &bfx[camIdx[j]];
                if (sx > f->cx - f->hw - PAD && sx < f->cx + f->hw + PAD && sz > f->cz - f->hd - PAD && sz < f->cz + f->hd + PAD &&
                    sy > f->bot - PAD && sy < f->top + PAD) blocked = 1;
            }
            if (blocked) { hitLen = CAM_DIST * (float)(k - 1) / 14.0f; break; }
        }
        if (hitLen < 1.2f) hitLen = 1.2f;
    }
    if (hitLen < camDist) camDist = hitLen;
    else { float up = hitLen - camDist; camDist += up > 0.06f ? 0.06f : up; }
    float dist = camDist;
    /* 1.7 keeps the eye above every wall in the arena; lower and the camera
       ends up inside the ledge, which fills the screen with one box */
#ifdef SCRIPT_EYE_X                 /* test: any camera at all (overview shots) */
    gluLookAt(SCRIPT_EYE_X, SCRIPT_EYE_Y, SCRIPT_EYE_Z, SCRIPT_AT_X, SCRIPT_AT_Y, SCRIPT_AT_Z, 0.0f, 1.0f, 0.0f);
    return;
#endif
#ifdef SCRIPT_SIDEWAYS               /* test: high side-on view so no wall hides the hand */
    gluLookAt(camX - fx * 2.6f, camY + 2.6f, camZ - fz * 2.6f,
              camX,             camY + 0.80f, camZ,
              0.0f, 1.0f, 0.0f);
    return;
#endif
    gluLookAt(camX - fx * dist, camY + CAM_HEIGHT, camZ - fz * dist,
              camX,             camY + 0.95f, camZ,
              0.0f, 1.0f, 0.0f);
}

/* ---- hud ---------------------------------------------------------------------*/
/* ---- the HUD ---------------------------------------------------------------------
   Formatting text is expensive on this CPU (about 0.3 ms per iprintf). The old HUD cleared the console
   and re-printed ~20 lines every 8th frame: one 6 ms frame in eight blew the 16.7 ms budget (53 fps
   instead of 60). Now the fixed text is drawn once, and each frame at most HUD_ROWS_PER_FRAME rows
   whose contents changed are redrawn (hudKey() is a cheap fingerprint of what a row shows). */
#define HUD_ROWS_PER_FRAME 2
#define msgSerial msgSerial_                             /* bumped by say(): the message text changed */

/* The tuning read-out (per-stage milliseconds, polygon count, position, build stamp) is for
   measuring, not for playing: build with -DDEV_HUD=1 to see it. */
#ifndef DEV_HUD
#define DEV_HUD 0
#endif
static int devRow(int r) {
    return r == 4 || r == 5 || r == 13 || r == 15 || r == 16 || r == 18 || r == 20 || r == 21 || r == 23;
}

static void hudStatic(void) {
    consoleClear();
    iprintf("\x1b[6;3H  \x1b[33m+\x1b[39m");
    iprintf("\x1b[7;1H \x1b[33m< + >\x1b[39m");
    iprintf("\x1b[8;3H  \x1b[33m+\x1b[39m");
    iprintf("\x1b[10;1H  U/D ride");
    iprintf("\x1b[11;1H  L/R steer");
    iprintf("\x1b[12;1H  (or d-pad)");
    iprintf("\x1b[2;19H\x1b[35m[ X ]\x1b[39m boost");
    iprintf("\x1b[6;19H\x1b[35m[ A ]\x1b[39m jump");
    iprintf("\x1b[10;19H\x1b[35m[ B ]\x1b[39m off ");
}

/* what the prompt line (row 17) says; strings are constants, so the pointer identifies the text */
static const char *promptText(void) {
    if (talkTimer) return talkText;
    if (msgTimer)  return msg;
    if (riding)    return "> B: get off";
    if (dist2(px, pz, bkx, bkz) < BIKE_REACH * BIKE_REACH) return "> B: ride the bike";
    return "";
}
static const char *promptNow;                            /* computed once per frame by hudKey(17) */

#define HUD_NROWS 25
static u32 hudKey(int r) {
    switch (r) {
    case 0:  return (u32)chaseCaughtCount | ((u32)chaseDone() << 8);
    case 1:  return 0;
    case 13: case 15: case 16: case 18: return (u32)profWorstShow * 977u + profShow[PF_UPD] + profShow[PF_WORLD] * 7u + profShow[PF_PLAYER] * 13u + profBuildShow + profShow[PF_EN] * 31u;
#if defined(SCRIPT_EFUZZ) || defined(SCRIPT_DEBUG_ENEMY)
    case 7: case 8: case 9: case 12: return (u32)(frame >> 2);
#endif
#if !(defined(SCRIPT_FUZZ) || defined(SCRIPT_EFUZZ) || defined(SCRIPT_DEBUG_DOOR) || defined(SCRIPT_DEBUG_ENEMY) || defined(SCRIPT_DEBUG_ITEM) || defined(SCRIPT_DEBUG_TRANS))
    case 3:  return mpOn ? (0x80000000u | (u32)mpNet.role | ((u32)netJoined(&mpNet) << 1) | ((u32)nifiReady() << 2) | ((u32)(frame >> 4) << 3)) : 0;
#endif
#ifdef NIFI_STATS
    case 2:  return mpOn ? (0x80000000u | (u32)(frame >> 4)) : 0;
#else
    case 2:  return (mpOn && nlogStatus() != NLOG_OFF) ? (0x80000000u | (u32)nlogStatus() | ((nlogBytes() >> 10) << 4) | ((u32)(nlogLost() > 0) << 3)) : 0;
#endif
    case 4: case 5: return texBytes * 7u + (u32)scene * 131u + loadTicks;
    case 14: return riding ? (2u + (u32)(bp.pitch > 0)) : (pa.sprintBlend > 2048 || sprintLatch) ? 1u : 0u;
    case 24: return riding ? (2u + (bp.boostT > 0 ? 1u : bp.boostCool > 0 ? 2u : 0u)) : 0u;
    case 17: promptNow = promptText(); return ((u32)(uintptr_t)promptNow) * 31u + (talkTimer ? 1u : 0u) + msgSerial * 7919u;
#ifdef SCRIPT_DEBUG_QUEST
    case 2: return (u32)(frame >> 2);
#endif
    case 19:
#ifdef SCRIPT_GR_DEBUG
        if (scene == SC_ARENA && !riding) return 0x40000000u | ((u32)grDrawFull << 8) | (u32)grDrawHusk | ((u32)grStuck << 12) | ((u32)grNear << 16) | ((u32)grMeanD << 20) ^ ((u32)grSwings << 4) ^ ((u32)grLastNh << 2);
#endif
        return riding ? 0x80000000u | ((u32)(bp.spd * 600.0f) << 8) | (u32)(bp.boost * 100.0f) | ((u32)(bp.pitch > 0) << 20) : (u32)(uintptr_t)animName;
    case 20: return (u32)(frame >> 3);                    /* polygons: refreshed 7 times a second */
    case 21: return (u32)(frame >> 2);                    /* position: 15 times a second */
    case 22: return (u32)chaseCaughtCount | ((u32)chaseDone() << 8) | 0x40u;
    case 23: return (u32)gameFps;
#if defined(SCRIPT_FUZZ) || defined(SCRIPT_EFUZZ) || defined(SCRIPT_DEBUG_DOOR) || defined(SCRIPT_DEBUG_ENEMY) || defined(SCRIPT_DEBUG_ITEM) || defined(SCRIPT_DEBUG_TRANS)
    case 2: case 3: return (u32)(frame >> 2);
#endif
    default: return 0;
    }
}

#define T10(x) (int)((x) / 10), (int)((x) % 10)
static void hudPrint(int r) {
    switch (r) {
    case 0:
        iprintf("\x1b[0;1H\x1b[39mpups ");
        for (int i = 0; i < CH_NPUP; i++) iprintf(i < chaseCaughtCount ? "\x1b[32m#" : "\x1b[37m.");
        iprintf("\x1b[39m            ");
        break;
    case 1:  break;
#if !(defined(SCRIPT_FUZZ) || defined(SCRIPT_EFUZZ) || defined(SCRIPT_DEBUG_DOOR) || defined(SCRIPT_DEBUG_ENEMY) || defined(SCRIPT_DEBUG_ITEM) || defined(SCRIPT_DEBUG_TRANS))
    case 3:  if (mpOn) {
                 const char *st = netJoined(&mpNet) ? "link"
                     : nifiReady() ? (mpNet.role == NET_ROLE_HOST ? "waiting for p2.." : "waiting for p1..")
                     : !nifiActive() ? "norad"
                     : nifiClientPhase() == 2 ? "joining.." : "searching..";     /* client with the radio on, not associated yet */
                 iprintf("\x1b[3;1H\x1b[36mmp %s %-16s", mpNet.role == NET_ROLE_HOST ? "H" : "C", st);
                 if (!nifiActive()) iprintf(" e%d", nifiFailCode());
#ifdef NIFI_STATS
                 else { int fr, dr, ll; nifiStats(&fr, &dr, &ll); iprintf(" c%d d%d l%d t%d ", fr % 1000, dr % 1000, ll / 10, ll % 10); }
#endif
                 if (guest.live) iprintf(" g%d,%d ", (int)(guest.x * 10), (int)(guest.z * 10));
             }
             break;
#endif
#ifdef NIFI_STATS
    case 2:  if (mpOn) iprintf("\x1b[2;1H\x1b[33m%-31s", nifiStatLine()); break;
#else
    case 2:  if (mpOn && nlogStatus() != NLOG_OFF) {                  /* the SD-card log: which file, how much (SELECT = mark) */
                 char lb[24];                                       /* at most 18 columns: the X-button label starts at column 19 */
                 if (nlogStatus() == NLOG_OK) snprintf(lb, sizeof lb, "log %.8s %uK%s", nlogName(), (unsigned)(nlogBytes() >> 10), nlogLost() ? "!" : "");
                 else snprintf(lb, sizeof lb, "%s", nlogStatus() == NLOG_NOSD ? "log: no SD card" : "log: card error");
                 iprintf("\x1b[2;1H\x1b[35m%-18s", lb);
             }
             break;
#endif
    case 13: iprintf("\x1b[13;1H\x1b[37mu%d.%d c%d.%d w%d.%d o%d.%d ", T10(profShow[PF_UPD]), T10(profShow[PF_CAM]), T10(profShow[PF_WORLD]), T10(profShow[PF_OTHER])); break;
    case 4:  iprintf("\x1b[4;19H\x1b[37mtex %3dK  ", (int)(texBytes >> 10)); break;
    case 5:  iprintf("\x1b[5;19H\x1b[37m%s ld %3dms", scene == SC_MEADOW ? "A" : scene == SC_SNOW ? "B" : scene == SC_ARENA ? "R" : scene == SC_TOWER ? "T" : "L", (int)(loadTicks * 1000u / 32728u)); break;
    case 24: if (riding) iprintf(bp.boostT > 0 ? "\x1b[2;19H\x1b[32m[ X ]\x1b[39m BOOST!   " : bp.boostCool > 0 ? "\x1b[2;19H\x1b[30m[ X ]\x1b[39m boost..  " : "\x1b[2;19H\x1b[35m[ X ]\x1b[39m boost    ");
             else iprintf("\x1b[2;19H\x1b[35m[ X ]\x1b[39m boost    ");
             break;
    case 14: if (riding) { iprintf(bp.pitch > 0 ? "\x1b[14;19H\x1b[32m[ Y ]\x1b[39m wheelie* " : "\x1b[14;19H\x1b[35m[ Y ]\x1b[39m wheelie  "); break; }
             iprintf(pa.sprintBlend > 2048 || sprintLatch ? "\x1b[14;19H\x1b[32m[ Y ]\x1b[39m sprint*" : "\x1b[14;19H\x1b[35m[ Y ]\x1b[39m sprint "); break;
    case 15: iprintf("\x1b[15;1H\x1b[37mplr %d.%d bld %d.%d sub %d.%d ", T10(profShow[PF_PLAYER]), T10(profBuildShow), T10(profSubShow)); break;
    case 16: iprintf("\x1b[16;1H\x1b[37mfl %d.%d hud %d.%d en %d.%d ", T10(profShow[PF_FLUSH]), T10(profShow[PF_HUD]), T10(profShow[PF_EN])); break;
    case 17:
        iprintf("\x1b[17;1H\x1b[39m\x1b[2K");
        if (talkTimer) iprintf("\x1b[36m\"%s\"", promptNow);
        else           iprintf("%s", promptNow);
        break;
    case 18:
#if defined(SCRIPT_EFUZZ)
        iprintf("\x1b[18;1H\x1b[33mR%ld T%ld U%ld bad %ld k%ld  ", efzReach, efzTimeout, efzUnreach, efzBad, efzSteps / 1000);
#elif defined(SCRIPT_FUZZ)
        iprintf("\x1b[18;1H\x1b[33mfuzz %ld bad %ld   ", fuzzFrames, fuzzBad);
#else
        iprintf("\x1b[18;1H\x1b[37mworst frame %d.%d ms (16.7)  ", T10(profWorstShow));
#endif
        break;
    case 19: if (riding) { const int sp = (int)(bp.spd * 600.0f);      /* the speedometer: units per second x 10 */
                 iprintf("\x1b[19;1H\x1b[37mspeed %2d.%d boost %3d%% ", sp / 10, sp % 10, (int)(bp.boost * 100.0f)); }
#ifdef SCRIPT_GR_DEBUG
             else if (scene == SC_ARENA) iprintf("\x1b[19;1H\x1b[37mf%d h%d s%d n%d d%d.%d sw%d/%d   ", grDrawFull, grDrawHusk, grStuck, grNear, grMeanD / 10, grMeanD % 10, grSwings, grLastNh);
#endif
             else iprintf("\x1b[19;1H\x1b[37manim %-24s", animName);
             break;
    case 20: iprintf("\x1b[20;1H\x1b[37mpoly %4d/2048 max %4d  ", polyUsed, polyMax); break;
    case 21:
        iprintf("\x1b[21;1H\x1b[37mpos %d.%d/%d.%d y%d.%d yaw%d cam%d",
                (int)px, abs((int)(px * 10) % 10), (int)pz, abs((int)(pz * 10) % 10),
                (int)py, abs((int)(py * 10) % 10), (yawI * 360) / 32768, (camYawI * 360) / 32768);
        iprintf("\x1b[K");
        break;
    case 22:
        if (chaseDone()) iprintf("\x1b[22;1H\x1b[32m obj: all three safe!     \x1b[39m");
        else             iprintf("\x1b[22;1H\x1b[37m obj: round up the pups %d/3", chaseCaughtCount);
        break;
    case 23: iprintf("\x1b[23;1H\x1b[37mbuild %s  fps %2d \x1b[39m", __TIME__, gameFps); break;
#ifdef SCRIPT_DEBUG_QUEST
    case 2:  iprintf("\x1b[2;1H\x1b[37msw%d st%d mt%d dr%d lk%d e%d h%d  ", swordState, pieceState, mantleDone, doorState, !doorUnlocked, estate, ehp); break;
#elif defined(SCRIPT_DEBUG_DOOR)
    case 2:  iprintf("\x1b[2;1H\x1b[37mdoor s%d t%3d ang%6d y%d  ", doorState, (int)(doorT * 100.0f), doorAng, (int)(py * 100.0f)); break;
    case 3:  iprintf("\x1b[3;1H\x1b[37mwater %s tex frame %d ", waterOk() ? "ok" : "FAILED", (frame / 6) % WATER_FRAMES); break;
#elif defined(SCRIPT_EFUZZ)
    case 3:  iprintf("\x1b[3;1H\x1b[37m1st@%d box%d enemyHits%d  ", efzBadAt, efzBadBox, efzBadEH); break;
    case 7:  iprintf("\x1b[7;1H\x1b[37mT@%d E%d,%d P%d,%d     ", efzTAt, (int)(efzTEX * 10), (int)(efzTEZ * 10), (int)(efzTX * 10), (int)(efzTZ * 10)); break;
    case 8:  iprintf("\x1b[8;1H\x1b[37mhave%d i%d/%d s%d ag%d los%d h%d a%d ", efzTHave, efzTI, efzTN, efzTSearch, efzTAggro, efzTLos, efzTHit, efzTAtk); break;
    case 9:  iprintf("\x1b[9;1H\x1b[37mE %d,%d  B %d,%d %dx%d    ", (int)(efzBadX * 10), (int)(efzBadZ * 10), (int)(efzBoxX * 10), (int)(efzBoxZ * 10), (int)(efzBoxW * 10), (int)(efzBoxD * 10)); break;
    case 12: iprintf("\x1b[12;1H\x1b[37mtop%d h%d nb%d      ", (int)(efzBoxTop * 100), (int)(efzBoxH * 100), nbox); break;
#elif defined(SCRIPT_DEBUG_TRANS)
    case 3:  iprintf("\x1b[3;1H\x1b[37mtrans %d t%2d sc%d f%3d  ", trans, transT, scene, frame); break;
#elif defined(SCRIPT_DEBUG_ITEM)
    case 2: {
        float dd = (ix - dbgX0) * (ix - dbgX0) + (iz - dbgZ0) * (iz - dbgZ0);
        int cm = (int)(((s64)sqrtf32(floattof32(dd)) * 100) >> 12);
        iprintf("\x1b[2;1H\x1b[37mslid %d.%02d r%d f%d  ", cm / 100, cm % 100, itemRest, (dbgStopFrame ? dbgStopFrame : frame) - dbgRelFrame);
        break; }
#elif defined(SCRIPT_DEBUG_ENEMY)
    case 2:  iprintf("\x1b[2;1H\x1b[37me%d,%d s%d h%d p%d/%d x%d a%d ", (int)(ex*10), (int)(ez*10), estate, ehp, eHavePath ? ePathI : -1, navPathLen(), eLastExp, eAggro); break;
    case 7:  iprintf("\x1b[7;1H\x1b[37mblk(+z)%d blk(-x)%d blk(+x)%d  ", enemyBlocker(ex, ez + 0.03f), enemyBlocker(ex - 0.03f, ez), enemyBlocker(ex + 0.03f, ez)); break;
    case 8:  iprintf("\x1b[8;1H\x1b[37mx%d z%d -> %d,%d m%d     ", (int)(ex * 100), (int)(ez * 100), (int)(eDbgTX * 100), (int)(eDbgTZ * 100), eDbgMode); break;
    case 9:  iprintf("\x1b[9;1H\x1b[37merr%d turn%d ask %d,%d got %d,%d     ", eDbgErr, eDbgTurnOnly, (int)(eDbgRX * 10000), (int)(eDbgRZ * 10000), (int)(eDbgAX * 10000), (int)(eDbgAZ * 10000)); break;
#endif
    }
}

static void drawHud(void) {
    static u32 lastKey[HUD_NROWS];
    static u32 valid;
    static int cursor;
    if (frame == 1 || hudReset) { hudStatic(); valid = 0; hudReset = 0; }
    int budget = HUD_ROWS_PER_FRAME;
    for (int n = 0; n < HUD_NROWS && budget; n++) {
        int r = (cursor + n) % HUD_NROWS;
        if (!DEV_HUD && devRow(r)) continue;                 /* the tuning read-out is a dev build only */
        u32 k = hudKey(r);
        if (k == 0 && !(valid & (1u << r)) && (r < 13 && r > 1 && r != 2 && r != 3 && r != 4 && r != 5 && r != 7 && r != 8 && r != 9 && r != 12)) continue;   /* no dynamic content on static rows */
        if ((valid & (1u << r)) && k == lastKey[r]) continue;
        lastKey[r] = k; valid |= 1u << r;
        hudPrint(r);
        budget--;
        cursor = r + 1;
    }
}

/* ---- frame-rate meter ----------------------------------------------------------
   Real game frames per second, from hardware timers (works on a real DS too).
   Counts loop iterations, not vblanks: a frame that overruns 1/60 s makes the
   loop wait for the next vblank, so a slow scene reads 30 here while an emulator
   or the console would still report 60 display refreshes. TIMER0 runs at
   32.728 kHz (bus clock / 1024) and TIMER1 counts its overflows -> 32-bit tick. */
static void fpsInit(void) {
    TIMER_DATA(0) = 0; TIMER_DATA(1) = 0;
    TIMER_CR(0) = TIMER_ENABLE | TIMER_DIV_1024;
    TIMER_CR(1) = TIMER_ENABLE | TIMER_CASCADE;
}
static u32 fpsTicks(void) {
    u32 hi, lo;
    do { hi = TIMER_DATA(1); lo = TIMER_DATA(0); } while (hi != TIMER_DATA(1));
    return (hi << 16) | lo;
}
static uint64_t nlogClockUs(void) { return (uint64_t)fpsTicks() * 1000000ull / 32728ull; }
static void fpsTick(void) {
    static u32 t0; static int n;
    n++;
    u32 now = fpsTicks();
    if (now - t0 >= 32728) {                     /* one second elapsed */
        gameFps = (int)(((u64)n * 32728 + (now - t0) / 2) / (now - t0));
        t0 = now; n = 0;
    }
}

#ifdef SCRIPT_FUZZ
/* Collision fuzz, run by the real game code (compiled out of real builds): random walking
   and jumping, half of it aimed at a random solid, restarting at random places with the
   door alternately open and closed. Every frame in which the player's box overlaps any
   solid counts as a violation. The result is printed on the HUD. */
static int fuzzHold, fuzzMove, fuzzSprint;
static void fuzzStep(void) {
    if (fuzzFrames % 900 == 0) {
        px = boundsX0 + (float)(rnd16() % (int)((boundsX1 - boundsX0) * 100.0f)) * 0.01f;
        pz = boundsZ0 + (float)(rnd16() % (int)((boundsZ1 - boundsZ0) * 100.0f)) * 0.01f;
        py = 3.5f; vy = 0.0f;
        int open = (int)((fuzzFrames / 900) & 1);
        if (inMeadow()) {
            doorState = open ? 2 : 0; doorT = open ? 1.0f : 0.0f; doorSign = (rnd16() & 1) ? 1 : -1;
            doorAng = open ? doorSign * 8192 : 0; doorAabb();
        }
    }
    if (inMeadow() && fuzzFrames % 120 == 60) {                            /* keep it swinging, both ways */
        if (doorState == 0) { doorSign = (rnd16() & 1) ? 1 : -1; doorState = 1; }
        else if (doorState == 2) doorState = 3;
    }
    if (fuzzHold-- <= 0) {
        fuzzHold = 15 + rnd16() % 50;
        fuzzMove = (rnd16() % 4) != 0;
        fuzzSprint = rnd16() & 1;
        if (rnd16() & 1) {                                   /* aim at something solid */
            const Box *tb = &boxes[rnd16() % nbox];
            camYawI = camYawGoal = angleOf(tb->cx - px, tb->cz - pz);
        } else camYawI = camYawGoal = rnd16() & 32767;
    }
    keys = fuzzMove ? KEY_UP : 0;
    if (fuzzSprint) keys |= KEY_Y;                           /* half the time at sprint speed */
    if (rnd16() % 100 < 4) keys |= KEY_A;
    tMoving = 0;
    frame++;
    updateWorld();
    updatePlayer();
    fuzzFrames++;
    if (hitAny(px, py, pz)) fuzzBad++;
}

#endif

#ifdef SCRIPT_EFUZZ
/* Enemy fuzzer. The enemy and a target are dropped on random free nav cells; he chases it; when he reaches it (or gives up after
   1,800 steps) it moves elsewhere. Every step it checks, with the PLAYER's collision test (a separate implementation with a
   smaller radius, so if he overlaps by that much he is really inside something), whether he is inside a solid. It also counts how
   many targets were reached, timed out, or unreachable (the search itself says so). */
static int efzFreePoint(float *ox, float *oz) {
    for (int tries = 0; tries < 400; tries++) {
        float x = boundsX0 + (float)(rnd16() % (int)((boundsX1 - boundsX0) * 100.0f)) * 0.01f;
        float z = boundsZ0 + (float)(rnd16() % (int)((boundsZ1 - boundsZ0) * 100.0f)) * 0.01f;
        if (x > 5.0f) continue;                                          /* the meadow only (the door stays shut to him) */
        buildNear(x, z);
        if (!navBlockedAt(q8(x), q8(z)) && !hitAny(x, 0.0f, z)) { *ox = x; *oz = z; return 1; }
    }
    return 0;
}
static void efuzzStep(void) {
    if (efzSteps == 0) { float x, z; if (efzFreePoint(&x, &z)) { ex = x; ez = z; ey = 0.0f; } estate = 0; hp = MAX_HP; invuln = 99999; }
    if (efzTargetT > 1800 || (px - ex) * (px - ex) + (pz - ez) * (pz - ez) < 1.3f * 1.3f) {
        if (efzTargetT <= 1800) efzReach++;
        else if (efzSteps > 0) {
            efzTimeout++;
            if (efzTimeout == 1) {
                efzTX = px; efzTZ = pz; efzTEX = ex; efzTEZ = ez; efzTHave = eHavePath; efzTI = ePathI; efzTN = navPathLen(); efzTSearch = eSearching;
                efzTAggro = eAggro; efzTAt = (int)efzSteps; efzTAtk = eAtkT; efzTLos = navLos(q8(ex), q8(ez), q8(px), q8(pz)); efzTHit = enemyHits(ex, ez);
            }
        }
        for (int tries = 0; tries < 30; tries++) {                       /* a new target the search can actually reach */
            float x, z; if (!efzFreePoint(&x, &z)) break;
            int sx, sz, gx, gz; navCellOf(q8(ex), q8(ez), &sx, &sz); navCellOf(q8(x), q8(z), &gx, &gz);
            navStart(sx, sz, gx, gz); int r; do { r = navStep(1000000); } while (r == 0);
            if (r == 1) { px = x; pz = z; py = 0.0f; break; }
            efzUnreach++;
        }
        efzTargetT = 0; eHavePath = 0; eSearching = 0; eRepathT = 0; eAtkT = 0; eatkCool = 0;
    }
    frame++; invuln = 99999; hp = MAX_HP;
    updateEnemy();
    efzTargetT++; efzSteps++;
    buildNear(ex, ez);
    if (hitAny(ex, ey, ez)) {
        efzBad++;
        if (efzBad == 1) {                                                  /* remember the first one: where, and against what */
            efzBadX = ex; efzBadZ = ez; efzBadEy = ey; efzBadAt = (int)efzSteps; efzBadEH = enemyHits(ex, ez); efzBadEstate = estate;
            for (int k = 0; k < nearN; k++) if (overlapsBox(&boxes[nearIdx[k]], ex, ey, ez)) { const Box *bb = &boxes[nearIdx[k]]; efzBadBox = nearIdx[k]; efzBoxX = bb->cx; efzBoxZ = bb->cz; efzBoxW = bb->w; efzBoxD = bb->d; efzBoxTop = bb->topY; efzBoxH = bb->h; break; }
        }
    }
}
#endif

/* generated from the layout script; edit freely */
static const float treePos[][2] = {
    {-9.00f, -14.00f},
    {-13.00f, -15.50f},
    {-19.50f, -15.50f},
    {-24.00f, -11.00f},
    {-24.00f, -3.00f},
    {-23.00f, 4.00f},
    {-24.00f, 10.00f},
    {-22.00f, 14.50f},
    {-16.00f, 16.00f},
    {-12.00f, 14.00f},
    {-7.50f, 15.50f},
    {-9.00f, 8.50f},
    {-15.50f, 8.00f},
    {-18.50f, 4.50f},
    {-14.50f, 0.20f},
    {-21.50f, 8.50f},
    {-6.50f, -11.00f},
    {-9.50f, -8.20f}
};
static const float rockDef[][5] = {
    {-8.50f, -3.80f, 1.60f, 1.20f, 0.90f},
    {-12.50f, 4.50f, 1.30f, 1.50f, 0.70f},
    {-20.50f, 0.50f, 2.20f, 1.60f, 1.15f},
    {-9.50f, 10.50f, 1.50f, 1.50f, 0.80f},
    {-18.50f, 12.50f, 1.80f, 1.30f, 0.95f},
    {-23.50f, -14.00f, 1.40f, 1.40f, 0.80f},
    {-6.50f, 6.50f, 1.10f, 1.10f, 0.60f}
};
static const float meadowCoin[][3] = {
    {-7.00f, 0.00f, -2.20f},
    {-9.00f, 0.00f, -2.20f},
    {-11.00f, 0.00f, -2.20f},
    {-13.00f, 0.00f, -2.20f},
    {-15.00f, 0.00f, -2.20f},
    {-17.00f, 0.00f, -2.20f},
    {-19.00f, 0.00f, -2.20f},
    {-21.00f, 0.00f, -2.20f},
    {-23.00f, 0.00f, -2.20f},
    {-7.80f, 0.00f, -8.00f},
    {-11.90f, 0.00f, -0.90f},
    {-16.00f, 0.00f, 0.20f},
    {-20.10f, 0.00f, -0.90f},
    {-23.10f, 0.00f, -3.90f},
    {-24.20f, 0.00f, -8.00f},
    {-23.10f, 0.00f, -12.10f},
    {-16.00f, 0.00f, -16.20f},
    {-11.90f, 0.00f, -15.10f},
    {-8.90f, 0.00f, -12.10f},
    {-19.85f, 0.70f, -8.00f},
    {-12.15f, 0.70f, -8.00f},
    {-18.80f, 1.40f, -8.00f},
    {-13.20f, 1.40f, -8.00f},
    {-17.50f, 2.10f, -8.00f},
    {-14.50f, 2.10f, -8.00f},
    {-16.00f, 2.80f, -8.00f}
};

static const float snowTree[][2] = {
    {-9.50f, -4.00f},
    {-10.00f, 0.00f},
    {-9.00f, 4.50f},
    {-10.00f, 8.00f},
    {-5.50f, 8.20f},
    {-1.00f, 7.50f},
    {3.50f, 8.50f},
    {9.50f, 7.50f},
    {10.50f, -1.50f},
    {6.00f, -5.50f},
    {-6.50f, -6.00f},
    {-6.00f, -1.00f},
    {0.00f, 3.80f}
};
static const float snowCoin[][2] = {
    {0.00f, -5.00f},
    {0.00f, -3.80f},
    {0.60f, -2.60f},
    {1.80f, -1.60f},
    {3.40f, -1.20f},
    {5.00f, -1.00f},
    {6.40f, -1.00f},
    {-2.60f, 0.20f},
    {-3.40f, 1.80f},
    {-3.20f, 3.60f},
    {-2.20f, 5.00f},
    {-0.20f, 5.80f},
    {3.60f, 6.20f},
    {5.40f, 6.20f},
    {7.20f, -3.50f},
    {8.60f, -3.20f},
    {-8.00f, 6.50f},
    {-7.20f, 0.90f},
    {-7.60f, -2.20f}
};

/* ---- building a scene ------------------------------------------------------------------------------ */
static int xmasTree = -1;
static Coin savedCoins[SC_COUNT][MAX_COINS];                /* a scene's coins as you left them */
static u8 sceneVisited[SC_COUNT];
static float sceneSpawn[SC_COUNT][3] = { { 0.0f, 0.0f, 16384.0f }, { 0.0f, -6.2f, 8192.0f }, { 0.0f, 0.0f, 8192.0f }, { 0.0f, 10.5f, 24576.0f }, { 0.0f, 6.6f, 24576.0f } };   /* x, z, yaw: 0 = +x, 8192 = +z, 16384 = -x, 24576 = -z */

static void addDeco(float cx, float cz, float w, float d, float top, float h, int r, int g, int b) {
    if (ndeco < MAX_DECO) deco[ndeco++] = (Box){ cx, cz, w, d, top, h, (u8)r, (u8)g, (u8)b, 0 };
}
static int addBox(int *n, float cx, float cz, float w, float d, float top, float h, int r, int g, int b, int flags) {
    boxesB[*n] = (Box){ cx, cz, w, d, top, h, (u8)r, (u8)g, (u8)b, (u8)flags };
    return (*n)++;
}

/* scene A: the meadow. Rocks, tree trunks, crowns and the flag are filled in here; everything else is in the static table. */
static void buildMeadow(void) {
    boxes = boxesA; nbox = BX_COUNT;
    for (int i = 0; i < NROCK; i++) {
        Box *b = &boxes[BX_ROCK0 + i];
        u8 g = (u8)(118 + (i * 17) % 28);
        *b = (Box){ rockDef[i][0], rockDef[i][1], rockDef[i][2], rockDef[i][3], rockDef[i][4], rockDef[i][4], g, (u8)(g - 4), (u8)(g - 10), 0 };
    }
    ndeco = 0;
    for (int i = 0; i < NTREE; i++) {
        float x = treePos[i][0], z = treePos[i][1];
        boxes[BX_TREE0 + i] = (Box){ x, z, 0.55f, 0.55f, 2.7f, 2.7f, 104, 72, 46, BF_TREE };         /* trunk: solid */
        float k = (float)((i * 7) % 5) * 0.05f;                                                 /* a little variety */
        addDeco(x, z, 2.3f, 2.3f, 4.0f, 1.3f, 52 + k * 80, 118 + k * 60, 62);                    /* crown */
        addDeco(x, z, 1.4f, 1.4f, 4.9f, 0.9f, 66 + k * 80, 138 + k * 60, 74);                    /* top */
    }
    treeBase = BX_TREE0; treeCount = NTREE; xmasTree = -1;
    addDeco(-16.0f, -8.0f, 0.18f, 0.18f, 6.2f, 3.4f, 226, 220, 200);                             /* the flag on the hill: pole */
    addDeco(-16.0f, -7.55f, 0.06f, 0.9f, 6.2f, 0.7f, 200, 50, 50);                               /* and a red pennant */
    addDeco(-0.95f, ARENA_GATE_Z, 0.34f, 0.34f, 3.0f, 0.4f, 255, 150, 40);                       /* a flame on each post of the dark gateway */
    addDeco( 0.95f, ARENA_GATE_Z, 0.34f, 0.34f, 3.0f, 0.4f, 255, 150, 40);
    addDeco(-0.95f, ARENA_GATE_Z, 0.18f, 0.18f, 3.3f, 0.4f, 255, 214, 90);
    addDeco( 0.95f, ARENA_GATE_Z, 0.18f, 0.18f, 3.3f, 0.4f, 255, 214, 90);
    addDeco(TOWER_GATE_X - 0.95f, TOWER_GATE_Z, 0.34f, 0.34f, 3.0f, 0.4f, 120, 220, 255);
    addDeco(TOWER_GATE_X + 0.95f, TOWER_GATE_Z, 0.34f, 0.34f, 3.0f, 0.4f, 120, 220, 255);
    addDeco(TOWER_GATE_X - 0.95f, TOWER_GATE_Z, 0.18f, 0.18f, 3.3f, 0.4f, 235, 250, 255);
    addDeco(TOWER_GATE_X + 0.95f, TOWER_GATE_Z, 0.18f, 0.18f, 3.3f, 0.4f, 235, 250, 255);
    portals[0] = (Portal){ 0.0f, 7.0f, 0.70f, 0.45f, SC_SNOW, 0.0f, -6.2f, 8192, 240, 190, 90, 0 };       /* arrive facing +z */
    portals[1] = (Portal){ 0.0f, ARENA_GATE_Z, 0.70f, 0.45f, SC_ARENA, sceneSpawn[SC_ARENA][0], sceneSpawn[SC_ARENA][1], 24576, 200, 40, 170, 1 };   /* the magic one */
    portals[2] = (Portal){ TOWER_GATE_X, TOWER_GATE_Z, 0.70f, 0.45f, SC_TOWER, sceneSpawn[SC_TOWER][0], sceneSpawn[SC_TOWER][1], 24576, 60, 180, 230, 1 };   /* the tower */
    nportal = 3;
    boundsX0 = -25.0f; boundsX1 = 14.0f; boundsZ0 = -17.0f; boundsZ1 = 17.0f;
    doorAabb();
    enemyBuildNav();
}

/* scene B: the snow yard (24 x 20), filled in at run time into boxesB. */
static void buildSnow(void) {
    int n = 0;
    boxes = boxesB;
    addBox(&n, 0.0f, 0.0f, 24.0f, 20.0f, 0.0f, 0.5f, 200, 210, 226, BF_GRASS);                  /* the snow floor (textured) */
    addBox(&n, 0.0f, -10.3f, 24.6f, 0.6f, 2.4f, 2.4f, 176, 184, 200, 0);                         /* boundary walls: too tall to jump */
    addBox(&n, 0.0f,  10.3f, 24.6f, 0.6f, 2.4f, 2.4f, 176, 184, 200, 0);
    addBox(&n, -12.3f, 0.0f, 0.6f, 21.2f, 2.4f, 2.4f, 176, 184, 200, 0);
    addBox(&n,  12.3f, 0.0f, 0.6f, 21.2f, 2.4f, 2.4f, 176, 184, 200, 0);
    addBox(&n, -0.95f, -8.0f, 0.5f, 0.5f, 2.4f, 2.4f, 150, 152, 168, 0);                         /* the gateway back: posts, lintel, wall */
    addBox(&n,  0.95f, -8.0f, 0.5f, 0.5f, 2.4f, 2.4f, 150, 152, 168, 0);
    addBox(&n,  0.00f, -8.0f, 2.4f, 0.5f, 2.9f, 0.5f, 170, 172, 188, 0);
    addBox(&n, -2.70f, -8.0f, 3.0f, 0.5f, 2.4f, 2.4f, 182, 190, 206, 0);
    addBox(&n,  2.70f, -8.0f, 3.0f, 0.5f, 2.4f, 2.4f, 182, 190, 206, 0);
    addBox(&n, 7.5f, 2.5f, 5.0f, 4.0f, 2.6f, 2.6f, 140, 92, 62, 0);                              /* the cottage */
    addBox(&n, -5.0f, 3.0f, 1.2f, 1.2f, 0.90f, 0.90f, 238, 242, 250, 0);                         /* a snowman: three stacked solids */
    addBox(&n, -5.0f, 3.0f, 0.9f, 0.9f, 1.55f, 0.65f, 240, 244, 252, 0);
    addBox(&n, -5.0f, 3.0f, 0.65f, 0.65f, 2.10f, 0.55f, 244, 247, 254, 0);
    addBox(&n,  0.8f, 1.2f, 4.0f, 3.0f, 0.06f, 0.06f, 150, 190, 224, 0);                         /* a frozen pond: a thin slab you can walk on */
    addBox(&n, -3.0f, -3.2f, 1.4f, 1.2f, 0.80f, 0.80f, 206, 212, 226, 0);                         /* snowy boulders */
    addBox(&n,  2.5f,  5.5f, 1.2f, 1.2f, 0.60f, 0.60f, 206, 212, 226, 0);
    addBox(&n, -9.0f, -7.0f, 1.6f, 1.3f, 0.95f, 0.95f, 200, 206, 220, 0);
    addBox(&n, 10.0f, -6.0f, 1.3f, 1.3f, 0.70f, 0.70f, 206, 212, 226, 0);
    treeBase = n; treeCount = (int)(sizeof(snowTree) / sizeof(snowTree[0])); xmasTree = treeCount - 1;
    ndeco = 0;
    for (int i = 0; i < treeCount; i++) {
        float x = snowTree[i][0], z = snowTree[i][1], k = (float)((i * 7) % 5) * 0.05f;
        addBox(&n, x, z, 0.55f, 0.55f, 2.7f, 2.7f, 88, 62, 44, BF_TREE);
        addDeco(x, z, 2.3f, 2.3f, 4.0f, 1.3f, 30 + k * 40, 80 + k * 40, 62);                      /* dark pine crown */
        addDeco(x, z, 1.4f, 1.4f, 4.9f, 0.9f, 206, 224, 232);                                       /* snow-covered top */
    }
    nbox = n;
    { /* the Christmas tree (the last one): baubles on the crown, a star on top. Each row: dx, dz, y, colour */
      static const float bo[][4] = { {-0.5f,-1.20f,3.2f,0}, {0.4f,-1.20f,3.7f,1}, {-0.1f,-1.20f,2.9f,2}, {0.7f,-1.20f,2.8f,3},
                                     {-1.20f,-0.4f,3.4f,1}, {-1.20f,0.5f,3.0f,0}, {1.20f,-0.3f,3.6f,2}, {1.20f,0.6f,3.1f,3},
                                     {-0.9f,-0.9f,4.1f,2}, {0.9f,-0.8f,4.1f,0}, {0.0f,0.95f,4.1f,1} };
      static const u8 bc[4][3] = { {226, 40, 44}, {244, 206, 70}, {70, 112, 236}, {240, 120, 190} };
      const float tx = snowTree[xmasTree][0], tz = snowTree[xmasTree][1];
      for (int i = 0; i < (int)(sizeof(bo) / sizeof(bo[0])); i++) {
          const u8 *c = bc[(int)bo[i][3]];
          addDeco(tx + bo[i][0], tz + bo[i][1], 0.2f, 0.2f, bo[i][2] + 0.1f, 0.2f, c[0], c[1], c[2]);
      }
      addDeco(tx, tz, 0.34f, 0.34f, 5.3f, 0.36f, 255, 224, 90);                                     /* the star */
    }
    /* the snowman's face and the cottage's trim: decoration only */
    addDeco(-5.0f, 3.0f, 0.70f, 0.70f, 2.45f, 0.30f, 34, 32, 44);  addDeco(-5.0f, 3.0f, 0.95f, 0.95f, 2.15f, 0.08f, 34, 32, 44);   /* hat */
    addDeco(-5.0f, 2.60f, 0.10f, 0.26f, 1.85f, 0.10f, 240, 130, 30);                                                                 /* nose */
    addDeco(-5.15f, 2.68f, 0.10f, 0.10f, 2.0f, 0.10f, 30, 30, 34); addDeco(-4.85f, 2.68f, 0.10f, 0.10f, 2.0f, 0.10f, 30, 30, 34);   /* eyes */
    addDeco(-5.0f, 3.0f, 0.80f, 0.80f, 1.62f, 0.12f, 200, 40, 50);                                                                   /* scarf */
    addDeco(7.5f, 2.5f, 5.8f, 4.8f, 3.5f, 0.9f, 236, 240, 248);                                                                      /* snowy roof */
    addDeco(9.2f, 3.6f, 0.7f, 0.7f, 4.4f, 1.2f, 120, 84, 72);                                                                        /* chimney */
    addDeco(4.97f, 2.5f, 0.08f, 1.0f, 1.9f, 1.9f, 86, 52, 34);                                                                       /* door */
    addDeco(4.97f, 1.1f, 0.08f, 0.8f, 1.9f, 0.7f, 250, 204, 96); addDeco(4.97f, 3.9f, 0.08f, 0.8f, 1.9f, 0.7f, 250, 204, 96);      /* lit windows */
    portals[0] = (Portal){ 0.0f, -8.0f, 0.70f, 0.45f, SC_MEADOW, 0.0f, 5.2f, 24576, 110, 190, 240, 0 }; nportal = 1;
    boundsX0 = -11.0f; boundsX1 = 11.0f; boundsZ0 = -9.0f; boundsZ1 = 9.0f;
}

/* scene R: the arena. A 28 x 28 hall of dark stone: a ring of eight pillars (alternately whole and broken: the broken ones are a jump), a
   low dais in the middle, two cover walls on the flanks, a gate behind the spawn (the way home). Fourteen skeletons sleep in it
   (gruntHome). Everything is a box, there are no trees and no grass, so this scene needs no texture VRAM of its own. */
static void buildArena(void) {
    int n = 0;
    boxes = boxesB;
    addBox(&n, 0.0f, 0.0f, 28.0f, 28.0f, 0.0f, 0.5f, 70, 64, 84, 0);                               /* the floor: a plain slab */
    addBox(&n, 0.0f, -14.3f, 28.6f, 0.6f, 2.8f, 2.8f, 52, 44, 66, 0);                              /* walls: too tall to jump */
    addBox(&n, 0.0f,  14.3f, 28.6f, 0.6f, 2.8f, 2.8f, 52, 44, 66, 0);
    addBox(&n, -14.3f, 0.0f, 0.6f, 29.2f, 2.8f, 2.8f, 52, 44, 66, 0);
    addBox(&n,  14.3f, 0.0f, 0.6f, 29.2f, 2.8f, 2.8f, 52, 44, 66, 0);
    addBox(&n, -0.95f, 13.3f, 0.6f, 0.6f, 2.6f, 2.6f, 70, 56, 88, 0);                              /* the gate home: two posts and a lintel */
    addBox(&n,  0.95f, 13.3f, 0.6f, 0.6f, 2.6f, 2.6f, 70, 56, 88, 0);
    addBox(&n,  0.00f, 13.3f, 2.5f, 0.6f, 3.2f, 0.6f, 88, 70, 108, 0);
    static const float pil[8][3] = { { 7.4f, 3.1f, 3.0f }, { 3.1f, 7.4f, 0.9f }, { -3.1f, 7.4f, 3.0f }, { -7.4f, 3.1f, 0.9f },
                                     { -7.4f, -3.1f, 3.0f }, { -3.1f, -7.4f, 0.9f }, { 3.1f, -7.4f, 3.0f }, { 7.4f, -3.1f, 0.9f } };
    for (int i = 0; i < 8; i++) {
        const int tall = pil[i][2] > 2.0f;
        addBox(&n, pil[i][0], pil[i][1], 1.1f, 1.1f, pil[i][2], pil[i][2], tall ? 104 : 120, tall ? 92 : 104, tall ? 126 : 132, 0);
        if (tall) addDeco(pil[i][0], pil[i][1], 1.4f, 1.4f, pil[i][2] + 0.25f, 0.25f, 128, 112, 150);          /* a capital */
        else      addDeco(pil[i][0] + 0.2f, pil[i][1] - 0.1f, 0.5f, 0.4f, pil[i][2] + 0.12f, 0.12f, 140, 124, 146);   /* rubble on the stump */
    }
    addBox(&n, 0.0f, 0.0f, 5.0f, 5.0f, 0.35f, 0.35f, 112, 92, 124, 0);                             /* the dais: a jump up */
    addBox(&n, -10.5f, 4.0f, 0.6f, 4.0f, 1.0f, 1.0f, 96, 86, 112, 0);                              /* cover on the flanks */
    addBox(&n,  10.5f, 4.0f, 0.6f, 4.0f, 1.0f, 1.0f, 96, 86, 112, 0);
    nbox = n;
    treeBase = n; treeCount = 0; xmasTree = -1;
    ndeco = 0;
    addDeco(0.0f, 0.0f, 9.0f, 9.0f, 0.05f, 0.04f, 92, 38, 74);                                      /* a rune on the floor: two rings ... */
    addDeco(0.0f, 0.0f, 7.0f, 7.0f, 0.06f, 0.04f, 70, 64, 84);
    addDeco(0.0f, 0.0f, 3.0f, 3.0f, 0.40f, 0.05f, 200, 60, 110);                                    /* ... and a glowing slab on the dais */
    static const float brz[4][2] = { { -12.6f, -12.6f }, { 12.6f, -12.6f }, { -12.6f, 12.6f }, { 12.6f, 12.6f } };
    for (int i = 0; i < 4; i++) {                                                                     /* a brazier in each corner */
        addDeco(brz[i][0], brz[i][1], 0.9f, 0.9f, 0.9f, 0.9f, 60, 52, 72);
        addDeco(brz[i][0], brz[i][1], 0.55f, 0.55f, 1.35f, 0.45f, 255, 150, 40);
        addDeco(brz[i][0], brz[i][1], 0.28f, 0.28f, 1.7f, 0.35f, 255, 220, 100);
    }
    for (int i = 0; i < 3; i++) addDeco(-8.0f + 8.0f * i, -13.9f, 1.4f, 0.1f, 2.4f, 1.6f, 150, 30, 44);      /* red banners on the far wall */
    addDeco(-0.95f, 13.3f, 0.34f, 0.34f, 3.0f, 0.4f, 255, 150, 40);                                  /* flames on the gate posts, like the meadow's */
    addDeco( 0.95f, 13.3f, 0.34f, 0.34f, 3.0f, 0.4f, 255, 150, 40);
    portals[0] = (Portal){ 0.0f, 13.3f, 0.70f, 0.45f, SC_MEADOW, 0.0f, ARENA_GATE_Z + 1.9f, 8192, 110, 190, 240, 0 };   /* home: out in front of the dark gateway, facing away from it */
    portals[0].r = 200; portals[0].g = 40; portals[0].b = 170; portals[0].fx = 1;
    nportal = 1;
    boundsX0 = -13.5f; boundsX1 = 13.5f; boundsZ0 = -13.5f; boundsZ1 = 13.5f;
}

#include "tower_scene.inc"
/* A level from the editor (levels.h): a floor, four walls, the solid blocks, the trees (trunks contiguous, crowns first in the decoration
   list: drawTrees relies on both), the decorative blocks, the exit gate. The same boxes docs/editor/level-lib.mjs draws as the preview. */
static void levelPrepare(void) {
    const LevelDef *lv = &levelDefs[curLevel];
    sceneSpawn[SC_LEVEL][0] = lv->spawnX; sceneSpawn[SC_LEVEL][1] = lv->spawnZ; sceneSpawn[SC_LEVEL][2] = (float)lv->spawnYaw;
}

static void buildLevel(void) {
    const LevelDef *lv = &levelDefs[curLevel];
    const int snow = lv->theme == 1;
    const u8 fl[3] = { snow ? 200 : 96, snow ? 210 : 112, snow ? 226 : 88 };
    const u8 wl[3] = { snow ? 176 : 138, snow ? 184 : 130, snow ? 200 : 116 };
    const float T = 0.6f, hw = lv->w * 0.5f, hd = lv->d * 0.5f;
    int n = 0;
    boxes = boxesB;
    addBox(&n, 0.0f, 0.0f, lv->w, lv->d, 0.0f, 0.5f, fl[0], fl[1], fl[2], BF_GRASS);                       /* the floor (textured top) */
    addBox(&n, 0.0f, -hd - T * 0.5f, lv->w + 2 * T, T, 2.4f, 2.4f, wl[0], wl[1], wl[2], 0);                 /* walls: too tall to jump */
    addBox(&n, 0.0f,  hd + T * 0.5f, lv->w + 2 * T, T, 2.4f, 2.4f, wl[0], wl[1], wl[2], 0);
    addBox(&n, -hw - T * 0.5f, 0.0f, T, lv->d, 2.4f, 2.4f, wl[0], wl[1], wl[2], 0);
    addBox(&n,  hw + T * 0.5f, 0.0f, T, lv->d, 2.4f, 2.4f, wl[0], wl[1], wl[2], 0);
    for (int i = 0; i < lv->nblocks; i++) {
        const LvlBlock *b = &lv->blocks[i];
        if (b->solid && n < MAX_BOX - lv->ntrees) addBox(&n, b->x, b->z, b->w, b->d, b->top, b->top - b->bottom, b->r, b->g, b->b, 0);
    }
    treeBase = n; treeCount = lv->ntrees; xmasTree = -1;
    ndeco = 0;
    for (int i = 0; i < lv->ntrees; i++) {
        const float x = lv->trees[i].x, z = lv->trees[i].z, k = (float)((i * 7) % 5) * 0.05f;
        if (n < MAX_BOX) addBox(&n, x, z, 0.55f, 0.55f, 2.7f, 2.7f, snow ? 88 : 104, snow ? 62 : 72, snow ? 44 : 46, BF_TREE);
        if (snow) { addDeco(x, z, 2.3f, 2.3f, 4.0f, 1.3f, 30 + k * 40, 80 + k * 40, 62); addDeco(x, z, 1.4f, 1.4f, 4.9f, 0.9f, 206, 224, 232); }
        else      { addDeco(x, z, 2.3f, 2.3f, 4.0f, 1.3f, 52 + k * 80, 118 + k * 60, 62); addDeco(x, z, 1.4f, 1.4f, 4.9f, 0.9f, 66 + k * 80, 138 + k * 60, 74); }
    }
    for (int i = 0; i < lv->nblocks; i++) {
        const LvlBlock *b = &lv->blocks[i];
        if (!b->solid) addDeco(b->x, b->z, b->w, b->d, b->top, b->top - b->bottom, b->r, b->g, b->b);
    }
    nbox = n;
    nportal = 1;
    if (lv->hasExit) portals[0] = (Portal){ lv->exitX, lv->exitZ, 0.70f, 0.45f, SC_MEADOW, 0.0f, 5.2f, 24576, 240, 190, 90, 0 };
    else             portals[0] = (Portal){ 1000.0f, 1000.0f, 0.70f, 0.45f, SC_MEADOW, 0.0f, 5.2f, 24576, 240, 190, 90, 0 };   /* nowhere: it never triggers */
    boundsX0 = -hw; boundsX1 = hw; boundsZ0 = -hd; boundsZ1 = hd;
}

/* Unload the current scene and load `id`; the player appears at (ax, az) facing ayaw. Everything that is scene-specific is
   rebuilt from scratch: the solid table, the decoration, the coins and ALL of texture VRAM. */
static void loadScene(int id, float ax, float az, int ayaw) {
    u32 t0 = fpsTicks();
    if (sceneLive) {                                         /* remember what was collected here */
        memcpy(savedCoins[scene], coins, sizeof(coins));
        sceneVisited[scene] = 1;
    }
    if (id == SC_LEVEL) sceneVisited[SC_LEVEL] = 0;          /* a level always starts fresh, its coins all back */
    if (held) itemScene = id;                                /* a carried crate comes with you */
    if (riding) bikeScene = id;                              /* and so does the bike you are on */
    glResetTextures();                                       /* free every texture and palette ... */
    texBytes = 0;
#ifdef PLAYER_ALICE
    bikeInit(); texBytes += bikeBytes;                       /* the motorbike's 16 KB: in every scene, you can ride it through a door */
    skelAliceInit(); texBytes += aliceBytes;                   /* Alice's three textures are in every scene */
#endif
    scene = id; sceneLive = 1;
    if (id == SC_MEADOW) { npcInit(); waterInit(); grassInit(0); treeInit(0); buildMeadow(); }     /* ... and upload only this scene's */
#ifdef DBG_B_THEME0
    else                 { grassInit(0); treeInit(1); buildSnow(); }
#else
    else if (id == SC_LEVEL) { const int sn = levelDefs[curLevel].theme == 1; grassInit(sn); treeInit(sn); buildLevel(); }
    else if (id == SC_ARENA) { buildArena(); }
    else if (id == SC_TOWER) { buildTower(); }
    else                 { grassInit(1); treeInit(1); buildSnow(); }
#endif
    if (id == SC_TOWER) glClearColor(6, 10, 22, 31);
    else if (id == SC_ARENA) glClearColor(9, 4, 12, 31);
    else if (id == SC_MEADOW || (id == SC_LEVEL && levelDefs[curLevel].theme == 0)) glClearColor(20, 24, 40, 31); else glClearColor(44, 58, 90, 31);
    fxBuildAll();
    if (sceneVisited[id]) memcpy(coins, savedCoins[id], sizeof(coins));
    else {
        memset(coins, 0, sizeof(coins));
        if (id == SC_MEADOW) {
            for (int i = 0; i < (int)(sizeof(meadowCoin) / sizeof(meadowCoin[0])); i++)
                spawnCoin(meadowCoin[i][0], meadowCoin[i][1] + COIN_H, meadowCoin[i][2], 0, 0, 0, 1);
            spawnCoin(13.3f, 1.8f + COIN_H, 1.2f, 0, 0, 0, 1);            /* three coins on the goal ledge, for the climb */
            spawnCoin(13.9f, 1.8f + COIN_H, 1.8f, 0, 0, 0, 1);
            spawnCoin(13.3f, 1.8f + COIN_H, 2.4f, 0, 0, 0, 1);
        } else if (id == SC_ARENA) {
            /* no coins lying about: they are what the skeletons drop */
        } else if (id == SC_TOWER) {
            towerSpawnCoins();
        } else if (id == SC_LEVEL) {
            const LevelDef *lv = &levelDefs[curLevel];
            for (int i = 0; i < lv->ncoins; i++) spawnCoin(lv->coins[i].x, lv->coins[i].y + COIN_H, lv->coins[i].z, 0, 0, 0, 1);
            levelCoinsTotal = lv->ncoins;
        } else {
            for (int i = 0; i < (int)(sizeof(snowCoin) / sizeof(snowCoin[0])); i++)
                spawnCoin(snowCoin[i][0], COIN_H, snowCoin[i][1], 0, 0, 0, 1);
        }
    }
    if (id == SC_ARENA) gruntsEnter();
    if (id == SC_TOWER) towerEnter();
    if (mpOn) nlogNote("scene %d", id);
    spawnX = sceneSpawn[id][0]; spawnZ = sceneSpawn[id][1]; spawnYaw = (int)sceneSpawn[id][2];
    if (id == SC_MEADOW && !bikePlaced) { bikePlaceNear(-2.4f, 2.6f, 8192); bikePlaced = 1; }      /* its home: beside the start, side-on to the camera */
    px = ax; pz = az; py = 0.0f; vy = 0.0f; standBox = -1; grounded = 1; jumpsLeft = 2;
    yawI = faceTarget = camYawI = camYawGoal = ayaw;
    camX = px; camY = py; camZ = pz; camDist = CAM_DIST;
    buildNear(px, pz);
    loadTicks = fpsTicks() - t0;
}

/* Walking into the doorway starts a transition: fade to black, load, fade in. Input is ignored while the screen fades. */
static int tDest, tYaw; static float tX, tZ;
#ifdef SCRIPT_PINGPONG
static int pingCount;
#endif
static void checkPortal(void) {
    if (trans || py > 1.2f) return;
    for (int pi = 0; pi < nportal; pi++) {
    const Portal *pt = &portals[pi];
    float dx = px - pt->x, dz = pz - pt->z;
    if (dx < 0.0f) dx = -dx;
    if (dz < 0.0f) dz = -dz;
    if (dx < pt->hw && dz < pt->hd) {
        if (scene == SC_LEVEL) {                              /* the exit: count what you collected before the scene is torn down */
            int left = 0;
            for (int i = 0; i < MAX_COINS; i++) if (coins[i].on && coins[i].rest) left++;
            int got = levelCoinsTotal - left; if (got < 0) got = 0;
            snprintf(levelMsg, sizeof levelMsg, "level done! coins %d/%d", got, levelCoinsTotal);
        }
        trans = 1; transT = 0;
        tDest = pt->dest; tX = pt->ax; tZ = pt->az; tYaw = pt->ayaw;
        return;
    }
    }
}
static int stepTransition(void) {                             /* returns 1 if this frame should be skipped entirely */
    if (!trans) return 0;
#ifdef SCRIPT_FREEZE_AT
    if (frame > SCRIPT_FREEZE_AT) return 0;                   /* test builds: freeze the fade too, to photograph it */
#endif
    keys = 0; tMoving = 0;
    if (trans == 1) {
        setBrightness(3, -((++transT * 16) / TRANS_FRAMES));
        if (transT >= TRANS_FRAMES) trans = 2;
        return 0;
    }
    if (trans == 2) {
        swiWaitForVBlank();                                   /* let the GPU finish its last frame before VRAM is rewritten */
        loadScene(tDest, tX, tZ, tYaw);
        trans = 3; transT = 0;
        if (scene == SC_LEVEL) say(levelDefs[curLevel].name, 120);
        else if (scene == SC_MEADOW && levelMsg[0]) { say(levelMsg, 180); levelMsg[0] = 0; }
        else if (scene == SC_ARENA) { char t[40]; snprintf(t, sizeof t, "the arena: %d foes asleep", grAlive); say(t, 150); }
        else if (scene == SC_TOWER) say("the tower: climb to the top", 150);
        else say(scene == SC_MEADOW ? "back in the meadow" : "the snow yard", 90);
        return 1;
    }
    setBrightness(3, -(16 - (++transT * 16) / TRANS_FRAMES));
    if (transT >= TRANS_FRAMES) { trans = 0; setBrightness(3, 0); }
    return 0;
}

/* ---- not in part one -------------------------------------------------------------------------
   The arena, the tower, the enemy, the crate, the sword and the rune stone, the villager, the coins,
   the portals and the co-op netcode all still live in this file — the later chapters of the plan use
   them — but the puppy chase calls none of them. Referencing them from a function that is never
   called keeps the build warning-free without deleting work the next part needs. */
static void partOneUnused(void) __attribute__((unused));
static void partOneUnused(void) {
    (void)npcLines; (void)talkLine;
    updateItem(); updateSword(); updateNpc(); updateVillager(); updateEnemy(); updateCoins();
    gruntsUpdate(); towerUpdate(); checkPortal(); mpTick(); updateGuest(0); updateEnemyRemote(0);
    resolveAttack(); doAttack(); releaseCrate(); (void)interactTarget(); dropSword(); dropPiece(); setOnMantle();
    (void)enemyBlocker(0.0f, 0.0f); (void)villagerLine(0); (void)chaseNearPup(0.0f, 0.0f, 1.0f);
    drawEnemy(); drawVillager(); drawShrine(); drawItem(); drawCoins(); drawPortal(); drawGrunts();
    drawMantleLight(); drawSwordWorld(); drawGuest();
}

/* ---- main --------------------------------------------------------------------*/
/* ---- the boot choice ---------------------------------------------------------
   A, X or B decides what this console is: alone, the host of a two-player game, or a guest. The
   touch zones for [X] [A] [B] are the same keys, so it works with a stylus too. */
static void startLevel(int i) {            /* one player only: a level is not part of the two-player game */
    curLevel = i; levelPrepare();
    tDest = SC_LEVEL; tX = levelDefs[i].spawnX; tZ = levelDefs[i].spawnZ; tYaw = levelDefs[i].spawnYaw;
    trans = 1; transT = 0;
}

static void menuStep(void) {
    static u32 prev;
    static int drawn, page, sel;
    u32 pr = keys & ~prev;
    prev = keys;
    if (!drawn) {
        consoleClear();
        if (page == 0) {
            iprintf("\x1b[1;1H\x1b[37m      GIFT       ");
            iprintf("\x1b[3;1H\x1b[33m[ A ]  one player");
            iprintf("\x1b[5;1H\x1b[33m[ X ]  host a game");
            iprintf("\x1b[7;1H\x1b[33m[ B ]  join a game");
            if (levelCount > 0) iprintf("\x1b[9;1H\x1b[33m[START] my levels");
            iprintf("\x1b[12;1H\x1b[36m(touch the buttons  ");
            iprintf("\x1b[13;1H\x1b[36m too)               ");
        } else {
            iprintf("\x1b[1;1H\x1b[37m    MY LEVELS    ");
            for (int i = 0; i < levelCount && i < MAX_LEVELS; i++)
                iprintf("\x1b[%d;1H\x1b[%dm%c %-24.24s", 3 + i, i == sel ? 33 : 37, i == sel ? '>' : ' ', levelDefs[i].name);
            iprintf("\x1b[14;1H\x1b[36mup/down choose, A play  ");
            iprintf("\x1b[15;1H\x1b[36mB back                  ");
        }
        drawn = 1;
    }
    if ((pr & KEY_TOUCH) && touchPx < 150) {      /* the stylus: tap a line of text (console rows are 8 px) */
        if (page == 0 && levelCount > 0 && touchPy >= 56 && touchPy < 80) pr |= KEY_START;
        else if (page == 1) {
            int i = (touchPy - 16) / 8;
            if (touchPy >= 16 && i < levelCount && i < MAX_LEVELS) { sel = i; pr |= KEY_A; }
        }
    }
    if (page == 0) {
        if (pr & KEY_A) bootMenu = 0;
        else if (pr & KEY_X) { mpBegin(NET_ROLE_HOST, nifiLink()); bootMenu = 0; }
        else if (pr & KEY_B) { mpBegin(NET_ROLE_CLIENT, nifiLink()); bootMenu = 0; }
        else if ((pr & KEY_START) && levelCount > 0) { page = 1; sel = 0; drawn = 0; }
    } else {
        if ((pr & KEY_UP) && sel > 0) { sel--; drawn = 0; }
        if ((pr & KEY_DOWN) && sel < levelCount - 1) { sel++; drawn = 0; }
        if (pr & KEY_B) { page = 0; drawn = 0; }
        if (pr & KEY_A) { startLevel(sel); bootMenu = 0; }
    }
    if (!bootMenu) { consoleClear(); hudReset = 1; return; }

    /* the world behind the menu: camera settles, nothing simulates */
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    applyCamera();
    glClearDepth(0x7FFF);
    drawScene();
    glFlush(0);
}

int main(void) {
    videoSetMode(MODE_0_3D);
    vramSetBankA(VRAM_A_TEXTURE);
    vramSetBankB(VRAM_B_TEXTURE);       /* A (128 KB) is the girl's texture; B holds the water frames */
    vramSetBankE(VRAM_E_TEX_PALETTE);   /* Alice's three 16-colour textures keep their palettes here */

    glInit();
    skelInit();
    animReset(&pa);
    /* textures are uploaded by loadScene(): only the current scene's are ever resident */
    glEnable(GL_ANTIALIAS);
    glEnable(GL_TEXTURE_2D);             /* was only done inside npcInit(): a scene without the girl drew every textured polygon flat white */
    glEnable(GL_BLEND);                  /* without this the DS ignores polygon alpha (the see-through tree crowns) */
    glClearColor(20, 24, 40, 31);
    glClearPolyID(63);
    glClearDepth(0x7FFF);
    glViewport(0, 0, 255, 191);

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    gluPerspective(60, 256.0 / 192.0, 0.3, 40);
    glMatrixMode(GL_MODELVIEW);

    videoSetModeSub(MODE_0_2D);
    vramSetBankC(VRAM_C_SUB_BG);
    consoleInit(NULL, 0, BgType_Text4bpp, BgSize_T_256x256, 15, 2, false, true);

    fpsInit();
    respawn();
    resetItem();
    swordState = 0; swordScene = SC_MEADOW; swx = SWORD_X; swz = SWORD_Z;
    pieceState = 0; pieceScene = SC_MEADOW; pcx = PIECE_X; pcz = PIECE_Z; pcy = 1.4f + PIECE_R;
    mantleDone = 0; doorUnlocked = 0; attackIsSword = 0;
    nx = -1.6f; nz = -1.0f; nyaw = 16384;
    ex = ENEMY_HOME_X; ez = ENEMY_HOME_Z; ey = 0.0f; evy = 0.0f;
    vnyaw = angleOf(DOOR_X - vnx, 0.0f - vnz);
#ifndef SCRIPT_START_SCENE
#define SCRIPT_START_SCENE SC_MEADOW
#endif
#ifdef SCRIPT_LEVEL
    curLevel = SCRIPT_LEVEL; levelPrepare();
#endif
    loadScene(SCRIPT_START_SCENE, sceneSpawn[SCRIPT_START_SCENE][0], sceneSpawn[SCRIPT_START_SCENE][1], (int)sceneSpawn[SCRIPT_START_SCENE][2]);

    /* part one opens on the bike: the pups have already bolted, and the others are alongside */
    chaseBegin();
    bkx = spawnX; bkz = spawnZ; bky = 0.0f; bkyaw = spawnYaw;
    mountBike();
    say("the pups bolted - go get them", 240);
    bootMenu = 0;

    while (1) {
        swiWaitForVBlank();
        frame++;
        fpsTick();
        profMark(-1);

        readInput();
        if (bootMenu) { menuStep(); continue; }
#ifdef SCRIPT_CHASE_AUTO
        /* test build: ride straight at the nearest free dog, so the catch path can be checked
           without a hand on the stick (and photographed at chosen frames). No path finding: when a
           tree stops it, it swings 60 degrees for a moment and tries again. */
        if (riding) {
            static int still, swerve;
            static float lastX, lastZ;
            float tx = 0.0f, tz = 0.0f, bd = 1e9f;
            for (int i = 0; i < CH_NPUP; i++) {
                ChPup *p = chasePup(i);
                if (!p || p->state) continue;
                float ddx = p->x - px, ddz = p->z - pz, d2 = ddx * ddx + ddz * ddz;
                if (d2 < bd) { bd = d2; tx = p->x; tz = p->z; }
            }
            if (bd < 1e8f) {
                float mx = px - lastX, mz = pz - lastZ;
                if (mx < 0.0f) mx = -mx;
                if (mz < 0.0f) mz = -mz;
                if (mx + mz < 0.02f) still++; else still = 0;
                lastX = px; lastZ = pz;
                if (still > 30) { swerve = 40; still = 0; }
                int h = angleOf(tx - px, tz - pz);
                if (swerve > 0) { swerve--; h = (h + 8192) & 32767; }     /* 90 degrees off, to get round it */
                yawI = faceTarget = h;
            }
            keys |= KEY_UP;
            tMoving = 0;
        }
#endif
        if (stepTransition()) continue;                   /* the frame the new scene was built: nothing to draw yet */
#ifdef SCRIPT_FUZZ
        for (int k = 0; k < SCRIPT_FUZZ; k++) fuzzStep();
#endif
#ifdef SCRIPT_EFUZZ
        for (int k = 0; k < SCRIPT_EFUZZ; k++) efuzzStep();
#endif
#ifdef SCRIPT_FREEZE_AT
        /* deterministic animation test (compiled out of real builds; define the
           SCRIPT_* values in include/script_cfg.h): scripted jumps and walking, then
           freeze the simulation on a chosen frame so a screenshot shows the exact pose */
        {
            keys = 0; tMoving = 0;
#ifndef SCRIPT_KEEP_ENEMY
            ex = -30.0f; ez = -30.0f;      /* enemy out of shot */
#endif
#ifdef SCRIPT_CAMYAW
            camYawI = camYawGoal = SCRIPT_CAMYAW;                                /* e.g. 8192: profile view */
#endif
#ifdef SCRIPT_HOLD
            if (frame < 5) held = 1;                              /* grab it once, so it can be thrown */
#endif
#ifdef SCRIPT_HOLD_SWORD
            if (frame < 5) { held = 0; pieceState = 0; swordState = 1; swordScene = scene; }     /* test: the sword in hand */
#endif
#ifdef SCRIPT_HOLD_STONE
            if (frame < 5) { held = 0; swordState = 0; pieceState = 1; pieceScene = scene; }     /* test: the rune stone in hand */
#endif
#ifdef SCRIPT_MP_HOST
            if (frame == 3) mpBegin(NET_ROLE_HOST, nifiLink());
#endif
#ifdef SCRIPT_MP_CLIENT
            if (frame == 3) mpBegin(NET_ROLE_CLIENT, nifiLink());
#endif
#ifdef SCRIPT_MPLOOP
            if (frame == 3) mpBegin(NET_ROLE_HOST, &fakeLink);
#endif
#ifdef SCRIPT_MPLOOPC
            if (frame == 3) mpBegin(NET_ROLE_CLIENT, &fakeHostLink);
#endif
#ifdef SCRIPT_LOOP        /* endless walk bursts + jumps: worst-case blend load, for fps sampling */
            if (frame % 50 == 0) keys |= KEY_A;
            if (frame % 100 == 5) held = 1;                       /* re-grab the crate ... */
            if (frame % 100 == 10) keys |= KEY_B;                 /* ... and throw it again */
            if (frame % 100 < 25) keys |= KEY_DOWN; else if (frame % 100 >= 50 && frame % 100 < 75) keys |= KEY_UP;
#endif
#ifdef SCRIPT_JUMP1_AT
            if (frame == SCRIPT_JUMP1_AT) keys |= KEY_A;
#endif
#ifdef SCRIPT_TELE_AT
            if (frame == SCRIPT_TELE_AT) { px = SCRIPT_TX; py = SCRIPT_TY; pz = SCRIPT_TZ; vy = 0.0f;
#ifdef SCRIPT_TYAW                    /* test: face this way after the teleport (0 = +x, 8192 = +z, 16384 = -x, 24576 = -z) */
                yawI = faceTarget = SCRIPT_TYAW;
#endif
#ifdef SCRIPT_ENEMY_X
                ex = SCRIPT_ENEMY_X; ez = SCRIPT_ENEMY_Z; ey = 0.0f; eHavePath = 0; eSearching = 0; eAtkT = 0;
#endif
            }
#endif
#ifdef SCRIPT_TELE2_AT                       /* test: a second teleport (collect a coin, then reach the exit) */
            if (frame == SCRIPT_TELE2_AT) { px = SCRIPT_T2X; py = SCRIPT_T2Y; pz = SCRIPT_T2Z; vy = 0.0f; }
#endif
#ifdef SCRIPT_DOOR_AT
            if (frame == SCRIPT_DOOR_AT && doorState == 0) doorState = 1;
#endif
#ifdef SCRIPT_GR_KILLALL_AT           /* test: defeat the whole horde at this frame (the 'hall falls silent' path) */
            if (frame == SCRIPT_GR_KILLALL_AT && scene == SC_ARENA) for (int i = 0; i < ngr; i++) if (gr[i].state < 2) gruntHurt(&gr[i], 9, px, pz);
#endif
#ifdef SCRIPT_RIDE_AT                 /* test: get on the bike at this frame (the player is moved to it first) */
            if (frame == SCRIPT_RIDE_AT && !riding) {
#ifdef SCRIPT_RIDE_X                  /* test: park the bike somewhere else (and which way it faces) first */
                bkx = SCRIPT_RIDE_X; bkz = SCRIPT_RIDE_Z; bkyaw = SCRIPT_RIDE_YAW;
#endif
                px = bkx + 1.0f; pz = bkz; mountBike(); }
#endif
#ifdef SCRIPT_BIKE_STEER_FROM         /* test: hold a steering key (KEY_RIGHT) while riding */
            if (frame >= SCRIPT_BIKE_STEER_FROM && frame < SCRIPT_BIKE_STEER_TO) keys |= KEY_RIGHT;
#endif
#ifdef SCRIPT_X_AT
            #ifndef SCRIPT_X_SPAN
#define SCRIPT_X_SPAN 90
#endif
            if (frame >= SCRIPT_X_AT && frame < SCRIPT_X_AT + SCRIPT_X_SPAN && (frame % 15) == 0) keys |= KEY_X;
#endif
#ifdef SCRIPT_B2_AT
            if (frame == SCRIPT_B2_AT) keys |= KEY_B;
#endif
#ifdef SCRIPT_B_AT
            if (frame == SCRIPT_B_AT) keys |= KEY_B;
#endif
#ifdef SCRIPT_RIGHT_FROM
            if (frame >= SCRIPT_RIGHT_FROM && frame < SCRIPT_RIGHT_TO) keys |= KEY_RIGHT;      /* hold the camera-orbit button */
#endif
#ifdef SCRIPT_JUMP2_AT
            if (frame == SCRIPT_JUMP2_AT) keys |= KEY_A;
#endif
#ifdef SCRIPT_SPRINT_FROM
            if (frame >= SCRIPT_SPRINT_FROM && frame < SCRIPT_SPRINT_TO) keys |= KEY_Y;
#endif
#ifdef SCRIPT_CIRCLE
            keys |= KEY_UP | KEY_LEFT | KEY_Y;                    /* sprint in a tight circle: for fps */
#endif
#ifdef SCRIPT_FWD_FROM
            if (frame >= SCRIPT_FWD_FROM && frame < SCRIPT_FWD_TO) keys |= KEY_UP;
#endif
#ifdef SCRIPT_FWD2_FROM
            if (frame >= SCRIPT_FWD2_FROM && frame < SCRIPT_FWD2_TO) keys |= KEY_UP;
#endif
#ifdef SCRIPT_PINGPONG       /* load A and B alternately, every 12 frames, with no fade: a texture leak would make an upload fail */
            if (frame >= 10 && frame % 12 == 0 && frame < SCRIPT_PINGPONG) {
                #ifndef SCRIPT_PING_B
#define SCRIPT_PING_B SC_SNOW
#endif
                int id = ((frame / 12) & 1) ? SCRIPT_PING_B : SC_MEADOW;
                loadScene(id, sceneSpawn[id][0], sceneSpawn[id][1], (int)sceneSpawn[id][2]);
                pingCount++;
            }
#endif
#ifdef SCRIPT_WALK_FROM
            if (frame >= SCRIPT_WALK_FROM && frame < SCRIPT_WALK_TO) keys |= KEY_DOWN;
#endif
            if (frame > SCRIPT_FREEZE_AT) { drawHud(); swiWaitForVBlank(); continue; }
        }
#endif
#ifdef SCRIPT_SELECT_AT
        if (frame >= SCRIPT_SELECT_AT && frame < SCRIPT_SELECT_AT + 3) keys |= KEY_SELECT;     /* test: a MARK in the session log */
#endif
        /* edge-detect our own mask: touch presses are injected here, so
           libnds' keysDown() would never see them */
        static u32 prevKeys;
        u32 pressed = keys & ~prevKeys;
        prevKeys = keys;
        updateWorld();
        updatePlayer();
        chaseUpdate();
        profMark(PF_UPD);
        if (pressed & KEY_B) doUse();
        if ((pressed & KEY_X) && riding) doBoost();

        if (msgTimer) msgTimer--;

        profMark(PF_UPD);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        applyCamera();
        profMark(PF_CAM);
        glClearDepth(0x7FFF);
        drawScene();

        glFlush(0);
        profMark(PF_FLUSH);
        polyUsed = GFX_POLYGON_RAM_USAGE; vtxUsed = GFX_VERTEX_RAM_USAGE; if (polyUsed > polyMax && frame > 30) polyMax = polyUsed;   /* before the swap clears them */
        drawHud();
#ifdef ANIM_DEBUG               /* test builds: the local and the remote animation state as numbers, to compare two consoles frame by frame */
        if (mpOn) {
            iprintf("\x1b[4;0H\x1b[37mL a%d.%02d s%02d w%d r%d ", pa.airState, pa.airT, pa.throwing ? pa.throwT + 1 : 0, pa.walkBlend >> 9, pa.sprintBlend >> 9);
            iprintf("\x1b[5;0H\x1b[36mG a%d.%02d s%02d w%d r%d ", ga.airState, ga.airT, ga.throwing ? ga.throwT + 1 : 0, ga.walkBlend >> 9, ga.sprintBlend >> 9);
            iprintf("\x1b[6;0H\x1b[33mE s%d a%02d y%.0d ", estate, eAtkT, (int)(guest.y * 10.0f));
        }
#endif
        profMark(PF_HUD);
    }
    return 0;
}
