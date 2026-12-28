# Design notes: Triggerheart Exelica (Dreamcast) -> original Xbox

The architecture is that of CCSTNVDXbox. "README §N" in the shared code refers to that project's `docs/design.md`.
This file records what is different here.

## The game

| Item | Detail |
|---|---|
| Disc | `1ST_READ.BIN` (2,021,320 bytes, no overlays), `DATA00.BIN` (graphics), `DATA01/02.BIN` (AFS: ADX voice and music), `DATA03.BIN` (Manatee sound effects), `MANATEE.DRV` |
| Libraries | Shinobi 2.25, Ninja2, KAMUI2, CRI ADXT 5.94 (the same build as CCS) |
| Functions | 4,609 recompiled after leaving out unused library code; 58 native |
| English version | differs in 28 functions, message strings and 1.4 MB of `DATA00.BIN` |

## What was done for this game

- **Symbols carried over:** `tools/sh4/match_lib.py` pairs library functions with those of CCS by their code (2,750 matches). `import_symbols.py` writes the symbol files, and `sdk/game_addrs.h` holds the matched data addresses.
- **Analysis:** any data word holding a code address names a function (pass 2b in `analyze.py`). Object handlers here have no recognisable prologue.
- **Two versions in one build:** `recomp.py --alt` emits both forms of a function that differs; `g_alt` picks one.
- **Code size:** functions that never write FPSCR (4,462) get single-precision code only, and literal floats are folded. Estimated code size fell from 18.4 MB to 12.2 MB (gcc -Os, 32-bit). Debug and callstack builds check the assumption at function entry.
- **Sound effects (`sdk/shot.c`):** Manatee's one-shot player, driven from its single host-command function. All 118 effects are ADPCM: 115 at 22.05 kHz, 3 at 44.1 kHz (from the note stored with each). Volume scale: 0.375 dB per step, inferred from CRI's own conversion.
- **Console font (`sdk/fontrom_data.c`):** stand-in for the BIOS font.
- **Renderer:** peak 108,322 vertices in 22,979 strips a frame (intro). Vertices are converted in place and translucent strips use a merge sort.
- **Late frames (`sdk/ta.c`, also needed in CCSTNVDXbox):** a render with no complete new scene keeps the picture, and an undrawn scene is replaced, never added to. Before, a late frame showed an empty picture and then two scenes on top of each other (flicker). `TH_SLOW=<ms>` on the test host simulates a slow console.
- **Safe geometry (`safe_strip` in `sdk/render.c`):** the game sends some positions that aren't numbers and many (up to 721 strips a frame) far off the screen, up to 10^17 pixels. The PowerVR ignores those; a D3D GPU may not (seen once in xbased as VK_ERROR_DEVICE_LOST in Story Mode; link not proven). Such strips are cut to a margin around the screen. Test host: `TH_CHECK_VERTS=1` reports extremes, `TH_CLIP_COMPARE=1` compares snapshots with and without.
- **Loading (`sdk/loading.c`, `plat_file_read`):** "the game gave up loading" at start-up was a race: CRI's disc stream step (8C04C384) was entered again from the vertical blank interrupt while the main loop was inside it, which lost the stream's buffer. It now runs with interrupts held off (`h_adxstm_exec`); `TH_IRQ_AT=<addr>` / `TH_IRQ_EVERY=<n>` force interrupts at chosen points on the test host. Failed reads and loads are repeated, and the stop screen shows CRI's message, the last four reads and the retry counts. `TH_BADREAD=<first>,<count>` simulates bad reads on the test host.
- **TA parser fix (also needed in CCSTNVDXbox):** the offset-colour bit is ignored on untextured polygons, so their global parameter is 32 bytes, not 64.
- **Wording (`sdk/xbox_text.c`):** whole lines are replaced in guest RAM at start-up.

## Memory estimate (64 MB)

| Consumer | MB |
|---|---:|
| Program (game code ~12, native layer and data ~1.5) | 13.5 |
| Dreamcast RAM / VRAM / sound RAM | 26 |
| Frame buffers (3) and depth | 4.9 |
| Vertex and strip buffers | 5.5 |
| Texture cache budget | 6 |
| Kernel, D3D, sound, stacks (rough) | 5 |
| **Total** | **~61** (the first Xbox build reported 1.8 MB free) |

This is tight. The status row on the freeze screen shows free memory.

## Open items

1. Runs in an emulator since 2026-12-26 (first report: crash in the options menu, fast sound effects, flicker; all addressed). Next: a console.
2. Speed: stages send 15,000-54,000 vertices a frame. Untested at 733 MHz. xemu slowed down badly with the first builds. Since then: the game's frame-wait loop gives the processor away (`sdk/idle.c`), store-queue writes and flushes have a short path (`runtime/`), functions that switch 64-bit moves with fschg get the mode worked out at recompile time (`fpu_modes`), indirect calls are cached, and `main.cpp` draws from a ring of vertex buffers with 16-bit indices instead of sending every triangle's vertices inline. Host CPU time over the same 25 s of Stages 1 and 2: 4.2 s before the last four (drawing not included), 2.8 s after. Then Ninja's vertex and strip routines were written directly (`sdk/njfast.c`; compared with the recompiled ones over 110 million vertices: positions, UVs and statistics the same, colours within 1/255) and the per-vertex work in `ta.c`/`render.c` trimmed: 43% less again. New textures are read by table straight to 16 bits (`decode16` in `render.c`, `Swizzle` in `main.cpp`): the worst frame of the run, 20 new textures at the start of Stage 2, went from 64 ms to 9 on the host. Then, from a recording of xemu with the readout on: (1) MSVC made x87 code of nearly all float arithmetic even with `/arch:SSE` (59,000 instructions in the generated code), which QEMU, and so xemu, calculates in software; all arithmetic that runs per frame is now written with SSE intrinsics (`sh4rt.h`, `njfast.c`, `ta.c`, `render.c`): keep it that way, and check the built exe for `fld`/`fmul` after changes. (2) A frame's vertices are copied to the vertex buffer before its first draw: xemu waits for the PC's GPU when a page it has already used in the frame is written again, a third of a millisecond per draw. (3) Strips wholly beside the screen (40%) are dropped, and the particle routine is native. A 32-bit x87 build of the test host under `qemu-i386` costs about what xemu does (character select 47 ms a frame there, 42 in xemu): after these changes 10 ms, Stages 1 and 2 about 10. `TH_BUILD_EVERY=1 TH_FRAME_TIMES=1` prints each frame's time. From a second recording: with drawing itself down to 1 ms, xemu's graphics side fell behind with the number of draw calls (300-600 in a bomb), so translucent strips are grouped by state where that can't change the picture (`merge_groups` in `render.c`; opaque ones too, by their depths; `TH_MERGE_COMPARE=1` compares each snapshot with the ungrouped one: rounding only). From xemu's source (hw/xbox/nv2a): every triangle passes a geometry shader chosen by primitive type (so only lists are drawn), the pixel shader writes the depth (no early rejection of hidden pixels), and the lock held while it waits for the PC's GPU also stops the guest where it touches PGRAPH registers, as D3D's vertical blank handler does, which the readout counts as GAME. The rest of the slowness in those recordings was xemu's OpenGL renderer on an AMD card: with Vulkan the same build runs at full speed. Compare on Vulkan before tuning further. Guest memory is reached by one comparison (P1 addresses; the mirrors go through `sh4_slow_*`), and interrupts are looked at every 64 function entries. Back + Y shows where a frame's time goes (`Sp*` in `main.cpp`).
3. Continue screen: the two black bars are the game's own artwork (drawn as part of the zigzag frame), not a fault.
4. MONO option: done. The game pans everything left; effects, music and voice now play on both sides (`sdk/shot.c`, `sdk/mwsnd.c`).
5. Mix level: done. A peak limiter turns the mix down for the moment it would exceed 16 bits (`snd_mix`).
6. On the test host, all modes and part of every stage run without a stop. Still to play: Crueltear, stage ends, endings, vertical play.
7. Button prompt graphics: dropped (user decision, 2026-12-26). The game shows button names as text only.
8. Any Dreamcast controller pictures or text baked into textures.

## Later: Enhanced extras (optional)

*Triggerheart Exelica Enhanced* (PS2, SLPM-55052) from the player's own disc. Off when its files are absent. Survey of the ISO:

| Part | Where | Difficulty |
|---|---|---|
| Music | `MEDIA/BGM1`: plain ADX. Done: `tools/enhanced/extract_enhanced.py`, `sdk/enhanced.c`, chosen in Options > AUDIO TYPE | done, 14 tracks |
| Opening movie | `MEDIA/OPENING.SFD` (119 MB): MPEG-1 512x336 at 24 fps, 48 kHz ADX | done: `sdk/movie.c`, `sdk/pl_mpeg.h` (MIT), plays the disc's file as it is |
| CG gallery | `CG/*`, `DATA/GALLERY?.BIN`, `MEDIA/BGM2/EXE_GALL.ADX`. Done: `sdk/gallery.c`, a main menu row | done, 72 files |
| Story scenes | `EVENT/EXE*, CRU*, FAI*` | done: `sdk/scene.c` plays every scene; hooked up so far: `ST1_OP` to `ST5_OP`, the endings (`N_END`, `T_END`), and `sdk/talk.c` the talks during the stages (`STn_m`) and with the last boss (`N_BS_*`, `T_BS_*`, `HIMEI`); both characters, translated. Not used: the prologue `PST1_*` and the mid-boss lines |
| Faintear | `DATA/PLAYER2.BIN` and code in `SLPM_550.52` (MIPS) | high: her behaviour is PS2 code and has to be reimplemented for this engine |

**Two builds, one program.** The installer (after console testing) asks whoever builds the port: original, or with the Enhanced extras. Each extra must therefore switch itself off completely when its files are absent, so the original build is simply a build without `Media/data/xbox/enhanced`.

Music notes: the PS2's stage 1-5, menu, boss 1-2, final boss, stage clear, game over, ending and credits tracks are new arrangements of Dreamcast tracks 20/22/24/26/28, 13, 1, 0, 16, 19, 15, 14, 10. Arranged mode keeps its own Dreamcast tracks (21/23/25/27/29). Character select (18) is new too; title and name entry are the same recordings on both. BOS3, BOS4, ED_C and ED_E have no Dreamcast counterpart and are not used yet.

Movie notes: it plays where the game starts its own intro (one-shot track 3, after the Warashi logo) and stands in for it; a made-up Start press then leads to the title. The sound is the clock; B pictures are left out when decoding is late. Decoding estimate for the console: about half of the 733 MHz CPU (from host timings, unmeasured). Shown 640x360 with bars. ENHANCED is on by default when the files are there. Test host: `TH_MOVIE_SNAP=<n>`, `TH_MOVIE_SLOW=<ms>`.

Gallery notes: a native screen, drawn by the CPU into the movie player's picture buffers. The formats are described at the top of `sdk/gallery.c`; an entry's name is the one its index points to, and the pieces of a picture have to be sorted by name (seven files store them out of order). All 74 pictures were compared with a separate decoder. All are open from the start (the PS2 unlocks them through its story). Needs about 5 MB while open; cached textures are dropped first. The menu row sits after TRAINING as on the PS2: GALLERY is cursor value 8, which the game's own menu ignores (`h_main_menu`, `h_menu_code`, `h_print_wide/tall` in `sdk/enhanced.c`).

Story notes: `tools/enhanced/scenes.py` turns each scene into one `.SCN` with the script's numbers resolved from the tables in the PS2 program (images 0x369CD0, voices 0x369CE0, effects 0x369CF0; one per character); `sdk/scene.c` plays it (needs about 7 MB), `sdk/clips.c` mixes voice and effects, `sdk/ahx.c` decodes AHX (compared with ffmpeg: within rounding). All 192 were played through with a memory checker; 25 are empty. `h_game_start` (8C194AD0, set-up before every stage; state at +12 (0 new game, 2 next stage), stage at +40, character at +44, mode at +0xAC of the play data) plays `STn_OP`. To run through the stages quickly on the host, write 2 to the state (as the bosses do when beaten) from a hook on 8C0EC890, the stages' per-frame function. The Dreamcast's own story scripts are plain text in `DATA00.BIN` (`~ST;` ... `~END;`, 68 of them) and share many lines with the PS2's `STn_m` scenes: use them to match the scenes during stages, and the English disc's wording for translations (Ver'mith, Ar'stear, D'rfend, C'rnBurn, C.H.I.L.D.A.; 姉さん = Crueltear). Test host: `TH_SCENE=EXE/ST1_OP` plays a scene in place of the gallery. The disc's formats: 192 scene archives, `EVENT/{EXE,CRU,FAI}{0,1,2}`, each with a plain Shift-JIS script (`.TXT`), a table of the characters it uses (`.INC`) with their font sheet (`.TM2`), pictures as in the gallery, and voice (`.AHX`, a few `.ADX` effects). `\` on a line of its own ends a page, `<END>` the scene. Commands: `FACE_x n`, `FACE_END_x n`, `VOICE n`, `VOICE_WAIT`, `LOAD_CGn slot`, `CGn image x y`, `RELEASE_CGn`, `DELETE_CG`, `SCROLLn image x y from speed`, `GALLERY n` (unlock), `SE n`, `SE_WAIT n`, `SE_LONGWAIT`, `STOP_SE`, `FLASH`, `SMALL_FLASH`, `WHITE`, `BLACK`, `BLACK2`, `WAIT n`, `AUTO_SKIP n`, `CLEAR_WINDOW`, `RETURN_WINDOW`, music by name (`EXE_OP`, `EXE_N1`, `EXE_ED1`, ...), `STOP_BGM`, `BGM_FOURTH`. About 1,380 different lines, 20,000 characters. Voice: 1,245 AHX clips (MPEG-2 layer II variant, 24 or 48 kHz mono), 56 minutes with the effects; stored entries (method 0) are XORed with `key[pos & 255] | a`, key = the 256 bytes at 0x39CDD0 of `SLPM_550.52` ("(C)2007GULTICO..."), pos counting stored bytes through the archive in entry order, a = ((size >> 8) & 255) + 5 as a byte, 5 if that is 0. Scene names: `PST1_OP/ED` prologue stage, `STn_OP` before a stage, `STn_m` during it, `N_*` and `T_*` two routes through the last boss and ending, `HIMEI`. Script interpreter's command names are at 0x3AAF98-0x3AB240 of the program.

Talk notes (`sdk/talk.c`): when the game starts one of its talks (8C180B64, a script number), a script in the game's own format is written from the PS2's scenes into an unused place of the talk data (numbers 69-79) and started instead, so window, typing, buttons and pausing stay the game's. Voices and Carna's portrait go through names the game doesn't have ("@012", "@N02", "@B" = no portrait), caught by hooks. Lines: 34 letters or 19 double-width ones, 3 to a page; longer pages are split and the voices follow their text. The PS2's `FACE_IMI n` is the Dreamcast's `FFnn` (Faintear's copy); `FACE_FAI` (the real Faintear) is `OFAI/CUT_OF` on the disc. `ST2_6` and `ST4_6` have no trigger in the Dreamcast version: they are shown when the boss sets the state to "stage cleared" (8C0C6410), which is held back until the talk is over. Left out because nothing triggers them: the mid-boss lines `ST1_5`-`8`, `ST1_12`, `ST2_3`-`5`, `ST3_3`-`4`, `ST4_3`-`5`. Checked on the host: every talk in both languages, all voices accounted for.

Last boss and endings: the Dreamcast version has the PS2's two routes. Stage 5's code (8C0EC610) looks at play data +36, "a continue was used", when the boss appears: used = one sister is lost (PS2 `N_*`), not used = both live (`T_*`); kept at +0xF4. The four endings (8C18EED4, 8C18F198, 8C18F5B0, 8C18F874) play the PS2's scene and then report being over (`h_ending`), so credits and game over follow as before. Checked by playing Stage 5 on the host with weakened bosses, both characters and routes: the PS2's voice numbers come up in their own order from start to end. One Dreamcast line without a PS2 counterpart stays (script 28). The picture that slides over the screen at "Come on!!" on the PS2 isn't shown.

Order: music, movie, gallery, story, Faintear. The PS2's `BGM1` set is the XBLA release's music: the same recordings (checked against the user's XBLA copy, whose `media/sounds` has them as `exe_st1` etc. and the Dreamcast's as `exe_st1n` etc.). BOS3 is listed with Stage 3 and BOS4 is started in Stage 5's code on the PS2; which fights exactly is still open.
