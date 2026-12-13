#!/bin/bash
# The bug-page test must pass on the real library and FAIL on each deliberately broken copy.
cd "$(dirname "$0")/.." || exit 1
NODE=${NODE:-/opt/hermes/tools/node-26.12.1-linux-x64/bin/node}; command -v node >/dev/null && NODE=node
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
mkdir -p "$W/docs/bugs" "$W/tools"; cp docs/bugs/labels.json "$W/docs/bugs/"; cp tools/test_bugs.mjs "$W/tools/"
run() { "$NODE" "$W/tools/test_bugs.mjs" >"$W/out" 2>&1; }
cp docs/bugs/bugs-lib.mjs "$W/docs/bugs/"; run || { echo "CLEAN RUN FAILED"; cat "$W/out"; exit 1; }
tail -1 "$W/out"
bad=0
mutant() {   # name, perl substitution
  cp docs/bugs/bugs-lib.mjs "$W/docs/bugs/bugs-lib.mjs"
  perl -0pi -e "$2" "$W/docs/bugs/bugs-lib.mjs"
  if cmp -s docs/bugs/bugs-lib.mjs "$W/docs/bugs/bugs-lib.mjs"; then echo "mutant $1: substitution changed nothing"; bad=1; return; fi
  if run; then echo "mutant $1: SURVIVED (test gap)"; bad=1; else echo "mutant $1: caught"; fi
}
mutant mentionsPass     's/\.replace\(\/\(\^\|\[\^\\w`\]\)\@\(\?=\[A-Za-z0-9_-\]\)\/g, "\$1\@\\u200b"\)//'
mutant metaForgeable    's/\.replace\(\/<!--\/g, "&lt;!--"\)//'
mutant shotAnyUrl       's/\^https:\\\/\\\/raw\\\.githubusercontent\\\.com\\\/\[\\w\.-\]\+\\\/\[\\w\.-\]\+\\\/\[\\w\.\/%-\]\+\\\.png\$/^.+\$/'
mutant alwaysHigh       's/if \(priority !== "normal"\) labels\.push\(`priority:\$\{priority\}`\)/labels.push("priority:high")/'
mutant agentAlways      's/if \(report\.agent\) labels\.push/if (true) labels.push/'
mutant noTruncate       's/if \(url\.length <= maxLen\) return url;\n  let body/return url;\n  let body/'
mutant blockedBelowWork 's/(if \(labels\.includes\("agent:blocked"\)\) return[^\n]*\n)(.*?)(  if \(labels\.includes\("agent:working"\)\)[^\n]*\n)/$3$1$2/s'
mutant closedAlwaysShip 's/return issue\.state_reason === "not_planned" \? \{ key: "wontfix", label: "Closed" \} : //'
mutant looseSimilar     's/common >= 2 && score >= 0\.6/common >= 1/'
mutant blankNever       's/return true;\n\}\n\n\/\* ---- talking/return false;\n}\n\n\/* ---- talking/'
mutant noBranchCreate   's/e\.status !== 404\) throw e;/e.status !== 404 || true) throw e;/'
mutant noTokenCheck     's/if \(!token\) throw new GhError\(0, "Connect GitHub first[^"]*"\);//'
mutant tokenAnything    's/return typeof t === "string" && \/[^\n]*\.test\(t\.trim\(\)\);/return typeof t === "string" \&\& t.length > 3;/'
mutant doublePrefix     's/if \(!title\.toLowerCase\(\)\.startsWith\(t\.prefix\.toLowerCase\(\)\)\) title/title/'
mutant prsListed        's/return data\.filter\(\(i\) => !i\.pull_request\);/return data;/'
mutant authAlways       's/if \(token\) headers\.Authorization = `Bearer \$\{token\}`;/headers.Authorization = `Bearer \$\{token\}`;/'
mutant status403        's/Issues: Read and write/Nothing/'
mutant sourceLabelGone  's/const labels = \[t\.gh, SOURCE_LABEL\];/const labels = [t.gh];/'
mutant labelsAlwaysCreate 's/if \(have\.has\(name\)\) continue;//'
mutant labelsUnknownCreate 's/if \(!d\) continue;/if (!d) { created.push(name); continue; }/'
mutant labels422Fatal   's/e\.status !== 422\)/e.status !== 999)/'
exit $bad
