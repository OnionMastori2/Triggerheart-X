# TriggerheartXbox

A work-in-progress static recompilation of **Triggerheart Exelica** (Dreamcast, JP T-29102M V1.002, Warashi 2007) for the original Xbox, with the English fan translation built in.

It is not an emulator. The game's SH-4 code is translated ahead of time into C and built with Team-Resurgent's RXDK. The Dreamcast SDK layer it calls into runs natively: polygon lists are drawn with Direct3D, and sound, files, saves and input are handled by the Xbox.

## Status

Runs on the PC test host (same code, software renderer): boot, save-file creation, logos, intro, title, menus, options, tutorial, arcade Stage 1 up to Continue, autosave, rankings and the attract demo, in both languages, with music and effects mixed.

Builds with Visual Studio and RXDK and runs in an Xbox emulator. Not tested on a console yet.

## Build

1. Disc files (already in place if this folder came with `Media/data`):
   ```
   python tools/extract_disc.py "<JP>/track03.bin" Media/data/disc --all
   python tools/extract_disc.py "<English>/track03.bin" en_tmp --all
   ```
   then move `1ST_READ.BIN` and `DATA00.BIN` from `en_tmp` to `Media/data/xbox/en`.
2. Recompile (only after changing the symbols or the recompiler; `generated/` is included):
   ```
   python tools/recomp/recomp.py Media/data/disc/1ST_READ.BIN generated --symbols symbols/sdk_symbols.tsv --natives symbols/native.tsv --entries symbols/manual.tsv --hooks symbols/hooks.tsv --prune --alt Media/data/xbox/en/1ST_READ.BIN
   ```
3. Open `TriggerheartXbox.slnx`, choose **Release | Xbox**, build. The ISO is written to `TriggerheartXbox\Release\XISO` or `Release\XISO`.

**In xemu, use the Vulkan renderer** (settings, Display, Renderer, Backend). With OpenGL, xemu's default, the game dropped to 2-30 FPS in busy scenes on a Radeon RX 6500 XT; with Vulkan it runs at full speed apart from small drops.

## Features

- English unless the console language is Japanese. One build holds both: only 28 functions differ, and they are compiled twice.
- Saves on the hard disk (default) or a memory unit. VMU, port and Dreamcast wording is changed to match.
- Black and White act as the arcade stick's C and Z, and are listed after L and R in the button config.
- Aimed at a stock 64 MB console (`/LIMITMEM`).
- Speed readout: hold Back and press Y (again to hide it). Milliseconds per frame: GAME the game's code, BUILD and DRAW the renderer, IDLE and SHOW waiting. TOP is the slowest single frame of the last five seconds, without the waiting. V = vertices, D = draw calls. Back + X then steps through tests: T1 draws nothing, T2 leaves out translucent shapes, T3 draws everything in one plain state.

`docs/design.md` has the plan, how it works and the open items.

## Game data

No game data belongs in the repository. The extracted disc, the recompiled code and the icons come from your own copy and are gitignored.

## Credits

- Warashi, for the game. The English translation is a fan patch credited in its executable to Josh (hasnopants).
- Team-Resurgent for RXDK. The recompiler and SDK layer come from CCS-Tomoyo-X.
- Noto Sans CJK JP (SIL Open Font License), for the stand-in console font.

Unofficial fan project, not endorsed by the rights holders. AI coding agents (Claude) wrote practically all of the code.

## Optional: Enhanced extras

With your own *Triggerheart Exelica Enhanced* (PS2, SLPM-55052) disc image:

    python tools/enhanced/extract_enhanced.py "Triggerheart Exelica Enhanced (Japan).iso" Media

Then rebuild. Options > AUDIO TYPE gets STEREO / ENHANCED and MONAURAL / ENHANCED, which play the PS2's new arrangements and its anime opening (skip with Start or A). The main menu gets GALLERY, the PS2 version's artwork: L and R triggers change the character, A shows a picture (Left/Right for the others, Up/Down on the tall ones), B goes back. Story Mode gets the PS2's scenes before Stages 1 to 5 (A: next, B: hide the text, Start: skip) and its talks during the stages, with its voices (shot button: next, Start: skip); also with the last boss, and its illustrated endings: one if you used a continue, another if you didn't. In English a scene is shown once it is translated: the text is in `english/scene`, one line per page, checked with `tools/enhanced/scene_text.py`. On by default once the files are there. Without the files (delete `Media/data/xbox/enhanced`) the build is the original game.
