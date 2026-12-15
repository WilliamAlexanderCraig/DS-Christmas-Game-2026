#ifndef BIKE_H
#define BIKE_H
#include <nds.h>
#include "bike_data.h"

/* The motorbike: one static, closed, 600-triangle mesh with a 256-colour 128x128 texture (16 KB + palette), baked by
   tools/bake_bike.py. Model space: ground at y = 0, origin on the middle of the wheelbase, length along X. */
#define BIKE_SCALE   1.0f      /* model units -> world units */

void bikeInit(void);           /* upload the texture (after glResetTextures, bank E mapped as texture palette) */
extern u32 bikeBytes;          /* texture VRAM held, for the HUD total */

/* Draw it at the current matrix, front pointing along local +Z (the same convention as the characters, so
   glRotateYi(8192 - yaw) turns it to face `yaw`). Any lean is the caller's matrix. */
void bikeDraw(void);
#endif
