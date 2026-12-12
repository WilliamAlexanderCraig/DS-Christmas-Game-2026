#ifndef GRASS_H
#define GRASS_H
#include <nds.h>

/* The meadow floor: ONE textured quad however big the meadow is. A 128x128 grass tile is generated
   at start-up (tileable: the colour patches come from a wrapping lattice, the rest is per-pixel hash
   noise) and repeated across the quad with the texture's repeat mode, so it costs one polygon and a
   32 KB texture, and gives the eye something to slide past when you run. */
void grassInit(int theme);  /* generate + upload; theme 0 = meadow grass with flowers, 1 = snow */
int  grassOk(void);         /* 0 if the texture did not fit in VRAM: callers fall back to a coloured box */

/* the top face of the box [cx +- w/2] x [cz +- d/2] at height y */
void grassDraw(float cx, float cz, float w, float d, float y);

#endif
