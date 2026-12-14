/* styles - an art-style demo: one small scene drawn nine ways, so the look of the game can be chosen by eye.

   The DS has no shaders. What it does have is a fixed pipeline with a few switches, and every look here is built from those
   plus colours worked out once, when the style changes (nothing per frame):
     * face shading baked into vertex colours      (smooth, flat, two-band "cel")
     * edge marking                                (GL_OUTLINE: ink lines where polygon ids differ)
     * fog                                         (GL_FOG: fades distance into a colour)
     * antialiasing on / off
     * wireframe                                   (polygon alpha 0)
     * 15-bit textures, modulated by the baked shade
     * a tint / pastel / posterise pass over the colours
   No light sources are used anywhere (the game has none): the hardware toon / highlight modes pick their colour from a light
   result, so a "toon" look is made by banding the baked face shade instead.

   Controls: L / R (or tap the list) change style, D-pad walks the skeleton, SELECT turns the camera slowly round it. */
#include <nds.h>
#include <stdio.h>
#include <string.h>
#include "skeleton.h"
#if __has_include("script_cfg.h")
#include "script_cfg.h"      /* test builds: SCRIPT_STYLE n, SCRIPT_PX / SCRIPT_PZ, SCRIPT_ORBIT_A */
#endif

#define NSTYLE 9
enum { F_TOP, F_PZ, F_PX, F_NZ, F_NX, F_BOT };

typedef struct {
    const char *name, *l1, *l2, *l3;
    u8 shade[6];                /* brightness of each face direction, 0..255 */
    u16 tr, tg, tb; u8 pastel;  /* tint (256 = none) and lift toward white */
    u8 post;                    /* levels per colour channel, 0 = off */
    u8 sky[3];                  /* background, 8 bit */
    u8 fog; u8 fogCol[3]; u8 fogStart, fogEnd; u8 fogMax;   /* fog from fogStart/10 to fogEnd/10 times the distance to the player, up to fogMax of 127 */
    u8 outline; u8 outCol[3];
    u8 aa, wire, tex;
    u8 wireCol[3];
} Style;

static const Style ST[NSTYLE] = {
    { "Soft (the game now)", "Smooth shade per face, no lines.", "What the game looks like today.", "Plain, readable, a bit flat.",
      {255, 215, 180, 145, 115, 95}, 256, 256, 256, 0, 0, {176, 208, 236},
      0, {0, 0, 0}, 0, 0, 0, 0, {0, 0, 0}, 1, 0, 0, {0, 0, 0} },
    { "Flat paper", "No shading at all, ink outlines.", "Pastel cut-out paper. Cheapest to", "make, very clean, no depth cues.",
      {255, 255, 255, 255, 255, 255}, 256, 256, 256, 40, 0, {246, 238, 216},
      0, {0, 0, 0}, 0, 0, 0, 1, {70, 44, 40}, 0, 0, 0, {0, 0, 0} },
    { "Cel + ink", "Two tones (lit / shadow) and a", "thick black outline: comic book.", "Strong shapes, gets busy in trees.",
      {255, 240, 240, 140, 140, 120}, 270, 260, 250, 0, 6, {250, 226, 150},
      0, {0, 0, 0}, 0, 0, 0, 1, {8, 6, 10}, 0, 0, 0, {0, 0, 0} },
    { "Storybook", "Pastel, warm, soft haze in the", "distance and thin brown outlines.", "Gentle. Good for a gift.",
      {255, 220, 190, 160, 135, 110}, 280, 255, 230, 70, 0, {250, 236, 214},
      1, {250, 236, 214}, 8, 24, 80, 1, {120, 84, 72}, 1, 0, 0, {0, 0, 0} },
    { "Winter night", "Everything cold and dark blue,", "the lamp and coins stay warm.", "Fog hides the far end.",
      {255, 215, 180, 145, 115, 95}, 150, 200, 330, 0, 0, {20, 32, 78},
      1, {20, 32, 78}, 5, 20, 100, 0, {0, 0, 0}, 1, 0, 0, {0, 0, 0} },
    { "Lo-fi palette", "Only 28 fixed colours, no", "antialiasing: chunky, retro.", "Hides low detail, a bit harsh.",
      {255, 215, 180, 145, 115, 95}, 256, 256, 256, 0, 1, {96, 160, 208},
      0, {0, 0, 0}, 0, 0, 0, 0, {0, 0, 0}, 0, 0, 0, {0, 0, 0} },
    { "Blueprint", "Wireframe, no fill. Looks great,", "but hard to read when busy and", "cannot show colour.",
      {255, 255, 255, 255, 255, 255}, 256, 256, 256, 0, 0, {8, 30, 74},
      0, {0, 0, 0}, 0, 0, 0, 0, {0, 0, 0}, 1, 1, 0, {150, 214, 255} },
    { "Textured", "Pixel textures (grass, brick,", "leaves) tinted by the baked shade.", "Richest look, costs texture VRAM.",
      {255, 215, 180, 145, 115, 95}, 256, 256, 256, 0, 0, {170, 200, 232},
      1, {170, 200, 232}, 10, 30, 60, 0, {0, 0, 0}, 1, 0, 1, {0, 0, 0} },
    { "Golden hour", "Warm orange tint and haze, like", "late sun. Colours simplified.", "Pretty, hides the far wall.",
      {255, 218, 185, 150, 120, 100}, 275, 228, 190, 18, 0, {255, 196, 140},
      1, {255, 196, 140}, 8, 24, 85, 0, {0, 0, 0}, 1, 0, 0, {0, 0, 0} },
};

/* ---- the scene -------------------------------------------------------------------------------------------------------- */
enum { C_GRASS, C_PATH, C_STONE, C_STONE2, C_WOOD, C_LEAF, C_LEAF2, C_WATER, C_COIN, C_LAMP, C_CRATE, NCOL };
enum { T_NONE, T_GRASS, T_BRICK, T_LEAF };
static const struct { u8 r, g, b, emissive, tex; } BASE[NCOL] = {
    { 96, 156, 78, 0, T_GRASS },  { 196, 170, 120, 0, T_NONE }, { 150, 146, 140, 0, T_BRICK }, { 112, 108, 112, 0, T_BRICK },
    { 120, 80, 50, 0, T_NONE },   { 52, 124, 62, 0, T_LEAF },  { 78, 150, 74, 0, T_LEAF },      { 70, 130, 210, 0, T_NONE },
    { 250, 200, 40, 1, T_NONE },  { 255, 220, 130, 1, T_NONE }, { 170, 120, 64, 0, T_BRICK },
};
enum { P_GROUND = 1, P_BLOCK, P_TRUNK, P_CROWN, P_CRATE, P_WATER, P_COIN, P_LAMP, P_PLAYER, P_ENEMY };

#define MAXBOX 96
typedef struct {
    s32 tx, ty, tz, sx, sy, sz;          /* centre and size, 20.12 */
    s32 uw, ud, uh;                      /* size in 1/16 texel at 32 texels per unit (texture coordinates) */
    float x, z, hw, hd, top;             /* collision */
    u8 col, poly, solid;
} Box;
static Box boxes[MAXBOX];
static int nbox;

static void addBox(float x, float z, float w, float d, float y0, float y1, int col, int poly, int solid) {
    Box *b = &boxes[nbox++];
    b->tx = floattof32(x); b->ty = floattof32((y0 + y1) * 0.5f); b->tz = floattof32(z);
    b->sx = floattof32(w); b->sy = floattof32(y1 - y0); b->sz = floattof32(d);
    b->uw = (int)(w * 512.0f); b->ud = (int)(d * 512.0f); b->uh = (int)((y1 - y0) * 512.0f);
    b->x = x; b->z = z; b->hw = w * 0.5f; b->hd = d * 0.5f; b->top = y1;
    b->col = col; b->poly = poly; b->solid = solid;
}

static const float TREES[][2] = { { -10.0f, -6.0f }, { -9.0f, 6.5f }, { 10.0f, 5.0f }, { 6.5f, 6.5f }, { -1.0f, -7.5f } };
static const float COINS[][3] = { { -4.0f, 3.0f, 0.6f }, { -2.0f, 3.0f, 0.6f }, { 0.0f, 3.0f, 0.6f }, { 5.5f, -3.0f, 1.3f }, { 9.5f, -3.0f, 2.1f } };

static void buildScene(void) {
    nbox = 0;
    addBox(0, 0, 24, 18, -0.4f, 0.0f, C_GRASS, P_GROUND, 0);
    addBox(0, 3.0f, 24, 2, 0.0f, 0.03f, C_PATH, P_GROUND, 0);
    for (int i = 0; i < 4; i++) addBox(4.5f + i, -3.0f, 1, 3, 0.0f, 0.4f * (i + 1), C_STONE, P_BLOCK, 1);     /* stairs */
    addBox(9.5f, -3.0f, 3, 3, 0.0f, 1.6f, C_STONE, P_BLOCK, 1);                                                /* platform */
    addBox(-3.0f, -4.0f, 5, 0.6f, 0.0f, 1.2f, C_STONE2, P_BLOCK, 1);                                           /* low wall */
    addBox(-8.0f, -2.5f, 1, 1, 0.0f, 3.0f, C_STONE, P_BLOCK, 1);                                               /* pillar */
    addBox(-5.0f, -6.5f, 4, 3.5f, 0.0f, 0.05f, C_WATER, P_WATER, 0);                                           /* pond */
    addBox(2.0f, 0.5f, 0.8f, 0.8f, 0.0f, 0.8f, C_CRATE, P_CRATE, 1);                                           /* crate */
    addBox(-8.0f, 1.5f, 0.2f, 0.2f, 0.0f, 2.4f, C_STONE2, P_LAMP, 1);                                          /* lamp post */
    addBox(-8.0f, 1.5f, 0.55f, 0.55f, 2.4f, 2.95f, C_LAMP, P_LAMP, 0);                                         /* lamp */
    for (unsigned i = 0; i < sizeof TREES / sizeof TREES[0]; i++) {
        addBox(TREES[i][0], TREES[i][1], 0.55f, 0.55f, 0.0f, 2.0f, C_WOOD, P_TRUNK, 1);
        addBox(TREES[i][0], TREES[i][1], 2.3f, 2.3f, 2.7f, 4.0f, (i & 1) ? C_LEAF2 : C_LEAF, P_CROWN, 0);
        addBox(TREES[i][0], TREES[i][1], 1.4f, 1.4f, 4.0f, 4.9f, C_LEAF2, P_CROWN, 0);
    }
    for (unsigned i = 0; i < sizeof COINS / sizeof COINS[0]; i++)
        addBox(COINS[i][0], COINS[i][1], 0.32f, 0.32f, COINS[i][2] - 0.05f, COINS[i][2] + 0.05f, C_COIN, P_COIN, 0);
}

/* ---- textures (made at start-up, 64x64 direct colour, 3 of them) ----------------------------------------------------- */
static u16 texData[3][64 * 64];
static int texName[4];

static u32 hash2(u32 x, u32 y) { x = x * 374761393u + y * 668265263u; x = (x ^ (x >> 13)) * 1274126177u; return x ^ (x >> 16); }
static int cl(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
#define PIX(r, g, b) ((u16)(((cl(r) >> 3) | ((cl(g) >> 3) << 5) | ((cl(b) >> 3) << 10))))

static void makeTextures(void) {
    for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) {
        u32 h = hash2(x, y);
        int n = (int)(h & 31) - 16;                                    /* grain */
        int blade = ((hash2(x >> 1, y >> 2) & 7) == 0) ? 22 : 0;       /* short lighter strokes */
        texData[0][y * 64 + x] = PIX(104 + n / 2 + blade / 2, 158 + n + blade, 76 + n / 2);                            /* grass */
        /* brick: 16 x 8 bricks, every other row shifted by half, 1 pixel mortar */
        int row = y >> 3, bx = (x + ((row & 1) ? 8 : 0)) & 15, by = y & 7;
        int id = hash2((x + ((row & 1) ? 8 : 0)) >> 4, row);
        if (bx == 0 || by == 0) texData[1][y * 64 + x] = PIX(104, 100, 98);                                              /* mortar */
        else { int v = (int)(id & 31) - 12 + n / 3; texData[1][y * 64 + x] = PIX(172 + v, 148 + v, 130 + v); }          /* brick */
        /* leaves: dark blotches, light blotches */
        int lb = (int)(hash2(x >> 2, y >> 2) & 3);
        int base = lb == 0 ? 70 : lb == 1 ? 100 : lb == 2 ? 130 : 160;
        texData[2][y * 64 + x] = PIX(base - 30 + n / 2, base + 60 + n, base - 20 + n / 2);
    }
    for (int i = 0; i < 3; i++) {
        glGenTextures(1, &texName[i + 1]);
        glBindTexture(0, texName[i + 1]);
        glTexImage2D(0, 0, GL_RGB, TEXTURE_SIZE_64, TEXTURE_SIZE_64, 0, TEXGEN_TEXCOORD | GL_TEXTURE_WRAP_S | GL_TEXTURE_WRAP_T, texData[i]);
    }
    glBindTexture(0, 0);
}

/* ---- the current style -------------------------------------------------------------------------------------------------- */
static int cur;
static u16 sc[NCOL][6];            /* box colour per base colour and face, for the current style */

static int quant8(int v, int levels) { int q = (v * (levels - 1) + 127) / 255; return q * 255 / (levels - 1); }

static void buildColours(const Style *s) {
    for (int c = 0; c < NCOL; c++) for (int f = 0; f < 6; f++) {
        int r = BASE[c].r, g = BASE[c].g, b = BASE[c].b;
        int em = BASE[c].emissive;
        if (s->tex && BASE[c].tex != T_NONE) r = g = b = 255;                       /* the texture carries the colour */
        int sf = em ? 255 : s->shade[f];
        r = r * sf >> 8; g = g * sf >> 8; b = b * sf >> 8;
        if (!em) { r = r * s->tr >> 8; g = g * s->tg >> 8; b = b * s->tb >> 8; }
        if (!(s->tex && BASE[c].tex != T_NONE)) { r += (255 - r) * s->pastel >> 8; g += (255 - g) * s->pastel >> 8; b += (255 - b) * s->pastel >> 8; }
        r = cl(r); g = cl(g); b = cl(b);
        if (s->wire) { sc[c][f] = RGB15(s->wireCol[0] >> 3, s->wireCol[1] >> 3, s->wireCol[2] >> 3); continue; }
        if (s->post == 1) { sc[c][f] = styleSnap(r, g, b); continue; }       /* 1 = the fixed lo-fi palette, otherwise levels per channel */
        if (s->post) { r = quant8(r, s->post); g = quant8(g, s->post); b = quant8(b, s->post); }
        if (s->wire) { r = s->wireCol[0]; g = s->wireCol[1]; b = s->wireCol[2]; }
        sc[c][f] = RGB15(r >> 3, g >> 3, b >> 3);
    }
}

/* The depth buffer is not linear: work out which depth values the fog start and end distances land on, then pick the fog table
   step (shift) that spans them. Called when the style or the camera changes, not per frame. */
static float focusDist = 17.0f;
static float depthOf(float d) {
    const float n = 1.0f, f = 40.0f;
    float ndc = (f + n) / (f - n) - 2.0f * f * n / ((f - n) * d);
    return 32767.0f * (0.5f + 0.5f * ndc);
}
static void setFogRange(void) {
    const Style *s = &ST[cur];
    float a = depthOf(focusDist * s->fogStart / 10.0f), b = depthOf(focusDist * s->fogEnd / 10.0f);
    int shift = 0;
    while (shift < 15 && 32.0f * (float)(0x400 >> (shift + 1)) >= (b - a)) shift++;
    glFogShift(shift);
    int off = (int)a; if (off < 0) off = 0; if (off > 0x7FFF) off = 0x7FFF;
    glFogOffset(off);
}

static void applyStyle(void) {
    const Style *s = &ST[cur];
    buildColours(s);
    glClearColor(s->sky[0] >> 3, s->sky[1] >> 3, s->sky[2] >> 3, 31);
    if (s->aa) glEnable(GL_ANTIALIAS); else glDisable(GL_ANTIALIAS);
    if (s->outline) {
        glEnable(GL_OUTLINE);
        for (int i = 0; i < 8; i++) glSetOutlineColor(i, RGB15(s->outCol[0] >> 3, s->outCol[1] >> 3, s->outCol[2] >> 3));
    } else glDisable(GL_OUTLINE);
    if (s->fog) {
        glEnable(GL_FOG);
        setFogRange();
        glFogColor(s->fogCol[0] >> 3, s->fogCol[1] >> 3, s->fogCol[2] >> 3, 31);
        for (int i = 0; i < 32; i++) glFogDensity(i, i * s->fogMax / 31);
    } else glDisable(GL_FOG);
    int over = s->wire ? (int)RGB15(s->wireCol[0] >> 3, s->wireCol[1] >> 3, s->wireCol[2] >> 3) : -1;
    skelSetStyle(1, s->tr, s->tg, s->tb, s->pastel, s->post, over, over);
}

static u32 polyFmt(int id) {
    const Style *s = &ST[cur];
    return POLY_ALPHA(s->wire ? 0 : 31) | POLY_CULL_BACK | POLY_ID(id) | (s->fog ? POLY_FOG : 0);
}

/* ---- drawing ---------------------------------------------------------------------------------------------------------------- */
static float eyeX, eyeY, eyeZ;

static void drawBox(const Box *b, int mask, int texOn) {
    static const s16 V[8][3] = {
        {-2048,-2048, 2048},{ 2048,-2048, 2048},{ 2048,-2048,-2048},{-2048,-2048,-2048},
        {-2048, 2048, 2048},{ 2048, 2048, 2048},{ 2048, 2048,-2048},{-2048, 2048,-2048}
    };
    static const u8 F[6][4] = { {4,5,6,7},{0,1,5,4},{1,2,6,5},{2,3,7,6},{3,0,4,7},{0,3,2,1} };
    glPushMatrix();
    glTranslate3f32(b->tx, b->ty, b->tz);
    glScalef32(b->sx, b->sy, b->sz);
    glBegin(GL_QUAD);
    for (int i = 0; i < 5; i++) {
        if (!(mask & (1 << i))) continue;
        glColor(sc[b->col][i]);
        int W = i == 0 ? b->uw : (i == 1 || i == 3) ? b->uw : b->ud, H = i == 0 ? b->ud : b->uh;
        for (int v = 0; v < 4; v++) {
            if (texOn) {
                static const u8 cu[4] = { 0, 1, 1, 0 }, cvSide[4] = { 1, 1, 0, 0 }, cvTop[4] = { 1, 1, 0, 0 };
                glTexCoord2t16(cu[v] ? W : 0, (i == 0 ? cvTop[v] : cvSide[v]) ? H : 0);
            }
            const s16 *p = V[F[i][v]]; glVertex3v16(p[0], p[1], p[2]);
        }
    }
    glEnd();
    glPopMatrix(1);
}

/* player */
static float px = -3.0f, py = 0.0f, pz = 5.0f;
static int pyaw = 24576;                   /* 0 = +x, 8192 = +z, 16384 = -x, 24576 = -z */
static float walkPh, idlePh;
static int moving;

#define R_BODY 0.30f
static int blockedAt(float x, float z, float y) {
    for (int i = 0; i < nbox; i++) {
        const Box *b = &boxes[i];
        if (!b->solid) continue;
        if (x > b->x - b->hw - R_BODY && x < b->x + b->hw + R_BODY && z > b->z - b->hd - R_BODY && z < b->z + b->hd + R_BODY && b->top > y + 0.45f) return 1;
    }
    return 0;
}
static float groundAt(float x, float z) {
    float g = 0.0f;
    for (int i = 0; i < nbox; i++) {
        const Box *b = &boxes[i];
        if (!b->solid) continue;
        if (x > b->x - b->hw - 0.1f && x < b->x + b->hw + 0.1f && z > b->z - b->hd - 0.1f && z < b->z + b->hd + 0.1f && b->top > g) g = b->top;
    }
    return g;
}

static void drawWorld(void) {
    const Style *s = &ST[cur];
    int lastPoly = -1, lastTex = -1;
    for (int i = 0; i < nbox; i++) {
        const Box *b = &boxes[i];
        int m = 0;
        float cy = (b->top);
        if (eyeY > cy) m |= 1;
        if (eyeZ > b->z + b->hd) m |= 2;
        if (eyeX > b->x + b->hw) m |= 4;
        if (eyeZ < b->z - b->hd) m |= 8;
        if (eyeX < b->x - b->hw) m |= 16;
        if (!m) continue;
        if (b->poly != lastPoly) { glPolyFmt(polyFmt(b->poly)); lastPoly = b->poly; }
        int t = s->tex ? BASE[b->col].tex : T_NONE;
        if (t != lastTex) { glBindTexture(0, texName[t]); lastTex = t; }
        drawBox(b, m, t != T_NONE);
    }
    glBindTexture(0, 0);
}

static void drawActor(float x, float y, float z, int yaw, const SkelMix *m, int enemy) {
    glPushMatrix();
    glTranslatef(x, y, z);
    glRotateYi((8192 - yaw) & 32767);
    glScalef(SKEL_SCALE, SKEL_SCALE, SKEL_SCALE);
    skelPolyFmt = polyFmt(enemy ? P_ENEMY : P_PLAYER);
    if (enemy) skelDrawEnemy(m, 256, 256, 256, NULL, 0, 0); else skelDrawMix(m, 256, 256, 256);
    glPopMatrix(1);
}

/* ---- main -------------------------------------------------------------------------------------------------------------------------- */
static int camMode;
static void drawHud(int polys) {
    iprintf("\x1b[2J");
    iprintf("\x1b[0;0H\x1b[36mART STYLES   L/R or tap a name\n");
    for (int i = 0; i < NSTYLE; i++)
        iprintf("\x1b[%d;0H%s %d %-27.27s", 2 + i, i == cur ? "\x1b[33m>" : "\x1b[37m ", i + 1, ST[i].name);
    iprintf("\x1b[12;0H\x1b[37m%s\n%s\n%s", ST[cur].l1, ST[cur].l2, ST[cur].l3);
    iprintf("\x1b[17;0H\x1b[36mD-pad walk  SELECT camera:\x1b[37m");
    iprintf("\x1b[18;0H%s", camMode == 0 ? "overview" : camMode == 1 ? "game chase camera" : "orbit");
    iprintf("\x1b[20;0Hpolygons %d / 2048", polys);
}

int main(void) {
    videoSetMode(MODE_0_3D);
    vramSetBankA(VRAM_A_TEXTURE);
    glInit();
    skelInit();
    glEnable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glClearPolyID(63);
    glClearDepth(0x7FFF);
    glViewport(0, 0, 255, 191);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    gluPerspective(60, 256.0 / 192.0, 1.0, 40);
    glMatrixMode(GL_MODELVIEW);
    videoSetModeSub(MODE_0_2D);
    consoleDemoInit();
    makeTextures();
    buildScene();
#ifdef SCRIPT_STYLE
    cur = SCRIPT_STYLE;
#endif
#ifdef SCRIPT_PX
    px = SCRIPT_PX; pz = SCRIPT_PZ;
#endif
    applyStyle();
    drawHud(0);

    int frame = 0, orbit = 0, orbitA = 0, polys = 0, dirty = 1;   /* camMode 0 overview, 1 game chase camera, 2 orbit */
#ifdef SCRIPT_ORBIT_A
    camMode = 2; orbitA = SCRIPT_ORBIT_A;
#endif
#ifdef SCRIPT_CAM
    camMode = SCRIPT_CAM;
#endif
    float ex = 3.0f, ez = 4.0f; (void)ex; (void)ez;
    while (1) {
        swiWaitForVBlank();
        frame++;
        scanKeys();
        u32 down = keysDown(), held = keysHeld();
        int want = cur;
        if (down & KEY_R) want = (cur + 1) % NSTYLE;
        if (down & KEY_L) want = (cur + NSTYLE - 1) % NSTYLE;
        if (down & KEY_TOUCH) {
            touchPosition t; touchRead(&t);
            int row = t.py / 8 - 2;
            if (row >= 0 && row < NSTYLE) want = row;
        }
        if (down & KEY_SELECT) { camMode = (camMode + 1) % 3; dirty = 1; }
        if (want != cur) { cur = want; applyStyle(); dirty = 1; }
        static int fogCam = -1;
        if (fogCam != camMode && ST[cur].fog) { fogCam = camMode; setFogRange(); }

        /* walk: world axes (north = up the screen) */
        float dx = 0, dz = 0;
        if (held & KEY_LEFT) dx -= 1;
        if (held & KEY_RIGHT) dx += 1;
        if (held & KEY_UP) dz -= 1;
        if (held & KEY_DOWN) dz += 1;
        moving = (dx != 0 || dz != 0);
        if (moving) {
            float sp = (dx != 0 && dz != 0) ? 0.05f : 0.07f;
            float nx = px + dx * sp, nz = pz + dz * sp;
            if (nx > -11.6f && nx < 11.6f && !blockedAt(nx, pz, py)) px = nx;
            if (nz > -8.6f && nz < 8.6f && !blockedAt(px, nz, py)) pz = nz;
            static const int Y[3][3] = { { 20480, 24576, 28672 }, { 16384, 0, 0 }, { 12288, 8192, 4096 } };
            int target = Y[dz < 0 ? 0 : dz > 0 ? 2 : 1][dx < 0 ? 0 : dx > 0 ? 2 : 1];
            int d = ((target - pyaw + 16384) & 32767) - 16384;
            if (d > 2200) d = 2200;
            if (d < -2200) d = -2200;
            pyaw = (pyaw + d) & 32767;
            walkPh += sp / SKEL_STRIDE_WORLD;
        }
        idlePh += 1.0f / 64.0f;
        float gt = groundAt(px, pz), dy = gt - py;
        if (dy > 0.2f) dy = 0.2f;
        if (dy < -0.2f) dy = -0.2f;
        py += dy;

        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        orbit = camMode == 2;
        focusDist = camMode == 0 ? 17.1f : camMode == 1 ? 5.1f : 9.2f;
#ifndef SCRIPT_ORBIT_A
        if (orbit) orbitA = (orbitA + 120) & 32767;
#endif
        float cs = (float)cosLerp(orbitA) / 4096.0f, sn = (float)sinLerp(orbitA) / 4096.0f;
        float lookX = px, lookY = py + 0.95f, lookZ = pz;
        if (camMode == 0) { eyeX = 0.0f; eyeY = 13.0f; eyeZ = 12.0f; lookX = 0.0f; lookY = 0.3f; lookZ = 0.5f; }       /* the whole scene */
        else if (camMode == 1) { eyeX = px; eyeY = py + 4.6f; eyeZ = pz + 3.6f; }                                          /* the game's chase camera */
        else { eyeX = px + sn * 8.0f; eyeY = py + 5.5f; eyeZ = pz + cs * 8.0f; }                                          /* round the player */
        gluLookAt(eyeX, eyeY, eyeZ, lookX, lookY, lookZ, 0.0f, 1.0f, 0.0f);

        drawWorld();
        SkelMix m; m.n = 0;
        if (moving) skelClipPose(&m.p[m.n++], SKEL_CLIP_WALK, walkPh, 4096);
        else skelClipPose(&m.p[m.n++], SKEL_CLIP_IDLE, idlePh, 4096);
        drawActor(px, py, pz, pyaw, &m, 0);
        SkelMix em; em.n = 0;
        skelClipPose(&em.p[em.n++], SKEL_CLIP_IDLE, idlePh + 0.37f, 4096);
        drawActor(4.0f, 0.0f, 4.5f, 16384, &em, 1);
        glFlush(0);

        int p; glGetInt(GL_GET_POLYGON_RAM_COUNT, &p);
        if (p != polys && (frame & 15) == 0) { polys = p; dirty = 1; }
        if (dirty) { drawHud(polys); dirty = 0; }
    }
    return 0;
}
