# Change Log
All notable changes to this project will be documented in this file.

## [1.0.0] - 2026-12-29

### Added

* Native JUCE 9 UI with Play, Explore (Atlas, search, tone-count filter, Modes), and Settings views
* 494-scale verified 12-TET catalogue across 59 musical systems and 29 traditions
* Personal preset library with save, rename, delete, JSON import/export, and legacy `scales.txt` import
* Keyboard preset switching via two black keys (works with the plug-in window closed)
* Per-instance UI state (window size, Colors, active view, filters) and per-user appearance preferences (Mini Orbit style, keyboard layout)
* macOS `.pkg` and Windows `.exe` installers alongside portable archives

### Changed

* Upgraded JUCE from 7.0.9 to 9.0.7 and replaced the React/WebView UI with native JUCE Components
* Switched project license to AGPLv3
* ROLI LUMI device ownership is managed per processor instance, working even when the editor window is closed

### Fixed

* Audio-thread scale derivation and `processBlock` avoid heap allocations (given sufficient host `MidiBuffer` capacity and a block within the 32 KiB output reserve) and defer interval parameter notifications to the message thread
* Backward-compatible state restoration for projects created with 0.7.6

### Removed

* Retired React/WebView UI (`ui/`, `external/react-juce`) and experimental Android build

## [0.7.6] - 2024-01-26

### Changed

* [ui] inner dependencies (music-theory)
* changed app icon, added more sizes

### Added

* AUv3 unsigned iOS .ipa release. It is not present in official Apple store and can be sideloaded/installed manualy (with Sideloadly or TrollStore)

## [0.7.5] - 2024-01-11

### Changed

* [ui] inner dependencies (music-theory)
* [juce] update to 7.0.9

## [0.7.4] - 2023-12-07

### Changed

* [ui] inner dependencies (music-theory)

## [0.7.3] - 2023-11-30

### Added

* AUv3 build configurations

## [0.7.2] - 2023-11-30

### Changed

* [ui] updated packages and add support for web

## [0.7.1] - 2023-02-25

### Fixed

* Disable WinRT in plugins due to performance issues

## [0.7.0] - 2023-02-15

### Fixed

* LV2 plugins didn't work due to incorrect URL
* [ui] incorrect sizing of list elements

### Added

* [ui] colors mode for remapped keyboard
* buttons to cycle through the modes with the same keys selected
* icon for standalone app
* [LUMI keys](https://roli.com/products/blocks/lumi-keys-studio-edition) hardware support (4 modes, if plugin is disabled it will only highlight the key, otherwise it will highlight remapped keys, power button is changing color mode)
* custom scales override is possible if `scales.txt` is placed near the plugin binary file. Text file should list scales in format `intervals scaleName`, ex:
    
    ```
    2 1 2 2 2 2 1 Melodic Minor 
    2 1 2 2 1 3 1 Harmonic Minor
    ```

### Changed

* updated JUCE to 7.0.5
* [ui] updated minor deps

## [0.6.1] - 2023-02-08

### Changed

* [ui] event system to support correct multiple parameters change

## [0.5.2] - 2022-07-26

### Added

* lv2 support
* vst support for hosts incompatible with vst3 midi (won't be distributed due to the license limitations)

## [0.5.1] - 2022-01-07

### Added

* [ui] interactive keyboard feature

## [0.4.2] - 2021-12-26

### Changed

* [ui] restyled color theme
* resticted window resize

## [0.4.1] - 2021-12-10

### Changed

* removed loading indicator

### Fixed

* [ui] index was set to 0 after first scale switching
* initial scale intervals were set to follow default scale (major)

## [0.4.0] - 2021-12-10

### Changed

* moved state to redux store
* now the saved params are restored correctly

### Fixed

* multiple inconsistencies in behavior

## [0.3.12] - 2021-12-5

### Fixed

* extract-release-notes action couldn't find changelog

## [0.3.11] - 2021-12-5

### Added

* Added changelog
* Integrated changelog into pipeline