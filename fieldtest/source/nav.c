/* see include/nav.h */
#include "nav.h"
#include <string.h>

#define NN (NAV_NX * NAV_NZ)
#define HEAP_MAX 6000

static uint8_t  blocked[NN];
static uint16_t gcost[NN], parent[NN];
static uint16_t seenGen[NN], closedGen[NN];       /* "valid in this search" stamps: no clearing between searches */
static uint16_t gen;
static uint16_t heapN[HEAP_MAX], heapF[HEAP_MAX];
static int heapSize;
static int goalX, goalZ, goalIdx, startIdx;
static int searching, expanded;
static uint16_t path[NAV_MAXPATH];
static int pathLen, pathCost;

void navClear(void) { memset(blocked, 0, sizeof(blocked)); }

static int32_t floordiv(int32_t a, int32_t b) { int32_t q = a / b; return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q; }

void navBlockRect(int32_t minx, int32_t minz, int32_t maxx, int32_t maxz) {
    /* centre of cell i = X0 + CELL/2 + i*CELL; need minx < centre < maxx */
    int ix0 = (int)floordiv(minx - NAV_X0 - NAV_CELL / 2, NAV_CELL) + 1;
    int ix1 = (int)floordiv(maxx - NAV_X0 - NAV_CELL / 2 - 1, NAV_CELL);
    int iz0 = (int)floordiv(minz - NAV_Z0 - NAV_CELL / 2, NAV_CELL) + 1;
    int iz1 = (int)floordiv(maxz - NAV_Z0 - NAV_CELL / 2 - 1, NAV_CELL);
    if (ix0 < 0) ix0 = 0;
    if (iz0 < 0) iz0 = 0;
    if (ix1 > NAV_NX - 1) ix1 = NAV_NX - 1;
    if (iz1 > NAV_NZ - 1) iz1 = NAV_NZ - 1;
    for (int z = iz0; z <= iz1; z++)
        for (int x = ix0; x <= ix1; x++) blocked[z * NAV_NX + x] = 1;
}

int navCellOf(int32_t x, int32_t z, int *cx, int *cz) {
    int ix = (int)floordiv(x - NAV_X0, NAV_CELL), iz = (int)floordiv(z - NAV_Z0, NAV_CELL), in = 1;
    if (ix < 0) { ix = 0; in = 0; } else if (ix >= NAV_NX) { ix = NAV_NX - 1; in = 0; }
    if (iz < 0) { iz = 0; in = 0; } else if (iz >= NAV_NZ) { iz = NAV_NZ - 1; in = 0; }
    *cx = ix; *cz = iz;
    return in;
}
void navCellCentre(int cx, int cz, int32_t *x, int32_t *z) {
    *x = NAV_X0 + NAV_CELL / 2 + cx * NAV_CELL;
    *z = NAV_Z0 + NAV_CELL / 2 + cz * NAV_CELL;
}
int navBlockedAt(int32_t x, int32_t z) {
    int cx, cz;
    if (!navCellOf(x, z, &cx, &cz)) return 1;
    return blocked[cz * NAV_NX + cx];
}

int navNearestFree(int32_t x, int32_t z, int maxr, int *ocx, int *ocz) {
    int cx, cz;
    navCellOf(x, z, &cx, &cz);
    int64_t best = -1; int bx = 0, bz = 0;
    for (int r = 0; r <= maxr; r++) {
        for (int dz = -r; dz <= r; dz++)
            for (int dx = -r; dx <= r; dx++) {
                if ((dx < 0 ? -dx : dx) != r && (dz < 0 ? -dz : dz) != r) continue;       /* only the ring */
                int ix = cx + dx, iz = cz + dz;
                if (ix < 0 || iz < 0 || ix >= NAV_NX || iz >= NAV_NZ || blocked[iz * NAV_NX + ix]) continue;
                int32_t px, pz; navCellCentre(ix, iz, &px, &pz);
                int64_t d = (int64_t)(px - x) * (px - x) + (int64_t)(pz - z) * (pz - z);
                if (best < 0 || d < best) { best = d; bx = ix; bz = iz; }
            }
        if (best >= 0) break;
    }
    if (best < 0) return 0;
    *ocx = bx; *ocz = bz;
    return 1;
}

int navLos(int32_t x0, int32_t z0, int32_t x1, int32_t z1) {
    int32_t dx = x1 - x0, dz = z1 - z0;
    int32_t ax = dx < 0 ? -dx : dx, az = dz < 0 ? -dz : dz;
    int32_t m = ax > az ? ax : az;
    int steps = (int)(m / 32) + 1;                    /* a sample every 1/8 unit: finer than a cell */
    for (int i = 0; i <= steps; i++) {
        int32_t x = x0 + (int32_t)((int64_t)dx * i / steps), z = z0 + (int32_t)((int64_t)dz * i / steps);
        if (navBlockedAt(x, z)) return 0;
    }
    return 1;
}

/* ---- binary min-heap on f ------------------------------------------------------------------------- */
static void hpush(uint16_t n, uint16_t f) {
    if (heapSize >= HEAP_MAX) return;                 /* full: drop it (the search degrades, it never overruns) */
    int i = heapSize++;
    while (i > 0) {
        int p = (i - 1) >> 1;
        if (heapF[p] <= f) break;
        heapN[i] = heapN[p]; heapF[i] = heapF[p]; i = p;
    }
    heapN[i] = n; heapF[i] = f;
}
static uint16_t hpop(void) {
    uint16_t top = heapN[0];
    heapSize--;
    if (heapSize > 0) {
        uint16_t n = heapN[heapSize], f = heapF[heapSize];
        int i = 0;
        for (;;) {
            int c = 2 * i + 1;
            if (c >= heapSize) break;
            if (c + 1 < heapSize && heapF[c + 1] < heapF[c]) c++;
            if (heapF[c] >= f) break;
            heapN[i] = heapN[c]; heapF[i] = heapF[c]; i = c;
        }
        heapN[i] = n; heapF[i] = f;
    }
    return top;
}

static int heur(int x, int z) {                        /* octile distance to the goal, in the same 10/14 units */
    int dx = x - goalX, dz = z - goalZ;
    if (dx < 0) dx = -dx;
    if (dz < 0) dz = -dz;
    return 10 * (dx + dz) - 6 * (dx < dz ? dx : dz);
}

void navStart(int scx, int scz, int gcx, int gcz) {
    if (++gen == 0) { memset(seenGen, 0, sizeof(seenGen)); memset(closedGen, 0, sizeof(closedGen)); gen = 1; }
    heapSize = 0; expanded = 0; pathLen = 0; pathCost = 0;
    goalX = gcx; goalZ = gcz; goalIdx = gcz * NAV_NX + gcx; startIdx = scz * NAV_NX + scx;
    seenGen[startIdx] = gen; gcost[startIdx] = 0; parent[startIdx] = (uint16_t)startIdx;
    hpush((uint16_t)startIdx, (uint16_t)heur(scx, scz));
    searching = 1;
}

static const int8_t DX[8] = { 1, -1, 0, 0, 1, 1, -1, -1 }, DZ[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };

int navStep(int budget) {
    if (!searching) return pathLen ? 1 : 2;
    while (budget-- > 0) {
        if (heapSize == 0) { searching = 0; return 2; }
        uint16_t cur = hpop();
        if (closedGen[cur] == gen) continue;           /* a stale duplicate */
        closedGen[cur] = gen;
        expanded++;
        if (cur == goalIdx) {                          /* walk the parents back, then reverse */
            int n = 0; uint16_t c = cur; uint16_t tmp[NN > 1024 ? 1024 : NN];
            for (;;) { if (n < 1024) tmp[n++] = c; if (c == startIdx) break; c = parent[c]; }
            pathCost = gcost[cur];
            pathLen = n > NAV_MAXPATH ? NAV_MAXPATH : n;
            for (int i = 0; i < pathLen; i++) path[i] = tmp[n - 1 - i];
            searching = 0;
            return 1;
        }
        int cx = cur % NAV_NX, cz = cur / NAV_NX;
        for (int d = 0; d < 8; d++) {
            int nx = cx + DX[d], nz = cz + DZ[d];
            if (nx < 0 || nz < 0 || nx >= NAV_NX || nz >= NAV_NZ) continue;
            int ni = nz * NAV_NX + nx;
            if (blocked[ni] || closedGen[ni] == gen) continue;
            int step = 10;
            if (d >= 4) {                              /* diagonal: both orthogonal cells must be free */
                if (blocked[cz * NAV_NX + nx] || blocked[nz * NAV_NX + cx]) continue;
                step = 14;
            }
            int g = gcost[cur] + step;
            if (seenGen[ni] == gen && g >= gcost[ni]) continue;
            seenGen[ni] = gen; gcost[ni] = (uint16_t)g; parent[ni] = cur;
            hpush((uint16_t)ni, (uint16_t)(g + heur(nx, nz)));
        }
    }
    return 0;
}

int navPathLen(void) { return pathLen; }
void navPathCell(int i, int *cx, int *cz) { *cx = path[i] % NAV_NX; *cz = path[i] / NAV_NX; }
int navPathCost(void) { return pathCost; }
int navExpanded(void) { return expanded; }
