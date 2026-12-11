#!/usr/bin/env bash
# Bake the talking NPC (a separate rig: textured, retargeted to the player's Idle_A).
# usage: scripts/bake_npc.sh [model.glb]   (default: assets/npc/AnimalCrossingGirlIdle.glb)
# Needs Pillow (the system python3 may not have it; falls back to Hermes' venv python).
set -euo pipefail
cd /opt/data/nds-dev
source scripts/env.sh >/dev/null 2>&1
PY=python3; python3 -c 'import PIL' 2>/dev/null || PY=/opt/hermes/.venv/bin/python
K=assets/kaykit/KayKit_Skeletons_1.1_FREE
OUT=${2:-projects/fieldtest}
$PY tools/bake_npc.py --char "${1:-assets/npc/AnimalCrossingGirlIdle.glb}" \
  --donor-char $K/characters/gltf/Skeleton_Rogue.glb \
  --donor-anim $K/Animations/gltf/Rig_Medium/Rig_Medium_General.glb --donor-clip Idle_A \
  --frames 12 --out "$OUT" --preview shots/npc_preview.png
cd "$OUT/data"
for f in npc_frames npc_uvs npc_cols npc_strips npc_tex; do
  bin2s -a 4 $f.bin > $f.s && mv $f.bin /opt/data/nds-dev/projects/assets/baked/$f.bin
done
cd .. && rm -rf build fieldtest.elf fieldtest.nds && make 2>&1 | grep -E ' error|warning|built'
