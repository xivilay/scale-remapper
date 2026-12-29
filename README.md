# ScaleRemapper

MIDI-only effect plug-in and standalone app that remaps the white keys of a standard MIDI keyboard onto any musical scale. Play Dorian, Hirajoshi, Maqam, Raga, or custom interval sets without learning a new keyboard layout.

### Screenshots

![Play](./docs/screenshots/play.png)

![Explore](./docs/screenshots/explore.png)

### Features

- **Play and Explore views.** Play shows the current scale, a Mini Orbit pitch circle, and the Original and Remapped keyboards. Explore provides a categorized Atlas, search, tone-count filter, and Modes list.
- **494 built-in scales.** Verified 12-TET catalogue covering Western tonal/modal, jazz chord-scales, blues, bebop, symmetric/composer scales, Greek, Arabic, Turkish, Persian, Indian, Japanese, Chinese, Korean, Southeast Asian, African, and Indigenous traditions.
- **Custom scales and presets.** Click keys on the Original keyboard to build any 12-tone interval set, save personal presets, rename or delete them, and import/export as JSON (including legacy `scales.txt` import). Personal presets are shared across all open instances.
- **Keyboard preset switching.** Optionally bind two black keys (on a chosen or any MIDI channel) to step through presets, even with the plug-in window closed.
- **Per-instance and per-user state.** Window size, Colors mode, active view, and filters save with each plug-in instance and DAW project. Mini Orbit style and keyboard layout persist per user.
- **ROLI LUMI support.** Optional key lighting and colour toggle through the ROLI Blocks API (Settings → LUMI).
- **Host automation.** Root, tones, scale group, mode, interval steps, and bypass are exposed to the host. Existing 0.7.6 DAW projects remain compatible.

### Platforms

| Platform | Formats | Distribution |
|---|---|---|
| macOS (Universal: Apple Silicon + Intel) | VST3, AU, Standalone | `.pkg` installer and portable `.zip` |
| Windows (x64) | VST3, LV2, Standalone | `.exe` installer and portable `.zip` |
| Linux (x64) | VST3, LV2, Standalone | `.tar.gz` archive with `install.sh` |
| iOS | AUv3 | Unsigned `.ipa` for sideloading |

### Building

Requirements: CMake 3.22+ and a C++17 compiler. JUCE 9.0.7 and `roli_blocks_basics` are pinned as submodules.

```sh
git clone https://github.com/xivilay/scale-remapper
cd scale-remapper
git submodule update --init
```

On Windows, apply the ROLI MIDI workaround once in Git Bash before configuring:

```sh
bash scripts/patches/prepare-roli.sh
```

Configure and build:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

On Windows, `scripts\win\build.bat` (Release) and `scripts\win\debug.bat` (Debug) build Standalone and VST3 into `build/windows-release` and `build/windows-debug`.

### Tests

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DSR_BUILD_TESTS=ON
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

`GoldenMidi` verifies MIDI remapping and state persistence against a recorded reference. `EditorMidi` drives the UI components and requires a display (use `xvfb-run` on headless Linux). Pass `-DSR_COUNT_ALLOCATIONS=ON` with Clang to verify zero allocations in `processBlock` and derived-step calculation (when the host's `MidiBuffer` has sufficient capacity).

### License

ScaleRemapper is free software under the [GNU Affero General Public License v3.0](./LICENSE.md) (AGPL-3.0). It is built with JUCE 9 (AGPLv3). Third-party component notices are listed in [docs/THIRD_PARTY_NOTICES.md](./docs/THIRD_PARTY_NOTICES.md). Version 0.7.6 and earlier were released under GPLv3.
