#ifndef SKELETON_H
#define SKELETON_H

#include <nds.h>
#include "skeleton_data.h"

/* the whole character is authored 2.36 units tall; scale it to game size */
/* The player (and the guest) are drawn as Alice (tools/bake_alice.py); build with -DPLAYER_SKELETON to get the skeleton back. */
#ifndef PLAYER_SKELETON
#define PLAYER_ALICE 1
#endif

#define SKEL_SCALE  0.80f
#define SKEL_STRIDE_WORLD (SKEL_STRIDE * SKEL_SCALE)   /* ground covered per cycle */
/* Alice's legs are longer, so her feet cover more ground per cycle (alice_data.h: ALICE_STRIDE_K, from the leg reach ratio) */
#ifdef PLAYER_ALICE
#include "alice_data.h"
#define PLAYER_STRIDE_K ALICE_STRIDE_K
#else
#define PLAYER_STRIDE_K 1.0f
#endif
#define PLAYER_STRIDE_WORLD (SKEL_STRIDE_WORLD * PLAYER_STRIDE_K)

/* One sampled position in a clip: blend baked frames a and b (global frame
   indices) by lerp (0..4096), and contribute w (0..4096) of the final pose. */
typedef struct { int a, b, lerp, w; } SkelPose;

/* The final pose is a weighted sum of up to four clip samples (e.g. idle + walk
   + jump). Weights must sum to 4096; skelClipPose just fills one entry. */
typedef struct { SkelPose p[4]; int n; } SkelMix;

void skelInit(void);
/* Upload Alice's three textures (call after glResetTextures, with VRAM bank E mapped as texture palette). */
void skelAliceInit(void);
extern u32 aliceBytes;

/* Sample clip `clip` (SKEL_CLIP_*) at phase 0..1. Looping clips wrap (the last
   frame blends into the first); one-shot clips clamp and hold their last frame. */
void skelClipPose(SkelPose *out, int clip, float phase, int w);

/* Remember the pose that was drawn last, and blend it back in with weight
   skelSetFade() (4096 = all old pose, 0 = none). Use at the moment a clip is
   switched discretely (jump start, landing) and let the weight decay to 0: the
   pose then dissolves from where it was instead of snapping. */
void skelFreeze(void);
void skelSetFade(int w);

/* Upper-body additive overlay (e.g. the throw): arms and torso follow `p` as an offset
   from frame `refFrame`, scaled by w (0..4096, 0 or a NULL pose = off), over whatever
   the legs are doing. See skeleton.c. */
void skelSetOverlay(const SkelPose *p, int refFrame, int w);

/* Build the pose and draw it (tint 256 = unchanged), then the hand attachment
   matrix for the very same pose, so a carried object cannot lag the mesh. */
void skelDrawMix(const SkelMix *m, int tr, int tg, int tb);
void skelHandMix(const SkelMix *m, m4x3 *out);

/* The same mesh in the red palette (the enemy), with its own optional upper-body overlay (e.g. the throw swing as an attack);
   the player's overlay and fade are left untouched. Draw it BEFORE the player: the hand matrix is taken from the last pose built. */
void skelDrawEnemy(const SkelMix *m, int tr, int tg, int tb, const SkelPose *pose, int refFrame, int weight);
/* Palettes: the one the local player is drawn in (skelSetPlayerPalette) and the one a REMOTE player is drawn in
   (skelDrawPlayerAs). Player 1 is always SKEL_PAL_ORIGINAL and player 2 always SKEL_PAL_TEAL, on both consoles, so each
   player is the same colour on every screen. */
enum { SKEL_PAL_ORIGINAL = 0, SKEL_PAL_RED = 1, SKEL_PAL_TEAL = 2 };
void skelSetPlayerPalette(int pal);
/* handOut (optional): the attachment matrix of the hand in THIS pose, to draw something the remote player carries */
void skelDrawPlayerAs(const SkelMix *m, int tr, int tg, int tb, int palette, const SkelPose *pose, int refFrame, int weight, m4x3 *handOut);

#endif
