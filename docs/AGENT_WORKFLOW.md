# Reports, and how a background agent turns them into shipped fixes

**Status:** the report page and the issue conventions below exist. The background agent that follows them is **not built yet**;
this file is the contract it will be built to, so the page and the agent cannot drift apart.

## 1. How a report gets in

`/bugs/` (the playtest page) runs the newest single-player build next to a form. **Save to the repo** files a GitHub Issue:

| Field | Becomes |
|---|---|
| Type: Bug / Problem / Feature | label `bug` / `problem` / `enhancement` and a `[Bug]` / `[Problem]` / `[Feature]` title prefix |
| Priority: Low / High (Normal = none) | `priority:low` / `priority:high` |
| "Let the background agent work on this" | `agent:ready` |
| always | `from-bug-page` |
| Capture | a PNG on the `report-assets` branch (never on `main`), embedded in the issue |
| Build | ROM sha256 (first 16) and the commit that shipped it |

The body is readable markdown **plus** a hidden line the agent should parse instead of guessing:

```
<!-- report:{"v":1,"type":"bug","priority":"high","where":"single","rom":"807de9926f9274f0","commit":"6da48bf","shot":"https://raw..."} -->
```

Issues filed straight on github.com have no such line: treat them as free text.
The label set lives in `docs/bugs/labels.json` (the page creates missing labels itself; `tools/setup_issue_labels.py` does it by hand).

## 2. The life of an issue (labels are the state)

```
(new)  --agent:ready-->  agent:working  --merged to main + ROM shipped-->  closed (completed)
                              |--> needs-info   (could not reproduce / unclear: a question is in the comments)
                              |--> agent:blocked (tried, needs a person: the comment says what and why)
```

The page shows these as Queued / In progress / Needs info / Blocked / Shipped.

## 3. What the agent does with one issue

1. **Pick** the next open issue with `agent:ready` and none of `agent:working`, `agent:blocked`, `needs-info`: `priority:high` first, then oldest.
2. **Claim**: swap `agent:ready` for `agent:working`; comment the branch name `agent/issue-<N>-<slug>`.
3. **Reproduce** before changing anything (the game's own scripted test builds, or the duo page for two-player bugs). Cannot reproduce: comment what was tried, label `needs-info`, remove `agent:working`, stop.
4. **Fix on the branch**, never on `main`. Add a test when the logic is testable on a PC (`tools/test_*.c`, `*.mjs`) and a mutant that proves the test bites.
5. **Verify** with real output, not a belief: build both Makefiles, run all suites (`run_net_mutants.sh`, `run_anim_mutants.sh`, `run_duo_mutants.sh`, `run_bugs_mutants.sh`, `run_relay_mutants.sh`), and look at emulator screenshots of the changed behaviour.
6. **Ship** only when 5 is clean: merge to `main`, copy the BlocksDS ROM to `docs/fieldtest.nds` and `dspico/sdcard/games/`, run `scripts/bump-player-cache.sh`, push, poll Pages until the served md5 matches, then comment the commit hash and ROM md5 and **close the issue as completed**.
7. **Fail loudly**: if any step fails and cannot be fixed, remove `agent:working`, add `agent:blocked`, and say exactly what happened. Never leave an issue silently stuck on `agent:working`.

## 4. Guardrails the agent must keep

- Ship only the BlocksDS build. No debug ROMs in `docs/`. Do not commit the original NPC `.glb`.
- No lighting (colours are baked). Angles use the `...i` functions. Stay inside the 2048-polygon budget; measure before optimising.
- A feature too big to finish in one pass: split it, comment the plan, ship the first slice. Do not leave `main` broken between slices.
- One issue per branch, one commit series per issue; keep `sp-baseline` untouched.
- Do not delete issues, branches or other people's comments. Do not touch tokens or settings.
- Real DS hardware cannot be tested by the agent. A fix that only hardware can confirm is shipped with that stated in the closing comment.

## 5. What the agent needs

A token (or the machine's `gh` login) with **Issues: Read and write**, **Contents: Read and write** and **Pull requests: Read and write** on this repository. The token this machine currently has can push but **cannot manage issues**, so it needs replacing before the agent can run.
