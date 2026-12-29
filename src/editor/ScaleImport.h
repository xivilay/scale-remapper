#pragma once

#include <utility>
#include <vector>
#include <juce_core/juce_core.h>

namespace scale_remapper {
struct ScaleImport {
    struct Entry {
        int line;
        juce::String name;
        std::vector<int> intervals;
    };
    enum class Reason { invalidInterval, incompleteOctave, missingName };
    struct Error { int line; Reason reason; };
    std::vector<Entry> entries;
    std::vector<Error> errors;

    static ScaleImport parse(const juce::String& text) {
        ScaleImport report;
        const auto lines = juce::StringArray::fromLines(text);
        for (int i = 0; i < lines.size(); ++i) {
            auto line = lines[i].trim();
            if (i == 0 && line.startsWithChar(0xfeff)) line = line.substring(1).trimStart();
            if (line.isEmpty() || line.startsWithChar('#')) continue;
            auto words = juce::StringArray::fromTokens(line, " \t", "");
            words.removeEmptyStrings();
            Entry entry{i + 1, {}, {}};
            int total = 0, word = 0;
            bool invalid = false;
            while (word < words.size() && words[word].containsOnly("0123456789")) {
                const auto& token = words[word++];
                const int interval = token.length() <= 2 ? token.getIntValue() : 0;
                if (interval < 1 || interval > 12 - total) {
                    invalid = true;
                    break;
                }
                entry.intervals.push_back(interval);
                total += interval;
            }
            if (invalid) report.errors.push_back({i + 1, Reason::invalidInterval});
            else if (total != 12) report.errors.push_back({i + 1, Reason::incompleteOctave});
            else if (word == words.size()) report.errors.push_back({i + 1, Reason::missingName});
            else {
                entry.name = words.joinIntoString(" ", word);
                report.entries.push_back(std::move(entry));
            }
        }
        return report;
    }
};
} // namespace scale_remapper
