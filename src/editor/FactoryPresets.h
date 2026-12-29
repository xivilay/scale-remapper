#pragma once

#include <algorithm>
#include <iterator>
#include <vector>
#include <juce_core/juce_core.h>
#include "FactoryCatalog.h"

namespace scale_remapper {
// IDs are stable across translations. Lower priority numbers are tried first;
// the order is library data, not a hierarchy hard-coded in the editor.
struct Classification {
    juce::String id, label;
    int priority;
    juce::String groupId{}, domain{};
    int order = 0;
};

struct ScaleNaming {
    ScaleId scale;
    juce::String contextId;
    juce::String name;
    juce::String source;
    juce::String aliases{}, qualifier{};
};

inline std::vector<Classification> factoryClassifications() {
    std::vector<Classification> result;
    for (const auto& branch : catalog::systems) {
        result.push_back({branch.id, juce::String::fromUTF8(branch.title),
                          branch.priority, branch.groupId, juce::String::fromUTF8(branch.domain),
                          static_cast<int>(result.size())});
    }
    return result;
}

// Built on demand and handed over: the shared index is the one long-lived copy.
inline std::vector<ScaleNaming> factoryNamings() {
    std::vector<ScaleNaming> result;
    result.reserve(std::size(catalog::entities));
    const juce::String source(catalog::source);
    for (const auto& item : catalog::entities)
        result.push_back({item.scale, item.system, juce::String::fromUTF8(item.name), source,
                          juce::String::fromUTF8(item.aliases), juce::String::fromUTF8(item.qualifier)});
    return result;
}
}  // namespace scale_remapper
