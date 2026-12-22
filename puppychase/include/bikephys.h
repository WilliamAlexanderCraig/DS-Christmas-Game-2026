#ifndef BIKEPHYS_H
#define BIKEPHYS_H
/* The motorbike's speed, boost and wheelie, as plain C with no DS headers so tools/test_bike.c can run it on a PC and check the
   numbers (how fast the boost eases in, how slowly it eases out, the wheelie's limits).  One call per game frame. */

#define BIKE_SPEED    0.115f  /* units per frame at full throttle: 6.9 u/s = 2.3x the sprint, 3.8x the walk */
#define BIKE_ACCEL    0.0030f /* ~0.6 s to full speed */
#define BIKE_BRAKE    0.0070f
#define BIKE_COAST    0.0010f /* friction with the throttle released */

/* Boost: X while riding. A level 0..1 (`boost`) rises FAST while the boost is on and falls SLOWLY after it, and the top speed follows it:
   speed cap = BIKE_SPEED * (1 + BIKE_BOOST_EXTRA * level). The thrust is extra acceleration that also scales with the level, so the bike
   really does follow the envelope (and a boost works with the throttle released). */
#define BIKE_BOOST_FRAMES 72      /* how long the boost burns: 1.2 s */
#define BIKE_BOOST_COOL   150     /* after it ends, X does nothing for this long: 2.5 s */
#define BIKE_BOOST_EXTRA  0.75f   /* +75% top speed: 0.115 -> 0.201 units/frame (12 u/s) */
#define BIKE_BOOST_IN     0.32f   /* each burning frame the level closes this fraction of its gap to 1: 90% in 6 frames (0.1 s) */
#define BIKE_BOOST_OUT    0.022f  /* each frame after, the level loses this fraction of itself ... */
#define BIKE_BOOST_OUT_K  0.0008f /* ... plus this much: the tail fades to nothing in about 2.5 s */
#define BIKE_BOOST_THRUST 0.030f  /* extra acceleration at level 1 */

/* Wheelie: Y held while riding and moving. The front wheel lifts about the rear axle: nose up to WHEELIE_MAX (DS angle units,
   32768 = 360 deg: 3400 = 37 deg), a little slower to rise than to drop. */
#define BIKE_WHEELIE_MAX   3400
#define BIKE_WHEELIE_UP    0.10f  /* closes this fraction of the gap each frame while held: ~60% in 9 frames */
#define BIKE_WHEELIE_DOWN  0.16f
#define BIKE_WHEELIE_MIN_SPEED 0.035f   /* below this the front wheel cannot be lifted (and it settles back if you slow) */

typedef struct {
    float spd;          /* units per frame along the heading, >= 0 */
    float boost;        /* the boost level 0..1 */
    int   boostT;       /* frames of boost left (0 = not boosting) */
    int   boostCool;    /* frames until X works again */
    int   pitch;        /* nose-up angle, DS units, 0..BIKE_WHEELIE_MAX */
} BikePhys;

static inline void bikeReset(BikePhys *b) { b->spd = 0.0f; b->boost = 0.0f; b->boostT = 0; b->boostCool = 0; b->pitch = 0; }

/* getting on or off, or falling: the bike stops dead and the boost ends, but the cooldown carries on (no reset by hopping off and on) */
static inline void bikeStop(BikePhys *b) { b->spd = 0.0f; b->boost = 0.0f; b->boostT = 0; b->pitch = 0; }

/* returns 1 if a boost began */
static inline int bikeBoostStart(BikePhys *b) {
    if (b->boostT > 0 || b->boostCool > 0) return 0;
    b->boostT = BIKE_BOOST_FRAMES;
    return 1;
}

static inline void bikeStep(BikePhys *b, int throttle, int brake, int wheelieHeld, int grounded) {
    /* the boost level */
    const int burning = b->boostT > 0;
    if (burning) {
        b->boost += (1.0f - b->boost) * BIKE_BOOST_IN;
        if (--b->boostT == 0) b->boostCool = BIKE_BOOST_COOL;
    } else {
        b->boost -= b->boost * BIKE_BOOST_OUT + (b->boost > 0.0f ? BIKE_BOOST_OUT_K : 0.0f);
        if (b->boost < 0.0f) b->boost = 0.0f;
        if (b->boostCool > 0) b->boostCool--;
    }
    /* speed */
    const float vmax = BIKE_SPEED * (1.0f + BIKE_BOOST_EXTRA * b->boost);
    if (brake)                           { b->spd -= BIKE_BRAKE; if (b->spd < 0.0f) b->spd = 0.0f; }
    else if (throttle || burning)        { b->spd += BIKE_ACCEL + BIKE_BOOST_THRUST * b->boost; }
    else                                 { b->spd -= BIKE_COAST; if (b->spd < 0.0f) b->spd = 0.0f; }
    if (b->spd > vmax) b->spd = vmax;
    /* the wheelie */
    const int target = (wheelieHeld && grounded && b->spd > BIKE_WHEELIE_MIN_SPEED) ? BIKE_WHEELIE_MAX : 0;
    if (target > b->pitch) b->pitch += (int)((float)(target - b->pitch) * BIKE_WHEELIE_UP) + 1;
    else                   b->pitch -= (int)((float)(b->pitch - target) * BIKE_WHEELIE_DOWN) + 1;
    if (b->pitch < 0) b->pitch = 0;
    if (b->pitch > BIKE_WHEELIE_MAX) b->pitch = BIKE_WHEELIE_MAX;
}
#endif
