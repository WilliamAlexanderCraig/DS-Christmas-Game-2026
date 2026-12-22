/*---------------------------------------------------------------------------------
    The meadow floor texture (see include/grass.h).
---------------------------------------------------------------------------------*/
#include <nds.h>
#include "grass.h"
#include "texstat.h"

#define GS 128                    /* texels per tile side */
#define TILE_WORLD 5.0f           /* world units covered by one tile: ~26 texels per unit */
#define CELL 8                    /* patch lattice cell, in texels: 16 x 16 cells wrap around the tile */

static int tex = -1, ok;
static u16 pix[GS * GS];

static u32 hash2(int x, int y) {
    u32 h = (u32)x * 374761393u + (u32)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static int clamp255(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }

static void pack(int x, int y, int r, int g, int b) {
    pix[(y & (GS - 1)) * GS + (x & (GS - 1))] = (u16)(RGB15(clamp255(r) >> 3, clamp255(g) >> 3, clamp255(b) >> 3) | BIT(15));
}

void grassInit(int theme) {
    /* 1: base colour = blend of dark and light grass by a smooth, wrapping patch value */
    for (int y = 0; y < GS; y++) {
        for (int x = 0; x < GS; x++) {
            int cx = x / CELL, cy = y / CELL, fx = (x % CELL) * 32, fy = (y % CELL) * 32;   /* 0..224 */
            int wrapN = GS / CELL;
            int v00 = hash2(cx % wrapN, cy % wrapN) & 255,        v10 = hash2((cx + 1) % wrapN, cy % wrapN) & 255;
            int v01 = hash2(cx % wrapN, (cy + 1) % wrapN) & 255,  v11 = hash2((cx + 1) % wrapN, (cy + 1) % wrapN) & 255;
            int top = v00 + (((v10 - v00) * fx) >> 8), bot = v01 + (((v11 - v01) * fx) >> 8);
            int p = top + (((bot - top) * fy) >> 8);                                       /* 0..255 */
            u32 h = hash2(x * 7 + 13, y * 11 + 5);
            if (theme == 1) {                                         /* snow: blue-white drifts, shadowed dimples, a little sparkle */
                int r = 164 + ((44 * p) >> 8), g = 184 + ((38 * p) >> 8), b = 214 + ((26 * p) >> 8);
                if ((h & 255) < 34)             { r = r * 100 >> 7; g = g * 104 >> 7; b = b * 110 >> 7; }      /* a dimple in the snow */
                else if (((h >> 8) & 255) < 3)  { r = g = b = 252; }                                           /* a glint */
                pack(x, y, r, g, b);
                continue;
            }
            int r = 62 + ((36 * p) >> 8), g = 104 + ((46 * p) >> 8), b = 50 + ((26 * p) >> 8);
            if ((h & 255) < 34)             { r = r * 82 >> 7; g = g * 82 >> 7; b = b * 82 >> 7; }       /* dark blade */
            else if (((h >> 8) & 255) < 26) { r += 16; g += 20; b += 8; }                                  /* light blade */
            pack(x, y, r, g, b);
        }
    }
    /* 2: a few tiny flowers, 2x2 texels so they survive nearest-neighbour sampling */
    static const u8 flower[3][3] = { {236, 236, 226}, {240, 212, 80}, {232, 146, 170} };
    for (int y = 0; y < GS && theme == 0; y++) {
        for (int x = 0; x < GS; x++) {
            u32 h = hash2(x * 31 + 7, y * 17 + 3);
            if (((h >> 10) & 1023) < 3) {
                const u8 *c = flower[(h >> 22) % 3];
                pack(x, y, c[0], c[1], c[2]); pack(x + 1, y, c[0], c[1], c[2]);
                pack(x, y + 1, c[0], c[1], c[2]); pack(x + 1, y + 1, c[0], c[1], c[2]);
            }
        }
    }
    glGenTextures(1, &tex);
    glBindTexture(0, tex);
    ok = glTexImage2D(0, 0, GL_RGBA, TEXTURE_SIZE_128, TEXTURE_SIZE_128, 0,
                      GL_TEXTURE_WRAP_S | GL_TEXTURE_WRAP_T | TEXGEN_TEXCOORD, pix);
    glBindTexture(0, 0);
    if (ok) texBytes += GS * GS * 2;
}

int grassOk(void) { return ok; }

void grassDraw(float cx, float cz, float w, float d, float y) {
    if (!ok) return;
    glBindTexture(0, tex);
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK | POLY_ID(0));
    /* the quad is far bigger than v16 can hold (+-8), so it is a unit quad scaled up by the matrix */
    const int u1 = (int)(w / TILE_WORLD * (float)(GS * 16)), v1 = (int)(d / TILE_WORLD * (float)(GS * 16));
    glPushMatrix();
    glTranslatef(cx, y, cz);
    glScalef(w * 0.5f, 1.0f, d * 0.5f);
    glBegin(GL_QUAD);                                  /* counter-clockwise seen from above */
    glColor(RGB15(31, 31, 31));
    glTexCoord2t16(0,  0);  glVertex3v16(-4096, 0, -4096);
    glTexCoord2t16(0,  v1); glVertex3v16(-4096, 0,  4096);
    glTexCoord2t16(u1, v1); glVertex3v16( 4096, 0,  4096);
    glTexCoord2t16(u1, 0);  glVertex3v16( 4096, 0, -4096);
    glEnd();
    glPopMatrix(1);
    glBindTexture(0, 0);
}
