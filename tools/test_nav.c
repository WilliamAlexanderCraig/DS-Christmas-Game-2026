/* host test for source/nav.c: gcc -O1 -Isource -Iinclude tools_test_nav.c source/nav.c && ./a.out */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nav.h"

static uint8_t ref[NAV_NX * NAV_NZ];            /* the test's own copy of which cells are blocked */
static int rnd(int n) { return rand() % n; }

static void block_cell(int x, int z) { navBlockRect(NAV_X0 + x * NAV_CELL + 1, NAV_Z0 + z * NAV_CELL + 1, NAV_X0 + (x + 1) * NAV_CELL - 1, NAV_Z0 + (z + 1) * NAV_CELL - 1); ref[z * NAV_NX + x] = 1; }

/* brute-force reference: Dijkstra with a linear scan, same 8-way rule with the diagonal corner check */
static int dijkstra(int sx, int sz, int gx, int gz) {
    static int dist[NAV_NX * NAV_NZ]; static uint8_t done[NAV_NX * NAV_NZ];
    for (int i = 0; i < NAV_NX * NAV_NZ; i++) { dist[i] = 1 << 30; done[i] = 0; }
    dist[sz * NAV_NX + sx] = 0;
    for (;;) {
        int best = -1, bd = 1 << 30;
        for (int i = 0; i < NAV_NX * NAV_NZ; i++) if (!done[i] && dist[i] < bd) { bd = dist[i]; best = i; }
        if (best < 0) return -1;
        if (best == gz * NAV_NX + gx) return bd;
        done[best] = 1;
        int cx = best % NAV_NX, cz = best / NAV_NX;
        for (int dz = -1; dz <= 1; dz++) for (int dx = -1; dx <= 1; dx++) {
            if (!dx && !dz) continue;
            int nx = cx + dx, nz = cz + dz;
            if (nx < 0 || nz < 0 || nx >= NAV_NX || nz >= NAV_NZ || ref[nz * NAV_NX + nx]) continue;
            int c = 10;
            if (dx && dz) { if (ref[cz * NAV_NX + nx] || ref[nz * NAV_NX + cx]) continue; c = 14; }
            if (bd + c < dist[nz * NAV_NX + nx]) dist[nz * NAV_NX + nx] = bd + c;
        }
    }
}

int main(void) {
    srand(12345);
    int fails = 0, searches = 0, found = 0, unreachable = 0, budgetMismatch = 0, invalid = 0, costWrong = 0, rectWrong = 0, losWrong = 0;
    for (int trial = 0; trial < 400; trial++) {
        navClear(); memset(ref, 0, sizeof(ref));
        int density = 5 + rnd(35);                                   /* percent of cells blocked, plus some walls */
        for (int z = 0; z < NAV_NZ; z++) for (int x = 0; x < NAV_NX; x++) if (rnd(100) < density) block_cell(x, z);
        for (int w = 0; w < rnd(6); w++) {                           /* long walls, to force detours */
            if (rnd(2)) { int z = rnd(NAV_NZ), x0 = rnd(NAV_NX / 2), l = 8 + rnd(NAV_NX / 2); for (int x = x0; x < x0 + l && x < NAV_NX; x++) block_cell(x, z); }
            else        { int x = rnd(NAV_NX), z0 = rnd(NAV_NZ / 2), l = 8 + rnd(NAV_NZ / 2); for (int z = z0; z < z0 + l && z < NAV_NZ; z++) block_cell(x, z); }
        }
        for (int q = 0; q < 6; q++) {
            int sx, sz, gx, gz;
            do { sx = rnd(NAV_NX); sz = rnd(NAV_NZ); } while (ref[sz * NAV_NX + sx]);
            do { gx = rnd(NAV_NX); gz = rnd(NAV_NZ); } while (ref[gz * NAV_NX + gx]);
            int want = dijkstra(sx, sz, gx, gz);
            int budgets[4] = { 1, 7, 64, 1000000 }, costs[4], res[4];
            for (int b = 0; b < 4; b++) {
                navStart(sx, sz, gx, gz);
                int r; do { r = navStep(budgets[b]); } while (r == 0);
                res[b] = r; costs[b] = r == 1 ? navPathCost() : -1;
            }
            searches++;
            for (int b = 1; b < 4; b++) if (res[b] != res[0] || costs[b] != costs[0]) budgetMismatch++;
            if (want < 0) { unreachable++; if (res[3] != 2) { fails++; printf("trial %d: A* found a path where none exists\n", trial); } continue; }
            if (res[3] != 1) { fails++; printf("trial %d: A* missed a path (ref cost %d)\n", trial, want); continue; }
            found++;
            if (costs[3] != want) { costWrong++; fails++; printf("trial %d: cost %d, optimal %d\n", trial, costs[3], want); }
            /* validity of the path itself */
            int n = navPathLen(), pc = 0, px_ = -1, pz_ = -1;
            for (int i = 0; i < n; i++) {
                int cx, cz; navPathCell(i, &cx, &cz);
                if (ref[cz * NAV_NX + cx]) { invalid++; }
                if (i == 0 && (cx != sx || cz != sz)) invalid++;
                if (i == n - 1 && (cx != gx || cz != gz)) invalid++;
                if (i > 0) {
                    int dx = cx - px_, dz = cz - pz_;
                    if (dx < -1 || dx > 1 || dz < -1 || dz > 1 || (!dx && !dz)) invalid++;
                    else if (dx && dz) { if (ref[pz_ * NAV_NX + cx] || ref[cz * NAV_NX + px_]) invalid++; pc += 14; } else pc += 10;
                }
                px_ = cx; pz_ = cz;
            }
            if (n < NAV_MAXPATH && pc != want) invalid++;
        }
        /* navBlockRect against a brute-force rectangle test, and navLos against its own definition */
        if (trial % 10 == 0) {
            navClear();
            int32_t x0 = NAV_X0 + rnd(NAV_NX * NAV_CELL), z0 = NAV_Z0 + rnd(NAV_NZ * NAV_CELL), x1 = x0 + rnd(1500), z1 = z0 + rnd(1500);
            navBlockRect(x0, z0, x1, z1);
            for (int z = 0; z < NAV_NZ; z++) for (int x = 0; x < NAV_NX; x++) {
                int32_t cx, cz; navCellCentre(x, z, &cx, &cz);
                int inside = cx > x0 && cx < x1 && cz > z0 && cz < z1;
                if (navBlockedAt(cx, cz) != inside) rectWrong++;
            }
            if (!navLos(x0 - 5000 < NAV_X0 ? NAV_X0 + 100 : x0 - 5000, z0, x0 - 4000 < NAV_X0 ? NAV_X0 + 200 : x0 - 4000, z0) && x0 - 4000 > NAV_X0 + 300 && x0 > NAV_X0 + 4500) losWrong++;
            if (x1 > x0 + 300 && z1 > z0 + 300 && navLos(x0 - 200, (z0 + z1) / 2, x1 + 200, (z0 + z1) / 2) && x0 > NAV_X0 + 300 && x1 < NAV_X0 + NAV_NX * NAV_CELL - 300) losWrong++;   /* a line straight through a blocked rectangle must not be "clear" */
        }
    }
    printf("searches %d: found %d, unreachable %d | cost-wrong %d, invalid-path %d, budget-mismatch %d, rect-wrong %d, los-wrong %d | FAILS %d\n",
           searches, found, unreachable, costWrong, invalid, budgetMismatch, rectWrong, losWrong, fails + invalid + budgetMismatch + rectWrong + losWrong);
    return (fails + invalid + budgetMismatch + rectWrong + losWrong) ? 1 : 0;
}
