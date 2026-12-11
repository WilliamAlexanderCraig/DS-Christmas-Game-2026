/*---------------------------------------------------------------------------------
    shapes3d — Nintendo DS 3D feasibility demo

    Bunch of cubes bouncing around a box, each cycling colour over time.
    Everything is driven by the DS geometry engine (libnds videoGL):
      top screen    : 3D (MODE_0_3D)
      bottom screen : text console (debug readout, tap to spawn a cube)

    Controls: tap the bottom screen to drop another cube, START to reset.
---------------------------------------------------------------------------------*/
#include <nds.h>
#include <stdio.h>

#define MAX_SHAPES 10
#define NSHAPES    7

#define BOX_X      4.2f
#define BOX_Z      3.4f
#define FLOOR_Y   -2.2f
#define CEIL_Y     5.4f

typedef struct {
    float x, y, z;
    float vx, vy, vz;
    float size;
    int   spin;         /* angle in libnds units (-32768..32767) */
    int   spinSpeed;
    int   hue;          /* 0..1535  (6 * 256) */
    int   hueSpeed;
} Shape;

static Shape shapes[MAX_SHAPES];
static int   shapeCount = NSHAPES;
static int   frame = 0;

/*---------------------------------------------------------------------------------
    colour wheel: hue 0..1535 -> rgb, no libm needed
---------------------------------------------------------------------------------*/
static void hue2rgb(int h, u8 *r, u8 *g, u8 *b) {
    int region = (h >> 8) % 6;
    int f = h & 255;
    int down = 255 - ((f * 255) >> 8);
    int up = (f * 255) >> 8;
    switch (region) {
    case 0:  *r = 255; *g = up;   *b = 0;    break;
    case 1:  *r = down; *g = 255; *b = 0;    break;
    case 2:  *r = 0;    *g = 255;  *b = up;  break;
    case 3:  *r = 0;    *g = down; *b = 255; break;
    case 4:  *r = up;   *g = 0;    *b = 255; break;
    default: *r = 255;  *g = 0;    *b = down; break;
    }
}

/*---------------------------------------------------------------------------------
    one cube, 6 faces, each face shaded differently so the shape reads as solid
---------------------------------------------------------------------------------*/
static void drawCube(float size, u8 r, u8 g, u8 b) {
    static const float V[8][3] = {
        {-0.5f, -0.5f,  0.5f}, { 0.5f, -0.5f,  0.5f},
        { 0.5f, -0.5f, -0.5f}, {-0.5f, -0.5f, -0.5f},
        {-0.5f,  0.5f,  0.5f}, { 0.5f,  0.5f,  0.5f},
        { 0.5f,  0.5f, -0.5f}, {-0.5f,  0.5f, -0.5f}
    };
    /* face list + brightness: top brightest, bottom darkest */
    static const int F[6][4] = {
        {4, 5, 6, 7},   /* top     */
        {0, 1, 5, 4},   /* front   */
        {1, 2, 6, 5},   /* right   */
        {2, 3, 7, 6},   /* back    */
        {3, 0, 4, 7},   /* left    */
        {0, 3, 2, 1}    /* bottom  */
    };
    static const int shade[6] = {255, 210, 175, 140, 110, 80};

    glScalef(size, size, size);
    for (int f = 0; f < 6; f++) {
        u8 rr = (u8)((r * shade[f]) >> 8);
        u8 gg = (u8)((g * shade[f]) >> 8);
        u8 bb = (u8)((b * shade[f]) >> 8);
        glColor3b(rr, gg, bb);
        glBegin(GL_QUAD);
        for (int v = 0; v < 4; v++) {
            const float *p = V[F[f][v]];
            glVertex3v16(floattov16(p[0]), floattov16(p[1]), floattov16(p[2]));
        }
        glEnd();
    }
}

/*---------------------------------------------------------------------------------
    spawn / reset
---------------------------------------------------------------------------------*/
static void spawnShape(int i, int seedHue) {
    Shape *s = &shapes[i];
    /* deterministic scatter across the box, no rand() needed */
    float spread = (float)(NSHAPES - 1) * 0.5f;
    s->x = ((float)i - spread) * 0.85f + (float)((i * 7) % 3) * 0.2f;
    s->z = (float)(((i * 7) % 5) - 2) * 0.55f;
    s->y = 1.2f + (float)((i * 29) % 30) * 0.10f;
    s->vx = (float)((i * 17) % 11 - 5) * 0.020f;
    s->vz = (float)((i * 23) % 11 - 5) * 0.020f;
    s->vy = -0.02f + (float)((i * 13) % 7) * 0.01f;
    s->size = 0.85f + (float)((i * 7) % 5) * 0.16f;
    s->spin = (i * 4096) & 32767;
    s->spinSpeed = 90 + (i * 37) % 220;
    s->hue = (seedHue + i * 170) & 1535;
    s->hueSpeed = 1 + (i % 3);
}

static void resetDemo(void) {
    shapeCount = NSHAPES;
    for (int i = 0; i < NSHAPES; i++) spawnShape(i, 0);
}

/*---------------------------------------------------------------------------------
    physics: gravity + bouncing off the walls of a box
---------------------------------------------------------------------------------*/
static void updateShapes(void) {
    for (int i = 0; i < shapeCount; i++) {
        Shape *s = &shapes[i];
        float half = s->size * 0.5f;

        s->vy -= 0.0072f;                 /* gravity per frame (60 fps) */
        s->x += s->vx;
        s->y += s->vy;
        s->z += s->vz;

        if (s->y - half < FLOOR_Y) {      /* floor */
            s->y = FLOOR_Y + half;
            s->vy = -s->vy * 0.92f;
            /* never let them go to sleep: always bounce back up a bit */
            if (s->vy < 0.105f) s->vy = 0.105f + (float)(i % 3) * 0.018f;
        }
        if (s->y + half > CEIL_Y - 0.4f) { /* invisible lid keeps them in frame */
            s->y = CEIL_Y - 0.4f - half;
            s->vy = -s->vy * 0.80f;
        }
        if (s->x - half < -BOX_X) { s->x = -BOX_X + half; s->vx = -s->vx; }
        if (s->x + half >  BOX_X) { s->x =  BOX_X - half; s->vx = -s->vx; }
        if (s->z - half < -BOX_Z) { s->z = -BOX_Z + half; s->vz = -s->vz; }
        if (s->z + half >  BOX_Z) { s->z =  BOX_Z - half; s->vz = -s->vz; }

        s->spin = (s->spin + s->spinSpeed) & 32767;
        /* keep the set spread around the colour wheel, rotating slowly together */
        s->hue = (frame * 2 + i * (1536 / MAX_SHAPES)) & 1535;
    }
}

/*---------------------------------------------------------------------------------
    draw the whole scene
---------------------------------------------------------------------------------*/
static void drawScene(void) {
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    /* camera: pull back and look slightly down into the box */
    glTranslatef(0.0f, -1.2f, -9.2f);
    glRotateX(7.0f);
    glRotateY((float)frame * 0.085f);      /* slow orbit so it reads as 3D */

    /* floor slab */
    glColor3b(28, 40, 64);
    glBegin(GL_QUAD);
    glVertex3v16(floattov16(-BOX_X - 1), floattov16(FLOOR_Y), floattov16(BOX_Z + 1));
    glVertex3v16(floattov16( BOX_X + 1), floattov16(FLOOR_Y), floattov16(BOX_Z + 1));
    glVertex3v16(floattov16( BOX_X + 1), floattov16(FLOOR_Y), floattov16(-BOX_Z - 1));
    glVertex3v16(floattov16(-BOX_X - 1), floattov16(FLOOR_Y), floattov16(-BOX_Z - 1));
    glEnd();

    /* grid on the floor: reads as a 3D space while the camera orbits */
    glColor3b(30, 42, 62);
    for (int g = -4; g <= 4; g++) {
        float o = (float)g;
        float w = 0.02f;
        /* line along X */
        glBegin(GL_QUAD);
        glVertex3v16(floattov16(-BOX_X - 1), floattov16(FLOOR_Y + 0.01f), floattov16(o - w));
        glVertex3v16(floattov16( BOX_X + 1), floattov16(FLOOR_Y + 0.01f), floattov16(o - w));
        glVertex3v16(floattov16( BOX_X + 1), floattov16(FLOOR_Y + 0.01f), floattov16(o + w));
        glVertex3v16(floattov16(-BOX_X - 1), floattov16(FLOOR_Y + 0.01f), floattov16(o + w));
        glEnd();
        /* line along Z */
        glBegin(GL_QUAD);
        glVertex3v16(floattov16(o - w), floattov16(FLOOR_Y + 0.01f), floattov16(-BOX_Z - 1));
        glVertex3v16(floattov16(o + w), floattov16(FLOOR_Y + 0.01f), floattov16(-BOX_Z - 1));
        glVertex3v16(floattov16(o + w), floattov16(FLOOR_Y + 0.01f), floattov16( BOX_Z + 1));
        glVertex3v16(floattov16(o - w), floattov16(FLOOR_Y + 0.01f), floattov16( BOX_Z + 1));
        glEnd();
    }

    /* soft shadows on the floor: bigger + brighter the closer to the ground */
    for (int i = 0; i < shapeCount; i++) {
        Shape *s = &shapes[i];
        float h = s->y - FLOOR_Y;
        float k = 1.6f / (1.0f + h * 0.9f);        /* shrink with height */
        float px = s->x, pz = s->z;
        int dark = 18 + (int)(h * 6.0f);
        if (dark > 46) dark = 46;
        glColor3b((u8)(dark / 3), (u8)(dark / 2), (u8)dark);
        glBegin(GL_QUAD);
        glVertex3v16(floattov16(px - k), floattov16(FLOOR_Y + 0.02f), floattov16(pz + k));
        glVertex3v16(floattov16(px + k), floattov16(FLOOR_Y + 0.02f), floattov16(pz + k));
        glVertex3v16(floattov16(px + k), floattov16(FLOOR_Y + 0.02f), floattov16(pz - k));
        glVertex3v16(floattov16(px - k), floattov16(FLOOR_Y + 0.02f), floattov16(pz - k));
        glEnd();
    }

    /* the shapes */
    for (int i = 0; i < shapeCount; i++) {
        Shape *s = &shapes[i];
        u8 r, g, b;
        hue2rgb(s->hue, &r, &g, &b);

        glPushMatrix();
        glTranslatef(s->x, s->y, s->z);
        glRotateYi(s->spin);
        glRotateXi(s->spin >> 1);
        drawCube(s->size, r, g, b);
        glPopMatrix(1);
    }
}

/*---------------------------------------------------------------------------------
    bottom screen readout
---------------------------------------------------------------------------------*/
static void drawHud(void) {
    static int lastDraw = -100;
    if (frame - lastDraw < 15) return;    /* ~4 Hz, keeps the console cheap */
    lastDraw = frame;

    consoleClear();
    iprintf("\x1b[1;0H  3D demo \x1b[33mrunning\x1b[39m");
    iprintf("\x1b[3;0H  cubes  %d", shapeCount);
    iprintf("\x1b[5;0H  frame  %d", frame);
    iprintf("\x1b[7;0H  gravity on");
    iprintf("\x1b[11;0H  \x1b[36mtap to add a cube\x1b[39m");
    iprintf("\x1b[13;0H  START resets");
    iprintf("\x1b[17;0H  libnds geometry engine");
    iprintf("\x1b[19;0H  MODE_0_3D  60 fps");
}

/*---------------------------------------------------------------------------------
    main
---------------------------------------------------------------------------------*/
int main(void) {
    touchPosition touch;

    videoSetMode(MODE_0_3D);      /* top screen = 3D layer */
    vramSetBankA(VRAM_A_TEXTURE);

    glInit();
    glEnable(GL_ANTIALIAS);
    glClearColor(0, 0, 0, 31);    /* backdrop must be opaque for AA */
    glClearPolyID(63);            /* and needs a unique poly id  */
    glClearDepth(0x7FFF);

    glViewport(0, 0, 255, 191);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    gluPerspective(70, 256.0 / 192.0, 0.1, 100);
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE);

    consoleDemoInit();            /* bottom screen console */
    resetDemo();

    while (pmMainLoop()) {
        swiWaitForVBlank();
        scanKeys();
        touchRead(&touch);

        if (keysDown() & KEY_START) resetDemo();

        if ((keysHeld() & KEY_TOUCH) && shapeCount < MAX_SHAPES) {
            spawnShape(shapeCount, frame);
            shapeCount++;
        }

        updateShapes();

        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        drawScene();
        glFlush(0);

        drawHud();
        frame++;
    }

    return 0;
}
