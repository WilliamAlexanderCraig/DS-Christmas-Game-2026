#ifndef ALICE_DS_H
#define ALICE_DS_H
#include <nds.h>
#define ALICE_PAL16 1
#define ALICE_PARTS 3
#define ALICE_RIDE_FRAME 95   /* the riding pose: one frame after the clips, from ride.json */
#define ALICE_RIDE_X 0.0000f
#define ALICE_RIDE_Y 0.3000f
#define ALICE_RIDE_Z -0.2800f   /* where she sits, bike frame, game units */
#define ALICE_STRIDE_K 1.69415f   /* walk/run stride vs the skeleton's: foot travel scales with leg reach x model scale */
extern const int alice_NVERT, alice_NFRAME;
extern const s16 alice_frames[][195][3];
extern const s16 alice_hand[][12];
extern const u8 alice_mask[];
extern const int alice_N0, alice_TEX0;
extern const s16 alice_tri0[][3];
extern const s16 alice_tuv0[][6];
extern const u16 alice_tex0[];
extern const u16 alice_pal0[];
extern const int alice_N1, alice_TEX1;
extern const s16 alice_tri1[][3];
extern const s16 alice_tuv1[][6];
extern const u16 alice_tex1[];
extern const u16 alice_pal1[];
extern const int alice_N2, alice_TEX2;
extern const s16 alice_tri2[][3];
extern const s16 alice_tuv2[][6];
extern const u16 alice_tex2[];
extern const u16 alice_pal2[];
#endif
