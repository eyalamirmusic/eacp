#!/usr/bin/env bash
# Runs the TcpClient demo against the local TcpServer demo: builds the gallery,
# starts the server in the background, points the client at it, prints the
# round-trip, then cleans up.
#
#   Apps/Network/TcpClient/run.sh [build-dir]   (default build dir: ./build)
set -euo pipefail

repo="$(cd "$(dirname "$0")/../../.." && pwd)"
build="${1:-$repo/build}"

cmake --build "$build" --target Gallery >/dev/null

# macOS produces a .app bundle; elsewhere a plain executable. Find whichever.
app="$build/Apps/Gallery/Gallery.app/Contents/MacOS/Gallery"
plain="$build/Apps/Gallery/Gallery"
[ -x "$app" ] && gallery="$app" || gallery="$plain"

"$gallery" --demo TcpServer &
server=$!
trap 'kill "$server" 2>/dev/null' EXIT
sleep 0.5

echo "--- client ---"
"$gallery" --demo TcpClient --host 127.0.0.1 --port 5050
