/*---------------------------------------------------------------------------------
    GiftGame — a small, AI-friendly Nintendo DS game skeleton (libnds)

    Layout:
      TOP screen    : 32x24 text console (title art, story, big "card" text)
      BOTTOM screen : 32x24 text console (menu / touch UI / debug readout)

    Everything is drawn with ANSI escape sequences in iprintf(), which is the
    cheapest way to iterate: no image assets required, instant visual feedback.
    Graphics (sprites / bitmap BGs) can be added later — see docs/AI_DEV_GUIDE.md.

    Controls:  D-pad / A / B / START / touch screen
---------------------------------------------------------------------------------*/
#include <nds.h>
#include <stdio.h>
#include <string.h>

#define COLS 32
#define ROWS 24

/* ---- console handles ---------------------------------------------------------*/
static PrintConsole topCon;
static PrintConsole bottomCon;

/* ---- scenes ------------------------------------------------------------------*/
typedef enum { SCENE_TITLE = 0, SCENE_GAME, SCENE_ENDING } Scene;
static Scene scene = SCENE_TITLE;

static int frame = 0;        /* frames since boot (60 per second)                */
static int score = 0;        /* example game state                               */

/* ---- helpers -----------------------------------------------------------------*/

/* clear + reset cursor of a console */
static void conClear(PrintConsole *c) {
    consoleSelect(c);
    iprintf("\x1b[2J");
    iprintf("\x1b[0;0H");
}

/* move cursor to row/col (0-based) */
static void conAt(PrintConsole *c, int row, int col) {
    consoleSelect(c);
    iprintf("\x1b[%d;%dH", row, col);
}

/* print a horizontal rule */
static void conRule(PrintConsole *c, int row) {
    conAt(c, row, 0);
    iprintf("--------------------------------");
}

/* ---- title scene -------------------------------------------------------------*/
static void titleEnter(void) {
    conClear(&topCon);
    conAt(&topCon, 2, 0);
    iprintf("\x1b[36m        * * * * * * * * *\x1b[39m");
    conAt(&topCon, 4, 0);
    iprintf("\x1b[33;1m      C H R I S T M A S\x1b[39m");
    conAt(&topCon, 6, 0);
    iprintf("\x1b[36m        * * * * * * * * *\x1b[39m");
    conAt(&topCon, 8, 0);
    iprintf("         2 0 2 6");
    conAt(&topCon, 11, 0);
    iprintf("   A little something made just");
    conAt(&topCon, 13, 0);
    iprintf("        for one person.");

    conClear(&bottomCon);
    conAt(&bottomCon, 2, 0);
    iprintf("  \x1b[32mPRESS START\x1b[39m  (or tap here)");
    conRule(&bottomCon, 4);
    conAt(&bottomCon, 6, 0);
    iprintf(" D-PAD  move        A  confirm");
    conAt(&bottomCon, 8, 0);
    iprintf(" START  begin       B  back");
}

static void titleUpdate(u32 down, touchPosition *touch) {
    /* a marker that slides left-right; clear the cell it just left */
    static int markerCol = -1;
    int col = 11 + (frame / 6) % 10;
    if (col != markerCol) {
        if (markerCol >= 0) {
            conAt(&topCon, 14, markerCol);
            iprintf(" ");
        }
        conAt(&topCon, 14, col);
        iprintf("\x1b[33m>\x1b[39m");
        markerCol = col;
    }

    if ((down & KEY_START) || (down & KEY_A) || (touch->px && touch->py))
        scene = SCENE_GAME;
}

/* ---- game scene --------------------------------------------------------------*/
static void gameEnter(void) {
    conClear(&topCon);
    conAt(&topCon, 1, 0);
    iprintf(" \x1b[35mPLAY\x1b[39m");
    conRule(&topCon, 2);
    conAt(&topCon, 4, 0);
    iprintf("  Tap the bottom screen, or");
    conAt(&topCon, 6, 0);
    iprintf("  press A to earn a point.");
    conAt(&topCon, 9, 0);
    iprintf("  (replace this with your");
    conAt(&topCon, 11, 0);
    iprintf("   actual game logic)");

    conClear(&bottomCon);
    conAt(&bottomCon, 1, 0);
    iprintf("  SCORE: %d", score);
    conRule(&bottomCon, 3);
    conAt(&bottomCon, 22, 0);
    iprintf("  B = back to title");
}

static void gameUpdate(u32 down, u32 held, touchPosition *touch) {
    /* Touch is sampled every frame, so "touching" must be turned into a
       one-shot event: hold your finger down and you get ONE point, not 60/s. */
    static bool wasTouching = false;
    bool touching = (held & KEY_TOUCH) && (touch->px > 0 || touch->py > 0);
    bool tapped = touching && !wasTouching;
    wasTouching = touching;

    if (tapped || (down & KEY_A)) score++;

    if (down & KEY_B) {
        scene = SCENE_TITLE;
        return;
    }

    conAt(&bottomCon, 1, 0);
    iprintf("  SCORE: %d  ", score);

    /* touch read-out on the bottom screen, handy while developing */
    conAt(&bottomCon, 5, 0);
    iprintf("  touch %3d,%3d   ", touch->px, touch->py);
    conAt(&bottomCon, 7, 0);
    iprintf("  raw   %04X,%04X ", touch->rawx, touch->rawy);
    conAt(&bottomCon, 9, 0);
    iprintf("  frame %6d   ", frame);

    /* a tiny "meter" drawn with characters — replace with real graphics */
    conAt(&bottomCon, 13, 0);
    iprintf("  [");
    for (int i = 0; i < 20; i++)
        iprintf(i < score % 21 ? "#" : "-");
    iprintf("]");

    if (score >= 10) scene = SCENE_ENDING;
}

/* ---- ending scene ------------------------------------------------------------*/
static void endingEnter(void) {
    conClear(&topCon);
    conAt(&topCon, 6, 0);
    iprintf("\x1b[33;1m        YOU DID IT!\x1b[39m");
    conAt(&topCon, 9, 0);
    iprintf("       score: %d", score);
    conAt(&topCon, 13, 0);
    iprintf("        thank you for playing");

    conClear(&bottomCon);
    conAt(&bottomCon, 4, 0);
    iprintf("   A = play again");
    conAt(&bottomCon, 6, 0);
    iprintf("   B = title screen");
}

static void endingUpdate(u32 down, touchPosition *touch) {
    (void)touch;
    if (down & KEY_A) {
        score = 0;
        scene = SCENE_GAME;
        gameEnter();
    } else if (down & KEY_B) {
        scene = SCENE_TITLE;
        titleEnter();
    }
}

/* ---- main --------------------------------------------------------------------*/
int main(void) {
    /* both engines in plain tile mode; one VRAM bank each for the consoles */
    videoSetMode(MODE_0_2D);
    videoSetModeSub(MODE_0_2D);
    vramSetBankA(VRAM_A_MAIN_BG);
    vramSetBankC(VRAM_C_SUB_BG);

    /* bg 3, 4bpp text, 256x256 tiles, 31 tile base, 0 map base */
    consoleInit(&topCon, 3, BgType_Text4bpp, BgSize_T_256x256, 31, 0, true, true);
    consoleInit(&bottomCon, 3, BgType_Text4bpp, BgSize_T_256x256, 31, 0, false, true);

    /* hide the hardware cursor */
    conAt(&topCon, 23, 31);
    conAt(&bottomCon, 23, 31);

    titleEnter();

    touchPosition touch = {0};

    while (pmMainLoop()) {
        swiWaitForVBlank();

        scanKeys();
        u32 held = keysHeld();
        u32 down = keysDown();   /* only keys that went down this frame */

        touchRead(&touch);
        if (!(held & KEY_TOUCH)) {
            touch.px = 0;
            touch.py = 0;
        }

        switch (scene) {
        case SCENE_TITLE:  titleUpdate(down, &touch);  break;
        case SCENE_GAME:   gameUpdate(down, held, &touch); break;
        case SCENE_ENDING: endingUpdate(down, &touch); break;
        }

        /* scene transitions: enter() runs once, after the update that changed it */
        static Scene drawnScene = (Scene)-1;
        if (drawnScene != scene) {
            drawnScene = scene;
            switch (scene) {
            case SCENE_TITLE:  titleEnter();  break;
            case SCENE_GAME:   gameEnter();   break;
            case SCENE_ENDING: endingEnter(); break;
            }
        }

        frame++;
    }

    return 0;
}
