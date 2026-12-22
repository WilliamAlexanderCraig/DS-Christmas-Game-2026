/* anim.c - see anim.h. No libnds, no skeleton: plain C so the PC can test it. */
#include <string.h>
#include "anim.h"

static float wrap01(float v) { v -= (float)(int)v; return v < 0.0f ? v + 1.0f : v; }
static float wrapErr(float e) { while (e > 0.5f) e -= 1.0f; while (e < -0.5f) e += 1.0f; return e; }

void animReset(Anim *a) { memset(a, 0, sizeof(*a)); a->sprintDir = -1; }

/* ---- local ------------------------------------------------------------------------------------------- */
void animSprint(Anim *a, int wanted) {
    a->sprintDir = wanted ? 1 : -1;
    a->sprintBlend += a->sprintDir * SPRINT_RAMP;
    if (a->sprintBlend > 4096) a->sprintBlend = 4096;
    if (a->sprintBlend < 0) a->sprintBlend = 0;
}

/* walk cycle driven by ground actually covered; `moving` eases the walk blend */
void animGait(Anim *a, float dist, int moving, float walkStride, float runStride) {
    a->walkPh += dist / walkStride;
    a->runPh  += dist / runStride;
    /* while the two gaits are being cross-faded their legs must be in the same part of the stride, or the blend
       smears them: the gait we are leaving leads, the other follows */
    if (a->sprintBlend > 0 && a->sprintBlend < 4096) {
        if (a->sprintDir > 0) a->runPh = a->walkPh + RUN_PHASE_LINK;
        else                  a->walkPh = a->runPh - RUN_PHASE_LINK;
    }
    a->walkPh = wrap01(a->walkPh);
    a->runPh  = wrap01(a->runPh);
    a->moved = moving;
    a->walkBlend += moving ? 700 : -420;
    if (a->walkBlend > 4096) a->walkBlend = 4096;
    if (a->walkBlend < 0) a->walkBlend = 0;
}

void animStartSwing(Anim *a) { a->throwing = 1; a->throwT = 0; }

/* the jump layer: take-off plays once then becomes the air loop; landing plays once then ends; the layer's weight eases */
void animAirTick(Anim *a) {
    switch (a->airState) {
    case AIR_START:
        if (++a->airT >= JUMP_START_FRAMES) { a->airState = AIR_LOOP; a->airT = 0; a->airLoopPh = 0.0f; }
        break;
    case AIR_LAND:
        a->airT++;
        if (a->airT >= JUMP_LAND_FRAMES) { a->airState = AIR_NONE; a->airT = 0; }
        break;
    default: break;
    }
    if (a->airState == AIR_LAND) {
        /* hold the landing crouch, then fade it out into idle/walk. Running on: start the fade almost at once */
        float fr = (float)a->airT / (float)JUMP_LAND_FRAMES;
        float hold = (a->walkBlend > 2048) ? 0.12f : 0.35f;
        a->airBlend = (fr < hold) ? 4096 : (int)(4096.0f * (1.0f - (fr - hold) / (1.0f - hold)));
        if (a->airBlend < 0) a->airBlend = 0;
    } else if (a->airState == AIR_NONE) {
        a->airBlend -= 1024; if (a->airBlend < 0) a->airBlend = 0;
    } else {
        a->airBlend += 1024; if (a->airBlend > 4096) a->airBlend = 4096;
    }
}

/* the swing clock; returns ANIM_RELEASE / ANIM_SWING_END bits */
int animSwingTick(Anim *a) {
    int r = 0;
    if (!a->throwing) return 0;
    a->throwT++;
    if (a->throwT == THROW_RELEASE_FRAME) r |= ANIM_RELEASE;
    if (a->throwT >= THROW_FRAMES) { a->throwing = 0; a->throwT = 0; r |= ANIM_SWING_END; }
    return r;
}

int animStep(Anim *a, int jumpedNow, int airNow, float idleStep, float airLoopStep) {
    int r = 0;
    if (jumpedNow) {
        /* (re)start the take-off. For a double jump the pose is still the air loop, so the caller freezes it and
           dissolves into the new take-off instead of snapping */
        r |= ANIM_FREEZE;
        a->airState = AIR_START; a->airT = 0;
    } else if (airNow && (a->airState == AIR_NONE || a->airState == AIR_LAND)) {
        /* walked off a ledge (or fell out of a landing): straight to the air loop */
        if (a->airState == AIR_LAND) r |= ANIM_FREEZE;
        a->airState = AIR_LOOP; a->airT = 0; a->airLoopPh = 0.0f;
    } else if (!airNow && (a->airState == AIR_START || a->airState == AIR_LOOP)) {
        r |= ANIM_FREEZE;
        a->airState = AIR_LAND; a->airT = 0;
    }
    {   /* the take-off ending is also a discrete switch (a different clip) */
        int was = a->airState;
        animAirTick(a);
        if (was == AIR_START && a->airState == AIR_LOOP) r |= ANIM_FREEZE;
    }
    a->idlePh = wrap01(a->idlePh + idleStep);
    a->airLoopPh = wrap01(a->airLoopPh + airLoopStep);
    r |= animSwingTick(a);
    return r;
}

float animGaitPhase(const Anim *a) {
    return a->sprintBlend > 2048 ? wrap01(a->runPh - RUN_PHASE_LINK) : a->walkPh;
}

/* ---- remote ------------------------------------------------------------------------------------------ */
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* A packet arrived. The sender's state is authoritative: take its jump layer and swing as they were `lat` frames ago
   (so now = then + lat). This runs BEFORE this frame's tick, which adds the last frame, hence the - 1 below. A timer that is already within 3 frames of ours is left alone, so a steady stream does not
   make the animation stutter; a bigger gap (a new swing, a lost packet) snaps. */
void animRemoteApply(Anim *a, int moving, int sprint, int air, int airT, int swingT1, int lat, float walkEquivalentPh, int idle64) {
    (void)moving; (void)sprint;
    /* the gait and idle targets: where the sender's cycles were `lat` frames ago, so now = then + lat * rate */
    a->tgtPh = wrap01(walkEquivalentPh + (float)lat * a->phRate);
    a->tgtIdle = (float)idle64 / 64.0f + (float)lat * a->idleStepSeen;
    a->haveTgt = 1;
    /* we may simply be a frame or two AHEAD (our timer already rolled over): do not flip back */
    int ahead = (air == AIR_START && a->airState == AIR_LOOP && airT >= JUMP_START_FRAMES - 4) ||
                (air == AIR_LAND  && a->airState == AIR_NONE && airT >= JUMP_LAND_FRAMES - 5);
    if (air != a->airState && !ahead) {
        a->airState = air;
        a->airT = (air == AIR_NONE || air == AIR_LOOP) ? 0
                : clampi(airT + lat - 1, 0, air == AIR_START ? JUMP_START_FRAMES - 1 : JUMP_LAND_FRAMES - 1);
        if (air == AIR_LOOP) a->airLoopPh = 0.0f;
    } else if (ahead) {
        /* nothing */
    } else if (air == AIR_START || air == AIR_LAND) {
        int want = airT + lat - 1, d = want - a->airT;
        if (d > 3 || d < -3) a->airT = clampi(want, 0, air == AIR_START ? JUMP_START_FRAMES - 1 : JUMP_LAND_FRAMES - 1);
    }
    if (swingT1 > 0) {
        int want = (swingT1 - 1) + lat - 1, d = want - a->throwT;
        if (!a->throwing) { if (want < THROW_FRAMES - 1) { a->throwing = 1; a->throwT = want < 0 ? 0 : want; } }   /* (not for one that has just ended here) */
        else if (d > 3 || d < -3) a->throwT = clampi(want, 0, THROW_FRAMES - 1);
    }
    /* swingT1 == 0: the sender's swing is over; ours finishes by itself within a few frames */
}

/* one frame of a remote player. `dist` is how far its DRAWN body moved this frame (so its feet follow what is on screen);
   the targets from the last packet keep advancing at the same pace, and the feet are nudged toward them. */
void animRemoteFrame(Anim *a, float dist, int moving, int sprint,
                     float walkStride, float runStride, float idleStep, float airLoopStep) {
    animSprint(a, sprint);
    animGait(a, dist, moving, walkStride, runStride);
    a->idleStepSeen = idleStep;
    if (a->haveTgt) {
        float rate = dist / (a->sprintBlend > 2048 ? runStride : walkStride);       /* phase advance this frame */
        a->phRate += (rate - a->phRate) * 0.1f;
        a->tgtPh = wrap01(a->tgtPh + rate);
        if (moving) {                                  /* the feet follow the ground; the sender's phase only nudges them */
            int running = a->sprintBlend > 2048;
            float *cur = running ? &a->runPh : &a->walkPh;
            float tgt = running ? a->tgtPh + RUN_PHASE_LINK : a->tgtPh;
            *cur = wrap01(*cur + wrapErr(tgt - *cur) * 0.25f);
            if (running) a->walkPh = wrap01(a->runPh - RUN_PHASE_LINK); else a->runPh = wrap01(a->walkPh + RUN_PHASE_LINK);
        }
    }
    animAirTick(a);
    a->idlePh = wrap01(a->idlePh + idleStep);
    a->airLoopPh = wrap01(a->airLoopPh + airLoopStep);
    if (a->haveTgt) {
        a->tgtIdle = wrap01(a->tgtIdle + idleStep);
        float err = wrapErr(a->tgtIdle - a->idlePh);
        a->idlePh = wrap01(a->idlePh + (err > 0.06f || err < -0.06f ? err : err * 0.2f));
    }
    animSwingTick(a);
}
