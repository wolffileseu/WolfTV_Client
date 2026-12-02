#!/usr/bin/env bash
#
# CI smoke test (runs as root in a throwaway ubuntu container):
# unpack a WolfTV Linux package, add a placeholder etmain/pak0.pk3 (no game
# data - the engine only checks that the file exists), start the client under
# Xvfb with software GL and check that the legacy UI module loads.
# A second run without the bundled mod pk3 must fail with "VM_Create on ui"
# (control: proves the bundled pk3 is what makes the difference).
#
#   ci-smoke.sh <arch> <package.tar.gz>

set -u

ARCH="$1"
PKG="$2"
WORK="$(mktemp -d)"
fail=0

export DEBIAN_FRONTEND=noninteractive
sfx=""
if [ "$ARCH" = i386 ]; then
	dpkg --add-architecture i386
	sfx=":i386"
fi
apt-get update -qq
# full GL stack for the binary's ABI: GLX and EGL dispatch (glvnd) + Mesa vendor
# libraries + DRI drivers; SDL loads libEGL/libGL at runtime
apt-get install -y -qq xvfb xauth zip procps "libc6$sfx" "libgl1$sfx" "libglx-mesa0$sfx" \
	"libegl1$sfx" "libegl-mesa0$sfx" "libgl1-mesa-dri$sfx" "libx11-6$sfx" "libxext6$sfx" >/dev/null \
	|| { echo "FAIL: apt-get install"; exit 1; }
echo "GL libraries for $ARCH:"
ldconfig -p | grep -E 'lib(GL|EGL|GLX)(_mesa)?\.so\.[0-9]' | sed 's/^/    /'

# run_client <basepath> <homepath> [extra args] -> prints the result marker
# (+etVersion logs the client identity once the client is up)
run_client() {
	local base="$1" home="$2" out="$WORK/out-$RANDOM.txt" pid i log
	shift 2
	log="$home/legacy/etconsole.log"
	(cd "$base" && xvfb-run -a -s "-screen 0 1024x768x24" \
		env LIBGL_ALWAYS_SOFTWARE=1 SDL_AUDIODRIVER=dummy \
		"./wolftv.$ARCH" +set fs_basepath "$base" +set fs_homepath "$home" +set logfile 2 \
		+set s_initsound 0 +set in_mouse 0 +set r_fullscreen 0 +set r_mode -1 \
		+set r_customwidth 800 +set r_customheight 600 "$@" +etVersion) >"$out" 2>&1 &
	pid=$!
	for i in $(seq 1 60); do
		sleep 1
		if grep -qs 'VM_Create on ui failed' "$out" "$log"; then
			break
		fi
		if grep -qs 'Initializing legacy ui' "$out" "$log"; then
			sleep 2
			break
		fi
		kill -0 "$pid" 2>/dev/null || break
	done
	kill "$pid" 2>/dev/null
	pkill -f "wolftv.$ARCH" 2>/dev/null
	wait "$pid" 2>/dev/null
	{
		grep -hE 'Initializing legacy ui|VM_Create on ui|Loading vm file|ui\.mp|WolfTV [0-9]|^ET Legacy|GL_RENDERER|GL_VENDOR|OpenGL|"etVersion" is|Unknown command|gfx/wolftv/|ERROR: .*ui/' "$out" "$log" 2>/dev/null | sort -u | head -30
	} | sed 's/^/    /'
	if grep -qs 'Initializing legacy ui' "$out" "$log"; then
		echo "RESULT: ui-loaded"
	elif grep -qs 'VM_Create on ui failed' "$out" "$log"; then
		echo "RESULT: ui-failed"
	else
		echo "RESULT: unknown"
		echo "    --- last output lines:"
		tail -25 "$out" | sed 's/^/    /'
	fi
}

prepare() {
	local base="$1"
	mkdir -p "$base"
	tar -xzf "$PKG" -C "$base"
	mkdir -p "$base/etmain"
	echo "placeholder, no game data" >"$WORK/README.txt"
	(cd "$WORK" && zip -q "$base/etmain/pak0.pk3" README.txt)
}

echo "===== $ARCH: package with bundled mod pk3"
prepare "$WORK/with"
ls -l "$WORK/with/legacy"
res="$(run_client "$WORK/with" "$WORK/home-with" +devmap oasis +imagelist)"
printf '%s\n' "$res"
case "$res" in *"RESULT: ui-loaded"*) echo "PASS: legacy UI module loaded" ;; *) echo "FAIL: UI module did not load"; fail=1 ;; esac

# client identity: etVersion is "WolfTV <ver> ..." by default and the upstream
# "ET Legacy <ver> ..." with +set cl_wtvIdentity 0
case "$res" in *'"etVersion" is: "WolfTV '[0-9]*) echo "PASS: default identity is WolfTV" ;; *) echo "FAIL: default etVersion is not the WolfTV identity"; fail=1 ;; esac

# branding: the WolfTV menus (loose legacy/ui/*.menu) parse cleanly and the
# images built into the client are loaded (menus: logo, overlay: badge)
case "$res" in *'ERROR: '*'ui/'*) echo "FAIL: menu parse errors"; fail=1 ;; *) echo "PASS: no menu parse errors" ;; esac
case "$res" in *'gfx/wolftv/logo'*) echo "PASS: WolfTV menu logo loaded" ;; *) echo "FAIL: gfx/wolftv/logo not loaded"; fail=1 ;; esac
case "$res" in *'gfx/wolftv/badge'*) echo "PASS: WolfTV overlay badge loaded" ;; *) echo "FAIL: gfx/wolftv/badge not loaded"; fail=1 ;; esac

# pure client: the listen-server commands do not exist
case "$res" in *'Unknown command "devmap'*) echo "PASS: no built-in server (devmap unknown)" ;; *) echo "FAIL: devmap exists - built-in server present"; fail=1 ;; esac

echo "===== $ARCH: +set cl_wtvIdentity 0"
res="$(run_client "$WORK/with" "$WORK/home-upstream" +set cl_wtvIdentity 0)"
printf '%s\n' "$res"
case "$res" in *'"etVersion" is: "ET Legacy '[0-9]*) echo "PASS: cl_wtvIdentity 0 gives the upstream identity" ;; *) echo "FAIL: cl_wtvIdentity 0 etVersion is not the upstream form"; fail=1 ;; esac

echo "===== $ARCH: control without the mod pk3"
prepare "$WORK/without"
rm -f "$WORK"/without/legacy/legacy_v*.pk3
res="$(run_client "$WORK/without" "$WORK/home-without")"
printf '%s\n' "$res"
case "$res" in *"RESULT: ui-failed"*) echo "PASS: control fails with VM_Create on ui as expected" ;; *) echo "FAIL: control did not show the VM_Create error"; fail=1 ;; esac

rm -rf "$WORK"
exit "$fail"
