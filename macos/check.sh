#!/bin/bash
# Checks what a release has for a Mac: unpacks the zip, starts the Floofy in it and ends it again. It
# has a profile of its own, so another Floofy can go on.
#
#   macos/check.sh build/deploy/Floofy-macos-arm64.zip
set -euo pipefail

folder=$(mktemp -d)
pid=
cleanUp() {
    if [ -n "$pid" ]; then kill "$pid" 2> /dev/null || true; fi
    rm -rf "$folder"
}
trap cleanUp EXIT

ditto -x -k "$1" "$folder"
codesign --verify --deep --strict "$folder/Floofy.app"
floofy="$folder/Floofy.app/Contents/MacOS/Floofy"

# Without a library or a QML module that it needs, it ends by itself.
"$floofy" --profile check &
pid=$!
sleep 10
if ! kill -0 "$pid" 2> /dev/null; then
    code=0
    wait "$pid" || code=$?
    pid=
    echo "::error::Floofy.app ended with code $code."
    exit 1
fi

"$floofy" --profile check --quit
wait "$pid"
pid=
echo "Floofy.app started, and ended when it was told to."
