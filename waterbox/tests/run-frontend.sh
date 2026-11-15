#!/bin/bash
# The frontend test script: the blueMSX package in Chimera's window, run
# headless (no display), through a project made with chimera-run, as a
# person opens a game. Each run's memory must be byte for byte the native
# reference's after the same frames:
#   cart:frontend        the test cartridge on the MSX2 with C-BIOS, nothing pressed
#   input:frontend       the same, holding joystick 1's Right and Button 1
#   keyboard:frontend    the same, holding the keyboard's A and Space
#   settings:machine     the MSX with C-BIOS (another machine, another system id)
#   settings:region      a 50 Hz project (a setting that makes another machine)
# and keybinds: the package's bindings are the machine's when nobody changed
# them. The program is this repository's own (tests/make-test-content.py)
# and the BIOS is C-BIOS, built into the package; no other ROM is used.
#
# Usage: ./run-frontend.sh [--chimera-root <path>] [--frames N]
set -u

here="$(cd "$(dirname "$0")" && pwd)"
wb="$(cd "$here/.." && pwd)"
root="$(cd "$wb/.." && pwd)"
frames=400
chimera_root=""
while [ $# -gt 0 ]; do
	case "$1" in
		--chimera-root) chimera_root="$2"; shift ;;
		--frames) frames="$2"; shift ;;
		*) echo "unknown option: $1" >&2; exit 2 ;;
	esac
	shift
done

if [ -z "$chimera_root" ] && [ -d "$root/../chimera" ]; then
	chimera_root="$root/../chimera"
fi
[ -n "$chimera_root" ] && [ -d "$chimera_root" ] || {
	echo "chimera checkout not found; pass --chimera-root <path>" >&2; exit 1; }
chimera_root="$(cd "$chimera_root" && pwd)"

chimera_exe="$chimera_root/build/meson-linux/source/ui/chimera"
crun="$chimera_root/build/meson-linux/chimera-run"
package="$chimera_root/build/Cores/bluemsx.chimeraCore"
rn="$root/build/meson-native/run-native"
[ -x "$chimera_exe" ] || { echo "Chimera not built: $chimera_exe" >&2; exit 1; }
[ -x "$crun" ] || { echo "chimera-run not built: $crun" >&2; exit 1; }
[ -f "$package" ] || { echo "package not installed: $package (run waterbox/build-package.sh)" >&2; exit 1; }
[ -x "$rn" ] || { echo "native reference not built" >&2; exit 1; }

work="$here/work"
rm -rf "$work"
mkdir -p "$work"
content="$work/content"
python3 "$root/tests/make-test-content.py" "$content" || exit 1

# Chimera's window, run headless: the cores installed in the checkout, its
# settings, cache and recovery files the run's own, and nothing carried over
# from a Chimera installed on this machine
export ALSOFT_DRIVERS=null CHIMERA_CORES_DIR="$chimera_root/build/Cores" CHIMERA_QT_CACHE="$work/qt-cache" CHIMERA_QT_RECOVERY="$work/qt-recovery" \
	CHIMERA_QT_HASHES="$work/qt-file-hashes.txt" CHIMERA_QT_CHIMERA_SETTINGS="$work/no-chimera-config.ini"

ok=0
failed=0
report() { printf "%-28s %-9s %s\n" "$1" "$2" "$3"; case "$2" in PASS) ok=$((ok+1)) ;; *) failed=$((failed+1)) ;; esac; }
printf "%-28s %-9s %s\n" "Check" "Result" "Detail"
printf "%-28s %-9s %s\n" "-----" "------" "------"

# the window's settings: no firmware (C-BIOS is built in)
cfg="$work/settings.json"
python3 "$here/settings-config.py" "$cfg" '{}'

# make_project <tag> <settings JSON>: the test cartridge, the project beside
# its files, where the window looks for them
make_project() {
	local tag="$1" settings="$2"
	"$crun" --new-project "$content/$tag.chimeraProject" "$package" "$content/msx-test.rom" --settings "$settings" \
		> "$work/$tag.make.log" 2>&1 && [ -f "$content/$tag.chimeraProject" ]
}

# run_window <tag> <system> <hold>
run_window() {
	local tag="$1" system="$2" hold="${3:-}"
	local job="$work/job.$tag.txt"
	printf 'frames=%s\nout=%s\nmeta=%s\nshot=\nhold=%s\nsystem=%s\ndomain=%s\n' \
		"$frames" "$work/$tag.ram.bin" "$work/$tag.meta.txt" "$hold" "$system" "Main RAM" > "$job"
	( cd "$chimera_root" && MINIHAWK_JOB="$job" timeout -s KILL 900 "$chimera_exe" --headless \
		"--config=$cfg" "--core=$package" \
		"--lua=$here/frontend-ram.lua" "--project=$content/$tag.chimeraProject" ) > "$work/$tag.log" 2>&1
	[ -f "$work/$tag.meta.txt" ] && grep -q "^status=OK" "$work/$tag.meta.txt"
}

# native_ram <tag> <settings JSON> [run-native options]
native_ram() {
	local tag="$1" settings="$2"
	shift 2
	local wd="$work/native.$tag"
	mkdir -p "$wd"
	printf '%s' "$settings" > "$wd/settings"
	printf '%s' '{"cart":["msx-test.rom"]}' > "$wd/slots"
	cp "$content/msx-test.rom" "$wd/"
	"$rn" "$wd" --frames "$frames" "$@" --dump-domain "Main RAM" "$work/native.$tag.ram.bin" > "$work/native.$tag.txt" 2>&1
}

compare() {
	local name="$1" tag="$2" detail="$3"
	if cmp -s "$work/native.$tag.ram.bin" "$work/$tag.ram.bin"; then
		report "$name" PASS "$detail"
	else
		report "$name" FAIL "the memory differs from the native reference"
	fi
}

# leg <name> <tag> <settings> <system> <window hold> <native hold> <must differ from tag or -> <detail>
leg() {
	local name="$1" tag="$2" settings="$3" system="$4" hold="$5" nhold="$6" unlike="$7" detail="$8"
	local nargs=()
	[ -n "$nhold" ] && nargs=(--hold "$nhold")
	if ! make_project "$tag" "$settings"; then
		report "$name" FAIL "no project made (see tests/work/$tag.make.log)"
	elif ! native_ram "$tag" "$settings" "${nargs[@]}"; then
		report "$name" FAIL "native runner error (see tests/work/native.$tag.txt)"
	elif ! run_window "$tag" "$system" "$hold"; then
		report "$name" FAIL "no OK from the window (see tests/work/$tag.log)"
	elif [ "$unlike" != - ] && cmp -s "$work/$tag.ram.bin" "$work/$unlike.ram.bin"; then
		report "$name" FAIL "the same memory as the $unlike run: it changed nothing"
	else
		compare "$name" "$tag" "$detail"
	fi
}

base='{"machine":"msx2-cbios"}'
leg cart:frontend base "$base" MSX2 "" "" - "$frames frames, Main RAM identical to the native reference"
leg input:frontend joy "$base" MSX2 "P1 Right,P1 Button 1" "4,5" base \
	"joystick 1's Right and Button 1 held through the window: the native twin's RAM"
leg keyboard:frontend keys "$base" MSX2 "Key A,Key Space" "53,81" base \
	"the keyboard's A and Space held through the window: the native twin's RAM"
leg settings:machine msx1 '{"machine":"msx-cbios"}' MSX "" "" base \
	"machine=msx-cbios reached the core: system MSX, Main RAM the native MSX run's"
leg settings:region pal '{"machine":"msx2-cbios","region":"pal"}' MSX2 "" "" base \
	"region=pal reached the machine: Main RAM is the native 50 Hz run's, not the 60 Hz one's"

# --- the bindings the package ships are the machine's when nobody changed them ---
job="$work/job.controls.txt"
printf 'out=%s/controls.json\nmeta=%s/controls.meta.txt\n' "$work" "$work" > "$job"
( cd "$chimera_root" && MINIHAWK_JOB="$job" timeout -s KILL 900 "$chimera_exe" --headless \
	"--config=$cfg" "--core=$package" \
	"--lua=$here/dump-controls.lua" "--project=$content/base.chimeraProject" ) > "$work/controls.log" 2>&1
if [ -f "$work/controls.meta.txt" ] && grep -q "^status=OK" "$work/controls.meta.txt" \
	&& python3 "$here/check-keybinds.py" "$work/controls.json" "$wb/default_keybinds.json" "MSX Controls" > "$work/controls.txt" 2>&1; then
	report "keybinds" PASS "$(cat "$work/controls.txt")"
else
	report "keybinds" FAIL "$(head -1 "$work/controls.txt" 2>/dev/null) (see tests/work/controls.log)"
fi

echo
echo "$ok ok, $failed failed"
[ "$failed" -eq 0 ]
