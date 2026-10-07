#!/usr/bin/env bash
#
# WolfTV - Linux runtime dependency helper
#
# Checks which system libraries the shipped wolftv.<arch> binary needs and,
# after showing the plan and asking, installs the missing ones with the
# distribution's package manager. sudo is only used for the install step.
#
#   ./wolftv-setup.sh           check, show plan, ask y/N, install
#   ./wolftv-setup.sh --check   report only, never installs (exit 1 if missing)
#
# Safe to run repeatedly: only missing packages are installed.

set -u

usage() {
	cat <<'EOF'
Usage: ./wolftv-setup.sh [--check] [--help]

  (no option)  check runtime libraries, show what would be installed,
               ask y/N, then install with sudo
  --check      report only, install nothing (exit 1 if something is missing)
  --help       this text
EOF
}

CHECK_ONLY=0
case "${1:-}" in
	"") ;;
	--check) CHECK_ONLY=1 ;;
	-h | --help) usage; exit 0 ;;
	*) echo "Unknown option: $1" >&2; usage >&2; exit 2 ;;
esac

info() { printf '%s\n' "$*"; }
warn() { printf 'WARNING: %s\n' "$*" >&2; }

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# ---------------------------------------------------------------- binary / arch

BIN=""
ARCH=""
for a in x86_64 i386 aarch64; do
	if [ -f "$DIR/wolftv.$a" ]; then
		BIN="$DIR/wolftv.$a"
		ARCH="$a"
		break
	fi
done
if [ -z "$BIN" ]; then
	echo "No wolftv.<arch> binary found next to this script ($DIR)." >&2
	exit 2
fi

HOST="$(uname -m)"
case "$ARCH:$HOST" in
	x86_64:x86_64 | i386:x86_64 | i386:i?86 | aarch64:aarch64 | aarch64:arm64) ;;
	*)
		echo "wolftv.$ARCH cannot run on this machine ($HOST)." >&2
		exit 1
		;;
esac

# ldconfig tag of the binary's ABI, used to tell 32-bit from 64-bit libraries
case "$ARCH" in
	x86_64) LDTAG='libc6,x86-64' ;;
	aarch64) LDTAG='libc6,AArch64' ;;
	i386) LDTAG='libc6' ;;
esac

# ---------------------------------------------------------------- distro family

OS_ID=""
OS_LIKE=""
if [ -r /etc/os-release ]; then
	# shellcheck disable=SC1091
	. /etc/os-release
	OS_ID="${ID:-}"
	OS_LIKE="${ID_LIKE:-}"
fi

FAMILY=""
case " $OS_ID $OS_LIKE " in
	*" debian "* | *" ubuntu "*) FAMILY=apt ;;
	*" fedora "* | *" rhel "* | *" centos "*) FAMILY=dnf ;;
	*" arch "*) FAMILY=pacman ;;
	*" suse "* | *" opensuse "* | *" sles "*) FAMILY=zypper ;;
esac
case "$OS_ID" in
	opensuse* | sles) FAMILY=zypper ;;
esac

# ---------------------------------------------------------------- library checks

LDCONFIG="$(command -v ldconfig 2>/dev/null || true)"
[ -z "$LDCONFIG" ] && [ -x /sbin/ldconfig ] && LDCONFIG=/sbin/ldconfig
LDCACHE=""
[ -n "$LDCONFIG" ] && LDCACHE="$("$LDCONFIG" -p 2>/dev/null || true)"

# have_lib SONAME -> 0 if a library for the binary's ABI is installed
have_lib() {
	local so="$1" line
	if [ -n "$LDCACHE" ]; then
		while IFS= read -r line; do
			case "$line" in
				*"$so ("*) ;;
				*) continue ;;
			esac
			if [ "$ARCH" = i386 ]; then
				# 32-bit entries carry no x86-64/x32/AArch64 marker
				case "$line" in
					*x86-64* | *x32* | *AArch64* | *IA-64*) continue ;;
					*"(libc6)"* | *"(libc6,"*) return 0 ;;
				esac
			else
				case "$line" in
					*"($LDTAG"*) return 0 ;;
				esac
			fi
		done <<<"$LDCACHE"
		# the linker cache is authoritative when available
		return 1
	fi
	# no ldconfig: look in the usual library directories. For i386 on x86_64
	# /lib and /usr/lib are skipped - they hold 64-bit libraries on Arch/Fedora.
	local d
	case "$ARCH:$HOST" in
		x86_64:*) set -- /lib/x86_64-linux-gnu /usr/lib/x86_64-linux-gnu /lib64 /usr/lib64 /usr/lib ;;
		aarch64:*) set -- /lib/aarch64-linux-gnu /usr/lib/aarch64-linux-gnu /lib64 /usr/lib64 /usr/lib ;;
		i386:x86_64) set -- /lib/i386-linux-gnu /usr/lib/i386-linux-gnu /lib32 /usr/lib32 ;;
		i386:*) set -- /lib/i386-linux-gnu /usr/lib/i386-linux-gnu /lib /usr/lib ;;
	esac
	for d in "$@"; do
		[ -e "$d/$so" ] && return 0
	done
	return 1
}

# sonames the binary links against (readelf, else ldd, else a built-in list)
needed_libs() {
	if command -v readelf >/dev/null 2>&1; then
		readelf -d "$BIN" 2>/dev/null | sed -n 's/.*(NEEDED).*\[\(.*\)\].*/\1/p'
		return
	fi
	local out
	out="$(ldd "$BIN" 2>/dev/null || true)"
	if printf '%s' "$out" | grep -q '=>'; then
		printf '%s\n' "$out" | sed -n 's/^[[:space:]]*\([^[:space:]]*\) => .*/\1/p'
		return
	fi
	printf '%s\n' libc.so.6 libm.so.6 libdl.so.2 libpthread.so.0 librt.so.1 libGL.so.1
}

# ---------------------------------------------------------------- package mapping

# base package name (apt / pacman) for a soname, empty if unknown
pkg_base() {
	local so="$1"
	case "$FAMILY:$so" in
		apt:libc.so.6 | apt:libm.so.6 | apt:libdl.so.2 | apt:libpthread.so.0 | apt:librt.so.1 | apt:ld-linux*) echo libc6 ;;
		apt:libGL.so.1) echo libgl1 ;;
		apt:libEGL.so.1) echo libegl1 ;;
		apt:libX11.so.6) echo libx11-6 ;;
		apt:libXext.so.6) echo libxext6 ;;
		apt:libasound.so.2) echo libasound2 ;;
		apt:libpulse.so.0) echo libpulse0 ;;
		apt:libstdc++.so.6) echo libstdc++6 ;;
		apt:libgcc_s.so.1) echo libgcc-s1 ;;
		apt:libwayland-client.so.0) echo libwayland-client0 ;;
		apt:libxkbcommon.so.0) echo libxkbcommon0 ;;
		pacman:libc.so.6 | pacman:libm.so.6 | pacman:libdl.so.2 | pacman:libpthread.so.0 | pacman:librt.so.1 | pacman:ld-linux*) echo glibc ;;
		pacman:libGL.so.1 | pacman:libEGL.so.1) echo libglvnd ;;
		pacman:libX11.so.6) echo libx11 ;;
		pacman:libXext.so.6) echo libxext ;;
		pacman:libasound.so.2) echo alsa-lib ;;
		pacman:libpulse.so.0) echo libpulse ;;
		pacman:libstdc++.so.6 | pacman:libgcc_s.so.1) echo gcc-libs ;;
		pacman:libwayland-client.so.0) echo wayland ;;
		pacman:libxkbcommon.so.0) echo libxkbcommon ;;
		*) echo "" ;;
	esac
}

apt_has_candidate() {
	LC_ALL=C apt-cache policy "$1" 2>/dev/null | grep -q 'Candidate: [^(]'
}

# apt package name that can actually be installed: Debian/Ubuntu's 64-bit
# time_t transition renamed some libraries (libasound2 -> libasound2t64) and
# left the old name as a purely virtual package. Without package lists the
# base name is kept and resolved again after `apt-get update`.
apt_name() {
	local name="$1" arch="${2:-}"
	if apt_has_candidate "$name$arch"; then
		echo "$name$arch"
	elif apt_has_candidate "${name}t64$arch"; then
		echo "${name}t64$arch"
	else
		echo "$name$arch"
	fi
}

# full package spec for the binary's ABI
pkg_for() {
	local so="$1" base
	case "$FAMILY" in
		apt)
			base="$(pkg_base "$so")"
			[ -z "$base" ] && return 1
			if [ "$ARCH" = i386 ] && [ "$HOST" = x86_64 ]; then
				apt_name "$base" ":i386"
			else
				apt_name "$base"
			fi
			;;
		pacman)
			base="$(pkg_base "$so")"
			[ -z "$base" ] && return 1
			if [ "$ARCH" = i386 ] && [ "$HOST" = x86_64 ]; then
				echo "lib32-$base"
			else
				echo "$base"
			fi
			;;
		dnf | zypper)
			# rpm capabilities resolve sonames directly
			if [ "$ARCH" = i386 ]; then
				echo "$so"
			else
				echo "$so()(64bit)"
			fi
			;;
		*) return 1 ;;
	esac
}

# 32-bit OpenGL driver (mesa) for i386 on x86_64: "check-cmd|package"
gl32_driver() {
	case "$FAMILY" in
		apt) echo "dpkg -s libgl1-mesa-dri:i386 libegl-mesa0:i386 libglx-mesa0:i386|libgl1-mesa-dri:i386 libegl-mesa0:i386 libglx-mesa0:i386" ;;
		dnf) echo "rpm -q mesa-dri-drivers.i686 mesa-libEGL.i686|mesa-dri-drivers.i686 mesa-libEGL.i686" ;;
		pacman) echo "pacman -Q lib32-mesa|lib32-mesa" ;;
		zypper) echo "rpm -q Mesa-dri-32bit Mesa-libEGL1-32bit|Mesa-dri-32bit Mesa-libEGL1-32bit" ;;
		*) echo "" ;;
	esac
}

# ---------------------------------------------------------------- analysis

MISSING_SO=()
PKGS=()
UNMAPPED=()
NOTES=()
EXTRA_STEPS=()

add_pkg() {
	local p
	for p in "${PKGS[@]+"${PKGS[@]}"}"; do
		[ "$p" = "$1" ] && return
	done
	PKGS+=("$1")
}

note_missing() {
	local so="$1" p
	MISSING_SO+=("$so")
	if p="$(pkg_for "$so")" && [ -n "$p" ]; then
		add_pkg "$p"
	else
		UNMAPPED+=("$so")
	fi
}

analyse() {
	MISSING_SO=()
	PKGS=()
	UNMAPPED=()
	NOTES=()
	EXTRA_STEPS=()
	LDCACHE=""
	[ -n "$LDCONFIG" ] && LDCACHE="$("$LDCONFIG" -p 2>/dev/null || true)"

	local so
	# 1. libraries the binary links against
	while IFS= read -r so; do
		[ -z "$so" ] && continue
		have_lib "$so" || note_missing "$so"
	done < <(needed_libs | sort -u)

	# 2. libraries SDL loads at runtime (not visible to ldd)
	for so in libX11.so.6 libXext.so.6 libEGL.so.1; do
		have_lib "$so" || note_missing "$so"
	done
	if ! have_lib libasound.so.2 && ! have_lib libpulse.so.0; then
		note_missing libasound.so.2
		note_missing libpulse.so.0
	fi

	# 3. i386 on x86_64: 32-bit userland + 32-bit OpenGL driver
	if [ "$ARCH" = i386 ] && [ "$HOST" = x86_64 ]; then
		if [ ! -e /lib/ld-linux.so.2 ] && [ ! -e /lib32/ld-linux.so.2 ] && [ ! -e /usr/lib32/ld-linux.so.2 ]; then
			NOTES+=("32-bit loader (ld-linux.so.2) not found: 32-bit glibc is missing")
			note_missing ld-linux.so.2
		fi
		local drv chk pkg
		drv="$(gl32_driver)"
		if [ -n "$drv" ]; then
			chk="${drv%%|*}"
			pkg="${drv#*|}"
			if ! $chk >/dev/null 2>&1; then
				NOTES+=("32-bit OpenGL driver (mesa) not installed")
				add_pkg "$pkg"
			fi
		fi
		if [ -r /proc/driver/nvidia/version ]; then
			NOTES+=("NVIDIA driver detected: also install its 32-bit GL libraries (e.g. Ubuntu: libnvidia-gl-<version>:i386); this script does not install vendor drivers")
		fi
		if [ "$FAMILY" = apt ] && [ "${#PKGS[@]}" -gt 0 ]; then
			if ! dpkg --print-foreign-architectures 2>/dev/null | grep -qx i386; then
				EXTRA_STEPS+=("dpkg --add-architecture i386")
			fi
		fi
		if [ "$FAMILY" = pacman ] && [ "${#PKGS[@]}" -gt 0 ]; then
			if ! pacman -Sl multilib >/dev/null 2>&1; then
				NOTES+=("the [multilib] repository is not enabled: uncomment [multilib] in /etc/pacman.conf, run 'sudo pacman -Sy', then run this script again")
			fi
		fi
	fi
}

install_cmd() {
	case "$FAMILY" in
		apt) echo "apt-get install -y ${PKGS[*]}" ;;
		dnf)
			if command -v dnf >/dev/null 2>&1; then
				echo "dnf install -y ${PKGS[*]}"
			else
				echo "yum install -y ${PKGS[*]}"
			fi
			;;
		pacman) echo "pacman -S --needed --noconfirm ${PKGS[*]}" ;;
		zypper) echo "zypper --non-interactive install ${PKGS[*]}" ;;
	esac
}

print_report() {
	info "Binary : $(basename "$BIN") (host $HOST)"
	info "Distro : ${OS_ID:-unknown}${FAMILY:+ ($FAMILY)}"
	if [ "${#MISSING_SO[@]}" -eq 0 ] && [ "${#PKGS[@]}" -eq 0 ]; then
		info "Status : all runtime libraries present"
		return
	fi
	if [ "${#MISSING_SO[@]}" -gt 0 ]; then
		info "Missing libraries:"
		printf '  %s\n' "${MISSING_SO[@]}"
	fi
	local n
	for n in "${NOTES[@]+"${NOTES[@]}"}"; do
		info "Note   : $n"
	done
	if [ "${#UNMAPPED[@]}" -gt 0 ]; then
		info "No package mapping for: ${UNMAPPED[*]} (install them manually)"
	fi
}

print_plan() {
	info ""
	info "Planned commands (run with sudo):"
	local s
	for s in "${EXTRA_STEPS[@]+"${EXTRA_STEPS[@]}"}"; do
		info "  $s"
	done
	[ "$FAMILY" = apt ] && info "  apt-get update"
	info "  $(install_cmd)"
}

# ---------------------------------------------------------------- main

analyse
print_report

if [ "${#MISSING_SO[@]}" -eq 0 ] && [ "${#PKGS[@]}" -eq 0 ]; then
	exit 0
fi

if [ -z "$FAMILY" ]; then
	info ""
	info "Unsupported distribution: install the libraries listed above with your package manager."
	exit 1
fi

if [ "${#PKGS[@]}" -eq 0 ]; then
	exit 1
fi

print_plan

if [ "$CHECK_ONLY" -eq 1 ]; then
	info ""
	info "--check: nothing installed."
	exit 1
fi

if [ "$FAMILY" = pacman ] && [ "$ARCH" = i386 ] && ! pacman -Sl multilib >/dev/null 2>&1; then
	info ""
	info "Enable [multilib] first (see note above). Nothing installed."
	exit 1
fi

if [ ! -t 0 ]; then
	info ""
	info "Not running interactively: nothing installed. Run it in a terminal to confirm."
	exit 1
fi

info ""
answer=""
read -r -p "Proceed with these commands? [y/N] " answer
case "$answer" in
	y | Y | yes | YES) ;;
	*) info "Aborted. Nothing installed."; exit 1 ;;
esac

SUDO=""
if [ "$(id -u)" -ne 0 ]; then
	if ! command -v sudo >/dev/null 2>&1; then
		echo "sudo not found; run the commands above as root." >&2
		exit 1
	fi
	SUDO=sudo
fi

run() {
	info "+ $*"
	$SUDO "$@"
}

rc=0
for s in "${EXTRA_STEPS[@]+"${EXTRA_STEPS[@]}"}"; do
	# shellcheck disable=SC2086
	run $s || rc=1
done
if [ "$rc" -eq 0 ] && [ "$FAMILY" = apt ]; then
	run apt-get update || rc=1
	# re-resolve package names with the fresh (possibly i386) package lists
	[ "$rc" -eq 0 ] && analyse
fi
if [ "$rc" -eq 0 ] && [ "${#PKGS[@]}" -gt 0 ]; then
	# shellcheck disable=SC2046
	run $(install_cmd) || rc=1
fi

info ""
info "== WolfTV setup summary =="
analyse
print_report
if [ "${#MISSING_SO[@]}" -eq 0 ] && [ "${#PKGS[@]}" -eq 0 ]; then
	info "Done."
	exit 0
fi
[ "$rc" -ne 0 ] && warn "a package manager command failed (see above)"
exit 1
