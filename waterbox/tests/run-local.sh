#!/bin/bash
# The owner's real BIOS files and games, from tests/roms-local (copied there
# by hand, never committed; see docs/BUILDING.md): each run must be the same
# machine native and sandboxed, and with a savestate saved and loaded
# before every frame (native == sandbox == rerecord), and the program must
# have read its controls. Frames to look at are saved in
# waterbox/tests/local-shots/ (ignored by git).
#
#   tests/roms-local/firmware/<the 17 BIOS files, by the names blueMSX gives them>
#   tests/roms-local/games/<the files named below>
#
# A file that is absent, or not the dump named by its SHA-1, is a SKIP for
# the runs that need it, never a pass.
#
# Usage: ./run-local.sh [<pattern>]   (after building build/meson-native and
# build/meson-guest; with a pattern, only the runs whose names hold it)
set -u
here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
nat="$root/build/meson-native"
gst="$root/build/meson-guest/core.wbx"
fw="$root/tests/roms-local/firmware"
games="$root/tests/roms-local/games"
shots="$here/local-shots"
mkdir -p "$shots"
only="${1:-}"

ok=0; failed=0; skipped=0
report() { printf "%-34s %-6s %s\n" "$1" "$2" "$3"; case "$2" in PASS) ok=$((ok+1)) ;; FAIL) failed=$((failed+1)) ;; SKIP) skipped=$((skipped+1)) ;; esac; }
digests() { grep -E '^(frames|vsync|videoHash|audioHash|audioSamples|lagFrames|domain\[)'; }
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

# the BIOS files each machine's description names, and their SHA-1s
declare -A SHA=(
	[MSX.rom]=e998f0c441f4f1800ef44e42cd1659150206cf79 [MSX2.rom]=6103b39f1e38d1aa2d84b1c3219c44f1abb5436e
	[MSX2EXT.rom]=5c1f9c7fb655e43d38e5dd1fcc6b942b2ff68b02 [MSX2P.rom]=e90f80a61d94c617850c415e12ad70ac41e66bb7
	[MSX2PEXT.rom]=fe0254cbfc11405b79e7c86c7769bd6322b04995 [MSX2PMUS.rom]=6354ccc5c100b1c558c9395fa8c00784d2e9b0a3
	[MSXTR.ROM]=242e73d8284a012b275c0a266844ebbc4269d787 [MSXTREXT.ROM]=018d7a5222f28514908fb1b1513286a6558a6d05
	[MSXTRMUS.ROM]=6aea1aef5ec31c1826c22edf580525f93baad425 [MSXTROPT.ROM]=b4433a3975c57dd440d6bf12dbd28b2ac1b90ef4
	[KANJI.rom]=5aff2d9b6efc723bc395b0f96f0adfa83cc54a49 [MSXKANJI.rom]=dcc3a67732aa01c4f2ee8d1ad886444a4dbafe06
	[MSXDOS23.ROM]=0527fb75775caa76c7eca8d449938ace83d36e96 [XBASIC2.rom]=47370bec7ca1f0615a54eda548b07fbc0c7ef398
	[MOONSOUND.rom]=32760893ce06dbe3930627755ba065cc3d8ec6ca [PHILIPSDISK.rom]=c3efedda7ab947a06d9345f7b8261076fa7ceeef
	[PANASONICDISK.rom]=7ed7c55e0359737ac5e68d38cb6903f9e5d7c2b6
)
declare -A NEEDS=(
	[msx]="MSX.rom PHILIPSDISK.rom"
	[msx2]="MSX2.rom MSX2EXT.rom MSX2PMUS.rom PHILIPSDISK.rom XBASIC2.rom MOONSOUND.rom"
	[msx2plus]="MSX2P.rom MSX2PEXT.rom MSX2PMUS.rom KANJI.rom MSXKANJI.rom PANASONICDISK.rom XBASIC2.rom MOONSOUND.rom"
	[turbor]="MSXTR.ROM MSXTREXT.ROM MSXTRMUS.ROM MSXTROPT.ROM KANJI.rom MSXKANJI.rom MSXDOS23.ROM XBASIC2.rom MOONSOUND.rom"
)
# the games, by the names they are kept under here, and their SHA-1s
declare -A GAME=(
	[arkanoid.rom]=2183f07fa3ba87360100b2fa21fda0f55c0f8814
	[arkanoid2.mx2]=1642891b693df616f27431299352e1d7750ac94b
	[aspar.cas]=21dedf778abbb12bc02edbb423d4c7d2614de6aa
	[lode-runner-plus.zip]=a70cef251f98aa4da26ddf2edb066a110c655ced
	[shattered-decks.zip]=fd4ff18d7b4b146d635cdf271118d380ad4b422d
	[prince-of-persia-v9990.zip]=488c5ecd8b713d34cd84961793a8e8756f176271
	[another-world-v9990.zip]=2004163c76958e02e46e6328882c5e9491ab3472
	[magical-happy-really-v9990.zip]=34160885ada8f8947d628a6fbef2c0ff5be75e53
)
sha() { sha1sum < "$1" | cut -d' ' -f1; }
have_machine() { # machine: every BIOS file there, each the right dump
	local f
	for f in ${NEEDS[$1]}; do
		[ -f "$fw/$f" ] && [ "$(sha "$fw/$f")" = "${SHA[$f]}" ] || return 1
	done
}
have_game() { [ -f "$games/$1" ] && [ "$(sha "$games/$1")" = "${GAME[$1]}" ]; }

# wd <dir> <machine> <slots JSON> <game file>...: a work dir with the machine's BIOS
wd() {
	local d="$1" m="$2" slots="$3"
	shift 3
	rm -rf "$d"; mkdir -p "$d"
	printf '{"machine":"%s"}' "$m" > "$d/settings"
	printf '%s' "$slots" > "$d/slots"
	local f
	for f in ${NEEDS[$m]}; do cp "$fw/$f" "$d/"; done
	for f in "$@"; do cp "$games/$f" "$d/"; done
}

# three_runs <name> <work dir> <frames> <screenshot frames> <harness options...>
three_runs() {
	local name="$1" d="$2" n="$3" at="$4"
	shift 4
	"$nat/run-native" "$d" --frames "$n" "$@" 2>/dev/null | digests > "$work/n.txt"
	"$nat/run-wbx" "$gst" "$d" --frames "$n" "$@" 2>"$work/b.err" | digests > "$work/b.txt"
	"$nat/run-wbx" "$gst" "$d" --frames "$n" "$@" --rerecord 2>/dev/null | digests > "$work/r.txt"
	local lag; lag="$(sed -n 's/^lagFrames=//p' "$work/b.txt")"
	if grep -q "^frames=$n" "$work/b.txt" && cmp -s "$work/n.txt" "$work/b.txt" && cmp -s "$work/b.txt" "$work/r.txt" \
		&& [ "${lag:-$n}" -lt "$n" ]; then
		report "$name" PASS "$n frames, native == sandbox == rerecord, $lag lag frames"
	else
		report "$name" FAIL "the three runs differ, or the program never read its controls (lag ${lag:-?}): $(head -1 "$work/b.err")"
	fi
	local f
	for f in $at; do
		"$nat/run-wbx" "$gst" "$d" --frames $((f + 1)) "$@" --screenshot-at "$f" --screenshot "$shots/$name-$f.tga" >/dev/null 2>&1
	done
}

# play <name> <machine> <slot> <game> <frames> <screenshot frames> <harness options...>
play() {
	local name="$1" m="$2" slot="$3" g="$4"
	shift 4
	case "$name" in *"$only"*) ;; *) return ;; esac
	if ! have_machine "$m"; then report "$name" SKIP "the $m BIOS files are not all in tests/roms-local/firmware"; return; fi
	if ! have_game "$g"; then report "$name" SKIP "needs tests/roms-local/games/$g, SHA-1 ${GAME[$g]}"; return; fi
	wd "$work/$name" "$m" "{\"$slot\":[\"$g\"]}" "$g"
	three_runs "$name" "$work/$name" "$@"
}

SPACE=81  # the wire of the keyboard's Space
# Each game with joystick 1 moved by the harness's pattern and Space tapped
# every 120 frames, which starts these games from their title screens.
play msx:arkanoid msx cart arkanoid.rom 3600 "600 1800 3599" --exercise --tap $SPACE 120
play msx2:arkanoid2 msx2 cart arkanoid2.mx2 3600 "600 1800 3599" --exercise --tap $SPACE 120
play msx2plus:lode-runner-plus msx2plus cart lode-runner-plus.zip 3600 "600 1800 3599" --exercise --tap $SPACE 120
play msx2plus:shattered-decks msx2plus cart shattered-decks.zip 3600 "600 1800 3599" --exercise --tap $SPACE 120
play turbor:arkanoid2 turbor cart arkanoid2.mx2 3600 "600 1800 3599" --exercise --tap $SPACE 120
play turbor:lode-runner-plus turbor cart lode-runner-plus.zip 3600 "600 1800 3599" --exercise --tap $SPACE 120
# games for a V9990 video cartridge, which blueMSX does not emulate: run to
# see what they do, not as a claim that they work
play turbor:prince-of-persia-v9990 turbor cart prince-of-persia-v9990.zip 1800 "600 1799" --exercise --tap $SPACE 120
play turbor:another-world-v9990 turbor cart another-world-v9990.zip 1800 "600 1799" --exercise --tap $SPACE 120
play turbor:magical-happy-v9990 turbor cart magical-happy-really-v9990.zip 1800 "600 1799" --exercise --tap $SPACE 120
# a tape, loaded from BASIC: on the MSX2 straight away, on the MSX past the
# disk ROM's question for the date (no clock chip there)
play msx2:aspar-tape msx2 tape aspar.cas 5000 "1500 4999" --type 600 'RUN"CAS:"|'
play msx:aspar-tape msx tape aspar.cas 5000 "1500 4999" --type 700 '|RUN"CAS:"|'

# ------------------------------------------------------------ disks
# An empty disk on the MSX2: a BASIC line saved to it, the change coming out
# as save data a second later, and that save data put back showing the file.
case "msx2:disk" in *"$only"*) disk=1 ;; *) disk=0 ;; esac
if [ "$disk" = 0 ]; then
	:
elif have_machine msx2; then
	python3 "$root/tests/make-test-content.py" "$work/content" >/dev/null
	rm -rf "$work/disk"; mkdir -p "$work/disk"
	printf '{"machine":"msx2"}' > "$work/disk/settings"
	printf '{"disk1":["test.dsk"]}' > "$work/disk/slots"
	for f in ${NEEDS[msx2]}; do cp "$fw/$f" "$work/disk/"; done
	cp "$work/content/test.dsk" "$work/disk/"
	save=(--frames 1500 --type 600 '10 PRINT 1|SAVE"CHIMERA.BAS"|')
	three_runs msx2:disk-save "$work/disk" 1500 "1499" --type 600 '10 PRINT 1|SAVE"CHIMERA.BAS"|'
	mkdir -p "$work/sd.n" "$work/sd.b"
	"$nat/run-native" "$work/disk" "${save[@]}" --savedata-out "$work/sd.n" >/dev/null 2>&1
	"$nat/run-wbx" "$gst" "$work/disk" "${save[@]}" --savedata-out "$work/sd.b" >/dev/null 2>&1
	nsd="$(find "$work/sd.b" -type f | wc -l)"
	if [ "$nsd" -ge 1 ] && diff -r "$work/sd.n" "$work/sd.b" >/dev/null; then
		report msx2:disk-savedata PASS "$nsd file(s) out ($(cd "$work/sd.b" && ls | tr '\n' ' ')), native == sandbox"
	else
		report msx2:disk-savedata FAIL "$nsd files; native and sandbox differ or nothing came out"
	fi
	# the save data back in, and FILES lists what was saved
	rm -rf "$work/disk2"; cp -r "$work/disk" "$work/disk2"
	sdname="$(cd "$work/sd.b" && ls | head -1)"
	cp "$work/sd.b/$sdname" "$work/disk2/"
	printf '{"disk1":["test.dsk"],"savedata":["%s"]}' "$sdname" > "$work/disk2/slots"
	three_runs msx2:disk-savedata-back "$work/disk2" 1200 "1199" --type 600 'FILES|'
	"$nat/run-wbx" "$gst" "$work/disk" --frames 1200 --type 600 'FILES|' --screenshot-at 1199 --screenshot "$shots/msx2:disk-nosavedata-1199.tga" >/dev/null 2>&1
	"$nat/run-wbx" "$gst" "$work/disk" --frames 1200 --type 600 'FILES|' 2>/dev/null | digests > "$work/nosd.txt"
	if ! cmp -s "$work/nosd.txt" "$work/b.txt"; then
		report msx2:disk-savedata-differs PASS "with the save data the machine is not the one without it"
	else
		report msx2:disk-savedata-differs FAIL "the save data changed nothing"
	fi
else
	report msx2:disk-save SKIP "the msx2 BIOS files are not all in tests/roms-local/firmware"
fi

echo
echo "$ok ok, $failed failed, $skipped skipped (frames to look at: waterbox/tests/local-shots/)"
[ "$failed" -eq 0 ]
