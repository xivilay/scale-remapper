#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace scale_remapper {
// Host automation addresses families by their 0.7.6 order, not by scale name.
class ScaleCatalogue {
    using Steps = std::array<std::uint8_t, 12>;

    static int position(float raw, int count) {
        // JS rounded the product in double precision, including at half steps.
        return static_cast<int>(std::round(static_cast<double>(raw) * (count - 1)));
    }

   public:
    struct Family {
        Steps base{};
        int tones = 0;
        int modes = 0;

        Steps intervals(float mode) const {
            auto result = base;
            std::rotate(result.begin(), result.begin() + position(mode, modes), result.begin() + tones);
            return result;
        }
    };

    // Initialise once when constructing the processor, never in the audio callback.
    static const ScaleCatalogue& instance() {
        static const ScaleCatalogue catalogue;
        return catalogue;
    }

    int size(int tones) const { return static_cast<int>(groups[static_cast<size_t>(tones)].size()); }

    const Family& family(int tones, float index) const {
        return groups[static_cast<size_t>(tones)][static_cast<size_t>(position(index, size(tones)))];
    }

   private:
    ScaleCatalogue() {
        // Each of the 11 semitones between two roots can start another step.
        for (int mask = 0; mask < (1 << 11); ++mask) {
            Family f;
            int previous = 0;
            for (int pitch = 1; pitch <= 12; ++pitch) {
                if (pitch != 12 && (mask & (1 << (pitch - 1))) == 0) continue;
                f.base[static_cast<size_t>(f.tones++)] = static_cast<std::uint8_t>(pitch - previous);
                previous = pitch;
            }

            // Keep only the least rotation. Symmetric scales repeat before a full turn.
            auto rotation = f.base;
            do {
                ++f.modes;
                std::rotate(rotation.begin(), rotation.begin() + 1, rotation.begin() + f.tones);
            } while (rotation > f.base);
            if (rotation == f.base) groups[static_cast<size_t>(f.tones)].push_back(f);
        }

        for (auto& group : groups) {
            std::sort(group.begin(), group.end(), [](const Family& a, const Family& b) {
                const auto x = *std::max_element(a.base.begin(), a.base.end());
                const auto y = *std::max_element(b.base.begin(), b.base.end());
                return x == y ? a.base > b.base : x < y;
            });
        }
    }

    std::array<std::vector<Family>, 13> groups;
};
}  // namespace scale_remapper
