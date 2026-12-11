# DS Christmas Game 2026

A small Nintendo DS homebrew game, written in C against
[libnds](https://libnds.devkitpro.org/) (devkitPro / devkitARM). Built as a
Christmas present and played on a real DS Lite from a
[DSpico](https://github.com/LNH-team/dspico) flashcart.

```
christmas/
├── source/main.c     the whole game so far (scenes, input, drawing)
├── gfx/              drop .png here; a grit makefile turns them into sprites
├── data/             raw binary blobs (songs, level data) -> use with bin2o
├── Makefile          standard libnds template
└── README.md
```

## Build

Requires devkitPro with devkitARM + libnds (see the
[devkitPro setup guide](https://devkitpro.org/wiki/Getting_Started)).

```sh
export DEVKITPRO=/opt/devkitpro DEVKITARM=/opt/devkitpro/devkitARM
make -j$(nproc)
# -> christmas.nds
```

CI builds the same way on every push (`.github/workflows/build.yml`,
`devkitpro/devkitarm` container) and attaches the ROM as an artifact; tagging
`v*` publishes it as a release asset.

## Run

* **Emulator:** melonDS needs a BIOS dump from a real console
  (`bios7.bin`, `bios9.bin`, `firmware.bin`) — drop them next to melonDS and
  point *Config → Emu settings* at them.
* **DS Lite:** copy `christmas.nds` to a FAT32 microSD, boot the DSpico, pick it
  in Pico Launcher.

## Controls

| input | action |
|---|---|
| D-pad | move / select |
| A | confirm |
| B | back |
| START | begin |
| touch | tap anything on the bottom screen |

## Structure of the code

`main.c` is a small scene machine:

* `titleEnter/titleUpdate`, `gameEnter/gameUpdate`, `endingEnter/endingUpdate`
* a 60 fps loop: `swiWaitForVBlank()` → `scanKeys()` → `touchRead()` → update
* both screens are libnds text consoles (`consoleInit`), so drawing is
  `iprintf()` with ANSI escapes — no art assets needed yet

## Notes

* Homebrew on the DSpico is DLDI-patched by Pico Loader automatically, so
  `fatInitDefault()` / `fat:/` file access works with no extra step.
* Keep `main()` looping forever; returning from it leaves a blank screen.
