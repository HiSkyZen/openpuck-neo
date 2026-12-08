#!/bin/sh
# ci_build_firmware.sh -- build every firmware image this fork publishes, with hashes and build info.
#
#   tools/ci_build_firmware.sh VERSION CHANNEL OUT_DIR
#
# VERSION  the string baked into the firmware (OPK_BUILD_VERSION, shown by the panel's "Firmware build"; the
#          panel reads at most 12 characters). Releases use a bare semver (1.2.3) so the panel's update notice
#          can compare it; nightlies use neo-<8 hex digits>.
# CHANNEL  "release" or "nightly" (only written into BUILDINFO.txt and the notes).
# OUT_DIR  where the release assets land (created; must not exist or be empty).
#
# Used by .github/workflows/firmware-release.yml; runs the same locally (Git Bash / Linux / macOS) with arduino-cli and
# the Adafruit nRF52 core installed. Builds run one after another on purpose: each is a full --clean compile.
#
# Asset names. The panel's in-browser updater looks for OpenPuck-<tag>-standard.uf2 (then any
# OpenPuck-*-standard.uf2), -factory-reset.uf2 and -debug.uf2, so those three keep exactly that shape.
set -eu

VERSION="${1:?usage: $0 VERSION CHANNEL OUT_DIR}"
CHANNEL="${2:?usage: $0 VERSION CHANNEL OUT_DIR}"
OUT="${3:?usage: $0 VERSION CHANNEL OUT_DIR}"
case "$CHANNEL" in release | nightly) ;; *)
	echo "CHANNEL must be release or nightly" >&2
	exit 2
	;;
esac
if [ "${#VERSION}" -gt 12 ]; then
	echo "VERSION '$VERSION' is longer than the 12 characters the panel shows" >&2
	exit 2
fi
cd "$(dirname "$0")/.."
ROOT="$(pwd)"
if [ -d "$OUT" ] && [ -n "$(ls -A "$OUT")" ]; then
	echo "$OUT is not empty" >&2
	exit 2
fi
mkdir -p "$OUT"
OUT="$(cd "$OUT" && pwd)"
B="$ROOT/build/ci"
rm -rf "$B"
mkdir -p "$B"

OPK_BUILD_VERSION="$VERSION" tools/gen_version.sh

# name: make target, output dir, extra make args
build() {
	echo "::group::make $1 $3"
	mkdir -p "$B/$2" "$B/cache-$2"
	# shellcheck disable=SC2086 # $3 is a list of make arguments
	make "$1" BUILD_PATH="$B/cache-$2" OUTPUT_DIR="$B/$2" $3
	echo "::endgroup::"
}

# Adafruit Feather nRF52840 Express and other boards with the Adafruit nRF52 UF2 bootloader (FQBN
# adafruit:nrf52:feather52840): the standard image, the one-shot factory-reset image, the diagnostic image
build build openpuck ""
tools/gen_uf2.sh "$B/openpuck/OpenPuck.ino.hex" "$B/openpuck/OpenPuck.ino.uf2"
build build-recovery openpuck-reset ""
tools/gen_uf2.sh "$B/openpuck-reset/OpenPuck.ino.hex" "$B/openpuck-reset/OpenPuck.ino.uf2"
build build-debug openpuck-debug ""
tools/gen_uf2.sh "$B/openpuck-debug/OpenPuck.ino.hex" "$B/openpuck-debug/OpenPuck.ino.uf2"
for ext in uf2 hex; do
	cp "$B/openpuck/OpenPuck.ino.$ext" "$OUT/OpenPuck-$VERSION-standard.$ext"
	cp "$B/openpuck-reset/OpenPuck.ino.$ext" "$OUT/OpenPuck-$VERSION-factory-reset.$ext"
	cp "$B/openpuck-debug/OpenPuck.ino.$ext" "$OUT/OpenPuck-$VERSION-debug.$ext"
done

# Only the mainline nRF52840 puck is built here. ReversePuck and the Raytac MDBT50Q-CX-40 build live on the
# side/reversepuck and side/raytac-mdbt50q branches (docs/BRANCHES.md).

# ---- build info: what this was built from and with ----
DATA_DIR="$(arduino-cli config get directories.data 2>/dev/null || true)"
GCC="$(find "${DATA_DIR:-/nonexistent}/packages/adafruit/tools/arm-none-eabi-gcc" -name 'arm-none-eabi-gcc*' -type f 2>/dev/null | grep -E 'bin/arm-none-eabi-gcc(\.exe)?$' | head -n1 || true)"
GCC_VER="$( [ -n "$GCC" ] && "$GCC" --version | head -n1 || echo unknown)"
CORE_VER="$(arduino-cli core list 2>/dev/null | awk '$1=="adafruit:nrf52"{print $2}')"
CLI_VER="$(arduino-cli version 2>/dev/null | head -n1)"
NRFUTIL_VER="$(adafruit-nrfutil version 2>/dev/null | sed "s/^adafruit-nrfutil version //" || echo "not installed")"
UPSTREAM_BASE="${OPK_UPSTREAM_BASE:-unknown}"
{
	echo "OpenPuck-Neo firmware $VERSION ($CHANNEL)"
	echo
	echo "commit:        $(git rev-parse HEAD)"
	echo "commit date:   $(git log -1 --format=%cI HEAD)"
	echo "commit title:  $(git log -1 --format=%s HEAD)"
	echo "upstream base: $UPSTREAM_BASE"
	echo "tree dirty:    $(grep -o 'OPK_GIT_DIRTY [01]' OpenPuck/git_version.h | cut -d' ' -f2)"
	echo "built:         $(date -u +%Y-%m-%dT%H:%M:%SZ)"
	echo
	echo "toolchain:"
	echo "  $CLI_VER"
	echo "  adafruit:nrf52 core $CORE_VER"
	echo "  $GCC_VER"
	echo "  adafruit-nrfutil $NRFUTIL_VER"
	echo "  make flags: OPT_FLAGS='-Os -ffast-math', CFG_TUD_HID=6, CFG_TUD_TASK_QUEUE_SZ=512, CFG_TUD_VENDOR_TX_BUFSIZE=512"
	echo
	echo "files (board, image):"
	echo "  OpenPuck-$VERSION-standard.uf2/.hex       Adafruit Feather nRF52840 (UF2 bootloader), normal firmware"
	echo "  OpenPuck-$VERSION-factory-reset.uf2/.hex  same board, wipes settings and pairing once on first boot"
	echo "  OpenPuck-$VERSION-debug.uf2/.hex          same board, diagnostics (capture view, counters, +25 KB RAM)"
} >"$OUT/BUILDINFO.txt"

SUMS="$B/SHA256SUMS.txt"
(cd "$OUT" && sha256sum -- * >"$SUMS")
mv "$SUMS" "$OUT/SHA256SUMS.txt"
ls -la "$OUT"
cat "$OUT/BUILDINFO.txt"
