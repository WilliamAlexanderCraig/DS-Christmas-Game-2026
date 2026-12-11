#!/bin/sh
# Common environment for the NDS dev kit.  Source it from other scripts:
#   . /opt/data/nds-dev/scripts/env.sh

export NDS_HOME=/opt/data/nds-dev
export DEVKITPRO=$NDS_HOME/devkitpro
export DEVKITARM=$DEVKITPRO/devkitARM
export PATH=$DEVKITARM/bin:$DEVKITPRO/tools/bin:$NDS_HOME/tools/bin:$PATH

export NDS_PROJECTS=$NDS_HOME/projects
export NDS_BIOS=$NDS_HOME/bios

# ---- emulator (melonDS AppImage, run against a rootless Xvfb + llvmpipe) ----
X11=$NDS_HOME/tools/x11
export LD_LIBRARY_PATH=$X11/usr/lib/x86_64-linux-gnu:$NDS_HOME/tools/libs:${LD_LIBRARY_PATH}
export LIBGL_DRIVERS_PATH=$X11/usr/lib/x86_64-linux-gnu/dri
export LIBGL_ALWAYS_SOFTWARE=1
export GALLIUM_DRIVER=llvmpipe
export __EGL_VENDOR_LIBRARY_FILENAMES=$X11/usr/share/glvnd/egl_vendor.d/50_mesa.json
export QT_QPA_PLATFORM=xcb
export XKB_CONFIG_ROOT=$X11/usr/share/X11/xkb
export DISPLAY=:99
export XDG_CONFIG_HOME=$NDS_HOME/config
export XDG_DATA_HOME=$NDS_HOME/config/share

MELONDS=$NDS_HOME/tools/melonds/usr/bin/melonDS
XVFB=$NDS_HOME/tools/Xvfb
