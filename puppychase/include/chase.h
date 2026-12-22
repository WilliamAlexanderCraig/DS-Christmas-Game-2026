#ifndef CHASE_H
#define CHASE_H

/* The puppy chase: three dogs bolt across the park, Alice rides after them on the motorbike.
   Ride up to one and press B to scoop it up; a caught dog trots along behind the bike. Catch all
   three and the chase is done.

   Plain C — no libnds, no libm — so the same file compiles on a PC. The world comes in through
   chaseBind(): a solid test and a ground-height query. */

#define CH_NPUP   3
#define CH_NHELP  3

typedef struct {
    float x, z, y;          /* position: y is the height of the feet */
    float vx, vz;           /* what it moved last step (the drawing turns the body to face it) */
    int   yaw;              /* held when it stops, so it does not snap to 0 */
    int   state;            /* 0 free, 1 caught (trots behind the bike) */
    int   kind;             /* 0 Luna (big), 1 Daisy, 2 Dougal */
    int   hop;              /* a small bob so a running dog does not look like a sliding box */
    int   caughtT;          /* 0,1,2: how far back it trots (the first one caught is closest) */
    float homeX, homeZ;     /* where it wanders back to */
} ChPup;

typedef struct {
    float x, z, y;
    int   yaw;
    int   mode;             /* 0 alongside, 1 peeling away, 2 gone */
    int   t;                /* frames in the current mode */
    float hx, hz;           /* the heading it peeled off along */
    int   slot;             /* 0,1,2: left, right, behind */
} ChHelper;

void chaseBind(int (*solid)(float x, float y, float z), float (*ground)(float x, float z, float fromY));
void chaseSetBounds(float x0, float x1, float z0, float z1);
void chaseInit(void);

/* One frame. (px,pz,py) is the rider, (fx,fz) the unit forward vector, riding: on the bike.
   The dogs only run from a rider — on foot you can walk right up to them. */
void chaseStep(float px, float pz, float py, float fx, float fz, int riding);

/* The nearest free dog within `reach` of (px,pz); -1 if none. chaseCatchNear also catches it. */
int  chaseNearPup(float px, float pz, float reach);
int  chaseCatchNear(float px, float pz, float reach);
int  chaseCaught(void);              /* how many are safe */
int  chaseDone(void);                /* all three */
int  chaseFrame(void);
ChPup    *chasePup(int i);
const ChHelper *chaseHelper(int i);

#endif
