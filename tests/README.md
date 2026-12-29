# Running tests

Follow the [platform setup](../docs/BUILDING.md) first. Run commands from the repository root. Tests are off by default; enabling them adds a separate executable without changing the plug-in.

## MIDI and editor tests

On a desktop with a display:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DSR_BUILD_TESTS=ON
cmake --build build --config Release --target ScaleRemapperTests --parallel 3
ctest --test-dir build -C Release --no-tests=error --output-on-failure
```

- **GoldenMidi** checks MIDI output against recorded examples, plus automation, state restore and preset handling. It can run without a display.
- **EditorMidi** drives real editor components and needs a display. Use `ctest --test-dir build -C Release -N` to check which tests were registered.

On **headless Linux**, CMake checks for `DISPLAY` **at configure time**. Wrapping only CTest in Xvfb can leave you with a passing run that never tested the editor. Install `xvfb` and `xauth` and use this sequence instead:

```sh
xvfb-run -a cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DSR_BUILD_TESTS=ON
cmake --build build --config Release --target ScaleRemapperTests --parallel 3
xvfb-run -a ctest --test-dir build -C Release --no-tests=error --output-on-failure
```

## Allocation counter

Use Clang with its AddressSanitizer runtime in a separate, native build. Only the test executable links the runtime. With Apple Clang on macOS:

```sh
cmake -S . -B build/alloc -DCMAKE_BUILD_TYPE=Release -DSR_BUILD_TESTS=ON -DSR_COUNT_ALLOCATIONS=ON
cmake --build build/alloc --config Release --target ScaleRemapperTests --parallel 3
ctest --test-dir build/alloc -C Release -R GoldenMidi --no-tests=error -V
```

The counter checks for zero heap allocations on the measured thread during the tested `processBlock` and parameter-change scenarios, including scale derivation. The host's `MidiBuffer` must have enough capacity for the resulting events, and the output must fit the processor's 32 KiB reserve. Larger blocks, such as several large SysEx messages, can trigger multiple allocations as buffers grow.

## Other checks

- **Linux installer:** `bash tests/packaging/linux-install.sh` exercises installation, rollback and removal in a temporary home directory. No plug-in build or system installation is required.
- **macOS VST3 host and benchmarks:** see [the benchmark guide](bench/README.md). These are separate CMake projects, not CTest targets.
