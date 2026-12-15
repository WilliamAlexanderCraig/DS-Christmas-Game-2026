#ifndef HERO_DS_H
#define HERO_DS_H
#include <nds.h>
#define HERO_PAL16 1
#define HERO_PARTS 3
#define HERO_STRIDE_K 1.69415f   /* walk/run stride vs the skeleton's: foot travel scales with leg reach x model scale */
extern const int hero_NVERT, hero_NFRAME;
extern const s16 hero_frames[][195][3];
extern const s16 hero_hand[][12];
extern const u8 hero_mask[];
extern const int hero_N0, hero_TEX0;
extern const s16 hero_tri0[][3];
extern const s16 hero_tuv0[][6];
extern const u16 hero_tex0[];
extern const u16 hero_pal0[];
extern const int hero_N1, hero_TEX1;
extern const s16 hero_tri1[][3];
extern const s16 hero_tuv1[][6];
extern const u16 hero_tex1[];
extern const u16 hero_pal1[];
extern const int hero_N2, hero_TEX2;
extern const s16 hero_tri2[][3];
extern const s16 hero_tuv2[][6];
extern const u16 hero_tex2[];
extern const u16 hero_pal2[];
#endif
