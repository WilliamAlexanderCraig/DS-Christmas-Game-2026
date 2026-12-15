#ifndef BIKE_H
#define BIKE_H
#include <nds.h>
#include "bike_data.h"
#include "bike_lo_data.h"

/* The motorbike: one static, closed, 600-triangle mesh with a 256-colour 128x128 texture (16 KB + palette), baked by
   tools/bake_bike.py. Model space: ground at y = 0, origin on the middle of the wheelbase, length along X. */
#define BIKE_SCALE   1.0f      /* model units -> world units */

void bikeInit(void);           /* upload the texture (after glResetTextures, bank E mapped as texture palette) */
extern u32 bikeBytes;
extern u32 bikeTris;           /* triangles the last bikeDraw sent (for the HUD) */          /* texture VRAM held, for the HUD total */

/* Level of detail: BIKE_HI is the 600-triangle mesh (256-colour texture), BIKE_LO the 300-triangle one (16-colour texture, 8 KB). Pick
   with bikeLod(distance^2, previousLevel): it switches to the low mesh beyond BIKE_LOD_FAR and back inside BIKE_LOD_NEAR (a little
   hysteresis, so a bike on the line does not flicker between the two). */
#define BIKE_HI 0
#define BIKE_LO 1
#ifndef BIKE_LOD_FAR
#define BIKE_LOD_FAR   9.0f    /* world units from the player: farther than this the 300-triangle bike is drawn */
#endif
#define BIKE_LOD_NEAR  (BIKE_LOD_FAR - 0.8f)
/* takes the SQUARED distance (no square root on a DS without an FPU) */
static inline int bikeLod(float d2, int prev) { return d2 > BIKE_LOD_FAR * BIKE_LOD_FAR ? BIKE_LO : d2 < BIKE_LOD_NEAR * BIKE_LOD_NEAR ? BIKE_HI : prev; }

/* Draw it at the current matrix, front pointing along local +Z (the same convention as the characters, so
   glRotateYi(8192 - yaw) turns it to face `yaw`). Any lean is the caller's matrix. */
void bikeDraw(int lod);
#endif
