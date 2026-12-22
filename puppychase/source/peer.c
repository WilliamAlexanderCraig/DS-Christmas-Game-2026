/* peer.c - see peer.h. No libnds: this much is testable, but it is also tiny. */
#include <string.h>
#include "peer.h"
#include "net.h"            /* NET_F_MOVING */

#define PEER_TAU_MS    90      /* how fast the drawn body chases its target (x, z) */
#define PEER_TAU_Y_MS  35      /* height chases faster: a jump is over in 0.7 s and must leave the ground WITH its animation */
#define PEER_LOST_MS 1500      /* no sample for this long: the other player is gone */

void peerReset(Peer *p, int x8, int z8, int y8) {
    memset(p, 0, sizeof(*p));
    p->x = p->tx = (float)x8 / 256.0f;
    p->z = p->tz = (float)z8 / 256.0f;
    p->y = p->ty = (float)y8 / 256.0f;
    p->live = 1;
}

void peerSetTarget(Peer *p, int x8, int z8, int y8, int yaw, int phase, int flags, int nowMs) {
    if (!p->live || !p->have) {
        peerReset(p, x8, z8, y8);
        p->have = 1;
        p->tyaw = yaw & 32767;
        p->phase = (float)(phase & 4095) / 4096.0f;
    }
    float nx = (float)x8 / 256.0f, nz = (float)z8 / 256.0f, ny = (float)y8 / 256.0f;
    int dt = nowMs - p->lastMs;
    if (p->have && dt >= 8 && dt <= 200) {              /* velocity from the last two samples, so the drawn body does not trail them */
        float inv = 1.0f / (float)dt;
        p->vx = (nx - p->tx) * inv; p->vz = (nz - p->tz) * inv; p->vy = (ny - p->ty) * inv;
        if (p->vx > 0.01f || p->vx < -0.01f || p->vz > 0.01f || p->vz < -0.01f || p->vy > 0.02f || p->vy < -0.02f) p->vx = p->vz = p->vy = 0.0f;
    } else { p->vx = p->vz = p->vy = 0.0f; }
    p->tx = nx;
    p->tz = nz;
    p->ty = ny;
    p->tyaw = yaw & 32767;
    p->tphase = phase & 4095;
    p->tflags = flags;
    p->lastMs = nowMs;
}

void peerUpdate(Peer *p, int nowMs, int dtMs) {
    if (!p->live) return;
    if (nowMs - p->lastMs > PEER_LOST_MS) {           /* the link dropped them */
        p->live = 0;
        p->have = 0;
        return;
    }
    if (dtMs <= 0) dtMs = 16;
    float k = (float)dtMs / (float)(PEER_TAU_MS + dtMs);    /* exponential ease, ~90 ms */

    float ox = p->x, oz = p->z;
    /* the target moves on at the sender's last velocity until the next sample (at most 100 ms: a stop is then corrected, not
       overshot); horizontally only while the sender says it is moving */
    int age = nowMs - p->lastMs; if (age > 100) age = 100; if (age < 0) age = 0;
    float ex = 0.0f, ez = 0.0f, ey = p->vy * (float)age;
    if (p->tflags & NET_F_MOVING) { ex = p->vx * (float)age; ez = p->vz * (float)age; }
    p->x += (p->tx + ex - p->x) * k;
    p->z += (p->tz + ez - p->z) * k;
    p->y += (p->ty + ey - p->y) * ((float)dtMs / (float)(PEER_TAU_Y_MS + dtMs));

    int d = p->tyaw - (int)(p->yaw + 0.5f);
    while (d > 16384) d -= 32768;
    while (d < -16384) d += 32768;
    p->yaw += (float)d * k;
    while (p->yaw < 0) p->yaw += 32768.0f;
    while (p->yaw >= 32768.0f) p->yaw -= 32768.0f;

    /* the walk cycle: follow the sender's phase (its feet then match its speed) */
    float fp = (float)p->tphase / 4096.0f;
    float pd = fp - p->phase;
    if (pd > 0.5f) pd -= 1.0f;
    else if (pd < -0.5f) pd += 1.0f;
    p->phase += pd * (k * 0.5f);
    while (p->phase < 0.0f) p->phase += 1.0f;
    while (p->phase >= 1.0f) p->phase -= 1.0f;

    /* idle <-> walk blend from how fast the drawn body is actually moving */
    float dx = p->x - ox, dz = p->z - oz;
    float m = (dx < 0 ? -dx : dx) + (dz < 0 ? -dz : dz);
    int target = m > 0.004f ? 4096 : 0;
    if (p->blend < target) { p->blend += 600; if (p->blend > target) p->blend = target; }
    else if (p->blend > target) { p->blend -= 600; if (p->blend < target) p->blend = target; }
}
