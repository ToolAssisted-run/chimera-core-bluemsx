#!/usr/bin/env python3
# Builds the test programs the test scripts run, from this file alone: no
# ROM of anybody else's is used or needed. Nothing built is committed.
#
#   msx-test.rom   a 16 KiB MSX cartridge. It turns interrupts off (so the
#                  BIOS never reads the keyboard behind its back) and, on
#                  each frame the video chip ends, counts the frame, reads
#                  the clock chip's 13 registers into RAM and, on three
#                  frames of four, reads both joysticks and the keyboard's
#                  nine rows: what it read goes to RAM (a history of 256
#                  frames), to the border's colour and to the sound chip's
#                  pitch. On every fourth frame it reads nothing, so those
#                  are lag frames.
#   msx-test2.rom  the same program, one byte different (a marker in RAM),
#                  for the tests that need a second, different cartridge.
#   test.dsk       a 720 KiB disk image (an empty MSX-DOS format), for the
#                  tests of the disk drives and their save data.
#   msx-test.zip   msx-test.rom zipped, after a text file: the core takes
#                  the first ROM in a zip.
#   no-rom.zip     a zip with a text file and nothing else.
#
# RAM the cartridge writes (all in page 3):
#   E000-E001 frames counted       E002-E003 reads of the controls
#   E004 joystick 1 (bits: up, down, left, right, button 1, button 2)
#   E005 joystick 2                E006 the marker (1 or 2)
#   E020-E028 keyboard rows 0-8 (a bit set: a key down)
#   E040-E04C the clock chip's registers 0-12 (block 0: the time and date)
#   E100-E1FF what was read, one byte a frame (frame number mod 256)
#
# Usage: make-test-content.py <output directory>
import os
import sys
import zipfile


class Asm:
    def __init__(self, org):
        self.org = org
        self.code = bytearray()
        self.labels = {}
        self.fixups = []  # (offset, label, kind)

    def here(self):
        return self.org + len(self.code)

    def label(self, name):
        self.labels[name] = self.here()

    def b(self, *bs):
        self.code += bytes(bs)

    def w(self, v):
        self.b(v & 0xFF, (v >> 8) & 0xFF)

    def jr(self, op, name):
        self.b(op, 0)
        self.fixups.append((len(self.code) - 1, name, "rel"))

    def jp(self, op, name):
        self.b(op, 0, 0)
        self.fixups.append((len(self.code) - 2, name, "abs"))

    def finish(self):
        for off, name, kind in self.fixups:
            target = self.labels[name]
            if kind == "rel":
                d = target - (self.org + off + 1)
                assert -128 <= d <= 127, name
                self.code[off] = d & 0xFF
            else:
                self.code[off] = target & 0xFF
                self.code[off + 1] = target >> 8
        return bytes(self.code)


def psg(a, reg, value):
    a.b(0x3E, reg, 0xD3, 0xA0, 0x3E, value, 0xD3, 0xA1)  # ld a,reg; out (A0),a; ld a,v; out (A1),a


def cartridge(marker):
    a = Asm(0x4000)
    a.b(ord("A"), ord("B"))
    a.w(0x4010)          # INIT
    a.code += bytes(12)  # STATEMENT, DEVICE, TEXT, reserved
    assert a.here() == 0x4010
    a.b(0xF3)                    # di
    a.b(0x31); a.w(0xF000)       # ld sp,F000
    psg(a, 7, 0xBE)              # tone A on; port A input, port B output
    psg(a, 8, 0x0F)              # channel A at full volume
    psg(a, 1, 0x00)
    # clear E000-E1FF
    a.b(0x21); a.w(0xE000)       # ld hl,E000
    a.b(0x01); a.w(0x0200)       # ld bc,0200
    a.label("clr")
    a.b(0x36, 0x00, 0x23, 0x0B)  # ld (hl),0; inc hl; dec bc
    a.b(0x78, 0xB1)              # ld a,b; or c
    a.jr(0x20, "clr")
    a.b(0x3E, marker, 0x32); a.w(0xE006)  # ld a,marker; ld (E006),a

    a.label("loop")
    a.label("wait")
    a.b(0xDB, 0x99, 0xE6, 0x80)  # in a,(99); and 80
    a.jr(0x28, "wait")           # jr z,wait
    a.b(0x2A); a.w(0xE000)       # ld hl,(E000)
    a.b(0x23)                    # inc hl
    a.b(0x22); a.w(0xE000)       # ld (E000),hl
    # the clock chip, registers 0-12 of block 0
    a.b(0x0E, 0x00)              # ld c,0
    a.label("rtc")
    a.b(0x79, 0xD3, 0xB4)        # ld a,c; out (B4),a
    a.b(0xDB, 0xB5, 0xE6, 0x0F)  # in a,(B5); and 0F
    a.b(0x59, 0x16, 0x00)        # ld e,c; ld d,0
    a.b(0x21); a.w(0xE040)       # ld hl,E040
    a.b(0x19, 0x77)              # add hl,de; ld (hl),a
    a.b(0x0C, 0x79, 0xFE, 13)    # inc c; ld a,c; cp 13
    a.jr(0x20, "rtc")
    # one frame in four reads nothing
    a.b(0x3A); a.w(0xE000)       # ld a,(E000)
    a.b(0xE6, 0x03)              # and 3
    a.jp(0xCA, "loop")           # jp z,loop
    # joystick 1, then 2
    psg(a, 15, 0x0F)
    a.b(0x3E, 14, 0xD3, 0xA0, 0xDB, 0xA2, 0x2F, 0xE6, 0x3F)  # sel 14; in a,(A2); cpl; and 3F
    a.b(0x32); a.w(0xE004)
    a.b(0x47)                    # ld b,a
    psg(a, 15, 0x4F)
    a.b(0x3E, 14, 0xD3, 0xA0, 0xDB, 0xA2, 0x2F, 0xE6, 0x3F)
    a.b(0x32); a.w(0xE005)
    a.b(0x07, 0x07, 0xA8, 0x47)  # rlca; rlca; xor b; ld b,a
    # the keyboard's rows 0-8
    a.b(0x0E, 0x00)              # ld c,0
    a.label("kb")
    a.b(0xDB, 0xAA, 0xE6, 0xF0, 0xB1, 0xD3, 0xAA)  # in a,(AA); and F0; or c; out (AA),a
    a.b(0xDB, 0xA9, 0x2F)        # in a,(A9); cpl
    a.b(0x59, 0x16, 0x00)        # ld e,c; ld d,0
    a.b(0x21); a.w(0xE020)
    a.b(0x19, 0x77)              # add hl,de; ld (hl),a
    a.b(0xA8, 0x07, 0x47)        # xor b; rlca; ld b,a
    a.b(0x0C, 0x79, 0xFE, 9)     # inc c; ld a,c; cp 9
    a.jr(0x20, "kb")
    # what was read: history, border colour, pitch
    a.b(0x3A); a.w(0xE000)
    a.b(0x5F, 0x16, 0x00)        # ld e,a; ld d,0
    a.b(0x21); a.w(0xE100)
    a.b(0x19, 0x70)              # add hl,de; ld (hl),b
    a.b(0x78, 0xE6, 0x0F, 0xD3, 0x99, 0x3E, 0x87, 0xD3, 0x99)  # border = b & 15 (VDP register 7)
    a.b(0x3E, 0x00, 0xD3, 0xA0, 0x78, 0xF6, 0x20, 0xD3, 0xA1)  # PSG 0 = b | 20
    a.b(0x2A); a.w(0xE002)
    a.b(0x23)
    a.b(0x22); a.w(0xE002)
    a.jp(0xC3, "loop")
    rom = a.finish()
    return rom + bytes(0x4000 - len(rom))


def empty_disk():
    # 720 KiB, double sided, 9 sectors a track: an MSX-DOS boot sector with
    # its BIOS parameter block, two FATs and an empty root directory
    disk = bytearray(737280)
    boot = bytearray(512)
    # a jump past the parameter block to a RET: Disk BASIC runs the boot
    # sector's code at start, and an empty disk returns from it at once
    boot[0:3] = bytes([0xEB, 0x3C, 0x90])
    boot[0x3E] = 0xC9
    boot[3:11] = b"CHIMERA "
    bpb = [(11, 512, 2), (13, 2, 1), (14, 1, 2), (16, 2, 1), (17, 112, 2), (19, 1440, 2),
           (21, 0xF9, 1), (22, 3, 2), (24, 9, 2), (26, 2, 2)]
    for off, value, size in bpb:
        boot[off:off + size] = value.to_bytes(size, "little")
    disk[0:512] = boot
    for fat in (1, 4):
        disk[fat * 512:fat * 512 + 3] = bytes([0xF9, 0xFF, 0xFF])
    return bytes(disk)


def main():
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    open(os.path.join(out, "msx-test.rom"), "wb").write(cartridge(1))
    open(os.path.join(out, "msx-test2.rom"), "wb").write(cartridge(2))
    open(os.path.join(out, "test.dsk"), "wb").write(empty_disk())
    fixed = (1980, 1, 1, 0, 0, 0)
    with zipfile.ZipFile(os.path.join(out, "msx-test.zip"), "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr(zipfile.ZipInfo("readme.txt", fixed), "a test cartridge\n")
        z.writestr(zipfile.ZipInfo("msx-test.rom", fixed), cartridge(1))
    with zipfile.ZipFile(os.path.join(out, "no-rom.zip"), "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr(zipfile.ZipInfo("readme.txt", fixed), "no cartridge here\n")


if __name__ == "__main__":
    main()
