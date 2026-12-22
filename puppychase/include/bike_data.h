#ifndef BIKE_DATA_H
#define BIKE_DATA_H
#include <nds.h>
#define BIKE_COLOURS 256
#define BIKE_LENGTH 1.881f
#define BIKE_HEIGHT 1.073f
extern const int bike_NVERT, bike_NTRI, bike_TEX;
extern const s16 bike_pos[][3];
extern const s16 bike_uv[][2];
extern const u16 bike_tri[][3];
extern const u16 bike_pal[];
extern const u16 bike_tex[];
#endif
