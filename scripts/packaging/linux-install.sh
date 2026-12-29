#!/usr/bin/env bash
# Install or uninstall ScaleRemapper (Standalone, VST3, LV2) for the current user.
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
bin_dir="${XDG_BIN_HOME:-$HOME/.local/bin}"
vst3_dir="$HOME/.vst3"
lv2_dir="$HOME/.lv2"

if [ "${1:-}" = "--uninstall" ]; then
    rm -f "$bin_dir/ScaleRemapper"
    rm -rf "$vst3_dir/ScaleRemapper.vst3" "$lv2_dir/ScaleRemapper.lv2"
    echo "Removed ScaleRemapper from $bin_dir, $vst3_dir, and $lv2_dir."
    exit 0
fi

mkdir -p "$bin_dir" "$vst3_dir" "$lv2_dir"
install -m 755 "$here/ScaleRemapper" "$bin_dir/ScaleRemapper"
rm -rf "$vst3_dir/ScaleRemapper.vst3" "$lv2_dir/ScaleRemapper.lv2"
cp -R "$here/ScaleRemapper.vst3" "$vst3_dir/"
cp -R "$here/ScaleRemapper.lv2" "$lv2_dir/"

echo "Installed:"
echo "  Standalone: $bin_dir/ScaleRemapper"
echo "  VST3:       $vst3_dir/ScaleRemapper.vst3"
echo "  LV2:        $lv2_dir/ScaleRemapper.lv2"
