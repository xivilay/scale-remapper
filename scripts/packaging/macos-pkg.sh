#!/usr/bin/env bash
# Build macOS universal .pkg installer and portable .zip archive.
# Usage: macos-pkg.sh <artefacts/Release dir> <output dir> <version> [repo root]
set -euo pipefail

artefacts=${1:?usage: macos-pkg.sh <artefacts/Release dir> <output dir> <version> [repo root]}
outdir=${2:?missing output dir}
version=${3:?missing version}
root=${4:-$(cd "$(dirname "$0")/../.." && pwd)}

app="$artefacts/Standalone/ScaleRemapper.app"
vst3="$artefacts/VST3/ScaleRemapper.vst3"
au="$artefacts/AU/ScaleRemapper.component"

for item in "$app" "$vst3" "$au"; do
    if [ ! -d "$item" ]; then
        echo "missing bundle: $item" >&2
        exit 1
    fi
done

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$outdir"

notices="$work/THIRD_PARTY_NOTICES.txt"
bash "$root/scripts/packaging/collect-notices.sh" "$root" "$notices"

embed_notices() {
    local bundle="$1"
    mkdir -p "$bundle/Contents/Resources"
    cp "$root/LICENSE.md" "$bundle/Contents/Resources/LICENSE.md"
    cp "$notices" "$bundle/Contents/Resources/THIRD_PARTY_NOTICES.txt"
    # Adding resources breaks the seal of a signed bundle, so seal it again (ad hoc, or with the
    # identity in SR_CODESIGN_IDENTITY for a release build). An unsigned bundle stays unsigned.
    if codesign -d "$bundle" >/dev/null 2>&1; then
        codesign --force --sign "${SR_CODESIGN_IDENTITY:--}" --timestamp=none "$bundle" >/dev/null 2>&1
        if ! codesign --verify --strict "$bundle" 2>/dev/null; then
            echo "bundle signature invalid after adding notices: $bundle" >&2
            exit 1
        fi
    fi
}

build_component_pkg() {
    local id="$1"
    local src="$2"
    local install_location="$3"
    local out_pkg="$4"
    local stage="$work/stage-$id"
    local plist="$work/plist-$id.plist"

    mkdir -p "$stage"
    local staged_bundle="$stage/$(basename "$src")"
    ditto "$src" "$staged_bundle"
    embed_notices "$staged_bundle"
    pkgbuild --analyze --root "$stage" "$plist" >/dev/null
    /usr/libexec/PlistBuddy -c "Set :0:BundleIsRelocatable false" "$plist" 2>/dev/null \
        || /usr/libexec/PlistBuddy -c "Add :0:BundleIsRelocatable bool false" "$plist"
    pkgbuild \
        --root "$stage" \
        --component-plist "$plist" \
        --identifier "$id" \
        --version "$version" \
        --install-location "$install_location" \
        "$out_pkg" >/dev/null
}

build_component_pkg "dev.xivilay.ScaleRemapper.standalone" "$app" "/Applications" "$work/standalone.pkg"
build_component_pkg "dev.xivilay.ScaleRemapper.vst3" "$vst3" "/Library/Audio/Plug-Ins/VST3" "$work/vst3.pkg"
build_component_pkg "dev.xivilay.ScaleRemapper.au" "$au" "/Library/Audio/Plug-Ins/Components" "$work/au.pkg"

mkdir -p "$work/resources"
cp "$root/LICENSE.md" "$work/resources/LICENSE.txt"
cp "$notices" "$work/resources/THIRD_PARTY_NOTICES.txt"

cat > "$work/distribution.xml" <<EOF
<?xml version="1.0" encoding="utf-8"?>
<installer-gui-script minSpecVersion="2">
    <title>ScaleRemapper $version</title>
    <options customize="allow" require-scripts="false" hostArchitectures="arm64,x86_64"/>
    <readme file="THIRD_PARTY_NOTICES.txt" mime-type="text/plain"/>
    <license file="LICENSE.txt" mime-type="text/plain"/>
    <choices-outline>
        <line choice="choice_standalone"/>
        <line choice="choice_vst3"/>
        <line choice="choice_au"/>
    </choices-outline>
    <choice id="choice_standalone" title="Standalone Application" description="Installs ScaleRemapper.app into /Applications.">
        <pkg-ref id="dev.xivilay.ScaleRemapper.standalone"/>
    </choice>
    <choice id="choice_vst3" title="VST3 Plug-in" description="Installs ScaleRemapper.vst3 into /Library/Audio/Plug-Ins/VST3.">
        <pkg-ref id="dev.xivilay.ScaleRemapper.vst3"/>
    </choice>
    <choice id="choice_au" title="Audio Unit (AU) Plug-in" description="Installs ScaleRemapper.component into /Library/Audio/Plug-Ins/Components.">
        <pkg-ref id="dev.xivilay.ScaleRemapper.au"/>
    </choice>
    <pkg-ref id="dev.xivilay.ScaleRemapper.standalone" version="$version" onConclusion="none">standalone.pkg</pkg-ref>
    <pkg-ref id="dev.xivilay.ScaleRemapper.vst3" version="$version" onConclusion="none">vst3.pkg</pkg-ref>
    <pkg-ref id="dev.xivilay.ScaleRemapper.au" version="$version" onConclusion="none">au.pkg</pkg-ref>
</installer-gui-script>
EOF

productbuild \
    --distribution "$work/distribution.xml" \
    --resources "$work/resources" \
    --package-path "$work" \
    "$outdir/ScaleRemapper-macOS.pkg" >/dev/null

# Portable .zip archive
portable="$work/ScaleRemapper-macOS"
mkdir -p "$portable"
ditto "$app" "$portable/ScaleRemapper.app"
ditto "$vst3" "$portable/ScaleRemapper.vst3"
ditto "$au" "$portable/ScaleRemapper.component"
embed_notices "$portable/ScaleRemapper.app"
embed_notices "$portable/ScaleRemapper.vst3"
embed_notices "$portable/ScaleRemapper.component"
cp "$root/LICENSE.md" "$portable/LICENSE.md"
cp "$notices" "$portable/THIRD_PARTY_NOTICES.txt"
ditto -c -k --sequesterRsrc --keepParent "$portable" "$outdir/ScaleRemapper-macOS.zip"

echo "Built $outdir/ScaleRemapper-macOS.pkg and $outdir/ScaleRemapper-macOS.zip"
