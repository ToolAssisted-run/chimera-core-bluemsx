# AGENTS.md - blueMSX core for Chimera

This repository builds blueMSX (the libretro port) as a sandboxed guest for
Chimera: the MSX, MSX2, MSX2+ and MSX turbo R. It produces one file,
`bluemsx.chimeraCore`. `docs/BUILDING.md` has the details; `docs/PLAN.md`
the reasons.

## Layout

- `extern/bluemsx/` - upstream, libretro/blueMSX-libretro, a submodule
  pinned to commit e3086eb5, never edited in place. Its `system/` folder
  holds some makers' ROMs: never package them.
- `patches/0001-chimera-hooks.patch` - every change to upstream: the hook at
  each read of the controls, the hook that sets the controls, the clock
  chip's start from the project, where the RAM and video RAM are, and the
  YM2413's filter history set at start. Applied by
  `waterbox/apply-patches.sh` (meson runs it; it checks for the marker
  `bluemsx_input_read_hook`). `Src/VideoChips/V9938.c` is never patched
  (its terms: LICENSE).
- `meson.build` - one description, two flavors: native (`run-native`,
  `run-wbx`) and guest (`core.wbx`).
- `waterbox/cinterface.c` - the adapter: a libretro frontend over
  upstream's libretro.c, and Chimera's exports. `waterbox/memfs.c` - the
  machine's files, in its own memory. `waterbox/embed-files.py` - builds
  the machine descriptions, databases and C-BIOS into the core.
- `waterbox/gate-harness.h`, `run-native.c`, `run-wbx.c` - the runners.
- `waterbox/waterbox.config`, `file_slots.json`, `default_keybinds.json`,
  `package-licenses.json`, `languages/*.json` (26 languages) - the package's
  declarations.
- `waterbox/run-gate.sh` - the core test script; `waterbox/tests/run-frontend.sh`
  - the frontend test script; `waterbox/tests/run-local.sh` - the real BIOS
  and games (local only).
- `tests/make-test-content.py` - builds the test cartridge; nothing built is
  committed.
- `tests/roms-local/` - BIOS files and games for local runs only (ignored by git).
- `licenses/` - licence texts the package carries that upstream does not.

## Commands, in order

```
MB=<chimera>/extern/chimera-common-minibox     # with build/meson-cpp built
meson setup build/meson-native -Dminibox_dir="$MB" && ninja -C build/meson-native
sh waterbox/setup-guest.sh -m "$MB" && ninja -C build/meson-guest core.wbx
./waterbox/run-gate.sh                                   # 32 ok (33 with CHIMERA_ROOT)
./waterbox/build-package.sh -m "$MB" -r <chimera>
<chimera>/build/meson-linux/source/ui/test-packages <folder with only the package>
./waterbox/tests/run-frontend.sh --chimera-root <chimera>   # 6 ok
./waterbox/tests/run-local.sh       # the BIOS files and games in tests/roms-local; SKIP when absent
```

## Rules

- Upstream changes are numbered patches; the series is all or nothing. After
  changing `patches/`, return the submodule's working tree to its pin.
  Never change `Src/VideoChips/V9938.c`: if a change to it seems needed,
  stop and ask the owner.
- Determinism is the product: no host clock, no host randomness, no
  threads, no host files (everything goes through memfs). A new check is
  broken on purpose once and seen to fail.
- Every text a person reads is a key of `waterbox/languages/*.json`, in all
  26 languages in the same commit. Control names stay as they are.
- `waterbox.config`, `file_slots.json` and `default_keybinds.json` were
  written by a script once; edit them by hand now, and keep the wire order
  in `cinterface.c` and `gate-harness.h` in step with the button list.
- Never commit a BIOS, a ROM or a game. No network code.
- Do not write `version` or `versionDate` into `waterbox.config`.
- Commits: `type(scope): what changed`, a short body with what was tested.
  Stage explicit paths. Prose is plain ASCII.
