#!/usr/bin/env bash

set -euo pipefail

cd "$(git rev-parse --show-toplevel)"

BRANCH=$(git branch --show-current)
COMMIT=$(git rev-parse --short HEAD)

NAME=${BRANCH//\//-}
NAME=${NAME:-detached}

BUILD_ROOT="$(git rev-parse --show-toplevel)/builds"

OUT="$BUILD_ROOT/windows-zig/$NAME"
DEST="$BUILD_ROOT/portable/$NAME/$COMMIT"

echo "Branch: $BRANCH"
echo "Commit: $COMMIT"
echo "Destination: $DEST"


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
OUT="$BUILD_ROOT/windows-zig/$NAME"
LOG="$BUILD_ROOT/logs/$NAME/$COMMIT.log"

# Windows portable deployment
DEST="/mnt/c/daws/LYNX-Dev/$NAME/$COMMIT"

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
"$DEST/LYNX.exe" --offline
