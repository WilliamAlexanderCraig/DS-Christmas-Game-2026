#ifndef TEXSTAT_H
#define TEXSTAT_H
#include <nds.h>
/* texture VRAM currently in use, in bytes: every module adds what it uploads, loadScene() zeroes it after glResetTextures() */
extern u32 texBytes;
#endif
