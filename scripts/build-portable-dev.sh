#!/usr/bin/env bash

set -euo pipefail

cd "$(git rev-parse --show-toplevel)"

BRANCH=$(git branch --show-current)
COMMIT=$(git rev-parse --short HEAD)

NAME=${BRANCH//\//-}
NAME=${NAME:-detached}

OUT="build-win-$NAME"
DEST="/mnt/c/daws/LYNX-Dev/$NAME/$COMMIT"

echo "Branch: $BRANCH"
echo "Commit: $COMMIT"
echo "Destination: $DEST"

OUT="$OUT" JOBS="${JOBS:-4}" \
    bash scripts/build-windows-zig.sh

bash scripts/fetch-onnxruntime.sh windows "$OUT"

mkdir -p "$DEST"

cp "$OUT"/*.exe "$DEST/"
cp "$OUT"/*.dll "$DEST/"

printf 'Branch: %s\nCommit: %s\n' \
    "$BRANCH" "$COMMIT" > "$DEST/build-info.txt"

echo "Build ready: $DEST"

"$DEST/LYNX.exe" --offline
