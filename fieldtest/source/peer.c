/* peer.c - see peer.h. No libnds: this much is testable, but it is also tiny. */
#include <string.h>
#include "peer.h"

#define PEER_TAU_MS    90      /* how fast the drawn body chases its target */
#define PEER_LOST_MS 1500      /* no sample for this long: the other player is gone */

void peerReset(Peer *p, int x8, int z8) {
    memset(p, 0, sizeof(*p));
    p->x = p->tx = (float)x8 / 256.0f;
    p->z = p->tz = (float)z8 / 256.0f;
    p->live = 1;
}

void peerSetTarget(Peer *p, int x8, int z8, int yaw, int phase, int flags, int nowMs) {
    if (!p->live || !p->have) {
        peerReset(p, x8, z8);
        p->have = 1;
        p->tyaw = yaw & 32767;
        p->phase = (float)(phase & 4095) / 4096.0f;
    }
    p->tx = (float)x8 / 256.0f;
    p->tz = (float)z8 / 256.0f;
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
    p->x += (p->tx - p->x) * k;
    p->z += (p->tz - p->z) * k;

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
