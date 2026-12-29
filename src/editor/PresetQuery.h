#pragma once

#include <bitset>
#include <map>
#include <juce_data_structures/juce_data_structures.h>

namespace scale_remapper {
struct PresetQuery {
    juce::String text, tag;

    // An empty selection means All, including after the last toggle.
    bool allTones() const { return tones.none(); }
    void clearTones() { tones.reset(); }

    bool isSelected(int count) const {
        return valid(count) && tones.test(static_cast<size_t>(count - 1));
    }

    void toggleTones(int count) {
        if (valid(count)) tones.flip(static_cast<size_t>(count - 1));
    }

    bool operator==(const PresetQuery& other) const {
        return text == other.text && tag == other.tag && tones == other.tones;
    }

    static juce::Identifier stateType() { return "PresetFilters"; }

    juce::ValueTree toState() const {
        juce::ValueTree state(stateType());
        state.setProperty("version", 1, nullptr);
        state.setProperty("text", text, nullptr);
        state.setProperty("tag", tag, nullptr);
        state.setProperty("tones", static_cast<int>(tones.to_ulong()), nullptr);
        return state;
    }

    static PresetQuery fromState(const juce::ValueTree& state) {
        if (!state.hasType(stateType()) || state.getProperty("version").toString() != "1") return {};
        PresetQuery result;
        result.text = state.getProperty("text").toString().replaceCharacters("\r\n", "  ").trim();
        result.tag = state.getProperty("tag").toString();
        const auto mask = state.getProperty("tones").toString();
        if (mask.isNotEmpty() && mask.length() <= 4 && mask.containsOnly("0123456789") && mask.getIntValue() < 4096)
            result.tones = std::bitset<12>(static_cast<unsigned long>(mask.getIntValue()));
        return result;
    }

    // Fold the Latin diacritics for lookup only (catalogue and user names).
    // Keep accidentals and numbers significant and never rewrite a display name.
    static juce::String searchKey(const juce::String& value) {
        struct Fold { char plain; const char* accented; };
        static const Fold folds[] = {
            {'a', u8"\u00e0\u00e1\u00e2\u00e3\u00e4\u00e5\u0101\u0103\u0105\u01ce\u1ea1\u1ea3\u1ea5\u1ea7\u1ea9\u1eab\u1ead\u1eaf\u1eb1\u1eb3\u1eb5\u1eb7\u00c0\u00c1\u00c2\u00c3\u00c4\u00c5\u0100\u0102\u0104\u01cd\u1ea0\u1ea2\u1ea4\u1ea6\u1ea8\u1eaa\u1eac\u1eae\u1eb0\u1eb2\u1eb4\u1eb6"},
            {'c', u8"\u00e7\u0107\u0109\u010b\u010d\u00c7\u0106\u0108\u010a\u010c"},
            {'d', u8"\u010f\u0111\u010e\u0110"},
            {'e', u8"\u00e8\u00e9\u00ea\u00eb\u0113\u0115\u0117\u0119\u011b\u1eb9\u1ebb\u1ebd\u1ebf\u1ec1\u1ec3\u1ec5\u1ec7\u00c8\u00c9\u00ca\u00cb\u0112\u0114\u0116\u0118\u011a\u1eb8\u1eba\u1ebc\u1ebe\u1ec0\u1ec2\u1ec4\u1ec6"},
            {'g', u8"\u011d\u011f\u0121\u0123\u011c\u011e\u0120\u0122"},
            {'h', u8"\u0125\u0127\u0124\u0126"},
            {'i', u8"\u00ec\u00ed\u00ee\u00ef\u0129\u012b\u012d\u012f\u0131\u1ec9\u1ecb\u00cc\u00cd\u00ce\u00cf\u0128\u012a\u012c\u012e\u0130\u1ec8\u1eca"},
            {'j', u8"\u0135\u0134"},
            {'k', u8"\u0137\u0136"},
            {'l', u8"\u013a\u013c\u013e\u0140\u0142\u0139\u013b\u013d\u013f\u0141"},
            {'n', u8"\u00f1\u0144\u0146\u0148\u00d1\u0143\u0145\u0147"},
            {'o', u8"\u00f2\u00f3\u00f4\u00f5\u00f6\u00f8\u014d\u014f\u0151\u01a1\u01d2\u1ecd\u1ecf\u1ed1\u1ed3\u1ed5\u1ed7\u1ed9\u1edb\u1edd\u1edf\u1ee1\u1ee3\u00d2\u00d3\u00d4\u00d5\u00d6\u00d8\u014c\u014e\u0150\u01a0\u01d1\u1ecc\u1ece\u1ed0\u1ed2\u1ed4\u1ed6\u1ed8\u1eda\u1edc\u1ede\u1ee0\u1ee2"},
            {'r', u8"\u0155\u0157\u0159\u0154\u0156\u0158"},
            {'s', u8"\u015b\u015d\u015f\u0161\u0219\u1e63\u015a\u015c\u015e\u0160\u0218\u1e62"},
            {'t', u8"\u0163\u0165\u021b\u0167\u0162\u0164\u021a\u0166"},
            {'u', u8"\u00f9\u00fa\u00fb\u00fc\u0169\u016b\u016d\u016f\u0171\u0173\u01b0\u01d4\u1ee5\u1ee7\u1ee9\u1eeb\u1eed\u1eef\u1ef1\u00d9\u00da\u00db\u00dc\u0168\u016a\u016c\u016e\u0170\u0172\u01af\u01d3\u1ee4\u1ee6\u1ee8\u1eea\u1eec\u1eee\u1ef0"},
            {'w', u8"\u0175\u0174"},
            {'y', u8"\u00fd\u00ff\u0177\u1ef3\u1ef9\u1ef7\u1ef5\u00dd\u0178\u0176\u1ef2\u1ef8\u1ef6\u1ef4"},
            {'z', u8"\u017a\u017c\u017e\u0179\u017b\u017d"},
        };
        static const auto table = [] {
            std::map<juce::juce_wchar, juce::juce_wchar> result;
            for (const auto& fold : folds)
                for (auto ch : juce::String::fromUTF8(fold.accented))
                    result[ch] = static_cast<juce::juce_wchar>(fold.plain);
            return result;
        }();
        juce::String key;
        for (auto ch : value) {
            if (ch == '-' || ch == ' ' || ch == '\'' || ch == 0x2013 || ch == 0x2019
                || (ch >= 0x300 && ch <= 0x36f)) continue;
            const auto found = ch < 128 ? table.end() : table.find(ch);
            key << (found == table.end() ? juce::CharacterFunctions::toLowerCase(ch) : found->second);
        }
        return key;
    }

    bool matchesName(const juce::String& name) const {
        return name.isNotEmpty() && (text.isEmpty() || name.containsIgnoreCase(text));
    }

   private:
    static bool valid(int count) { return count >= 1 && count <= 12; }
    std::bitset<12> tones;
};

// Shared only by an instance's editor and state callbacks, never processBlock.
class PresetFilterState {
   public:
    PresetQuery get() const {
        const juce::ScopedLock lock(mutex);
        return query;
    }
    void set(const PresetQuery& next) {
        const juce::ScopedLock lock(mutex);
        query = next;
    }

   private:
    mutable juce::CriticalSection mutex;
    PresetQuery query;
};
}  // namespace scale_remapper
