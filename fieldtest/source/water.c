/*---------------------------------------------------------------------------------
    Animated water (see include/water.h).

    Each pixel is the sum of three travelling sine waves. Spatial frequencies are whole
    cycles per 64-texel tile and temporal ones whole cycles per WATER_FRAMES frames, so the
    texture tiles in x, y and time. Colour is a deep-to-mid blue by wave height, plus bright
    "caustic" lines where two waves cancel (|a+b| near 0), which is what makes it read as water.
---------------------------------------------------------------------------------*/
#include <nds.h>
#include "texstat.h"
#include "water.h"

#define WS 64
#define TILE_WORLD 1.75f             /* world units covered by one texture tile */
#define FRAME_TICKS 6                /* game frames per texture frame (10 fps) */

static int tex[WATER_FRAMES];
static int ok;
static u8 pix[WS * WS];                 /* palette indices: 16 wave heights x 16 caustic strengths = 256 colours */
static u16 pal[256];

static inline int sn(int a) { return sinLerp(a & 32767); }       /* +-4096; 32768 = one cycle */

/* The colour is a function of two things only: the wave height t (0..8192) and the caustic strength k (0..4096). Quantise
   each to 16 levels and the whole water is a 16 x 16 = 256 colour palette, so a frame is 4 KB instead of 8 KB (8 frames:
   32 KB of the 256 KB texture memory freed, which is what the motorbike's texture needed). */
static void makePalette(void) {
    for (int ti = 0; ti < 16; ti++) {
        for (int ki = 0; ki < 16; ki++) {
            const int t = (ti * 2 + 1) * 256, k = (ki * 2 + 1) * 128;       /* the middle of the cell */
            int r = 24 + (((56 - 24) * t) >> 13);
            int g = 84 + (((140 - 84) * t) >> 13);
            int bl = 170 + (((214 - 170) * t) >> 13);
            r  += ((190 - r)  * k) >> 12;
            g  += ((235 - g)  * k) >> 12;
            bl += ((255 - bl) * k) >> 12;
            pal[ti * 16 + ki] = (u16)RGB15(r >> 3, g >> 3, bl >> 3);
        }
    }
}

static void makeFrame(int f) {
    const int ft = f * (32768 / WATER_FRAMES);                    /* one temporal cycle per loop */
    for (int y = 0; y < WS; y++) {
        for (int x = 0; x < WS; x++) {
            const int X = x * (32768 / WS), Y = y * (32768 / WS);  /* one spatial cycle per tile */
            int a = sn( X + 2 * Y + ft);
            int b = sn(-2 * X + Y + ft + 9000);
            int c = sn( 3 * X + Y - 2 * ft + 20000);
            int l1 = (a + b) >> 1, l2 = (b + c) >> 1;
            int t = (a + b + c) / 3 + 4096;                         /* 0..8192 */
            int r1 = 4096 - (l1 < 0 ? -l1 : l1) * 6; if (r1 < 0) r1 = 0;
            int r2 = 4096 - (l2 < 0 ? -l2 : l2) * 6; if (r2 < 0) r2 = 0;
            int k = (r1 * 3 + r2 * 2) / 5;                          /* 0..4096 caustic strength */
            int ti = t >> 9, ki = k >> 8;
            if (ti > 15) ti = 15;
            if (ki > 15) ki = 15;
            pix[y * WS + x] = (u8)(ti * 16 + ki);
        }
    }
}

void waterInit(void) {
    ok = 1;
    makePalette();
    for (int f = 0; f < WATER_FRAMES; f++) {
        makeFrame(f);
        glGenTextures(1, &tex[f]);
        glBindTexture(0, tex[f]);
        if (!glTexImage2D(0, 0, GL_RGB256, TEXTURE_SIZE_64, TEXTURE_SIZE_64, 0,
                          GL_TEXTURE_WRAP_S | GL_TEXTURE_WRAP_T | TEXGEN_TEXCOORD, pix))
            ok = 0;
        else { glColorTableEXT(0, 0, 256, 0, 0, pal); texBytes += WS * WS + 512; }
    }
    glBindTexture(0, 0);
}

int waterOk(void) { return ok; }

void waterDraw(float x0, float x1, float z0, float z1, float y, int tick) {
    if (!ok) return;
    glBindTexture(0, tex[(tick / FRAME_TICKS) % WATER_FRAMES]);
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK | POLY_ID(0));

    /* vertices relative to the centre: v16 only holds +-8 and the pool sits at x ~ 9.5 */
    const float hx = (x1 - x0) * 0.5f, hz = (z1 - z0) * 0.5f;
    const int drift = (tick * 2) & 1023;                          /* slow flow on top of the flipbook */
    const int uw = (int)((x1 - x0) / TILE_WORLD * 1024.0f), vw = (int)((z1 - z0) / TILE_WORLD * 1024.0f);
    glPushMatrix();
    glTranslatef((x0 + x1) * 0.5f, y, (z0 + z1) * 0.5f);
    glBegin(GL_QUAD);                                             /* counter-clockwise seen from above */
    glColor(RGB15(31, 31, 31));
    glTexCoord2t16(drift,      0);       glVertex3v16(floattov16(-hx), 0, floattov16(-hz));
    glTexCoord2t16(drift,      vw);      glVertex3v16(floattov16(-hx), 0, floattov16( hz));
    glTexCoord2t16(drift + uw, vw);      glVertex3v16(floattov16( hx), 0, floattov16( hz));
    glTexCoord2t16(drift + uw, 0);       glVertex3v16(floattov16( hx), 0, floattov16(-hz));
    glEnd();
    glPopMatrix(1);
    glBindTexture(0, 0);
}
