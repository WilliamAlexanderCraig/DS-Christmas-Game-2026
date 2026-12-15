#ifndef GAIT_H
#define GAIT_H
/* Measured by tools/clip_gait.py on the pack's clips (re-run it if the clips change):
     Walking_A  right-foot contact phase 0.346
     Running_A  right-foot contact phase 0.500, stride 2.45 model units per cycle
   (walk stride is SKEL_STRIDE from the bake). */
#define RUN_STRIDE        2.45f
#define RUN_STRIDE_WORLD  (RUN_STRIDE * SKEL_SCALE)          /* the skeleton's (the enemy never runs, so it is the player's before PLAYER_K) */
#define PLAYER_RUN_STRIDE_WORLD (RUN_STRIDE_WORLD * PLAYER_STRIDE_K)
/* the run clip's right foot lands this much LATER in the cycle than the walk's: when cross-fading,
   runPhase = walkPhase + RUN_PHASE_OFF puts both legs in the same part of the stride */
#define RUN_PHASE_OFF     (0.500f - 0.346f)
#endif
