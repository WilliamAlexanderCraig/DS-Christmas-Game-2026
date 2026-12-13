/* test_anim.c - do two consoles play the SAME animation at the SAME moment?
 *
 * A sender runs the real animation state machine (anim.c) from a scripted life: stand, walk, sprint, jump, double jump, swing,
 * stop. It publishes through the real session layer (net.c) over a simulated radio. A receiver runs the real remote path
 * (animRemoteApply / animRemoteFrame + peer.c easing) from what arrives. Every frame the two Anim states are compared.
 *
 *   gcc -O1 -Wall -Iinclude tools/test_anim.c source/anim.c source/net.c source/peer.c -lm -o test_anim && ./test_anim
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <math.h>
#include "net.h"
#include "peer.h"
#include "anim.h"

#define WALK_STRIDE 1.4f
#define RUN_STRIDE  1.96f
#define IDLE_STEP   (1.0f / (60.0f * 2.0f))
#define AIRLOOP_STEP (1.0f / (60.0f * 1.2f))
#define LAT_FRAMES_COMP NET_ANIM_LAT_FRAMES

/* ---- radio ----------------------------------------------------------------------------------------------- */
typedef struct { uint8_t d[NET_PKT_BYTES]; int at; int used; } Pkt;
typedef struct { Pkt q[256]; int lat, loss, jitter; } Dir;
static Dir hostToClient, clientToHost;
static int nowFrame;
static int rnd(void) { return rand(); }

static int send_to(Dir *d, const void *buf) {
    if (d->loss && (rnd() % 100) < d->loss) return NET_PKT_BYTES;
    for (int i = 0; i < 256; i++) if (!d->q[i].used) {
        memcpy(d->q[i].d, buf, NET_PKT_BYTES);
        d->q[i].at = nowFrame + d->lat + (d->jitter ? rnd() % (d->jitter + 1) : 0);
        d->q[i].used = 1;
        return NET_PKT_BYTES;
    }
    return NET_PKT_BYTES;
}
static int recv_from(Dir *d, void *buf) {
    int best = -1;
    for (int i = 0; i < 256; i++) if (d->q[i].used && d->q[i].at <= nowFrame && (best < 0 || d->q[i].at < d->q[best].at)) best = i;
    if (best < 0) return 0;
    memcpy(buf, d->q[best].d, NET_PKT_BYTES); d->q[best].used = 0;
    return NET_PKT_BYTES;
}
static int hostSend(const void *b, int l, void *c) { (void)l; (void)c; return send_to(&hostToClient, b); }
static int hostRecv(void *b, int cap, void *c) { (void)cap; (void)c; return recv_from(&clientToHost, b); }
static int cliSend(const void *b, int l, void *c)  { (void)l; (void)c; return send_to(&clientToHost, b); }
static int cliRecv(void *b, int cap, void *c)  { (void)cap; (void)c; return recv_from(&hostToClient, b); }

/* ---- the sender's life ----------------------------------------------------------------------------------- */
typedef struct { int moving, sprint, jump, airFrames, swing; } Script;
static Script scriptAt(int f) {
    Script s = {0, 0, 0, 0, 0};
    if (f >= 90 && f < 420)  s.moving = 1;
    if (f >= 200 && f < 330) s.sprint = 1;
    if (f == 250 || f == 520 || f == 524 /* double jump */ || f == 760) s.jump = 1;
    if (f == 150 || f == 300 || f == 480 || f == 620 || f == 621 /* ignored: already swinging */ || f == 800) s.swing = 1;
    return s;
}

typedef struct {
    int frames;
    int airDiff, airMismatchFrames, swingMismatchFrames, sprintDiffMax, blendDiffMax;
    int swingStartLagMax, swingStartLagSum, swings;
    int airStartLagMax, airStarts;
    float idleErrMax, phaseErrMax; long phaseN;
    double phaseErrSum;
    int airTDiffMax, swingTDiffMax;
    int yErrMaxCm;
} Result;

static int scene = 0;
static Result run(int latFrames, int lossPct, int jitter, int lat_comp, int frames) {
    Result r; memset(&r, 0, sizeof r);
    memset(&hostToClient, 0, sizeof hostToClient); memset(&clientToHost, 0, sizeof clientToHost);
    hostToClient.lat = clientToHost.lat = latFrames; hostToClient.loss = clientToHost.loss = lossPct;
    hostToClient.jitter = clientToHost.jitter = jitter;
    srand(4242);
    NetLink la = { hostSend, hostRecv, 0 }, lb = { cliSend, cliRecv, 0 };
    static Net A, B; netInit(&A, &la, NET_ROLE_HOST, 0); netInit(&B, &lb, NET_ROLE_CLIENT, 0);
    Anim S, R; animReset(&S); animReset(&R);
    S.idlePh = 0.37f;                                  /* the two consoles' idle cycles start out of step */
    Peer view; memset(&view, 0, sizeof view);
    float x = 0, y = 0, vy = 0; int airFrames = 0, swingStartedAt = -1, lastSwingSeq = -1;
    float rx = 0, rz = 0; int haveSeq = -1;
    int sStartFrame[64], sStartN = 0, rStartFrame[64], rStartN = 0; int prevRSwing = 0, prevSSwing = 0;
    int sAirStart[64], sAirN = 0, rAirStart[64], rAirN = 0; int prevRAir = 0, prevSAir = 0;
    (void)swingStartedAt; (void)lastSwingSeq;
    for (int f = 0; f < frames; f++) {
        nowFrame = f;
        uint32_t ms = (uint32_t)(f * 1000 / 60);
        /* --- sender frame --- */
        Script sc = scriptAt(f);
        animSprint(&S, sc.moving && sc.sprint);
        float spd = sc.moving ? 0.030f + 0.020f * (float)S.sprintBlend / 4096.0f : 0.0f;
        x += spd;
        int jumped = 0, landed = 0;
        if (sc.jump) { jumped = 1; airFrames = 26; vy = 0.0f; }
        if (airFrames > 0) { airFrames--; if (airFrames == 0) landed = 1; }
        int airNow = airFrames > 0;
        y = airNow ? 0.8f * sinf(3.14159f * (float)(26 - airFrames) / 26.0f) : 0.0f;
        animGait(&S, spd, spd > 0.0002f, WALK_STRIDE, RUN_STRIDE);
        int fl = animStep(&S, jumped, airNow, IDLE_STEP, AIRLOOP_STEP);
        (void)fl; (void)landed; (void)vy;
        if (sc.swing && !S.throwing) animStartSwing(&S);
        { int sw = S.throwing; if (sw && !prevSSwing && sStartN < 64) sStartFrame[sStartN++] = f; prevSSwing = sw; }
        { int a = S.airState == AIR_START; if (a && !prevSAir && sAirN < 64) sAirStart[sAirN++] = f; prevSAir = a; }
        /* publish (the order main.c uses) */
        int flags = 0;
        if (!airNow) flags |= NET_F_GROUND;
        if (S.sprintDir > 0) flags |= NET_F_SPRINT;
        if (S.moved) flags |= NET_F_MOVING;
        netSetMe(&A, (int)(x * 256.0f), 0, (int)(y * 256.0f), 0, (int)(animGaitPhase(&S) * 4096.0f) & 4095, flags, (int)(S.idlePh * 64.0f) & 63);
        netSetAnim(&A, scene, S.airState, S.airT, S.throwing ? S.throwT + 1 : 0);
        netPoll(&A, ms);
        netPump(&A, ms);
        /* --- receiver frame --- */
        netPoll(&B, ms);
        netPump(&B, ms);
        const NetPkt *pk = netPeerState(&B, 0);
        int moving = 0, sprint = 0; float gaitPh = 0; int idle64 = 0, have = 0;
        if (pk) {
            have = 1;
            moving = (pk->flags & NET_F_MOVING) != 0; sprint = (pk->flags & NET_F_SPRINT) != 0;
            gaitPh = (float)pk->phase / 4096.0f; idle64 = pk->idle;
            if ((int)B.peer[0].lastSeq != haveSeq) {
                haveSeq = B.peer[0].lastSeq;
                peerSetTarget(&view, pk->x, pk->z, pk->y, pk->yaw, pk->phase, pk->flags, (int)ms);
                animRemoteApply(&R, moving, sprint, NET_AUX_AIR(pk->aux), NET_AUX_AIRT(pk->aux), NET_AUX_SWING(pk->aux), lat_comp, gaitPh, idle64);
            }
            peerUpdate(&view, (int)ms, 16);
            float dx = view.x - rx, dz = view.z - rz; rx = view.x; rz = view.z;
            float dist = sqrtf(dx * dx + dz * dz);
            animRemoteFrame(&R, dist, moving, sprint, WALK_STRIDE, RUN_STRIDE, IDLE_STEP, AIRLOOP_STEP);
        }
        (void)have;
        if (f < 120) continue;                                  /* let the link come up */
        { int sw = R.throwing; if (sw && !prevRSwing && rStartN < 64) rStartFrame[rStartN++] = f; prevRSwing = sw; }
        { int a = R.airState == AIR_START; if (a && !prevRAir && rAirN < 64) rAirStart[rAirN++] = f; prevRAir = a; }
        /* --- compare --- */
        r.frames++;
        if (R.airState != S.airState) r.airMismatchFrames++;
        else if ((S.airState == AIR_START || S.airState == AIR_LAND) && S.airT >= 4) { int d = abs(R.airT - S.airT); if (d > r.airTDiffMax) r.airTDiffMax = d; }
        if (R.throwing != S.throwing) r.swingMismatchFrames++;
        else if (S.throwing) { int d = abs(R.throwT - S.throwT); if (d > r.swingTDiffMax) r.swingTDiffMax = d; }
        { int d = abs(R.sprintBlend - S.sprintBlend); if (d > r.sprintDiffMax) r.sprintDiffMax = d; }
        { int d = abs(R.walkBlend - S.walkBlend); if (d > r.blendDiffMax) r.blendDiffMax = d; }
        { float e = fabsf(R.idlePh - S.idlePh); if (e > 0.5f) e = 1.0f - e; if (e > r.idleErrMax) r.idleErrMax = e; }
        if (S.walkBlend > 3000 && R.walkBlend > 3000) {
            float a = animGaitPhase(&S), b = animGaitPhase(&R), e = fabsf(a - b); if (e > 0.5f) e = 1.0f - e;
            r.phaseErrSum += e; r.phaseN++; if (e > r.phaseErrMax) r.phaseErrMax = e;
        }
        { int e = (int)fabsf((view.y - y) * 100.0f); if (e > r.yErrMaxCm) r.yErrMaxCm = e; }
    }
    /* swing / take-off start lag: pair each sender start with the first receiver start at or after it */
    for (int i = 0, j = 0; i < sStartN; i++) {
        while (j < rStartN && rStartFrame[j] < sStartFrame[i]) j++;
        if (j < rStartN && rStartFrame[j] - sStartFrame[i] < 30) { int lag = rStartFrame[j] - sStartFrame[i]; r.swingStartLagSum += lag; if (lag > r.swingStartLagMax) r.swingStartLagMax = lag; r.swings++; j++; }
    }
    for (int i = 0, j = 0; i < sAirN; i++) {
        while (j < rAirN && rAirStart[j] < sAirStart[i]) j++;
        if (j < rAirN && rAirStart[j] - sAirStart[i] < 30) { int lag = rAirStart[j] - sAirStart[i]; if (lag > r.airStartLagMax) r.airStartLagMax = lag; r.airStarts++; j++; }
    }
    return r;
}

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void report(const char *name, const Result *r) {
    printf("  %-26s swing start lag max %d (n=%d) | air start lag max %d (n=%d) | timers: air %d swing %d | mismatch frames: air %d swing %d of %d | sprintBlend %d walkBlend %d | idle %.3f | gait phase max %.3f mean %.3f | y %d cm\n",
           name, r->swingStartLagMax, r->swings, r->airStartLagMax, r->airStarts, r->airTDiffMax, r->swingTDiffMax,
           r->airMismatchFrames, r->swingMismatchFrames, r->frames, r->sprintDiffMax, r->blendDiffMax, r->idleErrMax, r->phaseErrMax,
           r->phaseN ? r->phaseErrSum / r->phaseN : 0.0, r->yErrMaxCm);
}

int main(void) {
    const int N = 1000;
    Result r;
    r = run(1, 0, 0, LAT_FRAMES_COMP, N); report("1-frame link", &r);
    /* a link one frame long: everything must line up to within the radio's own frame */
    CHECK(r.swings >= 5, "only %d swings were paired", r.swings);
    CHECK(r.swingStartLagMax <= 1, "a swing started %d frames after the sender's (the link itself is 1)", r.swingStartLagMax);
    CHECK(r.airStarts >= 3, "only %d take-offs were paired", r.airStarts);
    CHECK(r.airStartLagMax <= 1, "a take-off started %d frames late", r.airStartLagMax);
    CHECK(r.swingTDiffMax == 0, "swing clocks drifted %d frames apart", r.swingTDiffMax);
    CHECK(r.airTDiffMax == 0, "jump clocks drifted %d frames apart", r.airTDiffMax);
    CHECK(r.airMismatchFrames <= 8, "jump layer disagreed on %d frames", r.airMismatchFrames);
    CHECK(r.swingMismatchFrames <= 8, "swing disagreed on %d frames", r.swingMismatchFrames);
    CHECK(r.sprintDiffMax <= 2 * SPRINT_RAMP, "sprint blend differed by %d", r.sprintDiffMax);
    CHECK(r.blendDiffMax <= 2 * 700, "walk blend differed by %d", r.blendDiffMax);
    CHECK(r.idleErrMax < 0.02f, "idle phase off by %.3f of a cycle", r.idleErrMax);
    CHECK(r.phaseErrMax < 0.08f, "gait phase off by %.3f of a stride", r.phaseErrMax);
    CHECK(r.yErrMaxCm <= 35, "a remote jump's height was %d cm off", r.yErrMaxCm);

    /* a worse radio: 3 frames of delay, jitter and 20% of the packets gone */
    r = run(3, 20, 2, LAT_FRAMES_COMP, N); report("3-frame link, 20% loss", &r);
    CHECK(r.swingStartLagMax <= 8, "lossy: a swing started %d frames late", r.swingStartLagMax);
    CHECK(r.swingTDiffMax <= 5, "lossy: swing clocks %d apart", r.swingTDiffMax);
    CHECK(r.airTDiffMax <= 5, "lossy: jump clocks %d apart", r.airTDiffMax);
    CHECK(r.idleErrMax < 0.06f, "lossy: idle %.3f off", r.idleErrMax);
    CHECK(r.phaseErrMax < 0.20f, "lossy: gait phase %.3f off", r.phaseErrMax);

    /* a bad one: 5 frames, 35% loss. Only "still the same animation, roughly the same moment" is promised */
    r = run(5, 35, 4, LAT_FRAMES_COMP, N); report("5-frame link, 35% loss", &r);
    CHECK(r.swings >= 4, "35%% loss: only %d swings paired", r.swings);
    CHECK(r.swingTDiffMax <= 10, "35%% loss: swing clocks %d apart", r.swingTDiffMax);
    CHECK(r.airTDiffMax <= 10, "35%% loss: jump clocks %d apart", r.airTDiffMax);

    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
