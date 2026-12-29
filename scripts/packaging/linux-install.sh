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
    rm -rf "$vst3_dir/ScaleRemapper.vst3" "$lv2_dir/ScaleRemapper.lv2"
    # The data directory also holds the user's presets (and a profile may share it): remove only
    # the documents this installer put there, and the directory itself only when nothing is left.
    rm -f "$data_dir/LICENSE.md" "$data_dir/THIRD_PARTY_NOTICES.txt"
    rmdir "$data_dir" 2>/dev/null || true
    echo "Removed ScaleRemapper from $bin_dir, $vst3_dir, and $lv2_dir. Presets in $data_dir are kept."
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
for document in LICENSE.md THIRD_PARTY_NOTICES.txt; do
    if [ ! -f "$here/$document" ]; then
        echo "missing $document: $here/$document" >&2
        exit 1
    fi
done

mkdir -p "$bin_dir" "$vst3_dir" "$lv2_dir" "$data_dir"

# Each target gets a private staging area on its own filesystem. Keep the
# previous entry there until all five renames have succeeded.
targets=("$bin_dir/ScaleRemapper" "$vst3_dir/ScaleRemapper.vst3" "$lv2_dir/ScaleRemapper.lv2"
         "$data_dir/LICENSE.md" "$data_dir/THIRD_PARTY_NOTICES.txt")
work=()
attempted=0
committed=0
cleanup() {
    local i dir target
    for ((i=${#work[@]}-1; i>=0; --i)); do
        dir=${work[i]}
        target=${targets[i]}
        if [ "$committed" = 0 ]; then
            # Only remove a new entry that was actually moved into place.
            if ((i < attempted)) && [ ! -e "$dir/new" ]; then
                rm -rf "$target" || { echo "Rollback failed; check $dir" >&2; continue; }
            fi
            if [ -e "$dir/old" ] || [ -L "$dir/old" ]; then
                mv "$dir/old" "$target" || { echo "Backup kept in $dir" >&2; continue; }
            fi
        fi
        rm -rf "$dir" || echo "Could not clean up $dir" >&2
    done
}
trap cleanup EXIT

for target in "${targets[@]}"; do
    if [ -d "$target" ] && [ ! -d "$here/${target##*/}" ]; then
        echo "Refusing to replace a directory with a file: $target" >&2
        exit 1
    fi
    dir=$(mktemp -d "${target%/*}/.ScaleRemapper.XXXXXXXX")
    work+=("$dir")
    name=${target##*/}
    case "$name" in
        ScaleRemapper) install -m 755 "$here/$name" "$dir/new" ;;
        *.vst3|*.lv2) cp -R "$here/$name" "$dir/new" ;;
        *) cp "$here/$name" "$dir/new" ;;
    esac
done

for i in "${!targets[@]}"; do
    target=${targets[i]}
    dir=${work[i]}
    if [ -e "$target" ] || [ -L "$target" ]; then
        mv "$target" "$dir/old"
    fi
    attempted=$((i+1))
    mv "$dir/new" "$target"
done
committed=1

echo "Installed:"
echo "  Standalone: $bin_dir/ScaleRemapper"
echo "  VST3:       $vst3_dir/ScaleRemapper.vst3"
echo "  LV2:        $lv2_dir/ScaleRemapper.lv2"
