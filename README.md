# ScaleRemapper

**Play a different scale without changing your fingering.** ScaleRemapper is a MIDI effect plug-in and standalone app that maps the white keys of your keyboard to the notes of a scale. Try the same riff in Dorian, Hirajōshi or a scale you build yourself.

**[Download ScaleRemapper](https://github.com/xivilay/scale-remapper/releases)** · [What's changed](CHANGELOG.md)

## Play your first notes

ScaleRemapper changes MIDI notes. It makes no sound on its own.

1. **Connect an instrument.** In your DAW, put ScaleRemapper before a synth or piano as a MIDI effect. If your DAW uses separate tracks, route the plug-in's MIDI output to the instrument track instead.
2. **Pick a scale.** Start with a fresh instance, leave **Major** selected and change **Root** from C to D in **Play**. Make sure the switch at the top says **On**.
3. **Play C, D, E** on the white keys. You should hear **D, E, F♯**. If you hear both melodies, turn off the direct MIDI route from your keyboard to the instrument.

## Play and Explore

| Play | Explore |
| --- | --- |
| ![Play: C Olympos Enharmonic, its intervals and the remapped keyboard](docs/screenshots/play.png) | ![Explore: browsing Japanese koto and shamisen modes in the Atlas](docs/screenshots/explore.png) |
| See the notes on the pitch circle and compare the Original and Remapped keyboards. | Search 494 built-in scales, browse the Atlas by tradition or filter by number of tones. |

- **Build your own scale.** Click notes on the **Original** keyboard to edit the scale. Choose any combination of notes from the 12-tone equal-tempered octave.
- **Keep a personal library.** Save presets, share them as JSON or import a legacy `scales.txt` file. Your presets are available across plug-in instances.
- **Switch presets while playing.** Assign two black keys to step back and forth, even with the plug-in window closed.
- **Automate changes.** Record root, scale group, tone count, mode, individual intervals and bypass in your DAW.
- **Pick up where you left off.** Your DAW project saves the scale, view and filters for each instance. You can also load projects saved with 0.7.6.
- **Light up a ROLI LUMI.** Enable key lighting in **Settings → LUMI**.

## Platforms and formats

Check the [release assets](https://github.com/xivilay/scale-remapper/releases) for the downloads available for each version.

| Platform | Formats | Packages |
| --- | --- | --- |
| macOS (Apple silicon and Intel) | AU, VST3, standalone | Universal installer (.pkg) and portable .zip |
| Windows (x64) | VST3, LV2, standalone | Installer (.exe) and portable .zip |
| Linux (x64) | VST3, LV2, standalone | .tar.gz with `install.sh` |
| iOS | AUv3 | Unsigned .ipa for sideloading |

## License

ScaleRemapper is free software under the [GNU AGPL v3](LICENSE.md). It uses JUCE 9 under the same license. See [third-party notices](docs/THIRD_PARTY_NOTICES.md). Version 0.7.6 and earlier were released under GPLv3.

**For developers:** [Build from source](docs/BUILDING.md) · [Run the tests](tests/README.md)
