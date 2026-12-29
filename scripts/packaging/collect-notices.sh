#!/usr/bin/env bash
# Collect full third-party copyright and permission notices from pinned submodules.
# Usage: collect-notices.sh <repo root> <output file>
set -euo pipefail

root=${1:?usage: collect-notices.sh <repo root> <output file>}
out=${2:?missing output file}

mkdir -p "$(dirname "$out")"

tmp=$(mktemp)
trap 'rm -f "$tmp"' EXIT

append_notice() {
    local title="$1"
    local rel="$2"
    local file="$root/$rel"
    if [ ! -f "$file" ]; then
        echo "missing notice file: $file" >&2
        exit 1
    fi
    {
        printf '\n================================================================================\n'
        printf '%s (%s)\n' "$title" "$rel"
        printf '================================================================================\n\n'
        cat "$file"
        printf '\n'
    } >> "$tmp"
}

if [ ! -f "$root/docs/THIRD_PARTY_NOTICES.md" ]; then
    echo "missing summary: $root/docs/THIRD_PARTY_NOTICES.md" >&2
    exit 1
fi

cat "$root/docs/THIRD_PARTY_NOTICES.md" > "$tmp"
printf '\n\n# Full Third-Party Licence Texts\n' >> "$tmp"

append_notice "JUCE 9.0.7" "external/juce/LICENSE.md"
append_notice "roli_blocks_basics 6.0.1" "external/roli_blocks_basics/LICENSE.txt"
append_notice "HarfBuzz" "external/juce/modules/juce_graphics/fonts/harfbuzz/COPYING"
append_notice "SheenBidi" "external/juce/modules/juce_graphics/unicode/sheenbidi/LICENSE"
append_notice "libpng" "external/juce/modules/juce_graphics/image_formats/pnglib/LICENSE"
append_notice "libjpeg (IJG)" "external/juce/modules/juce_graphics/image_formats/jpglib/README"
append_notice "libwebp" "external/juce/modules/juce_graphics/image_formats/libwebp/COPYING"
append_notice "LunaSVG" "external/juce/modules/juce_graphics/drawables/lunasvg/LICENSE"
append_notice "zlib" "external/juce/modules/juce_core/zip/zlib/LICENSE"
append_notice "Steinberg VST3 SDK" "external/juce/modules/juce_audio_processors_headless/format_types/VST3_SDK/LICENSE.txt"
append_notice "Apple AudioUnitSDK" "external/juce/modules/juce_audio_plugin_client/AU/AudioUnitSDK/LICENSE.txt"
append_notice "LV2 SDK (lv2)" "external/juce/modules/juce_audio_processors_headless/format_types/LV2_SDK/lv2/COPYING"
append_notice "LV2 SDK (lilv)" "external/juce/modules/juce_audio_processors_headless/format_types/LV2_SDK/lilv/COPYING"
append_notice "LV2 SDK (serd)" "external/juce/modules/juce_audio_processors_headless/format_types/LV2_SDK/serd/COPYING"
append_notice "LV2 SDK (sord)" "external/juce/modules/juce_audio_processors_headless/format_types/LV2_SDK/sord/COPYING"
append_notice "LV2 SDK (sratom)" "external/juce/modules/juce_audio_processors_headless/format_types/LV2_SDK/sratom/COPYING"
append_notice "FLAC (juce_audio_formats)" "external/juce/modules/juce_audio_formats/codecs/flac/Flac Licence.txt"
append_notice "Ogg (juce_audio_formats)" "external/juce/modules/juce_audio_formats/codecs/ogg/COPYING"
append_notice "Vorbis (juce_audio_formats)" "external/juce/modules/juce_audio_formats/codecs/vorbis/COPYING"
append_notice "Opus (juce_audio_formats)" "external/juce/modules/juce_audio_formats/codecs/opus/opus/COPYING"
append_notice "libopusenc (juce_audio_formats)" "external/juce/modules/juce_audio_formats/codecs/opus/libopusenc/COPYING"
append_notice "opusfile (juce_audio_formats)" "external/juce/modules/juce_audio_formats/codecs/opus/opusfile/COPYING"

mv "$tmp" "$out"
