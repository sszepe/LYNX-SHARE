#!/usr/bin/env bash

set -euo pipefail

ROOT="$(git rev-parse --show-toplevel)"
cd "$ROOT"

BRANCH=$(git branch --show-current)
COMMIT=$(git rev-parse --short HEAD)

NAME=${BRANCH//\//-}
NAME=${NAME:-detached}

# Build configuration
BUILD_ROOT="$ROOT/builds"
# WSL's Windows-mounted paths may resolve Windows.h and windows.h to
# the same file. Keep Zig objects/shims on the native Linux filesystem.
# Give each checkout its own output root even when branch names match.
ZIG_BUILD_ROOT="$BUILD_ROOT/windows-zig"
case "$(pwd -P)" in
    /mnt/*)
        checkout_id="$(printf '%s' "$ROOT" | sha256sum | cut -c1-12)"
        ZIG_BUILD_ROOT="$HOME/lynx-builds/$checkout_id/windows-zig"
        ;;
esac
OUT="${LYNX_ZIG_BUILD_ROOT:-$ZIG_BUILD_ROOT}/$NAME"
LOG="$BUILD_ROOT/logs/$NAME/$COMMIT.log"

# Windows portable deployment
DEST="${LYNX_PORTABLE_ROOT:-/mnt/c/daws/LYNX-Dev}/$NAME/$COMMIT"

mkdir -p "$OUT"
mkdir -p "$(dirname "$LOG")"

echo "Branch:      $BRANCH"
echo "Commit:      $COMMIT"
echo "Build:       $OUT"
echo "Destination: $DEST"
echo "Log:         $LOG"

# Compile Windows application
OUT="$OUT" JOBS="${JOBS:-4}" \
    bash scripts/build-windows-zig.sh 2>&1 | tee "$LOG"

# Fetch runtime dependencies
bash scripts/fetch-onnxruntime.sh windows "$OUT"

# Deploy portable build
mkdir -p "$DEST"

cp "$OUT"/*.exe "$DEST/"
cp "$OUT"/*.dll "$DEST/"

# Save build information
printf 'Branch: %s\nCommit: %s\nBuilt: %s\n' \
    "$BRANCH" "$COMMIT" "$(date -Iseconds)" \
    > "$DEST/build-info.txt"

echo "Build ready: $DEST"

# Launch the portable build
if [[ "${LYNX_LAUNCH:-1}" == 1 ]]; then
    "$DEST/LYNX.exe" --offline
fi
