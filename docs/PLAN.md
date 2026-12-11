# chimera-core-bluemsx: plan and design log

blueMSX (Daniel Vik and the blueMSX team, http://www.bluemsx.com/), as its
libretro port (https://github.com/libretro/blueMSX-libretro), made a
Chimera core: the MSX, MSX2, MSX2+ and MSX turbo R in miniBox's sandbox.
Requested in ToolAssisted-run/chimera#591; the owner decided to build it.
Chimera's ares core already runs the MSX and MSX2; this one adds the MSX2+
and the turbo R, and disks and tapes on all four.

## 1. Feasibility (docs/new-core.md, section 1), 2026-11-15

- **A new core?** Yes. No core here runs the MSX2+ or the turbo R.
- **Licence.** Upstream is pinned at commit
  e3086eb5d36d77fa11704cf53dc176686e70127d (2026-08-23). Checked file by
  file over the 277 files upstream's Makefile.common compiles:
  - 221 carry blueMSX's GPL-2.0-or-later header (Daniel Vik); 9 the
    zlib-style notice blueMSX's license.txt quotes; zlib, minizip and
    libretro-common are zlib or MIT.
  - The openMSX sound chips (YM2413, YMF262, YMF278) have no header of
    their own; license.txt names them openMSX, GPL.
  - Four files that came from MAME have no licence in blueMSX's copy:
    Fmopl.c and Ymdeltat.c (license.txt: "fMSX-SDL - GPL"), MameYM2151.c
    and MameVLM5030.c (not listed). Their authors later released the same
    code in MAME: fmopl.cpp and ymdeltat.cpp GPL-2.0+ (MAME 0.230),
    ym2151.cpp GPL-2.0+ (MAME 0.220), vlm5030.cpp BSD-3-Clause. The owner
    accepted this reading, with a note in LICENSE (owner, 2026-11-15).
  - **V9938.c**, the MSX2 video chip's command engine by Alex Wulms
    ("Freeware" in license.txt): "This command engine may be used in any
    MSX emulator. ... This command engine may not be used in any other kind
    of softwares." It does not say it may be modified, and its limit on use
    is a restriction the GPL does not allow, so it is not GPL-compatible.
    It cannot be left out: the MSX2, MSX2+ and turbo R all use it. Put to
    the owner with four options (accept its terms; replace it with
    openMSX's command engine; ask the author; decline). The owner chose to
    accept its terms and ship it unmodified, as libretro does, with its
    header quoted in LICENSE and the incompatibility said plainly
    (owner, 2026-11-15). This core never patches V9938.c.
  - The upstream repository's `system/bluemsx` holds some makers' ROMs
    (an MSX2+ European set, Spectravideo and Coleco BIOSes). None of them
    is built into the package: only the seven machine descriptions, three
    databases and C-BIOS (BSD-2-Clause) are (waterbox/embed-files.py).
- **One thread, one clock.** Upstream builds `SINGLE_THREADED`; a frame is
  `retro_run`, which runs the Z80 (or the turbo R's R800) to the video
  chip's frame end. Upstream's August 2026 work (its DETERMINISM.md) made
  the core free of floating point and of `rand()`, gave the clock chip a
  fixed start ("fixed epoch") and made savestates exact. The host's clock
  was still asked in four places: the mixer's level meters
  (`archGetSystemUpTime`, Src/Libretro/Timer.c, not compiled here: the
  adapter answers from the machine's time), the clock chip when not fixed
  (patched: it starts at the project's start), and three that this core
  never reaches (GIDE's clock, a folder used as a disk, the FT245 USB
  host).
- **The picture.** The machine's own frame buffer (RGB565, up to 544x480),
  converted to BGRA by the adapter. No GPU.
- **Recompiler.** None; an interpreter.
- **What the user brings.** The machine's BIOS files, pinned by the SHA-1s
  of the copies blueMSX itself ships (retrobios' emulators/bluemsx.yml
  lists them; the owner's set matches all 17). Or nothing, for the C-BIOS
  machines.
- **What a public runner can run.** Everything on the three C-BIOS
  machines with this repository's own test cartridge. Not the machines
  with their own BIOS, disks or tapes.
- **Size.** 512 KiB of RAM at most (the turbo R), a 2 MiB MoonSound sample
  ROM, cartridges of up to 8 MiB seen. Memory layout 64, 8, 4, 4, 256 MiB.

## 2. Shape

- The adapter is a **libretro frontend over upstream's own libretro.c**,
  kept whole: it answers libretro.c's questions (settings as libretro
  variables, the system and save folders, RGB565), takes its picture and
  sound, and calls `retro_load_game` and `retro_run`. So the machine is
  built exactly as RetroArch's blueMSX builds it.
- **Files**: blueMSX reaches every file through libretro-common's file
  layer, whose last stop is the `retro_vfs_*_impl` functions. This core
  does not compile upstream's (the host's files) but defines them in
  `waterbox/memfs.c`, on a table of files in the guest's heap: `/sys` (the
  built-in descriptions, databases, C-BIOS, and the user's BIOS files under
  `Machines/Shared Roms`), `/game` (the project's files) and `/save` (what
  the machine writes). No host file is ever opened for writing; what the
  machine writes is in its savestates and comes out only through Export
  Save Data.
- **Input**: two patched hooks. `bluemsx_input_hook` lets the adapter set
  blueMSX's event map (joysticks and every key) once a frame, after
  libretro.c's own mapping; `bluemsx_input_read_hook` is called at every
  read of the keyboard matrix or a joystick port (blueMSX's
  `boardCaptureUInt8`, its own input-recording tap), for lag frames and
  Chimera's input-poll callback.

## 3. Decisions

- **Scope** (owner, 2026-11-15): the MSX, MSX2, MSX2+ and MSX turbo R;
  cartridges, .dsk disks and .cas tapes; C-BIOS as a free alternative to
  the makers' BIOS. No ColecoVision, SG-1000 or SVI (other cores have
  them, and blueMSX's are left out of the setting). The machines are
  blueMSX's own generic descriptions (`Machines/MSX`, `MSX2`, `MSX2+`,
  `MSXturboR`, and the three C-BIOS ones), not particular makers' models:
  they are what the libretro port offers, and what its users' movies would
  name.
- **Every BIOS file a description names is required.** blueMSX builds a
  machine without a device whose ROM is missing (a different machine,
  silently); the adapter refuses instead and names the file. So the MSX2
  needs its MoonSound sample ROM and X-BASIC ROM too, as blueMSX's generic
  MSX2 has them.
- **The clock chip starts at the project's start**, read from the
  sandbox's clock at Init (time(NULL), which is the project's clockStart;
  2017-05-27 12:44:28 UTC by default), in UTC, by a patch to RTC.c in
  place of upstream's fixed 1985-01-01. The native reference takes the
  same default, or `--clock-start`.
- **Zipped cartridges**: libretro.c hands a zip to the cartridge slot as
  if it were the ROM. The adapter takes the first ROM out of the zip
  (.rom, .mx1, .mx2, .ri) and gives that instead.
- **Media**: libretro.c takes one file. The adapter gives it the cartridge,
  else disk A, else the tape, and puts the rest in their drives before the
  first instruction. A C-BIOS machine with a disk or a tape is refused
  (C-BIOS has no disk ROM or tape routines); so is a disk in drive B alone.
- **Save data**: every file the machine writes under `/save`. In practice
  that is a disk's changed sectors: blueMSX keeps a disk's writes in an
  overlay and writes it as `<disk name>.sav` a second (60 frames) after
  the last write. Put back through the project's save data slot, it goes
  back to `/save` and blueMSX reads it when the disk is inserted. A
  cartridge's battery memory and the clock chip's memory are written only
  when the machine is switched off, which never happens in a project, so
  they do not come out (see "What the tests do not prove").
- **Two fixes for memory nobody wrote**, found by the test that runs the
  native reference with fresh memory filled three ways: the YM2413's
  output filter history and three of each slot's outputs started as
  whatever the heap held (patched to zero at construction; the MSX2+ sound
  differed native against sandbox until then), and libretro.c's frame
  buffer is never cleared (the adapter clears it after loading).
- **Turbo** skips only the conversion of blueMSX's frame buffer to BGRA;
  the video chip still draws every line (its frame buffer is part of the
  machine and of every savestate). The converted picture and its size are
  in no savestate (2026-12-11, in the log below).
- **The wire**: 0 Reset, 1-6 joystick 1, 7-12 joystick 2, then the 93
  keys in blueMSX's key-code order. Reset is the machine's reset switch
  (blueMSX's soft reset). The keyboard is named by the international MSX
  legends; TAStudio shows Reset, joystick 1, Space, Return, the arrows,
  Esc and F1 by default.

## 4. The tests

`waterbox/run-gate.sh`, 32 checks (33 with `CHIMERA_ROOT`), on the three
C-BIOS machines with this repository's test cartridge
(tests/make-test-content.py: it turns interrupts off, counts frames, reads
the clock chip, and on three frames of four reads both joysticks and the
keyboard's nine rows into RAM, the border colour and the sound):

- each machine: native == sandbox over 900 frames (picture, sound, lag
  frames, Main RAM and VRAM), the input shaping the run, a savestate saved
  and loaded around every frame giving the same run, and turbo (half the
  frames undrawn) leaving the machine and the later pictures as they were;
- lag frames are exactly the frames less the program's own count of reads
  (381 = 900 - 519);
- each wire reaches the machine: joystick 1 Right and Button 1 read as
  0x18, joystick 2 Up as 0x01, the keys A and Space in rows 2 and 8; and
  nothing pressed reads nothing;
- Reset; the clock chip reading 2030-01-02 when the project starts then
  and 2017-05-27 by default, native == sandbox; region, cartridge type and
  border settings; another cartridge; a zipped cartridge running the same
  machine as its ROM;
- the native reference with fresh memory filled with 0x00, 0x55 and 0xAA
  giving one run on each machine (memory nobody wrote);
- a run leaving its work dir as it found it (no host files);
- what a load refuses: a missing BIOS (named), a disk or tape on C-BIOS,
  drive B alone, a zip with no ROM, an unknown machine;
- with `CHIMERA_ROOT`: through Chimera's engine, 3234 reads of the controls
  in 600 frames with 306 lag frames, and counting them moves nothing.

`waterbox/tests/run-frontend.sh`, 6 checks, in Chimera's window run headless
through projects: the cartridge, joystick 1 held, two keys held, the MSX
machine, a 50 Hz project, each byte for byte the native reference's Main
RAM; and the package's default keybinds being the window's.

Chimera's contract tests (`test-packages`): 0 failed.
`tools/check-core-texts.py`: 63 keys, every one in the tables.

Negative controls, 2026-11-15, on a throwaway copy, five sets of breaks:
(1) joystick 2 dropped, lag always read, turbo a no-op, region, border,
mapper and zip ignored, the clock start not given, the frame buffer not
cleared, a file written beside the work dir, Reset ignored, the C-BIOS
media refusal gone, and the savestate check given back the first frame's
state on every load: 12 ok, 20 failed, each break caught by its check
(the region rate check passed at first: a video chip just reset runs at
50 Hz, so a 2-frame run proved nothing; it now runs 300 frames and checks
both rates, and failed under the break); (2) every control dropped: the
three input-shaped checks and the wires check failed; (3) the native
picture changed: every native == sandbox check failed; (4) a package with
the input-poll callback ignored and, in the guest only, region, joystick 1,
keyboard and machine ignored: the engine check and four frontend checks
failed; (5) a package whose controller has another name and a native run
whose RAM differs: keybinds and the three Main RAM comparisons failed.

### The real BIOS and games

`waterbox/tests/run-local.sh`, 2026-11-15, on jaffanator01, with the
owner's BIOS files (from their retrobios set, all 17 the
copies blueMSX ships, SHA-1s in waterbox.config) and games. Each run is
native == sandbox == rerecord (15 ok, 0 failed). The frames named were
looked at.

| Machine | Game | Frames | What the frames show |
|---|---|---|---|
| MSX | Arkanoid (arkanoid.rom, 2183f07f) | 3600 | 600 "ROUND 1"; 1800 in play, score 380; 3599 the title after a game over, score 1120 |
| MSX | Grand Prix Master (aspar.cas, 21dedf77), tape | 5000 | Return at the disk ROM's date question, then `RUN"CAS:"`: 1500 the game's menu; 4999 a black screen |
| MSX2 | Arkanoid 2 (arkanoid2.mx2, 1642891b) | 3600 | 900 mode select (no input); 3599 "PLAYER 1 GAME OVER"; 600 and 1800 black screens between scenes |
| MSX2 | Grand Prix Master, tape | 5000 | `RUN"CAS:"`: 1500 the menu; 4999 the Jarama track screen |
| MSX2 | an empty disk (test.dsk, made by the tests) | 1500 + 1200 | `10 PRINT 1`, `SAVE"CHIMERA.BAS"`: Ok; the change comes out as save data `test.dsk.sav`; put back, `FILES` lists `CHIMERA .BAS` |
| MSX2+ | Lode Runner + (lode-runner-plus.zip, a70cef25) | 3600 | 1200 its title; 1800 in a level |
| MSX2+ | Shattered Decks (shattered-decks.zip, fd4ff18d) | 3600 | a blank blue screen throughout; 3571 lag frames: it never reads its controls. Every cartridge type was tried (ascii8, ascii16, konami4, konami5, MegaFlashRomScc and Plus): the same. Not run in upstream RetroArch to compare. |
| turbo R | Arkanoid 2 | 3600 | 3599 a game over, as on the MSX2 |
| turbo R | Lode Runner + | 3600 | 1800 in a level |
| turbo R | Prince of Persia, Another World, Magical Happy Really (V9990) | 1800 | a blank screen, BASIC (Another World does not start) and a blank screen: these need a V9990 video cartridge, which blueMSX-libretro does not emulate |

Through Chimera's headless runner (chimera-run), the package with the
owner's BIOS: a project per machine with a movie written by hand (Space
tapped every 120 frames, joystick 1 swept with its button), 3600 frames,
replayed in two processes and once with a savestate saved and loaded
around every frame: the same Main RAM each time, on the MSX (Arkanoid:
score 160 at frame 1500, a game over by 3599), MSX2 (Arkanoid 2: the boss
round, 1UP 200, at 1500), MSX2+ and turbo R (Lode Runner +: in its levels).

### What the tests do not prove

- The MSX with the Philips disk ROM and no disk shows the disk ROM's own
  "Enter date (M-D-Y)" question before BASIC (the MSX has no clock chip);
  the disk ROM file holds that text and no sector is read. Return goes on
  to Disk BASIC. Not compared with upstream RetroArch.
- No disk game: the owner's folders have none, so disks were run only with
  an empty disk made by the tests, saving a BASIC line. Two drives, drive
  B, and a multi-disk game are untried.
- Tapes: one game, loaded from BASIC. No game that BLOADs or CLOADs.
- Shattered Decks does not start (above). The three V9990 games cannot.
- Battery-backed cartridge memory (SRAM, FM-PAC) and the clock chip's
  memory are not exported as save data: blueMSX writes them to files only
  when the machine is switched off, which a project never does. They are
  part of every savestate.
- The C-BIOS machines are the only ones a public runner tests; the others
  are proved only here, on jaffanator01.
- The Windows and aarch64 builds and the macOS hosts are CI's; nothing was
  pushed, so CI has not run, and no movie was replayed on Windows.
- The Moonsound, SCC sound cartridges, MSX-MUSIC on/off, the mouse and
  other controllers than joysticks: not tried (the mouse, paddles and light
  guns are not offered).

## 5. Log

- 2026-11-15: the licence check, file by file; V9938.c and the MAME files
  put to the owner, who chose to accept V9938's terms and the MAME
  reading (owner, 2026-11-15). Scope decided by the owner: the four
  machines, cartridges, disks and tapes, C-BIOS.
- 2026-11-15: the core built: the adapter over libretro.c, memfs, the
  hooks, the clock start; two fixes for memory nobody wrote (the YM2413's
  filter history, the frame buffer); a memfs bug found by the disk test
  (a seek answered with the position, where upstream answers 0, so every
  disk read failed). Tests as above.
- 2026-11-15: the owner's answers before publishing (owner, 2026-11-15):
  publish it; the turbo R stays tested on MSX2-level games only (its R800
  not exercised by a game of its own), as the owner chose; Shattered Decks
  stays documented as not starting here and untried in upstream
  RetroArch; the default machine stays the MSX2 with the user's BIOS.
- 2026-12-11: the picture handed to Chimera (`g_video`) and its size
  (`g_vwidth`, `g_vheight`) are `ECL_INVISIBLE`, in no state. A Turbo seek
  runs frames without drawing them and stores states on the way; those
  states held the last picture drawn before the seek, and states stored
  after the same frames drawn held their own, so the two were not the same
  bytes and TAStudio's state history check reported them as bad. The three
  are output only: each frame drawn converts the whole picture again from
  blueMSX's frame buffer, which stays in the state. Every core's test script
  runs Chimera's check for this (user-decided, 2026-12-10):
  `engine:turbo-states` runs `chimera-run --check-turbo-states 200,400,600`
  on the test cartridge's project (C-BIOS MSX2). Measured on jaffanator01
  with Chimera 009340d4: before, every frame differed in `g_video` and in
  the page holding `g_vwidth` and `g_vheight`; after, all three are the
  same, in 1.2 s for 4 runs of 600 frames. A state at frame 600 is 514,322
  bytes before and after. Broken on purpose (`g_video` back in the state),
  the test fails naming `g_video`. Arkanoid on the C-BIOS MSX2, 600 frames
  with nothing pressed, from a local folder: the same at frames 200, 400
  and 600. No other machine or game was tried for this.
