# Building chimera-core-bluemsx

## Requirements

Linux on x86_64 or aarch64 (CI uses Ubuntu 24.04: GCC 13, meson 1.3), with
`meson ninja-build build-essential python3`, and a Chimera checkout with
miniBox's C++ guest toolchain (blueMSX has some C++ files):

```
git submodule update --init
CHIMERA=<path to a Chimera checkout>
git -C "$CHIMERA" submodule update --init extern/chimera-common-minibox
MB="$CHIMERA/extern/chimera-common-minibox"
meson setup "$MB/build/meson-cpp" "$MB" -Dguest_cpp=true && meson compile -C "$MB/build/meson-cpp"
```

The miniBox build downloads the GCC source once to build libstdc++.

## Sources

- blueMSX-libretro (`extern/bluemsx`, commit e3086eb5d36d, 2026-08-23),
  GPL-2.0-or-later with parts under other terms (LICENSE). Built: the list
  of upstream's Makefile.common, without `Src/Libretro/Timer.c` (it asks
  the host how long it has been up; `waterbox/cinterface.c` answers from
  the machine's own time) and `libretro-common/vfs/vfs_implementation.c`
  (the host's files; `waterbox/memfs.c` is the machine's own). Defines:
  upstream's `__LIBRETRO__ SINGLE_THREADED VIDEO_COLOR_TYPE_RGB565
  Z80_CUSTOM_CONFIGURATION HAVE_STDINT_H NDEBUG`.
- `patches/0001-chimera-hooks.patch`, applied at every meson configure by
  `waterbox/apply-patches.sh`.
- `embedded.c`, generated at build time by `waterbox/embed-files.py` from
  upstream's `system/bluemsx`: the seven machine descriptions, three
  software databases and C-BIOS. Nothing else from that folder is used.

## Building

```
meson setup build/meson-native -Dminibox_dir="$MB" && ninja -C build/meson-native   # run-native, run-wbx
sh waterbox/setup-guest.sh -m "$MB" && ninja -C build/meson-guest core.wbx           # the guest
./waterbox/build-package.sh -m "$MB" -r "$CHIMERA"
```

The package lands at `$CHIMERA/build/Cores/bluemsx.chimeraCore`. A package
built by hand is stamped `<commit>+local` (`-dirty` with changes, and the
applied patch counts as one); CI sets `CORE_VERSION`.

## The tests

Rebuild both flavors first: the scripts build nothing.

- `./waterbox/run-gate.sh` - native against sandbox, rerecord, turbo, lag
  frames, each control's wire, reset, the clock's start, the settings, a
  zipped cartridge, memory nobody wrote, no host files and what a load
  refuses (docs/PLAN.md, "The tests"). Ends `32 ok, 0 failed`; with
  `CHIMERA_ROOT=$CHIMERA` (a built Chimera with this package installed) it
  also runs the engine check, `33 ok`. It runs the C-BIOS machines only.
- `./waterbox/tests/run-frontend.sh --chimera-root "$CHIMERA"` - Chimera's
  window, headless, with `QT_QPA_PLATFORM=offscreen` or a private X display.
  Ends `6 ok, 0 failed`. Its work folder is `waterbox/tests/work`.
- Chimera's contract tests, on a folder holding only this package:
  `$CHIMERA/build/meson-linux/source/ui/test-packages <folder>`.
- `python3 $CHIMERA/tools/check-core-texts.py .` - every key the code and
  the declarations use is in the English table.
- `./waterbox/tests/run-local.sh` - the four machines with the real BIOS
  files and the games docs/PLAN.md names, from `tests/roms-local/` (ignored
  by git): `firmware/` holds the 17 BIOS files by blueMSX's names,
  `games/` the games by the names the script gives. Each file is checked
  by its SHA-1; one that is absent or another dump is a SKIP. Frames to look
  at are written to `waterbox/tests/local-shots/`.

## CI

`.github/workflows/chimera.yml`: for x86_64 (ubuntu-24.04) and aarch64
(ubuntu-24.04-arm), the core test script; then Chimera built from main, the
package, the frontend test script, the contract tests and the core test
script again with the engine check; the package is uploaded as
`bluemsx-<sha>-<arch>`. The daily schedule and a manual run publish a
nightly through Chimera's publish-core workflow.

## Troubleshooting

- "extern/bluemsx is not checked out": `git submodule update --init`.
- A stale guest after changing compiler flags: delete `build/meson-guest`.
- `apply-patches.sh` decides by a marker; after editing the patch, reset the
  submodule's working tree (`git -C extern/bluemsx checkout .`).
- A machine that will not start with "The firmware ... is missing": one of
  the BIOS files its description names is not given; each machine's list
  is in README.md.
