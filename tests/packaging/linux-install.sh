#!/usr/bin/env bash
# Exercise the installer with disposable payloads, including failures after earlier swaps.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export HOME="$tmp/test home" XDG_BIN_HOME="$tmp/user bin" XDG_DATA_HOME="$tmp/user data"
package="$tmp/package"
mkdir -p "$package" "$tmp/mock" "$XDG_DATA_HOME/ScaleRemapper"
cp "${1:-$root/scripts/packaging/linux-install.sh}" "$package/install.sh"
profile="$XDG_DATA_HOME/ScaleRemapper/presets.json"
echo keep > "$profile"
targets=("$XDG_BIN_HOME/ScaleRemapper" "$HOME/.vst3/ScaleRemapper.vst3" "$HOME/.lv2/ScaleRemapper.lv2"
         "$XDG_DATA_HOME/ScaleRemapper/LICENSE.md" "$XDG_DATA_HOME/ScaleRemapper/THIRD_PARTY_NOTICES.txt")
for file in "${targets[@]}"; do
    name=${file##*/}
    case "$name" in
        *.lv2|*.vst3) mkdir "$package/$name"; echo new > "$package/$name/version" ;;
        *) echo new > "$package/$name" ;;
    esac
done

# Fail exactly one staged rename, never the rollback of the backup.
REAL_MV=$(command -v mv)
export REAL_MV
cat > "$tmp/mock/mv" <<'SH'
#!/usr/bin/env bash
if [ "${!#}" = "$FAIL_DEST" ] && [ ! -e "$HOME/failed" ]; then
    touch "$HOME/failed"
    exit 73
fi
exec "$REAL_MV" "$@"
SH
chmod +x "$tmp/mock/mv"

has_old_target() {
    [ "$layout" = upgrade ] || { [ "$layout" = partial ] && [[ "$1" = *.vst3 || "$1" = */LICENSE.md ]]; }
}
for layout in fresh partial upgrade; do
    for file in "${targets[@]}"; do
        mkdir -p "${file%/*}"
        has_old_target "$file" || continue
        case "$file" in
            *.lv2|*.vst3) mkdir "$file"; echo old > "$file/version" ;;
            *) echo old > "$file" ;;
        esac
    done
    for dest in "${targets[@]}"; do
        rc=0
        PATH="$tmp/mock:$PATH" FAIL_DEST="$dest" bash "$package/install.sh" >/dev/null || rc=$?
        if [ "$rc" != 73 ]; then echo "Expected failure replacing $dest, got $rc" >&2; exit 1; fi
        rm "$HOME/failed"
        for file in "${targets[@]}"; do
            if ! has_old_target "$file"; then
                if [ -e "$file" ]; then echo "Unexpected $file after failed $layout" >&2; exit 1; fi
            elif [ -d "$file" ]; then
                grep -qx old "$file/version"
            else
                grep -qx old "$file"
            fi
        done
        grep -qx keep "$profile"
    done
    bash "$package/install.sh" >/dev/null
    for file in "${targets[@]}"; do
        if [ -d "$file" ]; then grep -qx new "$file/version"; else grep -qx new "$file"; fi
    done
    bash "$package/install.sh" --uninstall >/dev/null
    for file in "${targets[@]}"; do test ! -e "$file"; done
    grep -qx keep "$profile"
    echo "$layout: rollback and install/uninstall OK"
done
