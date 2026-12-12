#!/usr/bin/env bash
# Clips (NAME:file:clip:frames:loop|once[:t0:t1]) are baked back to back into one frame
# array; the first (WALK) also drives stride measurement. t0/t1 trim a one-shot.
#
# RUN (Running_A, last so no existing frame index moves) is the sprint gait; its stride and contact phase
# are measured by tools/clip_gait.py and live in include/gait.h.
#
# THROW is the pack's right-handed overhand Throw, mirrored (+mirror) so the LEFT hand
# (which carries the crate) throws, with hips/legs frozen (+lock) because it is played as
# an upper-body OFFSET from THROWREF (its own first pose) on top of walk/idle/jump.
# Trimmed to 0.30 s: the first 0.3 s is slow wind-up that only adds input lag.
#
# The canonical character bake for the field test. ALWAYS use this instead of
# calling glb2ds.py by hand: forgetting --target-tris silently blows the DS
# polygon budget (the body vanishes), and the drop flags define the look.
#
#   --drop-meshes Hood,Cape        no hood, no cape
#   --drop-cells ...               atlas swatches are materials: 31 = yellow
#                                  tunic/trousers, 26 = belt trim, 10 = tan collar
#                                  (teal gloves/boots and all bone are kept)
#   --bone-legs                    thigh/shin shafts (the legs are only trousers in the
#                                  model; target is 1790 so the added shafts keep the total ~1900)
#   --fine-cells 17 --fine/--coarse  bone swatch gets a finer decimation grid so
#                                  thin ribs/leg bones survive; gloves/boots go chunkier
set -euo pipefail
cd /opt/data/nds-dev
set +u   # env.sh reads LD_LIBRARY_PATH, which may be unset: under -u the script used to exit here, silently
source scripts/env.sh >/dev/null 2>&1
set -u
K=assets/kaykit/KayKit_Skeletons_1.1_FREE
A=$K/Animations/gltf/Rig_Medium
OUT=${1:-projects/fieldtest}
# Default = the 600-triangle character (598: 540 decimated + 58 leg-shaft triangles). The per-mesh / per-swatch grid scales
# below were FITTED (random search against a per-part budget: skull 199, ribs 70, arms 64 each, legs 54 each, eyes 16, jaw 19,
# which suits a camera that looks down on the head). The original hi-res character (1,874 tris) is:
#   SKEL_TARGET=1790 SKEL_LEG_SIDES=8 SKEL_SWATCH= SKEL_MESH= bash scripts/bake_character.sh
TARGET=${SKEL_TARGET:-540}           # triangles before the leg shafts are added (see --bone-legs)
LEGSIDES=${SKEL_LEG_SIDES:-5}
BAKED=${BAKED_DIR:-/opt/data/nds-dev/projects/assets/baked}
FINE=${SKEL_FINE:-0.45}; COARSE=${SKEL_COARSE:-1.7}
SWATCH=${SKEL_SWATCH-17:1.08,27:0.80,30:0.64,7:0.50}; MESHSC=${SKEL_MESH-Head:1.00,Body:0.60,ArmLeft:0.80,ArmRight:0.80,LegLeft:0.86,LegRight:0.86,Jaw:1.00,Eyes:0.99}     # optional per-swatch / per-mesh grid scales, see glb2ds.py
python3 tools/glb2ds.py \
  --char $K/characters/gltf/Skeleton_Rogue.glb \
  --clip-spec "WALK:$A/Rig_Medium_MovementBasic.glb:Walking_A:18:loop" \
  --clip-spec "IDLE:$A/Rig_Medium_General.glb:Idle_A:12:loop" \
  --clip-spec "JUMPSTART:$A/Rig_Medium_MovementBasic.glb:Jump_Start:6:once:0.20:0.50" \
  --clip-spec "JUMPAIR:$A/Rig_Medium_MovementBasic.glb:Jump_Idle:8:loop" \
  --clip-spec "JUMPLAND:$A/Rig_Medium_MovementBasic.glb:Jump_Land:8:once" \
  --clip-spec "THROWREF:$A/Rig_Medium_General.glb:Throw:1:once+mirror+lock" \
  --clip-spec "THROW:$A/Rig_Medium_General.glb:Throw:26:once+mirror+lock:0.30:1.366" \
  --clip-spec "RUN:$A/Rig_Medium_MovementBasic.glb:Running_A:16:loop" \
  --target-tris $TARGET --bone-legs --leg-sides $LEGSIDES \
  --texture $K/texture/skeleton_texture.png \
  --drop-meshes Hood,Cape \
  --drop-cells "Body:31,26,10;LegLeft:31;LegRight:31" \
  --fine-cells 17 --fine $FINE --coarse $COARSE --swatch-scale "$SWATCH" --mesh-scale "$MESHSC" \
  --out "$OUT"
cd "$OUT/data"
for f in skeleton_frames skeleton_idle skeleton_uvs skeleton_strips skeleton_colors skeleton_hand skeleton_mask; do
  bin2s -a 4 $f.bin > $f.s && mkdir -p $BAKED && mv $f.bin $BAKED/$f.bin
done
cd .. && rm -rf build fieldtest.elf fieldtest.nds && make 2>&1 | grep -E ' error|warning|built'
