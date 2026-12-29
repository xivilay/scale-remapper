#!/usr/bin/env bash
set -euo pipefail

here=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
blocks=${1:-"${here}/../../external/roli_blocks_basics"}
patch="${here}/roli.patch"

if ! git -C "$blocks" ls-files --error-unmatch topology/internal/roli_MIDIDeviceDetector.cpp >/dev/null 2>&1; then
    echo 'Initialise external/roli_blocks_basics before preparing Windows MIDI support.' >&2
    exit 1
fi

if git -C "$blocks" apply --check --reverse "$patch" 2>/dev/null; then
    echo 'ROLI Windows MIDI patch already applied.'
elif git -C "$blocks" apply --check --whitespace=fix "$patch"; then
    git -C "$blocks" apply --whitespace=fix "$patch"
else
    echo 'ROLI Windows MIDI patch conflicts with the checkout; leaving it unchanged.' >&2
    exit 1
fi
