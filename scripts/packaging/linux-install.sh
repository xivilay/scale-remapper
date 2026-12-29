#!/usr/bin/env bash
# Install or uninstall ScaleRemapper (Standalone, VST3, LV2) for the current user.
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
bin_dir="${XDG_BIN_HOME:-$HOME/.local/bin}"
data_dir="${XDG_DATA_HOME:-$HOME/.local/share}/ScaleRemapper"
vst3_dir="$HOME/.vst3"
lv2_dir="$HOME/.lv2"

if [ "${1:-}" = "--uninstall" ]; then
    rm -f "$bin_dir/ScaleRemapper"
    rm -rf "$vst3_dir/ScaleRemapper.vst3" "$lv2_dir/ScaleRemapper.lv2" "$data_dir"
    echo "Removed ScaleRemapper from $bin_dir, $vst3_dir, $lv2_dir, and $data_dir."
    exit 0
fi

# Validate all sources before touching any existing installation.
if [ ! -f "$here/ScaleRemapper" ]; then
    echo "missing standalone binary: $here/ScaleRemapper" >&2
    exit 1
fi
if [ ! -d "$here/ScaleRemapper.vst3" ]; then
    echo "missing VST3 bundle: $here/ScaleRemapper.vst3" >&2
    exit 1
fi
if [ ! -d "$here/ScaleRemapper.lv2" ]; then
    echo "missing LV2 bundle: $here/ScaleRemapper.lv2" >&2
    exit 1
fi

mkdir -p "$bin_dir" "$vst3_dir" "$lv2_dir" "$data_dir"

pid="$$"
stage_bin="$bin_dir/.ScaleRemapper.new.$pid"
stage_vst3="$vst3_dir/.ScaleRemapper.vst3.new.$pid"
stage_lv2="$lv2_dir/.ScaleRemapper.lv2.new.$pid"
bak_bin="$bin_dir/.ScaleRemapper.bak.$pid"
bak_vst3="$vst3_dir/.ScaleRemapper.vst3.bak.$pid"
bak_lv2="$lv2_dir/.ScaleRemapper.lv2.bak.$pid"

committed=0
cleanup() {
    rm -rf "$stage_bin" "$stage_vst3" "$stage_lv2"
    if [ "$committed" -eq 0 ]; then
        if [ -e "$bak_bin" ]; then
            rm -f "$bin_dir/ScaleRemapper"
            mv "$bak_bin" "$bin_dir/ScaleRemapper"
        fi
        if [ -e "$bak_vst3" ]; then
            rm -rf "$vst3_dir/ScaleRemapper.vst3"
            mv "$bak_vst3" "$vst3_dir/ScaleRemapper.vst3"
        fi
        if [ -e "$bak_lv2" ]; then
            rm -rf "$lv2_dir/ScaleRemapper.lv2"
            mv "$bak_lv2" "$lv2_dir/ScaleRemapper.lv2"
        fi
    else
        rm -rf "$bak_bin" "$bak_vst3" "$bak_lv2"
    fi
}
trap cleanup EXIT

# Stage all new files alongside their destinations first.
install -m 755 "$here/ScaleRemapper" "$stage_bin"
cp -R "$here/ScaleRemapper.vst3" "$stage_vst3"
cp -R "$here/ScaleRemapper.lv2" "$stage_lv2"

# Back up any previous installation, then swap staged files into place.
[ -e "$bin_dir/ScaleRemapper" ] && mv "$bin_dir/ScaleRemapper" "$bak_bin"
[ -e "$vst3_dir/ScaleRemapper.vst3" ] && mv "$vst3_dir/ScaleRemapper.vst3" "$bak_vst3"
[ -e "$lv2_dir/ScaleRemapper.lv2" ] && mv "$lv2_dir/ScaleRemapper.lv2" "$bak_lv2"

mv "$stage_bin" "$bin_dir/ScaleRemapper"
mv "$stage_vst3" "$vst3_dir/ScaleRemapper.vst3"
mv "$stage_lv2" "$lv2_dir/ScaleRemapper.lv2"
committed=1

[ -f "$here/LICENSE.md" ] && cp "$here/LICENSE.md" "$data_dir/LICENSE.md"
[ -f "$here/THIRD_PARTY_NOTICES.txt" ] && cp "$here/THIRD_PARTY_NOTICES.txt" "$data_dir/THIRD_PARTY_NOTICES.txt"

echo "Installed:"
echo "  Standalone: $bin_dir/ScaleRemapper"
echo "  VST3:       $vst3_dir/ScaleRemapper.vst3"
echo "  LV2:        $lv2_dir/ScaleRemapper.lv2"
