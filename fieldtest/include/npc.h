#ifndef NPC_H
#define NPC_H
#include <nds.h>
#include "npc_data.h"

/* The talking NPC: a second skinned character, baked offline (tools/bake_npc.py) from a
   different rig, with a real DS texture (her face is painted into it). 600 triangles. */

/* Same height as the player: the player's idle is 1.750 tall in game units; she is
   NPC_HEIGHT (1.730, hair bun included) in model units. */
#define NPC_SCALE (1.750f / NPC_HEIGHT)

void npcInit(void);                 /* upload the texture (call once, after glInit) */

/* Draw her at the current matrix origin, feet on y = 0, facing local +Z (the same
   convention as the player, so glRotateYi(8192 - yaw) turns her to face `yaw`).
   `tick` is the game frame counter; the idle loop is time-driven. */
void npcDraw(int tick);

#endif
