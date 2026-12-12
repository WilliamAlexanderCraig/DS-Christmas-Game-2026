#ifndef TREE_H
#define TREE_H
#include <nds.h>

/* Tree level-of-detail: a far tree is ONE camera-facing textured quad instead of ~9 box faces
   (trunk + crown + top). The sprite is painted at start-up (64x128, 1-bit alpha so the corners
   are cut out) to match the 3D tree: 0.55 wide trunk to 2.7, 2.3 crown to 4.0, 1.4 top to 4.9. */
#define TREE_SPRITE_W 2.45f      /* world width of the quad; 64 texels, so 26 texels per unit like the grass */
#define TREE_SPRITE_H 4.90f

void treeInit(int theme);        /* paints + uploads the texture; theme 0 = green tree, 1 = snowy pine */
int  treeOk(void);               /* 0 if the texture did not fit in VRAM: every tree stays 3D */

/* draw a batch: begin once (rx, rz = the camera's horizontal RIGHT vector, 4.12), then one call per tree
   with its base position in 20.12 fixed point and a brightness tint (RGB15), then end. */
void treeBillboardsBegin(int rx, int rz);
void treeBillboard(s32 tx, s32 tz, u16 tint);
void treeBillboardsEnd(void);

#endif
