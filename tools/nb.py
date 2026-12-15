"""nb.py - helpers for frozen-frame test builds of fieldtest and their emulator screenshots.

    build(name, cfg_lines)   compile a script ROM (devkitPro build) into $TMPDIR/<name>.nds using include/script_cfg.h, then remove it
    production()             a clean production make of the devkitPro build
    run(names, wait=27)      boot each ROM in melonDS under Xvfb, screenshot to shots/<name>.png
    tele(x, z, y=0)          cfg lines teleporting the player
"""
import os, subprocess

ROOT = "/opt/data/nds-dev"
F = ROOT + "/projects/fieldtest"
SHOTS = ROOT + "/shots"
SCR = "/opt/data/cache/scratch"
ENV = f"source {ROOT}/scripts/env.sh >/dev/null 2>&1;"


def sh(c):
    r = subprocess.run(c, shell=True, executable="/bin/bash", capture_output=True, text=True)
    return (r.stdout + r.stderr).strip()


def make(touch="source/main.c source/skeleton.c"):
    return sh(f"cd {F} && {ENV} touch {touch}; make 2>&1 | grep -E ' error|warning|built'")


def build(name, cfg):
    open(F + "/include/script_cfg.h", "w").write("\n".join(cfg) + "\n")
    try:
        r = sh(f"cd {F} && {ENV} touch source/main.c source/skeleton.c; make 2>&1 | grep -E ' error'; cp fieldtest.nds {SCR}/{name}.nds")
        if r: print(name, r)
    finally:
        os.remove(F + "/include/script_cfg.h")


def production():
    if os.path.exists(F + "/include/script_cfg.h"): os.remove(F + "/include/script_cfg.h")
    return make()


def run(names, wait=27, gap=3):
    cmd = f"cd {ROOT} && {ENV}"
    for n in names:
        cmd += (f" for q in $(pgrep -x melonDS); do kill -9 $q; done; sleep {gap};"
                f" (setsid scripts/emu.sh {SCR}/{n}.nds >/tmp/emu_out.log 2>&1 &); sleep {wait}; scripts/shot.sh shots/{n}.png >/dev/null;")
    cmd += " for q in $(pgrep -x melonDS); do kill -9 $q; done; echo ok"
    return sh(cmd)


def tele(x, z, y=0.0):
    return ["#define SCRIPT_TELE_AT 2", f"#define SCRIPT_TX {x:.2f}f", f"#define SCRIPT_TY {y:.2f}f", f"#define SCRIPT_TZ {z:.2f}f"]
