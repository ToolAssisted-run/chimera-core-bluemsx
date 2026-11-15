# chimera-core-bluemsx

[blueMSX](http://www.bluemsx.com/) by Daniel Vik and the blueMSX team, as
its libretro port ([blueMSX-libretro](https://github.com/libretro/blueMSX-libretro)),
made a core for [Chimera](https://github.com/ToolAssisted-run/chimera),
the tool-assisted speedrun frontend: the **MSX**, **MSX2**, **MSX2+** and
**MSX turbo R**, with cartridges, disks (.dsk) and tapes (.cas), two
joysticks and the whole keyboard.

The package, `bluemsx.chimeraCore`, goes in Chimera's Cores folder. The
setting Machine picks the computer.

## What you bring

- The BIOS files of the machine you choose, by the names blueMSX gives them
  (its `Machines/Shared Roms` folder). Chimera checks each by its SHA-1:
  only the copies blueMSX itself uses are taken.
  - MSX: `MSX.rom`, `PHILIPSDISK.rom`.
  - MSX2: `MSX2.rom`, `MSX2EXT.rom`, `MSX2PMUS.rom`, `PHILIPSDISK.rom`,
    `XBASIC2.rom`, `MOONSOUND.rom`.
  - MSX2+: `MSX2P.rom`, `MSX2PEXT.rom`, `MSX2PMUS.rom`, `KANJI.rom`,
    `MSXKANJI.rom`, `PANASONICDISK.rom`, `XBASIC2.rom`, `MOONSOUND.rom`.
  - MSX turbo R: `MSXTR.ROM`, `MSXTREXT.ROM`, `MSXTRMUS.ROM`,
    `MSXTROPT.ROM`, `KANJI.rom`, `MSXKANJI.rom`, `MSXDOS23.ROM`,
    `XBASIC2.rom`, `MOONSOUND.rom`.
- Or nothing: the MSX, MSX2 and MSX2+ machines "with C-BIOS" use C-BIOS,
  a free BIOS built into the package. It runs cartridges, not disks or
  tapes.
- Your games: cartridges (.rom, .mx1, .mx2, .ri, or a .zip holding one),
  disk images (.dsk, two drives) and tape images (.cas).

Nothing of Microsoft's or of any maker is in this repository or the package.

## More

- [docs/BUILDING.md](docs/BUILDING.md): building, the tests, CI.
- [docs/PLAN.md](docs/PLAN.md): the design decisions and what was tested.
- [AGENTS.md](AGENTS.md): the short operating guide.
- [LICENSE](LICENSE): MIT for this repository's own files. The package is
  blueMSX, GPL-2.0-or-later, with one part under its own terms: the V9938
  command engine, which may be used only in MSX emulators (LICENSE says
  what that means).
