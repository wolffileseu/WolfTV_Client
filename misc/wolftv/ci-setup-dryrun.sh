#!/usr/bin/env bash
#
# CI helper (runs as root inside a throwaway distro container):
# for every extracted Linux package under $1 run `wolftv-setup.sh --check`,
# then simulate the planned package-manager commands so each package name is
# proven resolvable. Nothing is installed.

set -u

ROOT="${1:-/t}"
fail=0

# Arch: enable [multilib] so the i386 plan can be resolved
if command -v pacman >/dev/null 2>&1; then
	if ! grep -q '^\[multilib\]' /etc/pacman.conf; then
		printf '\n[multilib]\nInclude = /etc/pacman.d/mirrorlist\n' >>/etc/pacman.conf
	fi
	pacman -Sy --noconfirm >/dev/null || fail=1
fi

# Debian/Ubuntu: a real system has package lists; a fresh container does not
if command -v apt-get >/dev/null 2>&1; then
	apt-get update >/dev/null || fail=1
fi

simulate() {
	local -a cmd=("$@")
	local rc=0 txt
	case "${cmd[0]}" in
		dpkg)
			"${cmd[@]}" || rc=$?
			;;
		apt-get)
			if [ "${cmd[1]}" = install ]; then
				# apt-get install -y PKGS -> apt-get install -s PKGS
				apt-get install -s "${cmd[@]:3}" >/dev/null || rc=$?
			else
				"${cmd[@]}" >/dev/null || rc=$?
			fi
			;;
		dnf | yum)
			# dnf install -y PKGS -> dnf install --assumeno PKGS
			txt="$("${cmd[0]}" install --assumeno "${cmd[@]:3}" 2>&1)"
			if printf '%s' "$txt" | grep -Eq 'No match for argument|Unable to find a match|Failed to resolve|^Error|Problem'; then
				printf '%s\n' "$txt" | tail -20
				rc=1
			fi
			;;
		pacman)
			# pacman -S --needed --noconfirm PKGS -> pacman -S --print --needed PKGS
			pacman -S --print --needed "${cmd[@]:4}" >/dev/null || rc=$?
			;;
		zypper)
			# zypper --non-interactive install PKGS -> ... install --dry-run PKGS
			zypper --non-interactive install --dry-run "${cmd[@]:3}" >/dev/null || rc=$?
			;;
		*)
			echo "unknown plan command: ${cmd[*]}"
			rc=1
			;;
	esac
	return "$rc"
}

for dir in "$ROOT"/*/; do
	arch="$(basename "$dir")"
	echo "===== $arch"
	out="$(cd "$dir" && ./wolftv-setup.sh --check 2>&1)"
	rc=$?
	printf '%s\n' "$out"
	echo "exit code: $rc"
	case "$out" in
		*"unbound variable"* | *"syntax error"* | *"command not found"*)
			echo "FAIL: script error"
			fail=1
			continue
			;;
	esac
	if ! printf '%s\n' "$out" | grep -q "^Binary : wolftv.$arch"; then
		echo "FAIL: no report"
		fail=1
		continue
	fi
	if [ "$rc" -gt 1 ]; then
		fail=1
		continue
	fi

	plan="$(printf '%s\n' "$out" | sed -n '/^Planned commands/,/^$/p' | sed -n 's/^  //p')"
	[ -z "$plan" ] && continue
	echo "--- simulating the plan"
	while IFS= read -r line; do
		[ -z "$line" ] && continue
		read -ra words <<<"$line"
		if simulate "${words[@]}"; then
			echo "ok   : $line"
		else
			echo "FAIL : $line"
			fail=1
		fi
	done <<<"$plan"
done

exit "$fail"
