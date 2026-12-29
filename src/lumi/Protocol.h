#pragma once

namespace scale_remapper {
// Host parameter IDs are independent of device IDs and host parameter order.
inline constexpr char baseOctaveId[] = "baseOctave";

namespace lumi {
inline constexpr int octaveId = roli::BlocksProtocol::octave;
// ROLI's local octave configuration maps to host baseOctave 0..10.
inline constexpr int minOctave = -4;
inline constexpr int maxOctave = 6;
inline constexpr int rootId = roli::BlocksProtocol::key;
inline constexpr int globalKeyColor = roli::BlocksProtocol::globalKeyColour;
inline constexpr int rootKeyColor = roli::BlocksProtocol::rootKeyColour;
inline constexpr int colorModeId = roli::BlocksProtocol::user0;
}  // namespace lumi
}  // namespace scale_remapper
