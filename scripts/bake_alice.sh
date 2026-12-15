#!/usr/bin/env bash
# The canonical bake of Alice (the player): 390 triangles, 3 x 16-colour textures, the 8 KayKit clips retargeted onto her rig
# (95 frames), plus ONE riding frame from the pose editor (docs/poser -> fieldtest/poses/ride.json).
# Needs assets/mario/biker_m390.glb and shots/uw.json (tools/unwrap_ds.py writes them).
set -euo pipefail
cd /opt/data/nds-dev
PY=$(cat /opt/data/cache/scratch/py.txt 2>/dev/null || ls -d /opt/hermes/tools/python-3.14.9*/bin/python3 | head -1)
OUT=${1:-projects/fieldtest}
POSE=${RIDE_POSE:-projects/christmas/fieldtest/poses/ride.json}
$PY tools/bake_alice.py assets/mario/biker_m390.glb shots/uw.json $OUT/source/alice_data.c --name alice --tex pal16 --ride $POSE
mv $OUT/source/alice_data.h $OUT/include/alice_data.h
