/*
 * tower_scene.inc -- 'the tower': a square stone room with a central
 * column and 14 floating slabs spiralling up to a summit 8 units high.
 * Included by main.c at file scope with #include "tower_scene.inc"
 * after buildArena, so it uses main.c's static helpers and globals.
 * Builds the room, a return portal, the slab coin pickups, and the
 * summit reward trigger. Not a header: no include guards.
 */
#include "tower_data.h"

static int towerSummitBox = -1, towerDone;

/* Build the tower room, slabs, gateway, decorations and return portal. */
static void buildTower(void)
{
    int n = 0;
    int i;

    boxes = boxesB;

    /* floor */
    addBox(&n, 0, 0, 2 * TOWER_HALF, 2 * TOWER_HALF, 0.0f, 0.5f, 78, 72, 90, 0);

    /* four walls, 0.6 thick and 11 high */
    addBox(&n, 0, -(TOWER_HALF + 0.3f), 2 * TOWER_HALF + 1.2f, 0.6f,
           11.0f, 11.0f, 58, 50, 72, 0);
    addBox(&n, 0, TOWER_HALF + 0.3f, 2 * TOWER_HALF + 1.2f, 0.6f,
           11.0f, 11.0f, 58, 50, 72, 0);
    addBox(&n, -(TOWER_HALF + 0.3f), 0, 0.6f, 2 * TOWER_HALF + 1.2f,
           11.0f, 11.0f, 58, 50, 72, 0);
    addBox(&n, TOWER_HALF + 0.3f, 0, 0.6f, 2 * TOWER_HALF + 1.2f,
           11.0f, 11.0f, 58, 50, 72, 0);

    /* central column */
    addBox(&n, 0, 0, 2.0f, 2.0f, 8.0f, 8.0f, 96, 86, 114, 0);

    /* the 14 floating slabs */
    for (i = 0; i < TOWER_NSLAB; i++) {
        int r = 140 + 8 * i;
        int g = 120 + 6 * i;
        int b = 100 + 10 * i;
        int k;

        if (i == TOWER_SUMMIT) {
            r = 230;
            g = 190;
            b = 80;
        }
        if (r > 255) r = 255;
        if (g > 255) g = 255;
        if (b > 255) b = 255;

        k = addBox(&n, towerSlab[i][0], towerSlab[i][1],
                   towerSlab[i][2], towerSlab[i][2],
                   towerSlab[i][3], TOWER_THICK, r, g, b, 0);
        if (i == TOWER_SUMMIT) towerSummitBox = k;
    }

    /* gateway home at the south wall */
    addBox(&n, -0.95f, 7.8f, 0.6f, 0.6f, 2.6f, 2.6f, 56, 76, 96, 0);
    addBox(&n, 0.95f, 7.8f, 0.6f, 0.6f, 2.6f, 2.6f, 56, 76, 96, 0);
    /* (no lintel: with the camera kept inside the wall it sat right at the eye and filled the bottom of the screen) */

    nbox = n;
    treeBase = n;
    treeCount = 0;
    xmasTree = -1;
    ndeco = 0;

    /* flames on the gate posts */
    addDeco(-0.95f, 7.8f, 0.34f, 0.34f, 3.0f, 0.4f, 120, 220, 255);
    addDeco(0.95f, 7.8f, 0.34f, 0.34f, 3.0f, 0.4f, 120, 220, 255);

    /* six wall torches on the side walls */
    for (i = 0; i < 3; i++) {
        float top = 3.4f + 3.0f * i;
        addDeco(-7.8f, 0.0f, 0.3f, 0.3f, top, 0.5f, 255, 170, 60);
        addDeco(7.8f, 0.0f, 0.3f, 0.3f, top, 0.5f, 255, 170, 60);
    }

    /* rune on the floor */
    addDeco(0.0f, 0.0f, 6.0f, 6.0f, 0.05f, 0.04f, 40, 60, 90);

    /* the way home */
    portals[0] = (Portal){ 0.0f, 7.8f, 0.70f, 0.45f, SC_MEADOW,
                           TOWER_GATE_X, TOWER_GATE_Z - 1.9f, 24576,
                           60, 180, 230, 1 };
    nportal = 1;

    boundsX0 = -7.6f;
    boundsX1 = 7.6f;
    boundsZ0 = -7.6f;
    boundsZ1 = 7.6f;
}

/* Entering the tower. towerDone is NOT reset: the summit reward is paid once per game (the coins on the slabs come back only if you
   have not taken them, see loadScene). */
static void towerEnter(void)
{
}

/* Spawn one resting coin on every slab except the summit. */
static void towerSpawnCoins(void)
{
    int i;

    for (i = 0; i < TOWER_NSLAB; i++) {
        if (i == TOWER_SUMMIT) continue;
        spawnCoin(towerSlab[i][0], towerSlab[i][3] + COIN_H,
                  towerSlab[i][1], 0, 0, 0, 1);
    }
}

/* Reward the player once for reaching the summit slab. */
static void towerUpdate(void)
{
    if (!towerDone && towerSummitBox >= 0 && standBox == towerSummitBox) {
        towerDone = 1;
        dropCoins(towerSlab[TOWER_SUMMIT][0],
                  towerSlab[TOWER_SUMMIT][3] + 1.2f,
                  towerSlab[TOWER_SUMMIT][1], 10);
        say("you made it to the top!", 150);
    }
}
