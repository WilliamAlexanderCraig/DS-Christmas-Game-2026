/*---------------------------------------------------------------------------------
    The motorbike (see include/bike.h). 600 triangles, one texture, no animation: the wheels do not turn, the bike leans
    in the corners (the caller rotates the matrix) and that is what makes it read as moving.

    Triangles go out in batches: one glBegin for all 600 overruns the 6144-word geometry FIFO and the tail vanishes.
    Texture coordinates are TEXELS x 16.
---------------------------------------------------------------------------------*/
#include <nds.h>
#include "bike.h"

#ifndef BIKE_CULL
#define BIKE_CULL POLY_CULL_BACK        /* the mesh is closed and consistently wound (checked by bake_bike.py) */
#endif
#define BATCH 48

/* The model's length runs along X and its nose points toward +X or -X (bike_data.h says which is the longer overhang, but
   the mesh decides: BIKE_NOSE_NEG_X is what the picture showed - the screen and fork are at the -X end). Turn it so the
   nose points along local +Z. */
#ifndef BIKE_NOSE_NEG_X
#define BIKE_NOSE_NEG_X 1
#endif

static int texId = -1;
u32 bikeBytes;

void bikeInit(void) {
    bikeBytes = 0;
    glGenTextures(1, &texId);
    glBindTexture(0, texId);
    glTexImage2D(0, 0, GL_RGB256, TEXTURE_SIZE_128, TEXTURE_SIZE_128, 0, TEXGEN_TEXCOORD, bike_tex);
    glColorTableEXT(0, 0, 256, 0, 0, bike_pal);
    glBindTexture(0, 0);
    bikeBytes = bike_TEX * bike_TEX + 512;
}

void bikeDraw(void) {
    glPushMatrix();
#if BIKE_NOSE_NEG_X
    glRotateYi(8192);                               /* local -X -> +Z... */
#else
    glRotateYi(-8192 & 32767);
#endif
    glScalef(BIKE_SCALE, BIKE_SCALE, BIKE_SCALE);
    glBindTexture(0, texId);
    glPolyFmt(POLY_ALPHA(31) | BIKE_CULL | POLY_ID(0));
    glColor(RGB15(31, 31, 31));
    for (int i0 = 0; i0 < bike_NTRI; i0 += BATCH) {
        const int i1 = i0 + BATCH < bike_NTRI ? i0 + BATCH : bike_NTRI;
        glBegin(GL_TRIANGLES);
        for (int i = i0; i < i1; i++)
            for (int k = 0; k < 3; k++) {
                const int v = bike_tri[i][k];
                glTexCoord2t16(bike_uv[v][0], bike_uv[v][1]);
                glVertex3v16(bike_pos[v][0], bike_pos[v][1], bike_pos[v][2]);
            }
        glEnd();
    }
    glBindTexture(0, 0);
    glPopMatrix(1);
}
