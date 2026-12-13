#!/bin/bash
# The editor-core and 3D-mesh tests must pass on the real modules and FAIL on each deliberately broken copy.
cd "$(dirname "$0")/.." || exit 1
NODE=${NODE:-/opt/hermes/tools/node-26.12.1-linux-x64/bin/node}; command -v node >/dev/null && NODE=node
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
mkdir -p "$W/docs/editor" "$W/tools"; cp docs/editor/level-lib.mjs "$W/docs/editor/"; cp tools/test_editor_core.mjs tools/test_view3d_mesh.mjs "$W/tools/"
bad=0
clean() { cp docs/editor/editor-core.mjs docs/editor/view3d-mesh.mjs "$W/docs/editor/"; }
run() { "$NODE" "$W/tools/test_editor_core.mjs" >"$W/out" 2>&1 && "$NODE" "$W/tools/test_view3d_mesh.mjs" >>"$W/out" 2>&1; }
clean; run || { echo "CLEAN RUN FAILED"; cat "$W/out"; exit 1; }; grep -h checks "$W/out"
mutant() {   # name, file, perl substitution
  clean; perl -0pi -e "$3" "$W/docs/editor/$2"
  if cmp -s "docs/editor/$2" "$W/docs/editor/$2"; then echo "mutant $1: substitution changed nothing"; bad=1; return; fi
  if run; then echo "mutant $1: SURVIVED (test gap)"; bad=1; else echo "mutant $1: caught"; fi
}
mutant snapFloor      editor-core.mjs 's/Math\.floor\(v \/ grid \+ 0\.5\)/Math.round(v \/ grid - 0.01)/'
mutant coinHitLast    editor-core.mjs 's/for \(let i = level\.coins\.length - 1; i >= 0; i--\) if \(Math\.hypot\(x - level\.coins/for (let i = level.coins.length - 1; i >= 0; i--) if (false \&\& Math.hypot(x - level.coins/'
mutant blockLowestWins editor-core.mjs 's/b\.top > o\.top \|\|/b.top < o.top ||/'
mutant noHandleRadius editor-core.mjs 's/const rad = 9 \/ pxPerUnit;/const rad = 0.01;/'
mutant resizeMoves    editor-core.mjs 's/if \(h\.includes\("e"\)\) x1 = Math\.max\(sx, x0 \+ minSize\);/if (h.includes("e")) x1 = sx;/'
mutant resizeInsideOut editor-core.mjs 's/x0 = Math\.min\(sx, x1 - minSize\)/x0 = sx/'
mutant bottomAboveTop editor-core.mjs 's/bottom: Math\.min\(d\.bottom, d\.top - 0\.05\)/bottom: d.bottom/'
mutant coinFloats     editor-core.mjs 's/y: L\.surfaceAt\(level, x, z\) \}\);\n  return \{ kind: "coin"/y: 0 });\n  return { kind: "coin"/'
mutant spawnDeletable editor-core.mjs 's/if \(sel\.kind === "spawn"\) return sel;[^\n]*\n//'
mutant dupSharesColor editor-core.mjs 's/const copy = JSON\.parse\(JSON\.stringify\(it\)\);/const copy = { ...it };/'
mutant noWallMargin   editor-core.mjs 's/const m = sel\.kind === "spawn" \|\| sel\.kind === "exit" \? L\.LIMITS\.wallMargin : 0;/const m = 0;/'
mutant fitKeepsOutside editor-core.mjs 's/level\.blocks = level\.blocks\.filter\(\(b\) => inside\(b\)\);//'
mutant redoSurvives   editor-core.mjs 's/this\.stack\.length = this\.at \+ 1;//'
mutant historyDup     editor-core.mjs 's/if \(text === this\.stack\[this\.at\]\) return false;//'
mutant nameClash      editor-core.mjs 's/taken\.has\(base\.toLowerCase\(\)\)\) return base/taken.has(base)) return base/'
mutant urlNotEncoded  editor-core.mjs 's/value=\$\{encodeURIComponent\(text\)\}/value=${text}/'
mutant urlNoFallback  editor-core.mjs 's/return url\.length <= maxLen \? url : /return url; const _u = /'
mutant noBoomPull     view3d-mesh.mjs 's/dist = \(CAM\.dist \* \(k - 1\)\) \/ CAM\.steps; break;/break;/'
mutant boomNoMin      view3d-mesh.mjs 's/dist = Math\.max\(CAM\.minDist, dist\);//'
mutant decorBlocksCam view3d-mesh.mjs 's/b\.kind === "solid" \|\| b\.kind === "wall"/b.kind === "decor" || b.kind === "wall"/'
mutant noseWrongSide  view3d-mesh.mjs 's/lv\.spawn\.x \+ Math\.cos\(a\) \* 0\.34/lv.spawn.x - Math.cos(a) * 0.34/'
mutant selectionFlat  view3d-mesh.mjs 's/marked\(b\) \? tint\(b\.color\) : b\.color/b.color/'
exit $bad
