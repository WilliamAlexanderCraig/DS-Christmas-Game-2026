/*---------------------------------------------------------------------------------
    skinned character playback for the KayKit rogue skeleton

    Baked at build time (tools/glb2ds.py) into per-frame vertex positions: the
    DS geometry engine has no vertex shader and this skin blends across joints,
    so the deformation is evaluated offline.

    Two DS limits shape this code:

    * Polygons per frame are capped (~2048). 5.3k triangles do not fit — the
      engine silently drops everything past its budget, which reads on screen
      as "half the character is missing". The mesh is decimated at build time
      and submitted as triangle strips (1 vertex per triangle, not 3).

    * Colour is per vertex (atlas sample x lambert), so there is no texture, no
      palette and no VRAM cost.

    Several clips (walk, idle, jump start / air / land) are baked back to back
    into one frame array. At run time the pose is a weighted mix of up to three
    clip samples, so any two animations can be cross-faded: idle <-> walk by
    walk speed, the jump layer over both. Because the blend is linear in vertex
    position it is cheap, and it is evaluated ONCE per vertex into a scratch
    buffer (about 1.1k vertices) rather than once per strip vertex (2.8k).
---------------------------------------------------------------------------------*/
#include <nds.h>
#include <string.h>
#include "skeleton.h"
#include "skeleton_data.h"
#ifdef PLAYER_ALICE
#include "alice_data.h"
#endif

extern const signed char skeleton_frames_bin[];
extern const unsigned short skeleton_colors_bin[];
extern const unsigned short skeleton_strips_bin[];
extern const signed char skeleton_hand_bin[];
extern const unsigned char skeleton_mask_bin[];

#define FRAMES  ((const s16 *)skeleton_frames_bin)
#define COLS    ((const u16 *)skeleton_colors_bin)
#define STRIPS  ((const u16 *)skeleton_strips_bin)
#define HAND    ((const s16 *)skeleton_hand_bin)
#define MASK    ((const u8 *)skeleton_mask_bin)

#define NCOORD  (SKEL_VERT_COUNT * 3)

#ifndef SKEL_CULL
#define SKEL_CULL POLY_CULL_BACK   /* the bake orients every triangle outward and strips keep that winding */
#endif

/* Which character a draw / hand / pose call is about. The red enemy is always the skeleton; the players are Alice when
   PLAYER_ALICE is on (tools/bake_alice.py: the SAME clips and frame numbers, retargeted onto Alice's rig, so the
   animation code and the network packets do not know the difference). The pose arrays differ in length, so everything
   that reads them goes through these four variables, set by selectModel() at the top of every call. */
static const s16 *mFrames = 0, *mHand = 0;
static const u8 *mMask = 0;
static int mCoords = NCOORD, mAlice = 0, snapAlice = 0;
static int usePalette;                            /* the palette the next skelDrawMix() uses: 0 = the original colours, 1..2 = see below */
static void selectModel(void) {
#ifdef PLAYER_ALICE
    mAlice = (usePalette != 1);
#else
    mAlice = 0;
#endif
#ifdef PLAYER_ALICE
    if (mAlice) { mFrames = &alice_frames[0][0][0]; mHand = &alice_hand[0][0]; mMask = alice_mask; mCoords = alice_NVERT * 3; return; }
#endif
    mFrames = FRAMES; mHand = HAND; mMask = MASK; mCoords = NCOORD;
}

/* per-draw colour scale (256 = unchanged) */
static int tintR = 256, tintG = 256, tintB = 256;

static inline rgb tinted(u16 c) {
    if (tintR == 256 && tintG == 256 && tintB == 256) return (rgb)c;
    int r = (((c) & 31) * tintR) >> 8;
    int g = (((c >> 5) & 31) * tintG) >> 8;
    int b = (((c >> 10) & 31) * tintB) >> 8;
    if (r > 31) r = 31;
    if (g > 31) g = 31;
    if (b > 31) b = 31;
    return (rgb)(r | (g << 5) | (b << 10));
}

/* The red variant (the enemy): the same mesh, recoloured. Per vertex, luminance of the original colour -> a red of the same
   brightness (so the shading in the atlas, the dark skull against the lighter limbs, survives), and the glowing eyes become
   a hot yellow-orange. Built once at start-up: 418 vertices, nothing per frame. */
static u16 palCols[2][SKEL_VERT_COUNT];             /* palette 1 = red (the enemy), 2 = teal (a guest player) */
static int playerPalette;                         /* the LOCAL player's palette: player 1 keeps the original, player 2 is teal, on both consoles */
void skelSetPlayerPalette(int pal) { playerPalette = usePalette = pal; }

void skelInit(void) {
    for (int v = 0; v < SKEL_VERT_COUNT; v++) {
        int c = COLS[v], r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
        int L = (r * 77 + g * 150 + b * 29) >> 8;                 /* luminance 0..31, keeps the model's shading */
        int R, G, B;
        R = L * 7 / 4 + 4; G = L * 2 / 7; B = L * 2 / 7;          /* red: hot */
        palCols[0][v] = (u16)((R > 31 ? 31 : R) | ((G > 31 ? 31 : G) << 5) | ((B > 31 ? 31 : B) << 10));
        R = L * 3 / 5 + 2; G = L * 3 / 2 + 6; B = L * 3 / 2 + 6;  /* teal: a guest, bright enough to pick out at a distance */
        palCols[1][v] = (u16)((R > 31 ? 31 : R) | ((G > 31 ? 31 : G) << 5) | ((B > 31 ? 31 : B) << 10));
    }
}

/*--- sampling a clip --------------------------------------------------------*/
void skelClipPose(SkelPose *o, int clip, float phase, int w) {
    const SkelClip *c = &skelClips[clip];
    float f;
    int a, b;
    if (c->loop) {
        phase -= (float)(int)phase;                 /* wrap into 0..1 */
        if (phase < 0.0f) phase += 1.0f;
        f = phase * (float)c->count;
        a = (int)f;
        if (a >= c->count) a = c->count - 1;
        b = (a + 1 >= c->count) ? 0 : a + 1;        /* last frame blends into the first */
    } else {
        if (phase < 0.0f) phase = 0.0f;
        if (phase > 1.0f) phase = 1.0f;
        f = phase * (float)(c->count - 1);
        a = (int)f;
        b = (a + 1 >= c->count) ? a : a + 1;        /* hold the final frame */
    }
    o->a = c->first + a;
    o->b = c->first + b;
    o->lerp = (int)((f - (float)a) * 4096.0f);
    o->w = w;
}

/*--- pose buffers -----------------------------------------------------------*/
static s16 posbuf[NCOORD];      /* the pose drawn last */
static s16 snapbuf[NCOORD];     /* frozen copy of an earlier pose */
static s16 lastHand[12], snapHand[12];
static int have, haveSnap, fadeW, lastAlice;

void skelFreeze(void) {
    if (!have) return;
    memcpy(snapbuf, posbuf, sizeof(posbuf));
    snapAlice = lastAlice;
    memcpy(snapHand, lastHand, sizeof(lastHand));
    haveSnap = 1;
}

void skelSetFade(int w) {
    fadeW = haveSnap ? w : 0;
    if (fadeW < 0) fadeW = 0;
    if (fadeW > 4096) fadeW = 4096;
}

/*--- upper-body overlay (the throw) ---------------------------------------------
   An ADDITIVE layer: pose += w * mask[v] * (overlay sample - overlay reference),
   where the reference is the overlay clip's own first pose and mask[v] is how much
   of the vertex's skin weight sits on upper-body bones. So the legs keep doing
   whatever walk / idle / jump says while the arms and torso throw, and because the
   offset is zero at the reference pose the layer needs no fade-out: the clip simply
   ends where it began. */
static SkelPose ovl;
static int ovlRef, ovlW;

void skelSetOverlay(const SkelPose *p, int refFrame, int w) {
    if (p && w > 0) { ovl = *p; ovlRef = refFrame; ovlW = w > 4096 ? 4096 : w; }
    else ovlW = 0;
}

/* one coordinate of a baked frame, blended with its neighbour */
static inline int sample(const s16 *base, const SkelPose *p, int i) {
    int x = base[p->a * mCoords + i];
    if (p->lerp) x += ((base[p->b * mCoords + i] - x) * p->lerp) >> 12;
    return x;
}

static void buildPose(const SkelMix *m) {
    selectModel();
    const s16 *fr = mFrames;
    const int nc = mCoords, nv = nc / 3;
    if (m->n == 1) {
        const SkelPose *p = &m->p[0];
        for (int i = 0; i < nc; i++) posbuf[i] = (s16)sample(fr, p, i);
    } else {
        for (int i = 0; i < nc; i++) {
            int acc = 0;
            for (int k = 0; k < m->n; k++)
                acc += (sample(fr, &m->p[k], i) * m->p[k].w) >> 12;
            posbuf[i] = (s16)acc;
        }
    }
    if (ovlW) {                                     /* add the upper-body throw offset */
        const s16 *ref = fr + ovlRef * nc;
        for (int v = 0; v < nv; v++) {
            int mk = mMask[v];
            if (!mk) continue;
            for (int k = 0; k < 3; k++) {
                int i = v * 3 + k;
                int d = ((sample(fr, &ovl, i) - ref[i]) * ovlW) >> 12;
                posbuf[i] = (s16)(posbuf[i] + ((d * mk) >> 8));
            }
        }
    }
    if (fadeW && snapAlice == mAlice) {               /* dissolve from the frozen pose (only if it was the same character) */
        int keep = 4096 - fadeW;
        for (int i = 0; i < nc; i++)
            posbuf[i] = (s16)((posbuf[i] * keep + snapbuf[i] * fadeW) >> 12);
    }
    have = 1;
    lastAlice = mAlice;
}

/*--- hand attachment ---------------------------------------------------------
   The hand attachment transform ("an empty parented to the hand bone"), baked
   per frame: 3 unit axis columns + position, 12 x s16 in 4.12 — libnds' f32 and
   the m4x3 layout glMultMatrix4x3 wants. It goes through the SAME mix and the
   SAME fade as the vertices, so the attachment can never lag the mesh. */
void skelHandMix(const SkelMix *m, m4x3 *out) {
    selectModel();
    const s16 *HANDS = mHand;
    for (int i = 0; i < 12; i++) {
        int acc = 0;
        for (int k = 0; k < m->n; k++) {
            const SkelPose *p = &m->p[k];
            int v = HANDS[p->a * 12 + i];
            if (p->lerp) v += ((HANDS[p->b * 12 + i] - v) * p->lerp) >> 12;
            acc += (m->n == 1) ? v : (v * p->w) >> 12;
        }
        if (ovlW) {                                 /* the same throw offset, mask = 1 */
            int o = HANDS[ovl.a * 12 + i];
            if (ovl.lerp) o += ((HANDS[ovl.b * 12 + i] - o) * ovl.lerp) >> 12;
            acc += ((o - HANDS[ovlRef * 12 + i]) * ovlW) >> 12;
        }
        if (fadeW && snapAlice == mAlice) acc = (acc * (4096 - fadeW) + snapHand[i] * fadeW) >> 12;
        lastHand[i] = (s16)acc;
        out->m[i] = acc;
    }
}

#ifdef PLAYER_ALICE
/*--- Alice ------------------------------------------------------------------------------------------------------
   390 triangles in three parts (face / jacket / rest), each with its own 16-colour texture (4 bpp + a 16-entry palette in
   VRAM bank E: 12 KB for all three, against 48 KB in direct colour). Triangles go out in batches: one glBegin for all of
   them overruns the 6144-word geometry FIFO and the tail silently vanishes. Texture coordinates are TEXELS x 16. */
static int aliceTex[3] = { -1, -1, -1 };
#define ALICE_BATCH 48

void skelAliceInit(void) {
    aliceBytes = 0;
    glGenTextures(3, aliceTex);
    for (int g = 0; g < 3; g++) {
        const int T = g == 0 ? alice_TEX0 : g == 1 ? alice_TEX1 : alice_TEX2;
        const u16 *tex = g == 0 ? alice_tex0 : g == 1 ? alice_tex1 : alice_tex2;
        const u16 *pal = g == 0 ? alice_pal0 : g == 1 ? alice_pal1 : alice_pal2;
        glBindTexture(0, aliceTex[g]);
        glTexImage2D(0, 0, GL_RGB16, T == 64 ? TEXTURE_SIZE_64 : TEXTURE_SIZE_128, T == 64 ? TEXTURE_SIZE_64 : TEXTURE_SIZE_128, 0, TEXGEN_TEXCOORD, tex);
        glColorTableEXT(0, 0, 16, 0, 0, pal);
        aliceBytes += T * T / 2 + 32;
    }
    glBindTexture(0, 0);
}

static void drawAlice(void) {
    /* colour: white keeps the painted texture as is; the guest's teal multiplies it. tint (256 = unchanged) scales either. */
    int r = 31, g = 31, b = 31;
    if (usePalette == 2) { r = 17; g = 31; b = 30; }
    r = (r * tintR) >> 8; g = (g * tintG) >> 8; b = (b * tintB) >> 8;
    if (r > 31) r = 31;
    if (g > 31) g = 31;
    if (b > 31) b = 31;
    glPolyFmt(POLY_ALPHA(31) | SKEL_CULL | POLY_ID(0));
    for (int part = 0; part < 3; part++) {
        const int n = part == 0 ? alice_N0 : part == 1 ? alice_N1 : alice_N2;
        const s16 *tri = part == 0 ? &alice_tri0[0][0] : part == 1 ? &alice_tri1[0][0] : &alice_tri2[0][0];
        const s16 *tuv = part == 0 ? &alice_tuv0[0][0] : part == 1 ? &alice_tuv1[0][0] : &alice_tuv2[0][0];
        glBindTexture(0, aliceTex[part]);
        glColor(RGB15(r, g, b));
        for (int i0 = 0; i0 < n; i0 += ALICE_BATCH) {
            const int i1 = i0 + ALICE_BATCH < n ? i0 + ALICE_BATCH : n;
            glBegin(GL_TRIANGLES);
            for (int i = i0; i < i1; i++)
                for (int k = 0; k < 3; k++) {
                    const int v = tri[i * 3 + k] * 3;
                    glTexCoord2t16(tuv[i * 6 + k * 2], tuv[i * 6 + k * 2 + 1]);
                    glVertex3v16(posbuf[v], posbuf[v + 1], posbuf[v + 2]);
                }
            glEnd();
        }
    }
    glBindTexture(0, 0);                              /* everything drawn after this is untextured */
}
#endif

/*--- drawing ------------------------------------------------------------------*/
/* where the time goes, for the HUD: 16-bit deltas of TIMER0 (32.7 kHz), accumulated until main reads them */
u32 skelProfBuild, skelProfSubmit;
u32 aliceBytes;                      /* texture VRAM Alice holds (palette textures + their palettes), added to the HUD's total */

void skelDrawMix(const SkelMix *m, int tr, int tg, int tb) {
    tintR = tr; tintG = tg; tintB = tb;
    u16 t0 = TIMER_DATA(0);
    buildPose(m);
    u16 t1 = TIMER_DATA(0);
    skelProfBuild += (u16)(t1 - t0);

#ifdef PLAYER_ALICE
    if (mAlice) {                                      /* Alice: textured triangles, three small palette textures */
        drawAlice();
        tintR = tintG = tintB = 256;
        skelProfSubmit += (u16)(TIMER_DATA(0) - t1);
        return;
    }
#endif
    const u16 *cols = usePalette ? palCols[usePalette - 1] : COLS;
    const u16 *p = STRIPS;
    int stripIdx = 0;

    glPolyFmt(POLY_ALPHA(31) | SKEL_CULL | POLY_ID(0));

    for (int mi = 0; mi < SKEL_MESH_COUNT; mi++) {
        while (stripIdx < skelMeshes[mi].firstStrip) {      /* strips are mesh-ordered */
            p += 1 + p[0];
            stripIdx++;
        }
        const int glow = skelMeshes[mi].glow;
        for (int i = 0; i < skelMeshes[mi].stripCount; i++) {
            int n = *p++;
            glBegin(GL_TRIANGLE_STRIP);
            for (int k = 0; k < n; k++) {
                int v = *p++;
                glColor(glow ? (usePalette ? RGB15(31, 24, 4) : RGB15(6, 30, 24)) : tinted(cols[v]));
                glVertex3v16(posbuf[v * 3], posbuf[v * 3 + 1], posbuf[v * 3 + 2]);
            }
            glEnd();
            stripIdx++;
        }
    }
    tintR = tintG = tintB = 256;
    skelProfSubmit += (u16)(TIMER_DATA(0) - t1);
}

/* Draw a second character with the red palette. It must not inherit the player's throw overlay or fade (those are global to
   this file), so they are saved, replaced by the enemy's own (a NULL overlay pose = none), and restored. */
static void skelDrawActor(const SkelMix *m, int tr, int tg, int tb, int palette, const SkelPose *pose, int refFrame, int weight, m4x3 *handOut) {
    SkelPose keepOvl = ovl; int keepRef = ovlRef, keepW = ovlW, keepFade = fadeW;
    if (pose && weight > 0) skelSetOverlay(pose, refFrame, weight); else ovlW = 0;
    fadeW = 0; usePalette = palette;
    skelDrawMix(m, tr, tg, tb);
    if (handOut) skelHandMix(m, handOut);                    /* the hand of THIS pose (with its overlay), for a carried object */
    usePalette = playerPalette;
    ovl = keepOvl; ovlRef = keepRef; ovlW = keepW; fadeW = keepFade;
}

/* the red enemy (palette 1) and a teal guest player (palette 2): same mesh, same overlays, different colours */
void skelDrawEnemy(const SkelMix *m, int tr, int tg, int tb, const SkelPose *pose, int refFrame, int weight) {
    skelDrawActor(m, tr, tg, tb, 1, pose, refFrame, weight, NULL);
}

void skelDrawPlayerAs(const SkelMix *m, int tr, int tg, int tb, int palette, const SkelPose *pose, int refFrame, int weight, m4x3 *handOut) {
    skelDrawActor(m, tr, tg, tb, palette, pose, refFrame, weight, handOut);
}
