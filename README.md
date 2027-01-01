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

- Niigi Gorgeous Blue and Shikigami no Shiro II: Alfa System. Nothing of that game is in this repository.
- Onion Mastori: character by OnionMastori2; his voice clips are from the MUGEN character Pororo by GTFoxN6Y0899, who is fine with this use.
- Warashi, for the game. The English translation is a fan patch credited in its executable to Josh (hasnopants).
- Team-Resurgent for RXDK. The recompiler and SDK layer come from CCS-Tomoyo-X.
- Noto Sans CJK JP (SIL Open Font License), for the stand-in console font.

Unofficial fan project, not endorsed by the rights holders. AI coding agents (Claude) wrote practically all of the code.

## Optional: Enhanced extras

With your own *Triggerheart Exelica Enhanced* (PS2, SLPM-55052) disc image:

    python tools/enhanced/extract_enhanced.py "Triggerheart Exelica Enhanced (Japan).iso" Media

Then rebuild. Options > AUDIO TYPE gets STEREO / ENHANCED and MONAURAL / ENHANCED, which play the PS2's new arrangements and its anime opening (skip with Start or A). The main menu gets GALLERY, the PS2 version's artwork: L and R triggers change the character, A shows a picture (Left/Right for the others, Up/Down on the tall ones), B goes back. Story Mode gets the PS2's scenes before Stages 1 to 5 (A: next, B: hide the text, Start: skip) and its talks during the stages, with its voices (shot button: next, Start: skip); also with the last boss, and its illustrated endings: one if you used a continue, another if you didn't. In English a scene is shown once it is translated: the text is in `english/scene`, one line per page, checked with `tools/enhanced/scene_text.py`. On by default once the files are there. Without the files (delete `Media/data/xbox/enhanced`) the build is the original game.

Faintear can be chosen on the character select screen (all modes): right of Crueltear, or left of Exelica. She has her own model, animations and pictures, her own laser (LASER F), speed, bomb and voice. Enemies are tougher against her, as on the PS2, and she has her own stage clear pictures and place in the rankings. Which scores are hers is kept in a small save of its own (`FAINTEAR.DAT`); without the extras they show as Crueltear's. In Story Mode she has her own story: scenes, talks and both endings, in Japanese with our English translation. The PS2's short prologue stage isn't ported; its two talks are shown before Stage 1.

A fourth character comes with the extras: **Onion Mastori**, a guest of this port and OnionMastori2's own character. He is two to the left of Exelica on the select screen, in every mode. His weapon, BUBBLE, takes after the bubble shot of Radirgy: large bubbles go straight up and cling to an enemy, wearing it away, while small ones drift out to the sides and burst. He is a little quicker than the others. He has his own model, pictures, voice and place in the rankings, and flies with Faintear's motions, which is why he needs the PS2 disc's files. His model and pictures are made by code in `tools/onion`.

A fifth character, **Niigi Gorgeous Blue** from *Shikigami no Shiro II*, needs your own Dreamcast disc of that game as well (the folder with the .gdi):

    python tools/enhanced/niigi.py "Shikigami no Shiro II (JP)" Media

Then rebuild. She is directly left of Exelica, in every mode. Her weapon, HALO, works as in her own game: tap the shot button for rows of three halos that spread as they rise; hold it and she lifts her cat, whose umbrella wears down what it touches and stops bullets. The circle around her shows how much of the umbrella is used up. Let go and she tosses the cat back onto her back. Her bomb adds a storm of pens. Model, motions, pictures, shots and voice come from the disc; without it (or without `NIIGI.BIN`) she isn't there.

Both guests have a full story of their own in Story Mode, written for this port: scenes before each stage, talks during the stages and with the last boss, and two endings, in English and Japanese, without voices. The two meet and team up. The text is in `english/story` (`*_ja.txt`: Japanese); after changing it, run `niigi.py` again and rebuild. New Japanese letters also need `tools/make_storyfont.py` and `tools/make_fontrom.py`. Onion Mastori's pictures of it are made by `tools/onion/story_art.py`; Niigi's come from her disc, which his story also needs for the pictures with her in them (without it she appears by name only).
