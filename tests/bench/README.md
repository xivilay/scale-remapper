# Benchmarks and spikes (macOS only)

Measurement rigs behind the stack decision and the performance baseline.
They are not part of the product build, are not run by CTest or CI, and need a desktop session.
Each is its own CMake project; the root `CMakeLists.txt` does not include them.

| Directory | What it is |
|---|---|
| `baseline/` | `MidiBaseline`: a minimal JUCE VST3 host that loads a plug-in, plays a synthetic MIDI stream, and samples RSS and CPU in phases (empty, closed, open, re-closed, clicks). `run.py` repeats it in three fresh processes and prints CSV only if every MIDI/state check passed. |
| `editors/` | `BenchWeb` and `BenchNative`: two minimal MIDI-effect VST3s with the same workload, one with a WebView editor (`WebEditor.h`) and one with native JUCE components (`NativeEditor.h`). They were built to compare editor costs for the stack decision. `observe.py` additionally logs macOS WebKit helper processes. `smoke/` checks state restore with a live editor. |

`editors/WebEditor.h` is the WebView spike of the stack decision. The product uses native components only; the spike stays here as the reproducible comparison.

## JUCE version

- `baseline/` uses the repository's JUCE (`external/juce`, 9.0.7) by default. The baseline numbers were taken with a separate JUCE 7.0.9 host so the host stays fixed while the plug-in changes: pass `-DJUCE_SOURCE=/path/to/JUCE-7.0.9` to reproduce them.
- `editors/` requires `-DJUCE_SOURCE=/path/to/JUCE-9.0.7`; `Processor.cpp` asserts that version.
- `editors/smoke/` always uses `external/juce`.

## Running

From the repository root, with a Release VST3 of the plug-in under test:

```sh
export MACOSX_DEPLOYMENT_TARGET=13.0
cmake -S tests/bench/baseline -B build/baseline -DCMAKE_BUILD_TYPE=Release
cmake --build build/baseline --config Release --target MidiBaseline
host=build/baseline/MidiBaseline_artefacts/Release/MidiBaseline
vst=build/ScaleRemapper_artefacts/Release/VST3/ScaleRemapper.vst3
# x y: RootNext button center in points from the window's top-left corner
# (112 407 for the default 550x750 Play layout; for a custom layout, run
# `"$host" "$vst" preview.png` or inspect the RootNext component bounds).
python3 tests/bench/baseline/run.py "$host" "$vst" 112 407 build/baseline/test.filtergraph > build/baseline/samples.csv
```

Do not interact with the window during a run and keep LUMI disconnected. Compare only runs on the same machine and the same host JUCE version.
