#pragma once

#include <algorithm>
#include <atomic>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>
#include "../ScaleState.h"
#include "FactoryPresets.h"
#include "PresetLibrary.h"
#include "PresetQuery.h"
#include "ScaleImport.h"  // Not used here; CustomEditor.h still relies on this include.

namespace scale_remapper {
// Message-thread view of the numeric catalogue. Never infer a host snapshot
// from navigation: reverse the actual, octave-closed steps instead.
struct ScaleChoice {
    int tones, index, mode;

    bool operator==(ScaleChoice other) const {
        return tones == other.tones && index == other.index && mode == other.mode;
    }

    int families() const { return ScaleCatalogue::instance().size(tones); }
    float rawIndex() const { return float(index) / std::max(1, families() - 1); }
    const ScaleCatalogue::Family& family() const { return ScaleCatalogue::instance().family(tones, rawIndex()); }
    float rawMode() const { return float(mode) / std::max(1, family().modes - 1); }
    auto intervals() const { return family().intervals(rawMode()); }

    ScaleId id() const {
        const auto steps = intervals();
        ScaleId result = 0;
        for (int i = 0; i < tones; ++i) result = (result << 4) | steps[static_cast<size_t>(i)];
        return result;
    }

    static std::optional<ScaleChoice> fromId(ScaleId id) {
        ScaleState::Pattern pattern;
        while (id != 0) {
            if (pattern.count == pattern.steps.size()) return {};
            pattern.steps[pattern.count++] = static_cast<int>(id & 0xf);
            id >>= 4;
        }
        std::reverse(pattern.steps.begin(), pattern.steps.begin() + pattern.count);
        // Only a catalogue match is valid: positive steps closing at 12.
        return find(pattern);
    }

    static std::optional<ScaleChoice> find(const ScaleState::Pattern& pattern) {
        if (pattern.count == 0 || pattern.count > 12) return {};
        ScaleChoice choice{static_cast<int>(pattern.count), 0, 0};
        for (; choice.index < choice.families(); ++choice.index) {
            const auto& f = choice.family();
            for (choice.mode = 0; choice.mode < f.modes; ++choice.mode) {
                const auto steps = f.intervals(choice.rawMode());
                if (std::equal(steps.begin(), steps.end(), pattern.steps.begin())) return choice;
            }
        }
        return {};
    }

    // Ordered pitch classes, starting at root even when the octave wraps.
    std::vector<int> keys(int root) const {
        const auto steps = intervals();
        std::vector<int> result;
        result.reserve(static_cast<size_t>(tones));
        for (int i = 0; i < tones; ++i) {
            result.push_back(root);
            root = (root + steps[static_cast<size_t>(i)]) % 12;
        }
        return result;
    }

    ScaleChoice shifted(int& root, int direction) const {
        const auto steps = intervals();
        const int delta = direction > 0 ? steps[0] : -steps[static_cast<size_t>(tones - 1)];
        root = (root + delta + 12) % 12;
        const int modes = family().modes;
        return {tones, index, (mode + direction + modes) % modes};
    }

    ScaleChoice toggleKey(int root, int key) const {
        if (key == root) return *this;
        const auto pitches = keys(0);
        const int changed = (key - root + 12) % 12;
        ScaleState::Pattern pattern;
        int previous = 0;
        for (int pitch = 1; pitch <= 12; ++pitch) {
            const bool selected = std::find(pitches.begin(), pitches.end(), pitch) != pitches.end();
            const bool include = pitch == changed ? !selected : selected;
            if (!include && pitch != 12) continue;
            pattern.steps[pattern.count++] = pitch - previous;
            previous = pitch;
        }
        return find(pattern).value_or(*this);
    }
};

class EditorScales {
   public:
    struct Entry {
        ScaleChoice choice;
        juce::String name;
        juce::String contextId{};
    };

    struct Label {
        size_t rank; // Index into classifications(), in source priority order.
        juce::String name, source, aliases, qualifier, searchKey;
    };

    struct Facet {
        int count = 0;
        ScaleId sample = 0;
    };
    using Counts = std::map<juce::String, Facet>;

    // The factory index is built once per process and shared, read-only, by every copy.
    static EditorScales factory() { return EditorScales(sharedFactoryIndex()); }

    explicit EditorScales(std::vector<Classification> contexts = {}, const std::vector<ScaleNaming>& names = {})
        : index(std::make_shared<const Index>(std::move(contexts), names)) {}

   #if defined(SR_TEST_BUILD)
    static inline std::atomic<int> indexBuilds{0};
   #endif

    // Replaces only the personal layer; the shared factory index is untouched.
    void setUserPresets(const PresetLibrary::Presets& presets) {
        users.clear();
        for (const auto& preset : presets) {
            ScaleId id = 0;
            for (int step : preset.intervals) id = (id << 4) | static_cast<ScaleId>(step);
            const auto choice = ScaleChoice::fromId(id);
            if (!choice) continue;
            auto& record = users.try_emplace(id, UserRecord{*choice, {}}).first->second;
            record.names.push_back(UserName::make(preset.name.isEmpty() ? "Untitled scale" : preset.name));
        }
    }

    const std::vector<Classification>& classifications() const { return index->systems; }

    const std::vector<Label>& labels(ScaleId id) const {
        static const std::vector<Label> empty;
        const auto it = index->records.find(id);
        return it == index->records.end() ? empty : it->second.names;
    }

    PresetQuery validQuery(PresetQuery query) const {
        const auto& systems = index->systems;
        if (query.tag.isNotEmpty() && std::none_of(systems.begin(), systems.end(), [&](const auto& system) {
                return query.tag == system.id || query.tag == system.groupId;
            })) query.tag.clear();
        return query;
    }

    juce::String name(ScaleChoice choice) const {
        const auto id = choice.id();
        const auto factory = index->records.find(id);
        const auto personal = users.find(id);
        if (factory != index->records.end() || personal != users.end()) {
            const auto entry = resolve(choice, factory == index->records.end() ? nullptr : &factory->second.names,
                                       personal == users.end() ? nullptr : &personal->second.names, {}, {});
            if (entry.name.isNotEmpty()) return entry.name;
        }
        return "Unknown";
    }

    std::vector<Entry> search(const PresetQuery& query) const {
        std::vector<Entry> result;
        const auto key = PresetQuery::searchKey(query.text);
        forEachRecord([&](ScaleId, const ScaleChoice& choice, const std::vector<Label>* names,
                          const std::vector<UserName>* personal) {
            if (!query.allTones() && !query.isSelected(choice.tones)) return;
            auto entry = resolve(choice, names, personal, query, key);
            if (entry.name.isNotEmpty()) result.push_back(std::move(entry));
        });
        // Natural order: "#2 Ratnangi" before "#10 Rishabhapriya".
        std::stable_sort(result.begin(), result.end(), [](const Entry& a, const Entry& b) {
            return a.name.compareNatural(b.name) < 0;
        });
        return result;
    }

    // Count each ID once per branch and once per domain, ignoring only the
    // active category. Never sum child counts: branches can share a scale.
    Counts counts(PresetQuery query) const {
        query.tag.clear();
        const auto key = PresetQuery::searchKey(query.text);
        const auto& systems = index->systems;
        Counts result;
        std::map<juce::String, ScaleId> last;
        forEachRecord([&](ScaleId id, const ScaleChoice& choice, const std::vector<Label>* names,
                          const std::vector<UserName>* personal) {
            if (!query.allTones() && !query.isSelected(choice.tones)) return;
            auto add = [&](const juce::String& tag) {
                auto& seen = last[tag];
                if (seen == id) return;
                seen = id;
                auto& facet = result[tag];
                if (facet.count++ == 0) facet.sample = id;
            };
            if (resolve(choice, names, personal, query, key).name.isNotEmpty()) add({});
            if (names == nullptr) return;
            for (const auto& label : *names) {
                if (!matches(label, query, key)) continue;
                const auto& system = systems[label.rank];
                add(system.id);
                if (system.groupId.isNotEmpty()) add(system.groupId);
            }
        });
        return result;
    }

   private:
    // The lookup key is computed once when the user presets are installed.
    struct UserName {
        juce::String name, key;
        static UserName make(const juce::String& name) { return {name, PresetQuery::searchKey(name)}; }
    };

    struct Record {
        ScaleChoice choice;
        std::vector<Label> names;
    };

    struct UserRecord {
        ScaleChoice choice;
        std::vector<UserName> names;
    };

    // Immutable after construction: shared by every editor and navigator in the process.
    struct Index {
        Index(std::vector<Classification> contexts, const std::vector<ScaleNaming>& naming)
            : systems(std::move(contexts)) {
           #if defined(SR_TEST_BUILD)
            ++indexBuilds;
           #endif
            std::sort(systems.begin(), systems.end(), [](const auto& a, const auto& b) {
                if (a.priority != b.priority) return a.priority < b.priority;
                return a.order != b.order ? a.order < b.order : a.id < b.id;
            });
            // Bind names to their own context before searching. Never take a
            // Cartesian product of all labels and all classifications of a scale.
            for (const auto& entry : naming) {
                const auto system = std::find_if(systems.begin(), systems.end(), [&](const auto& item) {
                    return item.id == entry.contextId;
                });
                if (system == systems.end() || entry.contextId.isEmpty() || entry.source.isEmpty() ||
                    entry.name.isEmpty()) continue;
                const auto choice = ScaleChoice::fromId(entry.scale);
                if (!choice) continue;
                auto& record = records.try_emplace(entry.scale, Record{*choice, {}}).first->second;
                const auto rank = static_cast<size_t>(system - systems.begin());
                auto key = PresetQuery::searchKey(entry.name);
                if (entry.aliases.isNotEmpty()) key << "\n" << PresetQuery::searchKey(entry.aliases);
                record.names.push_back({rank, entry.name, entry.source, entry.aliases, entry.qualifier, key});
            }
            for (auto& item : records) {
                // Independent entities in a single branch retain their editorial order.
                std::stable_sort(item.second.names.begin(), item.second.names.end(),
                                 [](const auto& a, const auto& b) { return a.rank < b.rank; });
            }
        }

        std::vector<Classification> systems;
        std::map<ScaleId, Record> records;
    };

    explicit EditorScales(std::shared_ptr<const Index> shared) : index(std::move(shared)) {}

    static const std::shared_ptr<const Index>& sharedFactoryIndex() {
        static const auto shared = std::make_shared<const Index>(factoryClassifications(), factoryNamings());
        return shared;
    }

    // Walks the factory and personal records together in ID order.
    template <typename Visit>
    void forEachRecord(Visit&& visit) const {
        auto factory = index->records.begin();
        auto personal = users.begin();
        const auto factoryEnd = index->records.end();
        const auto personalEnd = users.end();
        while (factory != factoryEnd || personal != personalEnd) {
            const bool takeFactory = factory != factoryEnd && (personal == personalEnd || factory->first <= personal->first);
            const bool takePersonal = personal != personalEnd && (factory == factoryEnd || personal->first <= factory->first);
            const auto id = takeFactory ? factory->first : personal->first;
            const auto& choice = takeFactory ? factory->second.choice : personal->second.choice;
            visit(id, choice, takeFactory ? &factory->second.names : nullptr,
                  takePersonal ? &personal->second.names : nullptr);
            if (takeFactory) ++factory;
            if (takePersonal) ++personal;
        }
    }

    static bool matches(const Label& label, const PresetQuery& query, const juce::String& key) {
        return key.isEmpty() ? query.matchesName(label.name) : label.searchKey.contains(key);
    }

    Entry resolve(const ScaleChoice& choice, const std::vector<Label>* names, const std::vector<UserName>* personal,
                  const PresetQuery& query, const juce::String& key) const {
        if (query.tag.isEmpty() && personal != nullptr) {
            for (const auto& user : *personal)
                if (key.isEmpty() ? query.matchesName(user.name) : user.key.contains(key)) return {choice, user.name};
        }
        if (names != nullptr) {
            for (const auto& label : *names) {
                const auto& system = index->systems[label.rank];
                if (query.tag.isNotEmpty() && query.tag != system.id && query.tag != system.groupId) continue;
                if (matches(label, query, key)) return {choice, label.name, system.id};
            }
        }
        return {choice, {}};
    }

    std::shared_ptr<const Index> index;
    std::map<ScaleId, UserRecord> users;
};

// One rule for every way of stepping through a result list: wrap around, start
// from the first (or last) entry when the sounding scale is not listed, do
// nothing for an empty list.
inline std::optional<ScaleChoice> adjacentChoice(const std::vector<EditorScales::Entry>& entries,
                                                 std::optional<ScaleChoice> current, int direction) {
    if (entries.empty()) return {};
    const int count = static_cast<int>(entries.size());
    int row = -1;
    if (current) {
        for (int i = 0; i < count; ++i)
            if (entries[static_cast<size_t>(i)].choice == *current) {
                row = i;
                break;
            }
    }
    const int next = row < 0 ? (direction > 0 ? 0 : count - 1) : (row + direction + count) % count;
    return entries[static_cast<size_t>(next)].choice;
}
}  // namespace scale_remapper
