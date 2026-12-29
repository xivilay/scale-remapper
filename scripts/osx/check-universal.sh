#!/usr/bin/env bash
# Fail unless every macOS desktop binary contains arm64 and x86_64.
# Usage: check-universal.sh <artefacts/Release directory> [name]
set -euo pipefail

dir=${1:?usage: check-universal.sh <artefacts/Release directory> [name]}
name=${2:-ScaleRemapper}
want="arm64 x86_64"

binaries=(
    "$dir/Standalone/$name.app/Contents/MacOS/$name"
    "$dir/VST3/$name.vst3/Contents/MacOS/$name"
    "$dir/AU/$name.component/Contents/MacOS/$name"
)

status=0
for binary in "${binaries[@]}"; do
    if [ ! -f "$binary" ]; then
        echo "missing: $binary" >&2
        status=1
        continue
    fi
    have=$(lipo -archs "$binary" | tr ' ' '\n' | sort | tr '\n' ' ' | sed 's/ $//')
    if [ "$have" != "$want" ]; then
        echo "not universal ($have): $binary" >&2
        status=1
    else
        echo "ok ($have): $binary"
    fi
done
exit "$status"
