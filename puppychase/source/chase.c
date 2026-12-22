/* The puppy chase — part one of the gift game.

   Three dogs bolt; Alice rides after them. Get close, press B, and the dog trots along behind the
   bike. Three of three and the chase is over.

   No libnds, no libm: only + - * and compares, so this file can be built and tested on a PC
   (tools/test_chase.c). Everything the world knows arrives through chaseBind(). */

#include "chase.h"

static ChPup   pup[CH_NPUP];
static ChHelper hlp[CH_NHELP];

static int   (*solidAt)(float x, float y, float z);
static float (*groundAt)(float x, float z, float fromY);

static float bx0 = -25.0f, bx1 = 5.0f, bz0 = -17.0f, bz1 = 17.0f;
static int   frame, caught;

/* the three dogs start apart: Luna west, Daisy in the far corner, Dougal south */
static const float start[CH_NPUP][2] = { { -16.0f, 4.0f }, { -22.0f, -10.0f }, { -9.0f, -13.0f } };

/* a dog that is running flat out, and one that is pottering about (world units per frame) */
#define CH_FLEE_SPEED 0.043f      /* 2.6 units/s: faster than a walk, far slower than the bike (6.9) */
#define CH_WANDER_SPEED 0.009f
#define CH_FLEE_R     6.5f        /* it notices the bike this close (squared test, no sqrt) */
#define CH_HOME_R     4.0f        /* farther than this from home and it drifts back */
#define CH_BODY_R     0.30f       /* how wide it is for the world, in main.c's test */
#define CH_HELP_FRAMES 600        /* the others ride beside you for the first 10 seconds */
#define CH_PEEL_FRAMES 200

static const float dir8[8][2] = {
    { 1, 0 }, { 0.7071f, 0.7071f }, { 0, 1 }, { -0.7071f, 0.7071f },
    { -1, 0 }, { -0.7071f, -0.7071f }, { 0, -1 }, { 0.7071f, -0.7071f }
};

/* a small deterministic hash: wander directions that do not need a random number generator */
static unsigned int hash(unsigned int a) { a ^= a >> 13; a *= 2654435761u; a ^= a >> 16; return a; }

void chaseBind(int (*solid)(float x, float y, float z), float (*ground)(float x, float z, float fromY)) {
    solidAt = solid; groundAt = ground;
}

void chaseSetBounds(float x0, float x1, float z0, float z1) {
    bx0 = x0; bx1 = x1; bz0 = z0; bz1 = z1;
}

void chaseInit(void) {
    frame = 0; caught = 0;
    for (int i = 0; i < CH_NPUP; i++) {
        ChPup *p = &pup[i];
        p->x = start[i][0]; p->z = start[i][1];
        p->homeX = p->x; p->homeZ = p->z;
        p->y = 0.0f;
        if (groundAt) { float g = groundAt(p->x, p->z, 99.0f); if (g > -90.0f) p->y = g; }
        p->vx = p->vz = 0.0f; p->yaw = 0; p->state = 0; p->kind = i; p->hop = i * 5; p->caughtT = 0;
    }
    for (int i = 0; i < CH_NHELP; i++) {
        ChHelper *h = &hlp[i];
        h->mode = 0; h->t = 0; h->slot = i; h->x = h->z = h->y = 0.0f; h->yaw = 0; h->hx = h->hz = 0.0f;
    }
}

/* octile length: within 8% of the real distance, and it needs no square root */
static float len2d(float x, float z) {
    float ax = x < 0 ? -x : x, az = z < 0 ? -z : z;
    return (ax > az) ? ax + 0.4142f * az : az + 0.4142f * ax;
}

static void movePup(ChPup *p, float dx, float dz) {
    float nx = p->x + dx, nz = p->z + dz;
    if (solidAt && solidAt(nx, p->y, p->z)) nx = p->x;      /* slide along it, one axis at a time */
    if (solidAt && solidAt(nx, p->y, nz))   nz = p->z;
    if (nx < bx0) nx = bx0;
    if (nx > bx1) nx = bx1;
    if (nz < bz0) nz = bz0;
    if (nz > bz1) nz = bz1;
    p->vx = nx - p->x; p->vz = nz - p->z;
    p->x = nx; p->z = nz;
    if (groundAt) { float g = groundAt(p->x, p->z, p->y + 0.35f); if (g > -90.0f) p->y = g; }
}

void chaseStep(float px, float pz, float py, float fx, float fz, int riding) {
    frame++;
    (void)py;

    for (int i = 0; i < CH_NPUP; i++) {
        ChPup *p = &pup[i];

        if (p->state == 1) {                                 /* caught: trot along behind the bike */
            float back = 1.15f + 0.85f * (float)p->caughtT;
            float tx = px - fx * back, tz = pz - fz * back;
            float dx = (tx - p->x) * 0.14f, dz = (tz - p->z) * 0.14f;
            if (len2d(dx, dz) > 0.09f) { float m = len2d(dx, dz); dx = dx / m * 0.09f; dz = dz / m * 0.09f; }
            movePup(p, dx, dz);
            continue;
        }

        float dx = p->x - px, dz = p->z - pz;                /* away from the bike */
        float d2 = dx * dx + dz * dz;
        int flee = riding && d2 < CH_FLEE_R * CH_FLEE_R;

        float mx = 0.0f, mz = 0.0f, spd = 0.0f;
        if (flee) {
            float m = len2d(dx, dz);
            if (m < 0.05f) { mx = 1.0f; mz = 0.0f; }         /* right under the wheel: bolt sideways */
            else { mx = dx / m; mz = dz / m; }
            spd = CH_FLEE_SPEED;
        } else {
            float hx = p->homeX - p->x, hz = p->homeZ - p->z;
            if (len2d(hx, hz) > CH_HOME_R) {                 /* drift home */
                float m = len2d(hx, hz);
                mx = hx / m; mz = hz / m;
                spd = CH_WANDER_SPEED;
            } else if ((frame / 90 + i * 3) % 4 == 0) {      /* now and then, a few steps */
                const float *d = dir8[hash((unsigned)(frame / 90) * 7u + (unsigned)i * 31u) & 7u];
                mx = d[0]; mz = d[1];
                spd = CH_WANDER_SPEED * 0.7f;
            }
        }

        if (spd > 0.0f) {
            float before_x = p->x, before_z = p->z;
            movePup(p, mx * spd, mz * spd);
            if ((p->x - before_x) * (p->x - before_x) + (p->z - before_z) * (p->z - before_z) < (spd * 0.25f) * (spd * 0.25f)) {
                /* both axes blocked: turn 45 degrees and try the other way round the obstacle */
                float rx = mx * 0.7071f - mz * 0.7071f, rz = mx * 0.7071f + mz * 0.7071f;
                movePup(p, rx * spd, rz * spd);
                if ((p->x - before_x) * (p->x - before_x) + (p->z - before_z) * (p->z - before_z) < (spd * 0.25f) * (spd * 0.25f)) {
                    rx = mx * 0.7071f + mz * 0.7071f; rz = -mx * 0.7071f + mz * 0.7071f;
                    movePup(p, rx * spd, rz * spd);
                }
            }
        } else {
            p->vx = p->vz = 0.0f;
        }
        p->hop++;
    }

    /* the other three riders: alongside for ten seconds, then they peel off and are gone */
    for (int i = 0; i < CH_NHELP; i++) {
        ChHelper *h = &hlp[i];
        if (h->mode == 2) continue;
        if (h->mode == 0) {
            float side = (h->slot == 0) ? -1.7f : (h->slot == 1) ? 1.7f : 0.0f;
            float back = (h->slot == 2) ? 1.6f : 0.5f;
            float rx = -fz, rz = fx;                          /* right of the heading */
            float tx = px + rx * side - fx * back, tz = pz + rz * side - fz * back;
            if (h->t == 0) { h->x = tx; h->z = tz; }
            h->x += (tx - h->x) * 0.22f;
            h->z += (tz - h->z) * 0.22f;
            h->hx = fx; h->hz = fz;                           /* facing the way you are going */
            h->t++;
            if (h->t > CH_HELP_FRAMES) {
                h->mode = 1; h->t = 0;
                if (h->slot == 0)      { h->hx = fx * 0.766f - fz * 0.643f; h->hz = fx * 0.643f + fz * 0.766f; }
                else if (h->slot == 1) { h->hx = fx * 0.766f + fz * 0.643f; h->hz = -fx * 0.643f + fz * 0.766f; }
                else                   { h->hx = fx; h->hz = fz; }
            }
        } else {
            h->x += h->hx * 0.105f;
            h->z += h->hz * 0.105f;
            h->t++;
            if (h->t > CH_PEEL_FRAMES) h->mode = 2;
        }
        if (groundAt) { float g = groundAt(h->x, h->z, h->y + 0.4f); if (g > -90.0f) h->y = g; }
    }
}

int chaseNearPup(float px, float pz, float reach) {
    int best = -1; float bd = reach * reach;
    for (int i = 0; i < CH_NPUP; i++) {
        if (pup[i].state != 0) continue;
        float dx = pup[i].x - px, dz = pup[i].z - pz;
        float d2 = dx * dx + dz * dz;
        if (d2 < bd) { bd = d2; best = i; }
    }
    return best;
}

int chaseCatchNear(float px, float pz, float reach) {
    int best = chaseNearPup(px, pz, reach);
    if (best >= 0) { pup[best].state = 1; pup[best].caughtT = caught++; }
    return best;
}

int chaseCaught(void) { return caught; }
int chaseDone(void)   { return caught >= CH_NPUP; }
int chaseFrame(void)  { return frame; }
ChPup    *chasePup(int i)    { return (i >= 0 && i < CH_NPUP) ? &pup[i] : 0; }
const ChHelper *chaseHelper(int i) { return (i >= 0 && i < CH_NHELP) ? &hlp[i] : 0; }
