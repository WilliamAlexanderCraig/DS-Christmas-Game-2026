/*---------------------------------------------------------------------------------
    Tree sprite for the far level of detail (see include/tree.h).
---------------------------------------------------------------------------------*/
#include <nds.h>
#include "tree.h"
#include "texstat.h"

#define TW 64
#define TH 128

static int tex = -1, ok;
static u16 pix[TW * TH];
static int bx0, bz0, bx1, bz1;          /* the quad's two bottom corners, relative to the tree, 4.12 */
static int btop;                        /* its height, 4.12 */

static u32 hash2(int x, int y) {
    u32 h = (u32)x * 374761393u + (u32)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
static int cl(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }
static void put(int x, int y, int r, int g, int b) {
    pix[y * TW + x] = (u16)(RGB15(cl(r) >> 3, cl(g) >> 3, cl(b) >> 3) | BIT(15));
}

/* a filled block with a light top edge, a dark bottom edge, a dark right edge and leafy noise */
static void block(int x0, int x1, int y0, int y1, int r, int g, int b, int leafy) {
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            int sh = 0;
            if (y < y0 + 2) sh += 18;                         /* lit from above */
            if (y >= y1 - 3) sh -= 22;
            if (x >= x1 - 3) sh -= 14;                        /* the shaded side */
            if (x < x0 + 2) sh += 6;
            u32 h = hash2(x * 7 + 3, y * 13 + 1);
            int nz = leafy ? (int)(h & 15) - 8 : (int)(h & 7) - 4;
            if (leafy && ((h >> 8) & 31) == 0) nz -= 20;      /* a dark leaf gap */
            put(x, y, r + sh + nz, g + sh + nz, b + sh + nz / 2);
        }
    }
}

void treeInit(int theme) {
    for (int i = 0; i < TW * TH; i++) pix[i] = 0;             /* bit 15 clear = transparent */
    /* rows count from the TOP of the image: world height y -> row (4.9 - y) * 26.1 */
    if (theme == 1) {                                         /* a snowy pine: dark crown, snow-covered top (matches the 3D one) */
        block(25, 39, 58, 128, 88, 62, 44, 0);
        block(2, 62, 24, 58, 30, 80, 62, 1);
        block(14, 50, 0, 24, 206, 224, 232, 1);
    } else {
        block(25, 39, 58, 128, 92, 62, 40, 0);                /* trunk  0..2.7 */
        block(2, 62, 24, 58, 44, 92, 48, 1);                  /* crown  2.7..4.0, 2.3 wide */
        block(14, 50, 0, 24, 58, 116, 62, 1);                 /* top    4.0..4.9, 1.4 wide */
    }
    glGenTextures(1, &tex);
    glBindTexture(0, tex);
    ok = glTexImage2D(0, 0, GL_RGBA, TEXTURE_SIZE_64, TEXTURE_SIZE_128, 0, TEXGEN_TEXCOORD, pix);
    glBindTexture(0, 0);
    if (ok) texBytes += TW * TH * 2;
}

int treeOk(void) { return ok; }

void treeBillboardsBegin(int rx, int rz) {
    int half = (int)(TREE_SPRITE_W * 0.5f * 4096.0f);
    bx0 = -((half * rx) >> 12); bz0 = -((half * rz) >> 12);
    bx1 =  ((half * rx) >> 12); bz1 =  ((half * rz) >> 12);
    btop = (int)(TREE_SPRITE_H * 4096.0f);
    glBindTexture(0, tex);
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(0));
}

void treeBillboard(s32 tx, s32 tz, u16 tint) {
    glPushMatrix();
    glTranslate3f32(tx, 0, tz);
    glColor(tint);
    glBegin(GL_QUAD);
    glTexCoord2t16(0,        TH * 16); glVertex3v16(bx0, 0,    bz0);
    glTexCoord2t16(TW * 16,  TH * 16); glVertex3v16(bx1, 0,    bz1);
    glTexCoord2t16(TW * 16,  0);       glVertex3v16(bx1, btop, bz1);
    glTexCoord2t16(0,        0);       glVertex3v16(bx0, btop, bz0);
    glEnd();
    glPopMatrix(1);
}

void treeBillboardsEnd(void) { glBindTexture(0, 0); }
