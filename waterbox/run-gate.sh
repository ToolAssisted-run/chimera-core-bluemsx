#!/bin/bash
# The core test script: the sandboxed core (core.wbx) must give the same
# picture, sound, lag frames and memory as the native reference build (the
# same sources built for the host), frame by frame, and must survive a
# savestate saved and loaded around every frame ("rerecord").
#
# The machines it runs are the three C-BIOS ones: C-BIOS is the free MSX
# BIOS the package carries, so no ROM of anybody else's is needed or used.
# The program is this repository's own test cartridge, built from source by
# tests/make-test-content.py. What these tests do not stand in for (the
# machines with their own BIOS, disks, tapes, real games) is in
# docs/PLAN.md, "What the tests do not prove", and in tests/run-local.sh.
#
# Usage: ./run-gate.sh [-n <native build dir>] [-g <guest build dir>]
# CHIMERA_ROOT=<a Chimera checkout with this package installed> adds the
# test through Chimera's engine.
set -u

here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/.." && pwd)"
nat="$root/build/meson-native"
gst="$root/build/meson-guest"
while getopts "n:g:" opt; do
	case "$opt" in
		n) nat="$OPTARG" ;;
		g) gst="$OPTARG" ;;
		*) exit 2 ;;
	esac
done

[ -x "$nat/run-native" ] && [ -x "$nat/run-wbx" ] || {
	echo "native build missing: meson setup build/meson-native && ninja -C build/meson-native" >&2; exit 1; }
[ -f "$gst/core.wbx" ] || {
	echo "guest build missing: sh waterbox/setup-guest.sh && ninja -C build/meson-guest" >&2; exit 1; }

work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
content="$work/content"
python3 "$root/tests/make-test-content.py" "$content" || { echo "could not build the test programs" >&2; exit 1; }

digests() { grep -E '^(frames|vsync|videoHash|audioHash|audioSamples|lagFrames|domain\[)'; }
# what a turbo run can be held to: all but the whole-run picture hash, which
# a run that drew nothing for its first half cannot match
turboDigests() { grep -E '^(frames|vsync|tailVideoHash|audioHash|audioSamples|lagFrames|domain\[)'; }

ok=0
failed=0
report() { printf "%-30s %-6s %s\n" "$1" "$2" "$3"; case "$2" in PASS) ok=$((ok+1)) ;; SKIP) ;; *) failed=$((failed+1)) ;; esac; }
printf "%-30s %-6s %s\n" "Check" "Result" "Detail"
printf "%-30s %-6s %s\n" "-----" "------" "------"

# A work dir holds what the sandbox would see mounted: the files under their
# mounted names, "slots" and "settings".
#   make_wd <dir> <settings JSON> <slots JSON> <file>=<content name>...
make_wd() {
	local wd="$1" settings="$2" slots="$3"
	shift 3
	rm -rf "$wd"
	mkdir -p "$wd"
	printf '%s' "$settings" > "$wd/settings"
	printf '%s' "$slots" > "$wd/slots"
	for pair in "$@"; do
		cp "$content/${pair#*=}" "$wd/${pair%%=*}"
	done
}
cart_wd() { # dir, machine, cartridge, [more settings]
	make_wd "$1" "{\"machine\":\"$2\"${4:+,$4}}" "{\"cart\":[\"$3\"]}" "$3=$3"
}
# the test cartridge's RAM (E000-E1FF) in a Main RAM dump: page 3 is the
# last 16 KiB of a 64 KiB RAM, and the memory mapper's segment 0 on an MSX2
ram_base() { case "$1" in msx-cbios) echo $((0xE000)) ;; *) echo $((0x2000)) ;; esac; }
# byte <dump> <machine> <offset in the cartridge's RAM, from E000>
byte() { python3 -c "import sys; print(open(sys.argv[1],'rb').read()[int(sys.argv[2])+int(sys.argv[3],0)])" "$1" "$(ram_base "$2")" "$3"; }
word() { python3 -c "import sys; d=open(sys.argv[1],'rb').read(); o=int(sys.argv[2])+int(sys.argv[3],0); print(d[o]|d[o+1]<<8)" "$1" "$(ram_base "$2")" "$3"; }

# equivalence + rerecord + turbo for one work dir and schedule, and the
# input-shaped check when the schedule drives anything
#   machine_legs <name> <wd> <idle args or -> <args...>
machine_legs() {
	local name="$1" wd="$2" idle="$3"
	shift 3
	if ! "$nat/run-native" "$wd" "$@" 2>"$work/err" | digests > "$work/nat.txt"; then
		report "$name:equivalence" FAIL "native runner error: $(head -1 "$work/err")"; return
	fi
	if ! "$nat/run-wbx" "$gst/core.wbx" "$wd" "$@" 2>"$work/err" | digests > "$work/box.txt"; then
		report "$name:equivalence" FAIL "sandbox runner error: $(head -1 "$work/err")"; return
	fi
	# a run that never started reports no frame; two such runs agree on nothing
	if ! grep -q '^frames=[1-9]' "$work/box.txt"; then
		report "$name:equivalence" FAIL "the sandboxed run reported no frame: $(head -1 "$work/err")"; return
	fi
	local frames
	frames="$(sed -n 's/^frames=//p' "$work/box.txt")"
	cp "$work/box.txt" "$work/box.$name.txt"
	if cmp -s "$work/nat.txt" "$work/box.txt"; then
		report "$name:equivalence" PASS "$frames frames, native == sandbox ($(grep -c '^domain' "$work/box.txt") memory domains, $(sed -n 's/^lagFrames=//p' "$work/box.txt") lag frames)"
	else
		report "$name:equivalence" FAIL "$(diff "$work/nat.txt" "$work/box.txt" | tr '\n' ' ' | head -c 160)"; return
	fi

	if [ "$idle" != "-" ]; then
		# shellcheck disable=SC2086
		"$nat/run-wbx" "$gst/core.wbx" "$wd" $idle 2>/dev/null | digests > "$work/idle.txt"
		if cmp -s "$work/box.txt" "$work/idle.txt"; then
			report "$name:input-shaped" FAIL "the input schedule changed nothing"
		else
			report "$name:input-shaped" PASS "the input visibly shaped the machine"
		fi
	fi

	if ! "$nat/run-wbx" "$gst/core.wbx" "$wd" "$@" --rerecord 2>/dev/null | digests > "$work/rr.txt"; then
		report "$name:savestate" FAIL "rerecord runner error"
	elif cmp -s "$work/box.txt" "$work/rr.txt"; then
		report "$name:savestate" PASS "saved and loaded around every frame: the same run"
	else
		report "$name:savestate" FAIL "$(diff "$work/box.txt" "$work/rr.txt" | tr '\n' ' ' | head -c 160)"
	fi

	# Turbo: nothing drawn for the first half; the machine, the sound and the
	# second half's pictures must be what they would have been. The whole-run
	# picture hash must differ, or nothing was skipped at all.
	"$nat/run-wbx" "$gst/core.wbx" "$wd" "$@" 2>/dev/null > "$work/tnorm.raw"
	if "$nat/run-wbx" "$gst/core.wbx" "$wd" "$@" --turbo 2>/dev/null > "$work/tturbo.raw"; then
		turboDigests < "$work/tnorm.raw" > "$work/tnorm.txt"
		turboDigests < "$work/tturbo.raw" > "$work/tturbo.txt"
		if ! cmp -s "$work/tnorm.txt" "$work/tturbo.txt"; then
			report "$name:turbo" FAIL "$(diff "$work/tnorm.txt" "$work/tturbo.txt" | tr '\n' ' ' | head -c 160)"
		elif [ "$(grep -m1 '^videoHash=' "$work/tnorm.raw")" = "$(grep -m1 '^videoHash=' "$work/tturbo.raw")" ]; then
			report "$name:turbo" FAIL "the turbo run drew every frame: nothing was skipped"
		else
			report "$name:turbo" PASS "half the frames undrawn, the same machine and the same later pictures"
		fi
	else
		report "$name:turbo" FAIL "turbo runner error"
	fi
}

# a run of one work dir in both flavors that must agree, and must not be the
# run of another work dir or schedule
#   differs_leg <name> <what it must not be> <wd> <other wd> <args...>
differs_leg() {
	local name="$1" unlike="$2" wd="$3" other="$4"
	shift 4
	"$nat/run-native" "$wd" "$@" 2>/dev/null | digests > "$work/dn.txt"
	"$nat/run-wbx" "$gst/core.wbx" "$wd" "$@" 2>/dev/null | digests > "$work/db.txt"
	"$nat/run-wbx" "$gst/core.wbx" "$other" "$@" 2>/dev/null | digests > "$work/do.txt"
	if ! grep -q '^frames=[1-9]' "$work/db.txt"; then
		report "$name" FAIL "the sandboxed run reported no frame"
	elif ! cmp -s "$work/dn.txt" "$work/db.txt"; then
		report "$name" FAIL "$(diff "$work/dn.txt" "$work/db.txt" | tr '\n' ' ' | head -c 160)"
	elif cmp -s "$work/db.txt" "$work/do.txt"; then
		report "$name" FAIL "the same machine as $unlike: the setting did not reach the guest"
	else
		report "$name" PASS "native == sandbox, and not the machine $unlike makes"
	fi
}

# refuse <name> <wd> <the error key the load must give> <its argument or -> <detail>
refuse() {
	local want="$3"
	[ "$4" = - ] || want="$3"$'\037'"$4"
	if "$nat/run-wbx" "$gst/core.wbx" "$2" --frames 2 2>&1 >/dev/null | grep -qF "$want"; then
		report "$1" PASS "$5"
	else
		report "$1" FAIL "the load did not fail with $3 ${4#-}"
	fi
}

# ------------------------------------------------------------ the three machines
ex=(--frames 900 --exercise --exercise-pad2 --exercise-keys)
for m in msx2-cbios msx-cbios msx2plus-cbios; do
	cart_wd "$work/$m" "$m" msx-test.rom
	machine_legs "$m" "$work/$m" "--frames 900" "${ex[@]}"
done

# lag frames are exactly the frames the program read nothing on: it counts
# its own reads, so the frames less the reads are the lag frames
"$nat/run-wbx" "$gst/core.wbx" "$work/msx2-cbios" "${ex[@]}" --dump-domain "Main RAM" "$work/lag.ram" >/dev/null 2>&1
reads="$(word "$work/lag.ram" msx2-cbios 2)"
lag="$(sed -n 's/^lagFrames=//p' "$work/box.msx2-cbios.txt")"
if [ -n "$reads" ] && [ "$reads" -gt 300 ] && [ "$lag" = "$((900 - reads))" ]; then
	report "lag" PASS "$lag lag frames = 900 frames less the $reads on which the program read its controls"
else
	report "lag" FAIL "lagFrames=${lag:-?}, the program read on ${reads:-?} frames of 900"
fi

# each control reaches the machine through its wire: joystick 1 Right and
# Button 1, joystick 2 Up, and the keyboard's A (row 2, bit 6) and Space
# (row 8, bit 0), held through the run
"$nat/run-wbx" "$gst/core.wbx" "$work/msx2-cbios" --frames 600 --hold 4,5,7,53,81 \
	--dump-domain "Main RAM" "$work/held.ram" >/dev/null 2>&1
j1="$(byte "$work/held.ram" msx2-cbios 4)"; j2="$(byte "$work/held.ram" msx2-cbios 5)"
r2="$(byte "$work/held.ram" msx2-cbios 0x22)"; r8="$(byte "$work/held.ram" msx2-cbios 0x28)"
if [ "$j1" = 24 ] && [ "$j2" = 1 ] && [ "$r2" = 64 ] && [ "$r8" = 1 ]; then
	report "input:wires" PASS "joystick 1 read 0x18 (Right, Button 1), joystick 2 0x01 (Up), keyboard rows 2 and 8 0x40 (A) and 0x01 (Space)"
else
	report "input:wires" FAIL "joystick 1 ${j1:-?}, joystick 2 ${j2:-?}, row 2 ${r2:-?}, row 8 ${r8:-?}; expected 24, 1, 64, 1"
fi
"$nat/run-wbx" "$gst/core.wbx" "$work/msx2-cbios" --frames 600 --dump-domain "Main RAM" "$work/idle.ram" >/dev/null 2>&1
if [ "$(byte "$work/idle.ram" msx2-cbios 4)$(byte "$work/idle.ram" msx2-cbios 5)$(byte "$work/idle.ram" msx2-cbios 0x22)" = 000 ]; then
	report "input:wires:control" PASS "with nothing held the program read nothing"
else
	report "input:wires:control" FAIL "controls read that nobody pressed"
fi

# Reset: pressed once, the machine is another one from that frame on
"$nat/run-native" "$work/msx2-cbios" --frames 600 --exercise --reset-at 400 2>/dev/null | digests > "$work/rn.txt"
"$nat/run-wbx" "$gst/core.wbx" "$work/msx2-cbios" --frames 600 --exercise --reset-at 400 2>/dev/null | digests > "$work/r1.txt"
"$nat/run-wbx" "$gst/core.wbx" "$work/msx2-cbios" --frames 600 --exercise 2>/dev/null | digests > "$work/r0.txt"
if ! cmp -s "$work/rn.txt" "$work/r1.txt"; then
	report reset FAIL "native and sandbox differ after the reset"
elif cmp -s "$work/r1.txt" "$work/r0.txt"; then
	report reset FAIL "pressing Reset changed nothing"
else
	report reset PASS "pressing Reset on frame 400 changes the run, native == sandbox"
fi

# ------------------------------------------------------------ the clock
# The clock chip starts at the project's start (the sandbox's clock), in
# UTC. 2030-01-02 03:04:05 must read as day 02, month 01, year 50 (from
# 1980); with no start given, the sandbox's own 2017-05-27: year 37.
clockdate() { # dump, machine: "DD MM YY" from the clock chip's registers
	python3 -c "
import sys; d=open(sys.argv[1],'rb').read(); b=int(sys.argv[2])+0x40
r=d[b:b+13]; print('%d%d %d%d %d%d' % (r[8],r[7],r[10],r[9],r[12],r[11]))" "$1" "$(ram_base "$2")"
}
"$nat/run-wbx" "$gst/core.wbx" "$work/msx2-cbios" --frames 400 --clock-start 1893553445 --dump-domain "Main RAM" "$work/c2030.ram" >/dev/null 2>&1
"$nat/run-native" "$work/msx2-cbios" --frames 400 --clock-start 1893553445 --dump-domain "Main RAM" "$work/c2030n.ram" >/dev/null 2>&1
"$nat/run-wbx" "$gst/core.wbx" "$work/msx2-cbios" --frames 400 --dump-domain "Main RAM" "$work/c2017.ram" >/dev/null 2>&1
d30="$(clockdate "$work/c2030.ram" msx2-cbios)"; d17="$(clockdate "$work/c2017.ram" msx2-cbios)"
if [ "$d30" = "02 01 50" ] && [ "$d17" = "27 05 37" ] && cmp -s "$work/c2030.ram" "$work/c2030n.ram"; then
	report "clock:start" PASS "the clock chip reads 2030-01-02 when the project starts then, 2017-05-27 by default; native == sandbox"
else
	report "clock:start" FAIL "read '$d30' and '$d17'; expected '02 01 50' and '27 05 37' (day month year-1980), or native differs"
fi

# ------------------------------------------------------------ settings
cart_wd "$work/pal" msx2-cbios msx-test.rom '"region":"pal"'
differs_leg settings:region "60 Hz" "$work/pal" "$work/msx2-cbios" --frames 300 --exercise
# after the BIOS has set the video chip up (a chip just reset runs at 50 Hz,
# so a short run proves nothing)
if "$nat/run-wbx" "$gst/core.wbx" "$work/pal" --frames 300 2>/dev/null | grep -q '^vsync=21477270/428184$' \
	&& "$nat/run-wbx" "$gst/core.wbx" "$work/msx2-cbios" --frames 300 2>/dev/null | grep -q '^vsync=21477270/358416$'; then
	report settings:region:rate PASS "after 300 frames 50 Hz runs at 21477270/428184 frames a second, Automatic (C-BIOS: 60 Hz) at 21477270/358416"
else
	report settings:region:rate FAIL "50 Hz does not report 21477270/428184, or Automatic does not report 21477270/358416, after 300 frames"
fi
cart_wd "$work/mapper" msx2-cbios msx-test.rom '"mapper":"ascii16"'
differs_leg settings:mapper "the automatic cartridge type" "$work/mapper" "$work/msx2-cbios" --frames 300 --exercise
cart_wd "$work/crop" msx2-cbios msx-test.rom '"border":"cropped"'
if "$nat/run-wbx" "$gst/core.wbx" "$work/crop" --frames 10 --screenshot "$work/crop.tga" >/dev/null 2>&1 \
	&& python3 -c "import sys; d=open(sys.argv[1],'rb').read(18); sys.exit(0 if (d[12]|d[13]<<8, d[14]|d[15]<<8) == (256, 192) else 1)" "$work/crop.tga"; then
	report settings:border PASS "the cropped border makes a 256x192 picture"
else
	report settings:border FAIL "the cropped border did not make a 256x192 picture"
fi
cart_wd "$work/other" msx2-cbios msx-test2.rom
differs_leg cartridge "the other cartridge" "$work/other" "$work/msx2-cbios" --frames 300

# a zipped cartridge: its first ROM is the cartridge, the same machine as
# the ROM itself
cart_wd "$work/zip" msx2-cbios msx-test.zip
"$nat/run-native" "$work/zip" "${ex[@]}" 2>/dev/null | digests > "$work/zn.txt"
"$nat/run-wbx" "$gst/core.wbx" "$work/zip" "${ex[@]}" 2>/dev/null | digests > "$work/zb.txt"
if grep -q '^frames=900' "$work/zb.txt" && cmp -s "$work/zn.txt" "$work/zb.txt" && cmp -s "$work/zb.txt" "$work/box.msx2-cbios.txt"; then
	report cartridge:zip PASS "the ROM in a zip runs the machine the ROM itself does, native == sandbox"
else
	report cartridge:zip FAIL "the zipped cartridge's run is not the ROM's"
fi

# ------------------------------------------------------------ memory nobody wrote
# The native reference with fresh memory filled three ways must give one
# run: a machine that read memory nobody wrote would follow the fill.
for m in msx2-cbios msx-cbios msx2plus-cbios; do
	for p in 0 85 170; do
		MALLOC_PERTURB_=$p "$nat/run-native" "$work/$m" "${ex[@]}" 2>/dev/null | digests > "$work/p$p.txt"
	done
	if cmp -s "$work/p0.txt" "$work/p85.txt" && cmp -s "$work/p0.txt" "$work/p170.txt" && grep -q '^frames=900' "$work/p0.txt"; then
		report "$m:unwritten-memory" PASS "fresh memory filled with 0x00, 0x55 and 0xAA: one run"
	else
		report "$m:unwritten-memory" FAIL "the run follows what fresh memory holds: $(diff "$work/p0.txt" "$work/p85.txt" | head -2 | tr '\n' ' ')"
	fi
done

# ------------------------------------------------------------ no host files
# Everything the machine writes stays in its memory (waterbox/memfs.c): a
# run leaves its work dir as it found it.
before="$(cd "$work/msx2-cbios" && ls -la --time-style=+%s . | sha1sum)"
"$nat/run-native" "$work/msx2-cbios" "${ex[@]}" >/dev/null 2>&1
after="$(cd "$work/msx2-cbios" && ls -la --time-style=+%s . | sha1sum)"
if [ "$before" = "$after" ]; then
	report host:files PASS "900 frames left the work dir as it was"
else
	report host:files FAIL "the run changed the files around it"
fi

# ------------------------------------------------------------ what a load refuses
make_wd "$work/nobios" '{"machine":"msx2"}' '{"cart":["msx-test.rom"]}' msx-test.rom=msx-test.rom
refuse refuse:no-bios "$work/nobios" "error.no_firmware" MSX2.rom "the MSX2 without its BIOS is refused, the file named"
make_wd "$work/cbdisk" '{"machine":"msx2-cbios"}' '{"disk1":["test.dsk"]}' test.dsk=test.dsk
refuse refuse:cbios-disk "$work/cbdisk" "error.cbios_media" - "a disk on a C-BIOS machine is refused"
make_wd "$work/b-alone" '{"machine":"msx2-cbios"}' '{"disk2":["test.dsk"]}' test.dsk=test.dsk
refuse refuse:disk-b-alone "$work/b-alone" "error.disk2_alone" - "a disk in drive B with none in drive A is refused"
cart_wd "$work/norom" msx2-cbios no-rom.zip
refuse refuse:zip-no-rom "$work/norom" "error.zip_no_rom" - "a zip with no ROM in it is refused"
make_wd "$work/badmachine" '{"machine":"msx3"}' '{}'
refuse refuse:machine "$work/badmachine" "error.machine_unknown" msx3 "a machine the core does not have is refused, named"

# ------------------------------------------------------------ Chimera's engine
# Each read of the controls reaches Chimera as it happens (a Lua script's
# event.oninputpoll runs there): at least one for every frame that is not a
# lag frame, and counting them moves nothing. Needs CHIMERA_ROOT, a Chimera
# checkout with this core's package installed in it.
runner="${CHIMERA_ROOT:-}/build/meson-linux/chimera-run"
package="${CHIMERA_ROOT:-}/build/Cores/bluemsx.chimeraCore"
if [ -n "${CHIMERA_ROOT:-}" ] && [ -x "$runner" ] && [ -f "$package" ]; then
	cart="$content/msx-test.rom"
	set_cb=(--settings '{"machine":"msx2-cbios"}')
	# a game runs only in a project: one with no input, to record 600 idle
	# frames in, then one of those frames
	"$runner" --new-project "$work/none.chimeraProject" "$package" "$cart" "${set_cb[@]}" > "$work/none.make.log" 2>&1
	"$runner" --project "$work/none.chimeraProject" "$package" --files "$content" \
		--frames 600 --record "$work/idle.txt" > "$work/idle.log" 2>&1
	"$runner" --new-project "$work/e.chimeraProject" "$package" "$cart" "$work/idle.txt" "${set_cb[@]}" > "$work/e.make.log" 2>&1
	"$runner" --project "$work/e.chimeraProject" "$package" --files "$content" \
		--dump "Main RAM=$work/plain.ram" --meta "$work/plain.meta" > "$work/plain.log" 2>&1
	"$runner" --project "$work/e.chimeraProject" "$package" --files "$content" --count-input-polls \
		--dump "Main RAM=$work/polls.ram" --meta "$work/polls.meta" > "$work/polls.log" 2>&1
	polls=$(sed -n 's/^inputPolls=//p' "$work/polls.meta" 2> /dev/null)
	lags=$(sed -n 's/^lagFrames=//p' "$work/polls.meta" 2> /dev/null)
	frames=$(sed -n 's/^frames=//p' "$work/polls.meta" 2> /dev/null)
	if [ "${polls:-none}" != none ] && [ "${frames:-0}" = 600 ] && [ "${lags:-600}" -lt 600 ] \
		&& [ "${polls:-0}" -ge $(( 600 - ${lags:-600} )) ] && [ -s "$work/plain.ram" ] && cmp -s "$work/plain.ram" "$work/polls.ram"; then
		report "engine:input-polls" PASS "$polls reads of the controls in 600 frames, $lags lag frames; Main RAM is the run's without counting"
	else
		report "engine:input-polls" FAIL "inputPolls=${polls:-missing} frames=${frames:-?} lagFrames=${lags:-?}, or counting moved Main RAM: $(tail -1 "$work/polls.log" 2> /dev/null)"
	fi
	# Chimera's turbo states check: a state stored after frames run without
	# drawing, as a Turbo seek runs them, is the one stored after them drawn
	if "$runner" --project "$work/e.chimeraProject" "$package" --files "$content" \
		--check-turbo-states 200,400,600 > "$work/turbo.log" 2>&1; then
		report "engine:turbo-states" PASS "states stored at frames 200, 400 and 600 run without drawing are the ones stored drawing them"
	else
		report "engine:turbo-states" FAIL "$(grep -c ': the same' "$work/turbo.log") of 3 the same; differs in $(sed -n 's/^turbo-states   0x[0-9a-f]*, [^:]*: //p' "$work/turbo.log" | sort -u | paste -sd ';')"
	fi
else
	report "engine:input-polls" SKIP "needs CHIMERA_ROOT with build/meson-linux/chimera-run and build/Cores/bluemsx.chimeraCore"
	report "engine:turbo-states" SKIP "needs CHIMERA_ROOT with build/meson-linux/chimera-run and build/Cores/bluemsx.chimeraCore"
fi

echo ""
echo "$ok ok, $failed failed"
[ "$failed" -gt 0 ] && exit 1
exit 0
