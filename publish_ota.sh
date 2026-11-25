#!/bin/bash
# ============================================================================
# publish_ota.sh — build the PUBLIC firmware and publish it on GitHub.
#
#   ./publish_ota.sh
#
# Every controller with "Install updates by itself" on picks it up within 6 hours
# (at once with "Check for update" in Zeus or on the controller's page). It never
# installs while the pump is running, and goes back to the previous firmware by
# itself if the new one does not get back on the network.
#
# Steps: parser tests → build env "ota" (no passwords inside) → check that no
# value of src/config.h is in the binary → ota/firmware.bin + ota/version.txt
# (version, MD5, size) → commit → push → check that GitHub really has it.
#
# 1.0.2 was never published because a stale .git/index.lock (14 Jul 2026) made
# "git commit" fail and nothing checked the push. This script checks both.
# ============================================================================
set -euo pipefail
cd "$(dirname "$0")"
PIO="$(command -v pio || echo "$HOME/.platformio/penv/bin/pio")"
BUILD_BIN="$HOME/.pio-build/pump-plc/build/ota/firmware.bin"

VER=$(grep -E '^#define FW_VERSION' src/config.h | sed -E 's/[^"]*"([^"]*)".*/\1/')
[ -n "$VER" ] || { echo "FW_VERSION not found in src/config.h"; exit 1; }
EXAMPLE_VER=$(grep -E '^#define FW_VERSION' src/config.h.example | sed -E 's/[^"]*"([^"]*)".*/\1/')
[ "$VER" = "$EXAMPLE_VER" ] || { echo "FW_VERSION is $VER in config.h but $EXAMPLE_VER in config.h.example: make them the same."; exit 1; }
LIVE=$(git show origin/main:ota/version.txt 2>/dev/null | head -1 | tr -d '\r' || true)
echo "On GitHub now: ${LIVE:-nothing}    To publish: $VER"
if [ -n "$LIVE" ] && [ "$(printf '%s\n%s\n' "$LIVE" "$VER" | sort -V | tail -1)" != "$VER" -o "$LIVE" = "$VER" ]; then
    echo "The version must be HIGHER than the one on GitHub (controllers only install a higher version)."
    echo "Raise FW_VERSION in src/config.h and src/config.h.example, add a line to ota/changelog.txt, run again."
    exit 1
fi
read -r -p "Publish v$VER to every controller? [y/N] " ANS
case "$ANS" in y|Y|yes) ;; *) echo "Nothing published."; exit 0 ;; esac

echo ">> Parser tests"
tools/host_tests/run.sh

echo ">> Build (public, no passwords inside)"
"$PIO" run -e ota
[ -f "$BUILD_BIN" ] || { echo "Build output not found: $BUILD_BIN"; exit 1; }
grep -aq "PUMP-PLC $VER" "$BUILD_BIN" || { echo "The binary does not say $VER: old build?"; exit 1; }

echo ">> Checking that nothing from src/config.h is inside the binary"
LEAK=0
while IFS= read -r line; do
    key=$(echo "$line" | awk '{print $2}')
    val=$(echo "$line" | sed -E 's/[^"]*"([^"]*)".*/\1/')
    case "$key" in WIFI_SSID|WIFI_PASSWORD|EMAIL_ADDRESS|EMAIL_APP_PASSWORD|EMAIL_OWNER|WEB_PASSWORD|ZEUS_LINK_CODE) ;; *) continue ;; esac
    [ ${#val} -ge 6 ] || continue
    [ "$val" = "changeme" ] && continue
    if grep -aqF -- "$val" "$BUILD_BIN"; then echo "   $key is INSIDE the binary"; LEAK=1; fi
done < <(grep -E '^#define [A-Z_]+ +"' src/config.h)
[ "$LEAK" = 0 ] || { echo "Not published: the public build must not hold a password. Is '#include \"public_build.h\"' the last line of src/config.h?"; exit 1; }

mkdir -p ota
cp "$BUILD_BIN" ota/firmware.bin
MD5=$(md5 -q ota/firmware.bin 2>/dev/null || md5sum ota/firmware.bin | cut -d' ' -f1)
SIZE=$(wc -c < ota/firmware.bin | tr -d ' ')
printf '%s\n%s\n%s\n' "$VER" "$MD5" "$SIZE" > ota/version.txt
echo ">> ota/firmware.bin  $SIZE bytes  md5 $MD5"

if [ -f .git/index.lock ]; then
    if pgrep -x git >/dev/null; then echo "Another git is running here: wait for it and run again."; exit 1; fi
    echo ">> Removing a stale .git/index.lock ($(date -r .git/index.lock '+%d %b %Y'))"
    rm -f .git/index.lock
fi
git rm --cached --ignore-unmatch -q .DS_Store 2>/dev/null || true
git add -A src tools ota platformio.ini .gitignore publish_ota.sh CLAUDE.md
git diff --cached --quiet -- src/config.h || { echo "src/config.h is staged: it must stay out of git."; git reset -q; exit 1; }
git commit -q -m "OTA v$VER"
git push origin main

echo ">> Checking GitHub"
git fetch -q origin
[ "$(git rev-parse HEAD)" = "$(git rev-parse origin/main)" ] || { echo "The push did not arrive: GitHub is not at this commit."; exit 1; }
[ "$(git show origin/main:ota/version.txt | head -1)" = "$VER" ] || { echo "GitHub does not have v$VER."; exit 1; }
echo
echo "PUBLISHED v$VER. Controllers see it within about 5 minutes (GitHub keeps the old file that long)."
