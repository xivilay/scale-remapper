# Build ScaleRemapper for desktop

You'll need Git, CMake 3.22 or newer and a C++17 compiler. The repository pins JUCE 9.0.7 and `roli_blocks_basics` as Git submodules.

```sh
git clone https://github.com/xivilay/scale-remapper
cd scale-remapper
git submodule update --init
```

Run the remaining commands from the repository root.

## Platform setup

- **macOS:** Install Xcode and its command line tools. The default desktop deployment target is macOS 13.0.
- **Windows:** Install Visual Studio with the Desktop development with C++ workload. Before configuring, run the following command in Git Bash to apply the ROLI MIDI workaround to the submodule. Repeat after resetting or updating the submodule.

  ```sh
  bash scripts/patches/prepare-roli.sh
  ```

- **Linux:** On Ubuntu 22.04, install the compiler, build tools and JUCE dependencies:

  ```sh
  sudo apt-get update
  sudo apt-get install -y build-essential pkg-config libasound2-dev libcurl4-openssl-dev \
    libfontconfig1-dev libfreetype6-dev libgl1-mesa-dev libx11-dev libxcomposite-dev \
    libxcursor-dev libxext-dev libxi-dev libxinerama-dev libxrandr-dev libxrender-dev
  ```

## Configure and build

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel 3
```

Look in `build/ScaleRemapper_artefacts/Release/` for the standalone app, VST3 and either AU (macOS) or LV2 (Windows and Linux). To build just one format, add a target such as `--target ScaleRemapper_VST3` to the build command.

On **macOS**, the commands above build for the native architecture by default. For a universal build, use a separate directory:

```sh
cmake -S . -B build/universal -DCMAKE_BUILD_TYPE=Release "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64"
cmake --build build/universal --config Release --parallel 3
```

On **Windows**, the optional x64 batch scripts build only Standalone and VST3:

| Script | Build directory |
| --- | --- |
| `scripts\win\build.bat` | `build/windows-release` |
| `scripts\win\debug.bat` | `build/windows-debug` |

See [Running tests](../tests/README.md) for the test targets and [the build workflow](../.github/workflows/cmake.yml) for packaging and iOS settings.
