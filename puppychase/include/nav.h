#ifndef NAV_H
#define NAV_H
/* A walkability grid and an incremental A* over it, for the enemy.

   Plain C with fixed-point world coordinates (8.8: 256 = 1 unit) and no DS headers, so it also compiles and is
   tested on a PC (tools/test_nav.c). The DS has no FPU, so nothing here touches a float.

   The grid is NAV_NX x NAV_NZ cells of NAV_CELL (0.5 units). A cell is "blocked" if a body of the enemy's radius
   centred on the cell centre would touch a solid: the caller inflates every solid by that radius and calls
   navBlockRect(). Moves are 8-way; a diagonal step needs both orthogonal neighbours free, so a path never
   squeezes through the corner of a blocked cell. */
#include <stdint.h>

#define NAV_NX      64
#define NAV_NZ      74
#define NAV_CELL    128                       /* 0.5 units in 8.8 */
#define NAV_X0      (-26 * 256)               /* world x of the grid's west edge */
#define NAV_Z0      (-4736)                   /* -18.5 units */
#define NAV_MAXPATH 192

void navClear(void);
/* block every cell whose centre lies strictly inside the rectangle (world 8.8) */
void navBlockRect(int32_t minx, int32_t minz, int32_t maxx, int32_t maxz);
int  navBlockedAt(int32_t x, int32_t z);       /* world point -> 1 if its cell is blocked or off the grid */
int  navCellOf(int32_t x, int32_t z, int *cx, int *cz);     /* 0 if off the grid (clamps the outputs) */
void navCellCentre(int cx, int cz, int32_t *x, int32_t *z);
/* the free cell nearest to (x, z), searching up to `maxr` cells out; returns 0 if there is none */
int  navNearestFree(int32_t x, int32_t z, int maxr, int *cx, int *cz);
/* is the straight segment between two world points free of blocked cells? */
int  navLos(int32_t x0, int32_t z0, int32_t x1, int32_t z1);

/* A*: navStart() begins a search, navStep() expands up to `budget` cells and returns 0 (keep going), 1 (path found) or 2 (no path) */
void navStart(int scx, int scz, int gcx, int gcz);
int  navStep(int budget);
int  navPathLen(void);                         /* cells in the last path found, start first */
void navPathCell(int i, int *cx, int *cz);
int  navPathCost(void);                        /* 10 per straight step, 14 per diagonal */
int  navExpanded(void);                        /* cells expanded by the last search (for profiling) */

#endif
