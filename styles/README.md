# styles: the art-style demo

One small scene drawn nine ways (see `docs/styles/` on the Pages site). Build from this folder with the devkitPro toolchain: `make` -> `styles.nds`.
The character code is copied from `fieldtest/` (`skeleton.c` has a small style hook added: `skelPolyFmt`, `skelSetStyle`, `styleSnap`).
Test builds: put `#define SCRIPT_STYLE n`, `SCRIPT_CAM 0|1|2`, `SCRIPT_PX/PZ x`, `SCRIPT_ORBIT_A a` in `include/script_cfg.h` (ignored by git).
