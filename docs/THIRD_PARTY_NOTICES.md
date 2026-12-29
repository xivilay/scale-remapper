# Third-party notices

ScaleRemapper itself is licensed under the GNU Affero General Public License v3.0 (see `LICENSE.md`).
Binary builds statically include the components below. Each keeps its own licence; the texts are
shipped with the corresponding source in the repository's submodules, at the paths given.

## Framework

| Component | Version | Licence | Where |
|---|---|---|---|
| [JUCE](https://juce.com) (submodule `external/juce`) | 9.0.7 | AGPLv3 or commercial. This project uses it under AGPLv3 | `external/juce/LICENSE.md` |
| [roli_blocks_basics](https://github.com/WeAreROLI/roli_blocks_basics) (submodule `external/roli_blocks_basics`), Copyright (c) 2020 ROLI Ltd | 6.0.1 | ISC | `external/roli_blocks_basics/LICENSE.txt` |

## Libraries bundled inside JUCE 9.0.7

Compiled into the plug-in through the JUCE modules in use (`juce_graphics`, `juce_core`,
`juce_audio_processors`, ...). Paths are relative to `external/juce/modules/`.

| Library | Licence | Licence file |
|---|---|---|
| HarfBuzz | "Old MIT" | `juce_graphics/fonts/harfbuzz/COPYING` |
| SheenBidi | Apache-2.0 | `juce_graphics/unicode/sheenbidi/LICENSE` |
| libpng | PNG Reference Library License v2 | `juce_graphics/image_formats/pnglib/LICENSE` |
| libjpeg (Independent JPEG Group) | IJG licence | `juce_graphics/image_formats/jpglib/README` |
| libwebp | BSD-3-Clause | `juce_graphics/image_formats/libwebp/COPYING` |
| LunaSVG | MIT | `juce_graphics/drawables/lunasvg/LICENSE` |
| zlib | zlib licence | `juce_core/zip/zlib/LICENSE` |
| Steinberg VST3 SDK (headless copy) | MIT | `juce_audio_processors_headless/format_types/VST3_SDK/LICENSE.txt` |
| Apple AudioUnitSDK | Apache-2.0 | `juce_audio_plugin_client/AU/AudioUnitSDK/LICENSE.txt` |
| LV2 (lv2, lilv, serd, sord, sratom), only in the LV2 build | ISC | `juce_audio_processors_headless/format_types/LV2_SDK/*/COPYING` |

The desktop macOS build includes the Standalone wrapper, which also uses `juce_audio_utils` and
`juce_gui_extra` (same AGPLv3 licence as the other JUCE modules). `juce_audio_formats` is not linked,
so its codecs (FLAC, Ogg, Vorbis, Opus) are not part of the plug-in binaries.

## Assets and data

| Asset | Source | Licence |
|---|---|---|
| Application icons `src/icons/*.png` | Drawn for this project from the plug-in's own header mark | Same as the project (AGPLv3) |
| Fonts | None bundled. The editor uses the system's default fonts | not applicable |
| Scale catalogue (`src/editor/FactoryCatalog.h`, 494 interval patterns and names) | Compiled for this project. Names and interval sets come from the Scala mode registry by Manuel Op de Coul (`modename.html`) and published treatises (Baker, Ricker, Lateef, Slonimsky, Russell, Harris/Kingstone, Levine, Yavorsky/Kholopov, Persichetti, Ron Miller), audited by the author | Factual data (interval sets, historical names). The compilation is distributed with the project under AGPLv3. No text of the sources is reproduced |

