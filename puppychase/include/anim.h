/* anim.h - the character animation STATE MACHINE, with no libnds and no skeleton in it.
 *
 * One Anim describes everything that decides which clips play and how they are weighted: the gait phases and the
 * walk/sprint blends, the take-off / air / landing layer, the idle phase and the swing (attack or throw) timer.
 *
 * The local player steps it from real input (animSprint, animGait, animStep). A REMOTE player steps the very same
 * struct with the very same functions, but is fed what the other console sent (animRemote*), so both screens run the
 * same clips at the same moment instead of the far one guessing "walking or idle". Being plain C it is also tested
 * on the PC (tools/test_anim.c) against a simulated radio with loss, latency and reordering.
 */
#ifndef ANIM_H
#define ANIM_H

enum { AIR_NONE, AIR_START, AIR_LOOP, AIR_LAND };

#define JUMP_START_FRAMES  16      /* Jump_Start plays once over this many game frames  */
#define JUMP_LAND_FRAMES   30      /* Jump_Land plays once, its tail faded into walking */
#define THROW_FRAMES       40      /* a whole swing / throw, game frames */
#define THROW_RELEASE_FRAME 15     /* the frame the blow lands / the crate leaves the hand */
#define THROW_RAMP          5      /* ease the offset in */
#define SPRINT_RAMP       410      /* sprintBlend per frame (4096 = fully running) */
#define RUN_PHASE_LINK  (0.500f - 0.346f)   /* the run clip's foot lands this much later than the walk's (gait.h) */

typedef struct {
    float walkPh, runPh;            /* gait cycles 0..1, driven by distance covered */
    float idlePh, airLoopPh;        /* time-driven cycles 0..1 */
    int   walkBlend;                /* 0 idle .. 4096 moving */
    int   sprintBlend, sprintDir;   /* 0 walking .. 4096 running; +1 while sprint is wanted */
    int   airState, airT, airBlend; /* the jump layer */
    int   throwing, throwT;         /* the swing: throwT counts frames since it began (0 = just started) */
    int   moved;                    /* the body moved last frame (what eases walkBlend): sent so the far side agrees */
    float tgtIdle, idleStepSeen; int haveTgt;
    float tgtPh, phRate;            /* REMOTE: the sender's gait phase, kept advancing between packets (and its per-frame rate) */
} Anim;

/* results of animStep(), as bits */
enum {
    ANIM_FREEZE  = 1,               /* a clip was switched discretely: snapshot the pose and dissolve from it */
    ANIM_RELEASE = 2,               /* the swing reached THROW_RELEASE_FRAME this frame */
    ANIM_SWING_END = 4              /* the swing finished this frame */
};

void animReset(Anim *a);

/* LOCAL, in the order the player code runs them each frame */
void animSprint(Anim *a, int wanted);                                           /* before moving: speed uses sprintBlend */
void animGait(Anim *a, float dist, int moving, float walkStride, float runStride);   /* after moving */
int  animStep(Anim *a, int jumpedNow, int airNow, float idleStep, float airLoopStep);
void animStartSwing(Anim *a);

/* shared by local and remote: the jump layer's clocks and weight, and the swing clock */
void animAirTick(Anim *a);
int  animSwingTick(Anim *a);

/* REMOTE: apply what a packet said, `lat` frames of transit already elapsed, then step once per frame.
   (air: 0..3; airT, swingT1: as sent: swingT1 = 0 for none, else frames since the swing began + 1.) */
void animRemoteApply(Anim *a, int moving, int sprint, int air, int airT, int swingT1, int lat, float walkEquivalentPh, int idle64);
void animRemoteFrame(Anim *a, float dist, int moving, int sprint,
                     float walkStride, float runStride, float idleStep, float airLoopStep);

/* the single number a remote needs for the gait: the WALK-equivalent phase of whichever gait is showing */
float animGaitPhase(const Anim *a);

#endif
