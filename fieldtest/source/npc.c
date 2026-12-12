/*---------------------------------------------------------------------------------
    The talking NPC (see include/npc.h).

    Baked at build time: 12 idle frames of vertex positions (the DS has no vertex shader),
    per-vertex UVs, per-vertex shade, winding-correct triangle strips, and a 256x256
    RGB555 texture. At run time the idle loop is two baked frames blended by the
    fractional phase, then submitted as strips.

    Texturing is switched on for her strips only: glBindTexture(0, 0) turns it off again,
    so the world boxes and the vertex-coloured player are unaffected.
---------------------------------------------------------------------------------*/
#include <nds.h>
#include "texstat.h"
#include "npc.h"

#ifndef NPC_CULL
#define NPC_CULL POLY_CULL_BACK    /* her mesh is closed and consistently wound: checked against an unculled render from 4 sides */
#endif
#define FRAMES ((const s16 *)npc_frames_bin)
#define UVS    ((const s16 *)npc_uvs_bin)
#define COLS   npc_cols_bin
#define STRIPS npc_strips_bin

static int texId = -1;
static s16 posbuf[NPC_VERT_COUNT * 3];

void npcInit(void) {
    glEnable(GL_TEXTURE_2D);
    glGenTextures(1, &texId);
    glBindTexture(0, texId);
    glTexImage2D(0, 0, GL_RGBA, TEXTURE_SIZE_256, TEXTURE_SIZE_256, 0, TEXGEN_TEXCOORD, npc_tex_bin);
    glBindTexture(0, 0);
    texBytes += 256 * 256 * 2;
}

void npcDraw(int tick) {
    /* time-driven idle loop */
    float ph = (float)tick / (60.0f * NPC_CLIP_SECONDS);
    ph -= (float)(int)ph;
    float fpos = ph * (float)NPC_FRAME_COUNT;
    int a = (int)fpos;
    if (a >= NPC_FRAME_COUNT) a = NPC_FRAME_COUNT - 1;
    int b = (a + 1) % NPC_FRAME_COUNT;
    int lerp = (int)((fpos - (float)a) * 4096.0f);

    const s16 *fa = FRAMES + a * NPC_VERT_COUNT * 3;
    const s16 *fb = FRAMES + b * NPC_VERT_COUNT * 3;
    for (int i = 0; i < NPC_VERT_COUNT * 3; i++)
        posbuf[i] = (s16)(fa[i] + (((int)fb[i] - (int)fa[i]) * lerp >> 12));

    glBindTexture(0, texId);
    glPolyFmt(POLY_ALPHA(31) | NPC_CULL | POLY_ID(0));

    const u16 *p = STRIPS;
    for (int s = 0; s < NPC_STRIP_COUNT; s++) {
        int n = *p++;
        glBegin(GL_TRIANGLE_STRIP);
        for (int k = 0; k < n; k++) {
            int v = *p++;
            glTexCoord2t16(UVS[v * 2], UVS[v * 2 + 1]);
            glColor((rgb)COLS[v]);
            glVertex3v16(posbuf[v * 3], posbuf[v * 3 + 1], posbuf[v * 3 + 2]);
        }
        glEnd();
    }
    glBindTexture(0, 0);                          /* everything drawn after this is untextured */
}
