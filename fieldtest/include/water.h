#ifndef WATER_H
#define WATER_H
#include <nds.h>

/* Animated water: a flipbook texture. WATER_FRAMES 64x64 frames are generated once at start-up
   (tileable in space AND in time: every wave has a whole number of cycles per tile and per loop,
   so the loop has no seam) and uploaded as separate textures; drawing just binds the next one.
   Nothing is uploaded per frame. */
#define WATER_FRAMES 8

void waterInit(void);       /* generate + upload (call once, after glInit); 1 if every frame fitted in VRAM */
int  waterOk(void);

/* a horizontal quad over [x0,x1] x [z0,z1] at height y; `tick` is the game frame counter */
void waterDraw(float x0, float x1, float z0, float z1, float y, int tick);

#endif
