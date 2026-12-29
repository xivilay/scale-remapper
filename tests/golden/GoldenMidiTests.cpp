#include <juce_core/juce_core.h>
// ROLI's Runner uses this unqualified name at template definition time.
namespace roli::littlefoot {
using juce::readLittleEndianBitsInBuffer;
}
#include <JuceHeader.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <map>
#include <optional>
#include <set>
#include <vector>

#if SR_COUNT_ALLOCATIONS
#include <sanitizer/allocator_interface.h>
#include <thread>
#endif

#include "ScaleCatalogue.h"
#include "ScaleRemapper.h"
#include "editor/EditorScales.h"
#include "editor/PresetLibrary.h"
#include "PresetNavigation.h"

namespace {
struct Event {
    int offset;
    MidiMessage message;

    bool operator==(const Event& other) const {
        const auto size = message.getRawDataSize();
        return offset == other.offset && size == other.message.getRawDataSize() &&
               std::memcmp(message.getRawData(), other.message.getRawData(), size) == 0;
    }
};
using Events = std::vector<Event>;

int passes = 0;
int failures = 0;

void printEvents(const char* label, const Events& events) {
    std::printf("  %s (%zu):", label, events.size());
    for (const auto& e : events) {
        const auto bytes = String::toHexString(e.message.getRawData(), e.message.getRawDataSize());
        std::printf(" @%d [%s]", e.offset, bytes.toRawUTF8());
    }
    std::printf("\n");
}

void expect(const String& name, const Events& actual, const Events& expected) {
    if (actual == expected) {
        ++passes;
        return;
    }
    ++failures;
    std::printf("FAIL  %s\n", name.toRawUTF8());
    printEvents("expected", expected);
    printEvents("actual", actual);
}

template <typename Parameter, typename Value>
void set(MidiScaleRemapper& processor, const String& id, Value value) {
    for (auto* p : processor.getParameters()) {
        if (auto* param = dynamic_cast<Parameter*>(p); param != nullptr && param->getParameterID() == id) {
            *param = value;
            if (param->get() == value) return;
            break;
        }
    }
    ++failures;
    std::printf("FAIL  could not set parameter %s\n", id.toRawUTF8());
}

constexpr int majorIntervals[] = {2, 2, 1, 2, 2, 2, 1, 1, 1, 1, 1, 1};

void resetMajor(MidiScaleRemapper& p) {
    set<AudioParameterBool>(p, "transformEnabled", true);
    set<AudioParameterInt>(p, "tonics", 7);
    set<AudioParameterInt>(p, "baseOctave", 4);
    set<AudioParameterInt>(p, "root", 0);
    for (int i = 0; i < 12; ++i) set<AudioParameterInt>(p, "interval" + String(i), majorIntervals[i]);
}

Events process(MidiScaleRemapper& p, const Events& input, bool hostBypass = false) {
    AudioBuffer<float> audio(2, 64);
    MidiBuffer midi;
    for (const auto& e : input) midi.addEvent(e.message, e.offset);
    if (hostBypass)
        p.processBlockBypassed(audio, midi);
    else
        p.processBlock(audio, midi);
    Events output;
    for (const auto e : midi) output.push_back({e.samplePosition, e.getMessage()});
    return output;
}

Event on(int offset, int note, int channel = 1, uint8 velocity = 80) {
    return {offset, MidiMessage::noteOn(channel, note, velocity)};
}

Event off(int offset, int note, int channel = 1, uint8 velocity = 0) {
    return {offset, MidiMessage::noteOff(channel, note, velocity)};
}

void expectPitch(const String& name, std::optional<int> actual, std::optional<int> expected) {
    if (actual == expected) {
        ++passes;
        return;
    }
    ++failures;
    std::printf("FAIL  %s (expected %d, got %d; -1 = unplayable)\n", name.toRawUTF8(), expected.value_or(-1),
                actual.value_or(-1));
}

void testScaleCatalogue() {
    // Reference order from @xivilay/music-theory 0.0.8, iterating index, mode, then step.
    constexpr int families[] = {1, 6, 19, 43, 66, 80, 66, 43, 19, 6, 1, 1};
    constexpr int scales[] = {1, 11, 55, 165, 330, 462, 462, 330, 165, 55, 11, 1};
    constexpr uint32 order[] = {12u, 1113923776u, 1072305932u, 2308020672u, 3749069016u, 2164061568u,
                                2910701028u, 2864581504u, 3035366756u, 833176512u, 1533742604u, 3283028160u};
    const auto& catalogue = scale_remapper::ScaleCatalogue::instance();
    std::set<scale_remapper::ScaleId> ids;
    for (int n = 1; n <= 12; ++n) {
        const String label = String(n) + " tones";
        const int count = catalogue.size(n);
        expectPitch(label + " families", count, families[n - 1]);
        int total = 0;
        uint32 sequence = 0;
        for (int i = 0; i < count; ++i) {
            const auto& family = catalogue.family(n, float(i) / std::max(1, count - 1));
            total += family.modes;
            for (int m = 0; m < family.modes; ++m) {
                const auto steps = family.intervals(float(m) / std::max(1, family.modes - 1));
                for (int j = 0; j < n; ++j) sequence = 31u * sequence + steps[j];
                scale_remapper::ScaleState::Pattern pattern;
                pattern.count = static_cast<size_t>(n);
                std::copy(steps.begin(), steps.end(), pattern.steps.begin());
                const auto choice = scale_remapper::ScaleChoice::find(pattern);
                const scale_remapper::ScaleChoice expected{n, i, m};
                expectPitch(label + " reverse lookup", choice == expected, true);
                const auto id = expected.id();
                expectPitch(label + " unique ID", ids.insert(id).second, true);
                expectPitch(label + " ID round trip", scale_remapper::ScaleChoice::fromId(id) == expected, true);
            }
        }
        expectPitch(label + " modes", total, scales[n - 1]);
        expectPitch(label + " interval order", sequence == order[n - 1], true);
    }
    using scale_remapper::ScaleChoice;
    expectPitch("all scale IDs", int(ids.size()), 2048);
    // Numeric Scale.toNumber from music-theory 0.0.8, not decimal concatenation.
    expectPitch("one octave", ScaleChoice{1, 0, 0}.id() == 0xc, true);
    expectPitch("two large steps", ScaleChoice{2, 4, 0}.id() == 0x2a && ScaleChoice{2, 4, 1}.id() == 0xa2, true);
    expectPitch("distinct elevenths", ScaleChoice{2, 5, 0}.id() == 0x1b && ScaleChoice{2, 5, 1}.id() == 0xb1, true);
    expectPitch("full 48-bit ID", ScaleChoice{12, 0, 0}.id() == 0x111111111111, true);
    for (auto invalid : {0ULL, 0x606ULL, 0xdULL, 0x123ULL, 0x78ULL, 0x1111111111111ULL})
        expectPitch("invalid scale ID", !ScaleChoice::fromId(invalid), true);
    expectPitch("halfway index rounds up", catalogue.family(2, 0.5f).intervals(0)[0], 3);
    expectPitch("halfway mode rounds up", catalogue.family(2, 1).intervals(0.5f)[0], 11);
}

void testEditorScales() {
    using namespace scale_remapper;
    const auto names = EditorScales::factory();
    const auto inTones = [](const EditorScales& library, int tones) {
        PresetQuery query;
        query.toggleTones(tones);
        return library.search(query);
    };
    const ScaleChoice major{7, 0, 1};
    const auto seven = inTones(names, 7);
    const int sevenTones = int(seven.size());
    expectPitch("seven tone browser lists catalogue scales", sevenTones > 35, true);
    expectPitch("Major browser position", std::any_of(seven.begin(), seven.end(), [&](const auto& e) { return e.choice == major; }), true);
    int root = 11;
    const auto dorian = major.shifted(root, 1);
    expectPitch("ID follows mode, not family", major.id() == 0x2212221 && dorian.id() == 0x2122212, true);
    expectPitch("shift crosses octave", root, 1);
    expectPitch("shift mode", names.name(dorian) == "Dorian", true);
    expectPitch("shift back", dorian.shifted(root, -1) == major && root == 11, true);
    const ScaleChoice wholeTone{6, 0, 0};
    expectPitch("symmetric shift", wholeTone.shifted(root, 1) == wholeTone && root == 1, true);
    expectPitch("root cannot be removed", major.toggleKey(11, 11) == major, true);
    const auto added = major.toggleKey(11, 0);
    expectPitch("insert across boundary", added.tones, 8);
    expectPitch("remove across boundary", added.toggleKey(11, 0) == major, true);
    // A personal name replaces the default label, never adds a position or renames the catalogue.
    auto personal = EditorScales::factory();
    personal.setUserPresets({{"My Major", {2, 2, 1, 2, 2, 2, 1}}, {"Solo", {12}}, {"Unlisted", {1, 2, 3}}});
    expectPitch("personal alias", personal.name(major) == "My Major", true);
    expectPitch("alias not new position", int(inTones(personal, 7).size()), sevenTones);
    expectPitch("personal name without a catalogue entry", personal.name({1, 0, 0}) == "Solo", true);
    expectPitch("invalid personal intervals ignored", int(inTones(personal, 3).size()), int(inTones(names, 3).size()));
    expectPitch("no global rename", names.name(major) == "Major", true);
}

void testLegacyScaleImport() {
    using namespace scale_remapper;
    using Reason = ScaleImport::Reason;
    const auto text = String::charToString(0xfeff) + "\t 1  11  01: First\r\n"
        " # Notes\r\n\t\r\n2 3 Incomplete\r\n0 12 Zero\r\n6 6\r\n"
        "12 1 Overflow\r\n2.5 9 Decimal\r\n12 Solo\r\n1 11 Later\r\n11 1 Last";
    const auto parsed = ScaleImport::parse(text);
    expectPitch("legacy mixed valid count", int(parsed.entries.size()), 4);
    expectPitch("legacy mixed error count", int(parsed.errors.size()), 5);
    if (parsed.entries.size() == 4) {
        const auto& first = parsed.entries.front();
        expectPitch("legacy BOM, tabs, numbered name", first.line == 1 && first.intervals == std::vector<int>{1, 11} && first.name == "01: First", true);
        expectPitch("legacy final line without newline", parsed.entries.back().line == 11 && parsed.entries.back().intervals == std::vector<int>{11, 1}, true);
    }
    if (parsed.errors.size() == 5) {
        const Reason reasons[]{Reason::incompleteOctave, Reason::invalidInterval, Reason::missingName,
                               Reason::invalidInterval, Reason::incompleteOctave};
        for (size_t i = 0; i < parsed.errors.size(); ++i)
            expectPitch("legacy error line and reason", parsed.errors[i].line == static_cast<int>(i) + 4 &&
                        parsed.errors[i].reason == reasons[i], true);
    }
}

void testPresetQuery() {
    using namespace scale_remapper;
    const ScaleChoice six{6, 19, 4}, seven{7, 3, 6};
    const auto factory = EditorScales::factory();
    PresetQuery query;
    const auto all = factory.search(query);
    std::set<ScaleId> catalogued;
    for (const auto& entity : catalog::entities) catalogued.insert(entity.scale);
    expectPitch("all catalogue scales, once each", all.size() == catalogued.size() && all.size() == 494, true);
    expectPitch("natural order across tone counts", std::is_sorted(all.begin(), all.end(),
                [](const auto& a, const auto& b) { return a.name.compareNatural(b.name) < 0; }), true);
    expectPitch("counts match the catalogue", factory.counts({})[""].count == 494, true);
    query.tag = "Blues";
    expectPitch("names do not imply tags", factory.search(query).empty(), true);
    query.tag.clear();
    query.text = "Locrian";
    const auto locrian = factory.search(query);
    expectPitch("Locrian search finds scales", locrian.empty(), false);
    for (const auto& entry : locrian)
        expectPitch("every search result is a catalogue scale", catalogued.count(entry.choice.id()) == 1, true);
    expectPitch("retired Locrian label is not attached to 0x32142",
                std::none_of(locrian.begin(), locrian.end(), [](const auto& entry) { return entry.choice.id() == 0x32142; }), true);
    query = {};

    // Test metadata only. The five-tone entry also matches the text; the
    // other seven-tone entry shares the tag but not the text.
    const EditorScales tagged({{"Blues", "Blues", 1}, {"Second", "Second", 2}},
                              {{0x321132, "Blues", "Blues", "test"}, {0x2121312, "Blues", "Blues", "test"},
                               {0x32322, "Blues", "Blues Minor", "test"}, {0x2212221, "Blues", "Major", "test"},
                               {0x2121312, "Second", "Blues", "test"}});
    query.tag = "Blues";
    expectPitch("one tag across all tones", int(tagged.search(query).size()), 4);
    query.text = "LuE";
    expectPitch("case-insensitive name substring and tag", int(tagged.search(query).size()), 3);
    query.toggleTones(6);
    const auto onlySix = tagged.search(query);
    expectPitch("six-tone Blues", onlySix.size() == 1 && onlySix.front().choice == six, true);
    query.toggleTones(7);
    const auto both = tagged.search(query);
    expectPitch("distinct Blues in factory order", both.size() == 2 && both[0].choice == six &&
                both[1].choice == seven && both[0].name == "Blues" && both[1].name == "Blues", true);
    query.clearTones();
    expectPitch("All keeps text and tag", query.allTones() && tagged.search(query).size() == 3, true);
    query.tag = "Second";
    const auto onlySeven = tagged.search(query);
    expectPitch("tag identifies one namesake", onlySeven.size() == 1 && onlySeven.front().choice == seven, true);
    query.toggleTones(6);
    expectPitch("empty intersection", tagged.search(query).empty(), true);
    query.toggleTones(6);
    expectPitch("last toggle restores All", query.allTones() && tagged.search(query).size() == 1, true);
    query = {};
    const auto reset = tagged.search(query);
    expectPitch("reset lists each named scale once, in natural order", reset.size() == 4 &&
                std::is_sorted(reset.begin(), reset.end(),
                               [](const auto& a, const auto& b) { return a.name.compareNatural(b.name) < 0; }), true);

    auto local = EditorScales::factory();
    local.setUserPresets({{"10: Alias", {2, 2, 1, 2, 2, 2, 1}}, {"2: Solo", {12}}, {"Full", {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1}}});
    const auto sorted = local.search(query);
    expectPitch("personal additions and natural order", sorted.size() == all.size() + 1 && sorted[0].name.startsWith("#") &&
                std::is_sorted(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
                    return a.name.compareNatural(b.name) < 0; }), true);
    expectPitch("personal names replace, not duplicate, catalogue rows", sorted.size() == all.size() + 1, true); // The chromatic "Full" is already catalogued.
    query.toggleTones(1);
    query.toggleTones(12);
    const auto ends = local.search(query);
    expectPitch("tone range endpoints keep personal names", std::any_of(ends.begin(), ends.end(),
                [](const auto& e) { return e.name == "2: Solo"; }) &&
                std::any_of(ends.begin(), ends.end(), [](const auto& e) { return e.name == "Full"; }), true);
    query = {};
    query.text = "alias";
    const auto aliased = local.search(query);
    expectPitch("personal alias is searchable", aliased.size() == 1 && aliased.front().choice == ScaleChoice{7, 0, 1}, true);
    query.tag = "tonal";
    query.text = "Major";
    const auto tonal = local.search(query);
    expectPitch("catalogue context keeps its own name", std::any_of(tonal.begin(), tonal.end(),
                [](const auto& e) { return e.choice.id() == 0x2212221 && e.name == "Major"; }), true);
}

void testFactoryCatalog() {
    using namespace scale_remapper;
    auto library = EditorScales::factory();
    const auto& systems = library.classifications();
    std::set<String> keys, groups;
    for (const auto& system : systems) {
        keys.insert(system.id);
        groups.insert(system.groupId);
    }
    expectPitch("59 unique systems in 29 domains", systems.size() == 59 && keys.size() == 59 &&
                groups.size() == 29 && !keys.count({}) && !groups.count({}), true);
    const auto all = library.search({});
    std::set<ScaleId> ids;
    std::set<std::pair<ScaleId, String>> links;
    int entities = 0;
    for (const auto& entry : all) {
        const auto id = entry.choice.id();
        expectPitch("catalogue choice round trip", ScaleChoice::fromId(id) == entry.choice && ids.insert(id).second, true);
        for (const auto& label : library.labels(id)) {
            ++entities;
            expectPitch("source and name", label.name.isNotEmpty() && label.source.isNotEmpty(), true);
            links.emplace(id, systems[label.rank].id);
        }
    }
    expectPitch("active catalogue coverage", ids.size() == 494 && links.size() == 1083 && entities == 1477, true);
    for (ScaleId id : {ScaleId{0x2113131}, ScaleId{0x1232211}}) {
        const auto choice = ScaleChoice::fromId(id);
        expectPitch("excluded legacy scales leave numeric navigation intact", choice && !ids.count(id) &&
                    library.name(*choice) == "Unknown" && choice->id() == id, true);
    }
    const auto superlocrianB3 = library.labels(0x1122222);
    expectPitch("0x1122222 is only Superlocrian double-flat 3, never plain Superlocrian",
                superlocrianB3.size() == 1 && systems[superlocrianB3.front().rank].id == "neapolitan-major" &&
                superlocrianB3.front().name == "Superlocrian double-flat 3", true);
    for (ScaleId id : {ScaleId{0x2a}, ScaleId{0xa2}, ScaleId{0x327}, ScaleId{0x345}, ScaleId{0x2172}, ScaleId{0x2235},
                       ScaleId{0x3225}, ScaleId{0x3432}, ScaleId{0x23322}, ScaleId{0x22233}, ScaleId{0x13134},
                       ScaleId{0x31242}, ScaleId{0x214221}, ScaleId{0x122142}, ScaleId{0x121224}, ScaleId{0x241122},
                       ScaleId{0x142221}, ScaleId{0x1123113}, ScaleId{0x2211312}, ScaleId{0x1112232},
                       ScaleId{0x21311112}, ScaleId{0x12311211}, ScaleId{0x11122212}, ScaleId{0x12122121},
                       ScaleId{0x12111312}, ScaleId{0x112111221}, ScaleId{0x112111212}, ScaleId{0x1211111112}})
        expectPitch("archived Scala ID is excluded from active catalogue", !ids.count(id), true);
    PresetQuery query;
    auto check = [&](const String& tag, const String& text, ScaleId id, const String& name) {
        query.tag = tag;
        query.text = text;
        const auto list = library.search(query);
        expectPitch("context: " + tag + " / " + text, std::any_of(list.begin(), list.end(), [&](const auto& e) {
            return e.choice.id() == id && e.name == name;
        }), true);
    };
    check({}, {}, 0x2212221, "Major");
    check("diatonic", "Ionian", 0x2212221, "Ionian");
    check("melodic-minor", "Superlocrian", 0x1212222, "Superlocrian");
    check("tonal", "Hungarian Minor", 0x2131131, "Hungarian Minor");
    check("composers", "Protopopov tritone mode", 0x312312, "Protopopov tritone mode");
    check("composers", "Shostakovich double-minor", 0x312312, "Shostakovich double-minor tritone mode");
    check("composers", "Eight-Tone Spanish", 0x12111222, "Eight-Tone Spanish");
    check("rwandan", "Pygmy", 0x21432, "Five Note Pygmy Scale of Rwanda");
    check("bebop", "Seventh Diminished", 0x22121211, "Seventh Diminished Scale");
    check("yavorsky", "Chain Mode", 0x21112131, "Chain Mode");
    check("neapolitan-minor", "Mixolydian Augmented", 0x2213112, "Mixolydian Augmented");
    check("lydian-chromatic", "Lydian Diminished", 0x2131221, "Lydian Diminished Scale");
    check("makam", "Cargah", 0x2212221, String::fromUTF8(u8"\u00c7\u00e2rg\u00e2h"));
    query.tag = "tonal";
    expectPitch("do not join unrelated contexts", library.search(query).empty(), true);
    check("koto", "hirajoshi", 0x14214, String::fromUTF8(u8"Hiraj\u014dshi"));
    expectPitch("two distinct Hirajoshi scales", int(library.search(query).size()), 2);
    StringArray names, notes;
    for (const auto& label : library.labels(0x14214)) {
        if (systems[label.rank].id != "koto") continue;
        names.add(label.name);
        notes.add(label.qualifier);
        if (names.size() == 1) expectPitch("variant belongs to first entity", label.aliases == "Hira-joshi", true);
    }
    expectPitch("independent names and qualifiers", names.size() == 2 && names[1].startsWith("Hon-kumoi") &&
                notes[0].contains("1/5") && notes[1].contains("2/7"), true);
    query = {};
    auto count = [&](const String& tag, int expected) {
        query.tag = tag;
        expectPitch("unique rows: " + tag, int(library.search(query).size()), expected);
        expectPitch("facet count: " + tag, library.counts(query)[tag].count, expected);
    };
    count("group:japanese", 18);
    query.toggleTones(5);
    count("group:japanese", 9);
    count("koto", 5);
    query = {};
    query.toggleTones(6);
    query.toggleTones(7);
    count("blues", 12);
    query = {};
    for (auto key : {"melakarta", "asampurna"}) {
        query.tag = key;
        const auto list = library.search(query);
        expectPitch("72 Melakarta modes", int(list.size()), 72);
        int number = 0;
        for (const auto& e : list)
            expectPitch("natural numeric order", e.name.startsWith("#" + String(++number) + " "), true);
    }
    query.text = "#2";
    const auto numbered = library.search(query);
    expectPitch("filtered catalogue keeps numeric order", numbered.size() == 11 && numbered.front().name.startsWith("#2 ") &&
                numbered.back().name.startsWith("#29 "), true);
    query.tag = "rock";
    expectPitch("retired filter cleared", library.validQuery(PresetQuery::fromState(query.toState())).tag.isEmpty(), true);
    library.setUserPresets({{"Personal", {2, 2, 1, 2, 2, 2, 1}}});
    expectPitch("personal name before factory", library.name({7, 0, 1}) == "Personal", true);
    // Quirky punctuation and diacritics fold the same way for personal names.
    library.setUserPresets({{"My Whole-Tone", {2, 2, 2, 2, 2, 2}}, {juce::String::fromUTF8(u8"R\u0101ga"), {1, 3, 1, 2, 1, 3, 1}},
                            {juce::String::fromUTF8(u8"\u00c9tude"), {2, 1, 2, 2, 1, 3, 1}}, {juce::String::fromUTF8(u8"\u0141\u00f3d\u017a"), {3, 2, 3, 2, 2}}});
    auto personal = [&](const char* text) {
        PresetQuery q;
        q.text = text;
        std::set<juce::String> names;
        for (const auto& entry : library.search(q)) names.insert(entry.name);
        return names;
    };
    expectPitch("personal: spaces and hyphen", personal("whole tone").count("My Whole-Tone") == 1, true);
    expectPitch("personal: macron", personal("raga").count(juce::String::fromUTF8(u8"R\u0101ga")) == 1, true);
    expectPitch("personal: acute", personal("etude").count(juce::String::fromUTF8(u8"\u00c9tude")) == 1, true);
    expectPitch("personal: stroke and caron", personal("lodz").count(juce::String::fromUTF8(u8"\u0141\u00f3d\u017a")) == 1, true);
    expectPitch("fold keeps accidentals", PresetQuery::searchKey("C#-Dorian") == "c#dorian", true);
    check("diatonic", {}, 0x2212221, "Ionian");
}

void testNamingPriority() {
    using namespace scale_remapper;
    // Synthetic classifications, not attributions for the shipping library.
    const Classification first{"first", "System", 10};
    const Classification east{"z", "Zulu", 20};
    const Classification west{"a", "Alpha", 30};
    const ScaleChoice unnamed{2, 0, 0}, major{7, 0, 1};
    std::vector<ScaleNaming> names{{0x66, "a", "Shared low", "test"}, {0x66, "z", "Shared high", "test"},
                                   {0x2212221, "z", "Other", "test"}, {0x2212221, "first", "Primary", "test"},
                                   {0x66, "first", "No provenance", {}}, {0x66, "missing", "Orphan", "test"},
                                   {0x660, "first", "Invalid", "test"}, {0x2212221, "first", {}, "test"}};
    const EditorScales library({west, first, east}, names);
    expectPitch("one new scale, not one row per name", int(library.search({}).size()), 2);
    expectPitch("preferred system when available", library.name(major) == "Primary", true);
    expectPitch("skip missing system, not alphabetical", library.name(unnamed) == "Shared high", true);
    expectPitch("no invented name", library.name({1, 0, 0}) == "Unknown", true);
    std::reverse(names.begin(), names.end());
    const EditorScales reordered({east, west, first}, names);
    expectPitch("priority independent of input order", reordered.name(unnamed) == library.name(unnamed), true);
    auto promoted = west;
    promoted.priority = east.priority;
    const EditorScales tied({east, promoted}, names);
    expectPitch("equal priority uses stable context ID", tied.name(unnamed) == "Shared low", true);
    promoted.priority = 15;
    const EditorScales revised({first, east, promoted}, names);
    expectPitch("data selects the other name", revised.name(unnamed) == "Shared low", true);
    expectPitch("other scales unchanged", revised.name(major) == "Primary", true);
    PresetQuery query;
    auto only = [&](String label) {
        const auto rows = library.search(query);
        return rows.size() == 1 && rows.front().choice == unnamed && rows.front().name == label;
    };
    query.text = "shared";
    expectPitch("multiple names match once", only("Shared high"), true);
    query.tag = "a";
    expectPitch("filter overrides priority", only("Shared low"), true);
    query.text = "HIGH";
    expectPitch("no cross-context matches", library.search(query).empty(), true);
    query.tag.clear();
    expectPitch("matched spelling, not default label", only("Shared high"), true);
    query.text = "LOW";
    expectPitch("search finds hidden name", only("Shared low"), true);
    query.toggleTones(7);
    expectPitch("tone filter still applies", library.search(query).empty(), true);
    expectPitch("search leaves primary unchanged", library.name(unnamed) == "Shared high", true);
    auto personal = library;
    personal.setUserPresets({{"My scale", {6, 6}}});
    expectPitch("personal name by default", personal.name(unnamed) == "My scale", true);
    query = {};
    query.tag = "a";
    query.text = "My scale";
    expectPitch("personal name not assigned to a tradition", personal.search(query).empty(), true);
}

void testIntervalDefaults() {
    MidiScaleRemapper p;
    auto check = [&](const String& phase, int firstStep) {
        for (int i = 0; i < 12; ++i) {
            const String id = "interval" + String(i);
            auto* hostParam = p.getParameters()[6 + i];
            auto* param = dynamic_cast<AudioParameterInt*>(hostParam);
            const int expected = i == 0 ? firstStep : majorIntervals[i];
            if (param && param->getParameterID() == id && param->get() == expected &&
                param->convertFrom0to1(hostParam->getDefaultValue()) == majorIntervals[i]) {
                ++passes;
            } else {
                ++failures;
                std::printf("FAIL  %s: %s (expected %d, got %d)\n", phase.toRawUTF8(), id.toRawUTF8(),
                            expected, param ? param->get() : -1);
            }
        }
    };

    check("fresh processor", majorIntervals[0]);
    MemoryBlock state;
    p.getStateInformation(state);
    for (int i = 0; i < 12; ++i) set<AudioParameterInt>(p, "interval" + String(i), 12);
    p.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    check("restored defaults", majorIntervals[0]);

    // Old APVTS layout: keep a manual first step, clamp unused zero steps to one.
    XmlElement legacy("PARAMETERS");
    constexpr int oldIntervals[] = {1, 2, 1, 2, 2, 2, 1, 0, 0, 0, 0, 0};
    for (int i = 0; i < 12; ++i) {
        auto* child = legacy.createNewChildElement("PARAM");
        child->setAttribute("id", "interval" + String(i));
        child->setAttribute("value", oldIntervals[i]);
    }
    AudioProcessor::copyXmlToBinary(legacy, state);
    p.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    check("legacy intervals", 1);
    expect("legacy manual step", process(p, {on(1, 50), off(2, 50)}), {on(1, 49), off(2, 49)});
}

MemoryBlock legacyState() {
    // 0.7.6 APVTS format: five manual steps, deliberately NOT index=0, mode=0.
    // Put the navigation parameters last to catch order-dependent restore.
    XmlElement xml("PARAMETERS");
    auto add = [&](String id, int value) {
        auto* param = xml.createNewChildElement("PARAM");
        param->setAttribute("id", id);
        param->setAttribute("value", value);
    };
    constexpr int steps[] = {3, 1, 3, 3, 2, 0, 0, 0, 0, 0, 0, 0};
    for (int i = 0; i < 12; ++i) add("interval" + String(i), steps[i]);
    add("baseOctave", 4);
    add("root", 0);
    add("transformEnabled", 1);
    add("tonics", 5);
    add("index", 0);
    add("mode", 0);
    MemoryBlock state;
    AudioProcessor::copyXmlToBinary(xml, state);
    return state;
}

// rename and delete in the personal library, with reasons for refused saves.
void testPresetLibraryEditing() {
    using Library = scale_remapper::PresetLibrary;
    TemporaryFile profile(".json");
    const Library library(profile.getFile()), other(profile.getFile());
    Library::MergeReport report;
    Library::Presets entries;
    expectPitch("seed", library.add({"One", {1, 11}}, report).wasOk() && library.add({"Two", {2, 10}}, report).wasOk() &&
                library.add({{}, {12}}, report).wasOk(), true);
    library.add({"one", {2, 10}}, report);
    expectPitch("name conflict is explained", report.conflicts == 1 && report.reason.contains("\"One\"") &&
                report.reason.contains("different intervals"), true);
    library.add({"Other name", {1, 11}}, report);
    expectPitch("same intervals under another name are a new entry", report.added == 1 && report.reason.isEmpty(), true);
    library.add({"One", {1, 11}}, report);
    expectPitch("duplicate is explained", report.duplicates == 1 && report.reason.contains("already saved"), true);
    library.add({{}, {12}}, report);
    expectPitch("an unnamed duplicate is called Untitled scale", report.duplicates == 1 &&
                report.reason.startsWith("\"Untitled scale\""), true);

    expectPitch("rename keeps the intervals", library.rename({"Two", {2, 10}}, "  Second  ").wasOk() &&
                library.read(entries).wasOk() && std::any_of(entries.begin(), entries.end(), [](const auto& e) {
                    return e.name == "Second" && e.intervals == std::vector<int>{2, 10}; }), true);
    expectPitch("rename to a taken name (case-insensitive) fails", library.rename({"Second", {2, 10}}, "ONE").failed() &&
                library.rename({"Second", {2, 10}}, "ONE").getErrorMessage().contains("already exists"), true);
    expectPitch("rename to the same name is allowed", library.rename({"Second", {2, 10}}, "second").wasOk(), true);
    expectPitch("rename to empty allowed for a unique shape", library.rename({"second", {2, 10}}, "").wasOk(), true);
    expectPitch("unnamed slots are told apart by intervals", library.rename({"One", {1, 11}}, "").wasOk(), true);
    expectPitch("rename of a missing entry fails", other.rename({"gone", {3, 9}}, "x").failed(), true);
    expectPitch("rename too long fails", library.rename({"Other name", {1, 11}}, String::repeatedString("x", 129)).failed(), true);

    library.read(entries);
    const auto before = entries.size();
    const auto victim = entries.front();
    expectPitch("delete removes only that entry", other.remove(victim).wasOk() && library.read(entries).wasOk() &&
                entries.size() == before - 1 && std::find(entries.begin(), entries.end(), victim) == entries.end(), true);
    expectPitch("deleting twice reports the race", library.remove(victim).getErrorMessage().contains("no longer exists"), true);
    expectPitch("corrupt library is never rewritten by delete", profile.getFile().replaceWithText("not json") &&
                library.remove(victim).failed() && profile.getFile().loadFileAsString() == "not json", true);
}

void testPresetLibrary() {
    using Library = scale_remapper::PresetLibrary;
    TemporaryFile profile(".json"), archive(".json"), fresh(".json"), bad(".json");
    const Library library(profile.getFile()), another(profile.getFile()), imported(fresh.getFile());
    Library::Presets entries;
    Library::MergeReport report;
    expectPitch("missing profile starts empty", library.read(entries).wasOk() && entries.empty(), true);
    expectPitch("save trimmed UTF-8 name", library.add({String::fromUTF8("  Étude  "), {1, 11}}, report).wasOk() && report.added == 1, true);
    expectPitch("second instance saves unnamed scale", another.add({{}, {12}}, report).wasOk() && report.added == 1, true);
    expectPitch("same shape can have another name", library.add({"Alias", {1, 11}}, report).wasOk() && report.added == 1, true);
    const Library::Presets original{{String::fromUTF8("Étude"), {1, 11}}, {{}, {12}}, {"Alias", {1, 11}}};
    expectPitch("read back both instances' writes", another.read(entries).wasOk() && entries == original, true);
    expectPitch("reject invalid interval sum", library.add({"Bad", {1, 10}}, report).failed(), true);
    expectPitch("export library", library.exportTo(archive.getFile()).wasOk(), true);
    const auto exported = archive.getFile().loadFileAsString();
    // The system dialog confirms replacement, so export replaces the chosen file.
    expectPitch("export replaces a chosen file", archive.getFile().replaceWithText("stale") &&
                library.exportTo(archive.getFile()).wasOk() && archive.getFile().loadFileAsString() == exported, true);
    {
        const auto directory = archive.getFile().getSiblingFile("sr-export-dir-" + String::toHexString(Random::getSystemRandom().nextInt()));
        const auto link = archive.getFile().getSiblingFile("sr-export-link-" + String::toHexString(Random::getSystemRandom().nextInt()));
        expectPitch("export rejects a directory", directory.createDirectory().wasOk() && library.exportTo(directory).failed() &&
                    directory.isDirectory(), true);
        directory.deleteRecursively();
        if (archive.getFile().createSymbolicLink(link, true))
            expectPitch("export rejects a symlink", library.exportTo(link).failed() &&
                        archive.getFile().loadFileAsString() == exported, true);
        link.deleteFile();
        expectPitch("failed export leaves no temporary file", [&] {
            Array<File> left;
            archive.getFile().getParentDirectory().findChildFiles(left, File::findFiles, false, "*" + archive.getFile().getFileName() + "*");
            return left.size() == 1;
        }(), true);
        expectPitch("export into a missing parent creates it", [&] {
            const auto nested = directory.getChildFile("a").getChildFile("lib.json");
            const bool ok = library.exportTo(nested).wasOk() && nested.existsAsFile();
            directory.deleteRecursively();
            return ok;
        }(), true);
    }
    expectPitch("import on clean profile", imported.importFrom(archive.getFile(), report).wasOk() && report.added == 3 &&
                imported.read(entries).wasOk() && entries == original, true);
    expectPitch("case-insensitive conflicts preserve originals", imported.add({"  alias  ", {11, 1}}, report).wasOk() &&
                report.conflicts == 1 && report.added == 0, true);
    expectPitch("reimport skips duplicates", imported.importFrom(archive.getFile(), report).wasOk() &&
                report.added == 0 && report.duplicates == 3, true);
    expectPitch("write mixed import", bad.getFile().replaceWithText(R"({"version":1,"presets":[{"name":"ALIAs","intervals":[11,1]},{"name":"Alias","intervals":[1,11]},{"name":"","intervals":[11,1]}]})"), true);
    expectPitch("merge counts and keeps nonconflicting unnamed entry", imported.importFrom(bad.getFile(), report).wasOk() &&
                report.conflicts == 1 && report.duplicates == 1 && report.added == 1, true);
    const auto saved = fresh.getFile().loadFileAsString();
    for (const auto* data : {"{", R"({"version":2,"presets":[]})", R"({"version":1,"presets":[{"name":"valid","intervals":[12]},{"name":"bad","intervals":[1.5,10.5]}]})", R"({"version":1,"presets":[]} junk)"}) {
        expectPitch("write bad import fixture", bad.getFile().replaceWithText(data), true);
        expectPitch("reject whole malformed or unsupported import", imported.importFrom(bad.getFile(), report).failed() &&
                    fresh.getFile().loadFileAsString() == saved && report.added == 0, true);
    }
    const Library unusable(profile.getFile().getChildFile("presets.json"));
    expectPitch("cannot write under a file", unusable.add({"New", {12}}, report).failed() && report.added == 0 &&
                library.read(entries).wasOk() && entries == original, true);
    const auto corrupted = bad.getFile().loadFileAsString();
    expectPitch("cannot replace corrupt existing profile", Library(bad.getFile()).add({"New", {12}}, report).failed() &&
                bad.getFile().loadFileAsString() == corrupted, true);

    // The shared profile helper: names resolve inside an isolated test directory, writes replace atomically.
    {
        using scale_remapper::ProfileFile;
        const auto one = ProfileFile::path("presets.json"), two = ProfileFile::path("lumi.json");
        expectPitch("profile files share a directory", one.getParentDirectory() == two.getParentDirectory() &&
                    one.getFileName() == "presets.json" && two.getFileName() == "lumi.json", true);
        expectPitch("tests never use the real profile", !one.getFullPathName().contains("Application Support") &&
                    !one.getFullPathName().contains(".config"), true);
        ProfileFile::useFreshTestProfile();
        const auto next = ProfileFile::path("presets.json");
        expectPitch("a fresh test profile is empty and separate", next != one && !next.exists() &&
                    !next.getParentDirectory().getChildFile("lumi.json").exists(), true);
        expectPitch("atomic write creates and replaces", ProfileFile::write(next, "one").wasOk() &&
                    ProfileFile::write(next, "two").wasOk() && next.loadFileAsString() == "two", true);
        Array<File> left;
        next.getParentDirectory().findChildFiles(left, File::findFiles, false);
        expectPitch("no temporary file is left", left.size() == 1, true);
        std::atomic<int> failed{0};
        auto writer = [&](const char* text) { for (int i = 0; i < 50; ++i) if (ProfileFile::write(next, text).failed()) ++failed; };
        std::thread t1(writer, "aaaa"), t2(writer, "bbbb");
        for (int i = 0; i < 50; ++i) {
            const auto now = next.loadFileAsString();
            if (now != "aaaa" && now != "bbbb" && now != "two") ++failed;
        }
        t1.join();
        t2.join();
        expectPitch("concurrent writers never expose partial content", failed.load() == 0, true);
        expectPitch("write refuses a directory", ProfileFile::write(next.getParentDirectory(), "x").failed(), true);
    }

    MidiScaleRemapper p;
    p.prepareToPlay(48000, 64);
    const auto state = legacyState();
    auto restore = [&] { p.setStateInformation(state.getData(), static_cast<int>(state.getSize())); };
    restore();
    const Events input{on(1, 50), off(7, 50)};
    expect("saved DAW state plays beside library", process(p, input), {on(1, 51), off(7, 51)});
    expectPitch("delete user library", profile.getFile().deleteFile(), true);
    restore();
    expect("saved DAW state plays without library or editor", process(p, input), {on(1, 51), off(7, 51)});

    // 0x1122222 was labelled Superlocrian. Never migrate a snapshot by name
    // to 0x1212222: the third note would move from D to D sharp.
    auto old = AudioProcessor::getXmlFromBinary(state.getData(), static_cast<int>(state.getSize()));
    for (auto* param : old->getChildIterator()) {
        const auto id = param->getStringAttribute("id");
        if (id == "tonics") param->setAttribute("value", 7);
        if (id.startsWith("interval")) param->setAttribute("value", id.getTrailingIntValue() < 2 ? 1 : 2);
    }
    MemoryBlock retired;
    AudioProcessor::copyXmlToBinary(*old, retired);
    p.setStateInformation(retired.getData(), static_cast<int>(retired.getSize()));
    expect("retired factory ID preserves project pitch", process(p, {on(1, 52), off(7, 52)}),
           {on(1, 50), off(7, 50)});
    p.releaseResources();
}

void testScaleState(MidiScaleRemapper& p, CustomEditor* editor = nullptr) {
    auto check = [&](const String& name, int pitch) {
        if (editor) editor->timerCallback();
        expect(name, process(p, {on(1, 50), off(7, 50)}), {on(1, pitch), off(7, pitch)});
    };
    auto restore = [&](const MemoryBlock& data) {
        p.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
    };

    MemoryBlock defaults;
    p.getStateInformation(defaults);
    check("initial major", 50);
    set<AudioParameterFloat>(p, "mode", 0.0f);
    check("mode zero", 49);
    set<AudioParameterFloat>(p, "mode", 1.0f);
    set<AudioParameterFloat>(p, "index", 1.0f);
    MemoryBlock navigated;
    p.getStateInformation(navigated);  // No render or editor tick required before saving.
    check("last family and mode", 54);
    restore(legacyState());
    check("manual steps override restored navigation", 51);
    expect("restored pentatonic octave", process(p, {on(1, 57), off(2, 57)}), {on(1, 60), off(2, 60)});
    set<AudioParameterInt>(p, "root", 2);
    check("root preserves restored step", 53);
    set<AudioParameterFloat>(p, "mode", 1.0f);
    expect("resume navigation after restore", process(p, {on(1, 52), off(2, 52)}), {on(1, 55), off(2, 55)});
    set<AudioParameterInt>(p, "tonics", 2);
    check("symmetric two-tone family", 56);
    set<AudioParameterInt>(p, "interval0", 4);
    // Some hosts resend the current navigation values. This isn't a new selection.
    for (int i : {1, 2, 3}) {
        auto* control = p.getParameters()[i];
        control->setValueNotifyingHost(control->getValue());
    }
    check("manual step after navigation", 54);
    MemoryBlock manual;
    p.getStateInformation(manual);
    restore(navigated);
    check("navigation round trip", 54);
    restore(manual);
    check("manual step round trip", 54);
    expect("manual scale second step", process(p, {on(1, 52), off(2, 52)}), {on(1, 62), off(2, 62)});
    restore(defaults);
    check("restore initial state", 50);
}

// a navigation change delivered by another thread while restore() runs
// is a real selection. It must not be swallowed by the restoring guard.
struct ConcurrentNavigation : AudioProcessorParameter::Listener {
    AudioProcessorParameter* watched = nullptr;   // restore notifies this one...
    AudioProcessorParameter* injected = nullptr;  // ...while another thread changes this one
    AudioProcessorParameter* manual = nullptr;
    std::atomic<bool> armed{false};
    void parameterGestureChanged(int, bool) override {}
    void parameterValueChanged(int, float) override {
        if (!armed.exchange(false)) return;
        // The restore is mid-flight on this thread. JUCE holds the watched
        // parameter's lock here, so the other thread must touch a different one.
        std::thread([this] {
            injected->setValueNotifyingHost(1.0f);
            if (manual != nullptr) manual->setValueNotifyingHost(5.0f / 11);
        }).join();
    }
};

// a navigation change from a non-message thread (the audio thread under host automation)
// plays at once, changes the step values silently, and reaches their listeners later.
struct StepWrites : AudioProcessorParameter::Listener {
    std::atomic<int> count{0};
    void parameterGestureChanged(int, bool) override {}
    void parameterValueChanged(int id, float) override {
        if (id >= 6) ++count;
    }
};

void testAudioThreadNavigation() {
    MidiScaleRemapper p;
    p.prepareToPlay(48000, 64);
    StepWrites writes;
    for (auto* param : p.getParameters()) param->addListener(&writes);
    auto steps = [&] {
        std::array<int, 7> result{};
        for (int i = 0; i < 7; ++i) result[size_t(i)] = static_cast<AudioParameterInt*>(p.getParameters()[6 + i])->get();
        return result;
    };
    const std::array<int, 7> major{2, 2, 1, 2, 2, 2, 1}, locrian{1, 2, 2, 1, 2, 2, 2};

    std::thread([&] { p.getParameters()[3]->setValue(0.0f); p.getParameters()[3]->sendValueChangedMessageToListeners(0.0f); }).join();
    expectPitch("audio-thread navigation writes no listener notification and updates parameter value", writes.count == 0 && steps() == locrian, true);
    expect("audio-thread navigation plays at once", process(p, {on(1, 50), off(7, 50)}), {on(1, 49), off(7, 49)});
    expectPitch("still no write after processing", writes.count == 0, true);

    p.syncScale();  // The message-thread timer.
    expectPitch("message thread writes the derived steps", steps() == locrian, true);
    expectPitch("listeners are told once per changed step", writes.count == 4, true);
    expect("sound unchanged by the sync", process(p, {on(1, 50), off(7, 50)}), {on(1, 49), off(7, 49)});
    p.syncScale();
    expectPitch("sync is idempotent", writes.count == 4 && steps() == locrian, true);

    // A manual edit made before the sync wins over the pending derived step.
    std::thread([&] { p.getParameters()[3]->setValue(0.17f); p.getParameters()[3]->sendValueChangedMessageToListeners(0.17f); }).join();
    p.getParameters()[6]->setValueNotifyingHost(5.0f / 11);  // interval0 = 6
    p.syncScale();
    expectPitch("manual edit beats a pending selection", static_cast<AudioParameterInt*>(p.getParameters()[6])->get() == 6, true);

    // A state restore also drops a pending selection and state saves include synced steps.
    std::thread([&] { p.getParameters()[3]->setValue(1.0f); p.getParameters()[3]->sendValueChangedMessageToListeners(1.0f); }).join();
    MemoryBlock saved;
    p.getStateInformation(saved);
    for (auto* param : p.getParameters()) param->removeListener(&writes);
    MidiScaleRemapper q;
    q.setStateInformation(saved.getData(), static_cast<int>(saved.getSize()));
    q.prepareToPlay(48000, 64);
    expect("saved state carries the steps of the host selection", process(q, {on(1, 50), off(7, 50)}), process(p, {on(1, 50), off(7, 50)}));
    p.releaseResources();
    q.releaseResources();
}

// A smaller scale chosen on the audio thread leaves the unused tail as the user set it, and a save
// carries a pending selection without writing any parameter.
void testPendingSteps() {
    auto step = [](MidiScaleRemapper& p, int i) { return static_cast<AudioParameterInt*>(p.getParameters()[size_t(6 + i)])->get(); };
    auto automate = [](MidiScaleRemapper& p, int index, float value) {
        std::thread([&] { p.getParameters()[index]->setValue(value); p.getParameters()[index]->sendValueChangedMessageToListeners(value); }).join();
    };
    {
        MidiScaleRemapper p;
        p.getParameters()[6 + 6]->setValueNotifyingHost(3.0f / 11);  // interval6 = 4
        automate(p, 1, 4.0f / 11);                                    // 5 tones: tail interval6 stays 4
        p.syncScale();
        expectPitch("a smaller scale keeps the custom tail", step(p, 6) == 4, true);
    }
    {
        MidiScaleRemapper p;
        StepWrites writes;
        for (auto* param : p.getParameters()) param->addListener(&writes);
        automate(p, 3, 0.0f);  // Locrian: interval0 becomes 1
        MemoryBlock saved;
        std::thread([&] { p.getStateInformation(saved); }).join();
        expectPitch("saving notifies no listener", writes.count == 0 && step(p, 0) == 1, true);
        for (auto* param : p.getParameters()) param->removeListener(&writes);
        MidiScaleRemapper q;
        q.setStateInformation(saved.getData(), static_cast<int>(saved.getSize()));
        expectPitch("the save carries the pending steps", step(q, 0) == 1 && step(q, 1) == 2 && step(q, 3) == 1, true);
    }
}

void testConcurrentRestore() {
    MidiScaleRemapper reference;
    set<AudioParameterInt>(reference, "tonics", 5);
    set<AudioParameterFloat>(reference, "index", 1.0f);
    set<AudioParameterFloat>(reference, "mode", 0.0f);
    reference.prepareToPlay(48000, 64);
    const auto expected = process(reference, {on(1, 50), off(7, 50)});
    reference.releaseResources();

    MidiScaleRemapper p;
    p.prepareToPlay(48000, 64);
    ConcurrentNavigation injector;
    injector.watched = p.getParameters()[3];   // mode: restored after index
    injector.injected = p.getParameters()[2];  // index
    injector.watched->addListener(&injector);
    injector.armed = true;
    const auto state = legacyState();
    p.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    injector.watched->removeListener(&injector);
    expectPitch("injected change ran during restore", !injector.armed, true);
    expectPitch("concurrent index change is not lost", process(p, {on(1, 50), off(7, 50)}) == expected, true);
    expectPitch("concurrent change differs from the manual steps", expected != Events{on(1, 51), off(7, 51)}, true);
    p.releaseResources();

    // Both edits land after the restored index and steps, before replaceState returns.
    MidiScaleRemapper edited;
    injector.watched = edited.getParameters()[3];
    injector.injected = edited.getParameters()[2];
    injector.manual = edited.getParameters()[6];
    injector.watched->addListener(&injector);
    injector.armed = true;
    edited.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    injector.watched->removeListener(&injector);
    edited.syncScale();
    expectPitch("manual step following queued navigation survives restore",
                static_cast<AudioParameterInt*>(injector.manual)->get(), 6);

    // Two threads hammer navigation while a third restores. Only meaningful under
    // TSan, but must always finish and keep the processor usable.
    MidiScaleRemapper q;
    std::atomic<bool> stop{false};
    auto hammer = [&](int index) {
        for (int i = 0; !stop && i < 20000; ++i) q.getParameters()[index]->setValueNotifyingHost((i % 7) / 6.0f);
    };
    std::thread a(hammer, 3), b(hammer, 2);
    for (int i = 0; i < 200; ++i) q.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    stop = true;
    a.join();
    b.join();
    q.prepareToPlay(48000, 64);
    expectPitch("processor usable after concurrent restore", process(q, {on(1, 50), off(7, 50)}).size(), size_t(2));
    q.releaseResources();
}

struct FakeLumi {
    using Ptr = FakeLumi*;
    using Message = roli::Block::ProgramEventMessage;
    static constexpr auto lumiKeysBlock = roli::Block::lumiKeysBlock;
    auto getType() const { return lumiKeysBlock; }
    Time getConnectionTime() const { return connectedAt; }
    Time connectedAt;

    struct ProgramEventListener {
        virtual ~ProgramEventListener() = default;
        virtual void handleProgramEvent(FakeLumi&, const Message&) = 0;
    };
    struct ProgramLoadedListener {
        virtual ~ProgramLoadedListener() = default;
        virtual void handleProgramLoaded(FakeLumi&) = 0;
    };
    struct Program {
        explicit Program(FakeLumi&) {}
    };

    ProgramEventListener* events = nullptr;
    ProgramLoadedListener* loaded = nullptr;
    int eventAdds = 0, loadedAdds = 0, attempts = 0, compilations = 0;
    bool fail = false;
    std::unique_ptr<Program> program;
    std::vector<Message> packets;

    void addProgramEventListener(ProgramEventListener* l) { ++eventAdds; events = l; }
    void addProgramLoadedListener(ProgramLoadedListener* l) { ++loadedAdds; loaded = l; }
    void removeProgramEventListener(ProgramEventListener* l) { if (events == l) events = nullptr; }
    void removeProgramLoadedListener(ProgramLoadedListener* l) { if (loaded == l) loaded = nullptr; }
    void sendProgramEvent(const Message& message) { packets.push_back(message); }
    Program* getProgram() const { return program.get(); }
    Result setProgram(std::unique_ptr<Program> next) {
        // Like ROLI, retain failed programs and skip compilation of identical source.
        if (next) {
            ++attempts;
            if (program) return Result::ok();
            ++compilations;
        }
        program = std::move(next);
        return program && fail ? Result::fail("compile") : Result::ok();
    }
    bool detached() const { return !events && !loaded && !program; }
};

struct FakeTopology {
    using Listener = roli::TopologySource::Listener;
    std::vector<FakeLumi*> blocks;
    Listener* listener = nullptr;
    void addListener(Listener* l) { listener = l; }
    void removeListener(Listener* l) { if (listener == l) listener = nullptr; }
    auto getBlocks() const { return blocks; }
    void update(std::vector<FakeLumi*> next) {
        blocks = std::move(next);
        if (listener) listener->topologyChanged();
    }
};

void testLumiSession(AudioProcessorValueTreeState& params, const int& writes) {
    using Session = scale_remapper::lumi::DeviceSession<FakeTopology, FakeLumi, FakeLumi::Program>;
    FakeLumi a, b;
    FakeTopology source{{&a, &b}};
    TemporaryFile profile(".json");
    scale_remapper::lumi::Preferences policy(profile.getFile());
    expectPitch("legacy LUMI session test opts in", policy.setAutoLoad(true), true);
    {
        Session session(source, params, policy);
        expectPitch("first LUMI discovered on open", a.events && a.loaded && a.program && b.detached(), true);
        if (!a.events || !a.loaded) return;
        auto* events = a.events;
        auto* loaded = a.loaded;
        source.update({&a});
        expectPitch("unchanged LUMI pending", a.attempts == 1 && a.eventAdds == 1 && a.loadedAdds == 1, true);
        const int before = writes;
        events->handleProgramEvent(a, {{4, 2, 0}}); // initialise can precede loaded.
        expectPitch("initial octave received", writes == before + 1 &&
                    roundToInt(params.getRawParameterValue("baseOctave")->load()) == 6, true);
        session.sendCommand(1);
        expectPitch("no output while loading", a.packets.empty() && !session.takeKeysRequest(), true);
        loaded->handleProgramLoaded(a);
        source.update({&a});
        expectPitch("unchanged LUMI ready", a.attempts == 1 && a.eventAdds == 1 && a.loadedAdds == 1, true);
        expectPitch("loaded requests current keys", session.takeKeysRequest(), true);
        loaded->handleProgramLoaded(a);
        expectPitch("only one refresh per load", session.takeKeysRequest(), false);
        for (int bits : {0, 1, 0x3bfff}) {
            const auto count = a.packets.size();
            session.sendCommand(bits);
            expectPitch("LUMI packet " + String(bits), a.packets.size() == count + 1 &&
                        a.packets.back().values[0] == bits && a.packets.back().values[1] == 0 &&
                        a.packets.back().values[2] == 0, true);
        }
        source.update({});
        session.sendCommand(2);
        expectPitch("unplug A", a.detached() && a.packets.size() == 3, true);
        const int after = writes;
        events->handleProgramEvent(a, {{4, 0, 0}});
        loaded->handleProgramLoaded(a);
        expectPitch("unplugged A cannot write or request keys", writes == after && !session.takeKeysRequest(), true);
        source.update({&b});
        expectPitch("plug B", b.events && b.loaded && b.program, true);
        events->handleProgramEvent(a, {{4, 0, 0}});
        events->handleProgramEvent(a, {{64, 1, 0}});
        loaded->handleProgramLoaded(a);
        session.sendCommand(3);
        expectPitch("late A cannot write host or toggle colour", writes == after && !session.takeColourToggle(), true);
        expectPitch("late A cannot ready B", !session.takeKeysRequest() && b.packets.empty(), true);
        if (!b.loaded) return;
        b.loaded->handleProgramLoaded(b);
        session.sendCommand(4);
        expectPitch("B ready independently", b.packets.size() == 1 && a.packets.size() == 3, true);
        source.update({&a});
        expectPitch("direct replacement clears B and pending refresh", b.detached() && !session.takeKeysRequest(), true);
        expectPitch("direct replacement subscribes A", a.events && a.loaded && a.program, true);
        if (!a.loaded) return;
        a.loaded->handleProgramLoaded(a);
        const int compilations = a.compilations;
        a.program.reset(); // Detector reused the block after a quick reconnect.
        a.connectedAt = Time(1);
        source.update({&a});
        expectPitch("reinstall on reused block", a.compilations == compilations + 1 && a.events && a.loaded, true);
        session.sendCommand(5);
        expectPitch("reconnect waits for loaded", a.packets.size() == 3 && !session.takeKeysRequest(), true);
    }
    expectPitch("close before loaded", !source.listener && a.detached(), true);
    a.fail = true;
    {
        const int compilations = a.compilations;
        Session session(source, params, policy);
        expectPitch("failed program rolled back", a.compilations == compilations + 1 && a.detached(), true);
        a.fail = false;
        source.update({&a});
        expectPitch("retry recompiles", a.compilations == compilations + 2 && a.events && a.loaded, true);
        if (!a.loaded) return;
        a.loaded->handleProgramLoaded(a);
        expectPitch("retry ready", session.takeKeysRequest(), true);
    }
    expectPitch("close after loaded", !source.listener && a.detached(), true);
    {
        Session session(source, params, policy);
        a.program = std::make_unique<FakeLumi::Program>(a);
        const int attempts = a.attempts;
        source.update({&a});
        expectPitch("do not reclaim replacement program", a.attempts, attempts);
    }
    expectPitch("leave replacement program intact", a.program && !a.events && !a.loaded, true);
    {
        Session session(source, params, policy); // ROLI keeps the existing program for identical source.
        expectPitch("reuse matching program", a.events && a.loaded, true);
    }
    expectPitch("do not unload borrowed program", a.program && !a.events && !a.loaded, true);
}

// one device owner for the process; the newest instance owns the lights and the buttons.
void testLumiHub() {
    using namespace scale_remapper::lumi;
    using Hub = DeviceHub<FakeTopology, FakeLumi, FakeLumi::Program>;
    auto makeParams = [](AudioProcessorGraph& graph) {
        AudioProcessorValueTreeState::ParameterLayout layout;
        layout.add(std::make_unique<AudioParameterInt>("baseOctave", "Base Octave", 0, 10, 4));
        return std::make_unique<AudioProcessorValueTreeState>(graph, nullptr, "PARAMETERS", std::move(layout));
    };
    AudioProcessorGraph graphA, graphB, graphC;
    auto a = makeParams(graphA), b = makeParams(graphB), c = makeParams(graphC);
    auto octave = [](AudioProcessorValueTreeState& p) { return roundToInt(p.getRawParameterValue("baseOctave")->load()); };
    TemporaryFile profile(".json");
    Preferences policy(profile.getFile());
    expectPitch("hub test opts in", policy.setAutoLoad(true), true);
    FakeLumi lumi;
    FakeTopology source{{&lumi}};
    Hub hub(source, policy);  // One session, whatever the number of instances.
    expectPitch("one program for the process", lumi.attempts == 1 && lumi.eventAdds == 1 && hub.instances() == 0, true);
    if (!lumi.events || !lumi.loaded) return;
    auto* A = a.get();
    auto* B = b.get();
    auto* C = c.get();

    hub.attach(A);
    lumi.loaded->handleProgramLoaded(lumi);
    expectPitch("first instance is active and gets the keys request", hub.active() == A && hub.takeKeysRequest(A), true);
    hub.sendCommand(A, 11);
    expectPitch("active instance sends to the device", lumi.packets.size() == 1 && lumi.packets.back().values[0] == 11, true);
    lumi.events->handleProgramEvent(lumi, {{4, 2, 0}});
    expectPitch("device octave reaches the active instance", octave(*a) == 6, true);

    hub.attach(B);  // Background sync on B does not steal focus from A.
    expectPitch("background attach keeps A active", hub.active() == A && hub.instances() == 2, true);
    lumi.events->handleProgramEvent(lumi, {{4, 1, 0}});
    expectPitch("octave still goes to A after background attach", octave(*a) == 5 && octave(*b) == 4, true);
    hub.activate(B);  // B's editor opens: it becomes active.
    expectPitch("second instance becomes active on open", hub.active() == B && hub.instances() == 2, true);
    expectPitch("the new active instance gets the current lights request", hub.takeKeysRequest(B) && !hub.takeKeysRequest(A), true);
    hub.sendCommand(A, 22);
    expectPitch("an inactive instance cannot light the device", lumi.packets.size() == 1, true);
    hub.sendCommand(B, 33);
    expectPitch("the active one can", lumi.packets.size() == 2 && lumi.packets.back().values[0] == 33, true);
    lumi.events->handleProgramEvent(lumi, {{4, 0, 0}});
    expectPitch("octave goes to B only", octave(*b) == 4 && octave(*a) == 5, true);
    lumi.events->handleProgramEvent(lumi, {{64, 1, 0}});
    expectPitch("Colors press goes to B only", !hub.takeColourToggle(A) && hub.takeColourToggle(B), true);

    hub.activate(A);  // A's scale changed last.
    expectPitch("a scale change makes an instance active", hub.active() == A && hub.takeKeysRequest(A), true);
    hub.activate(A);
    expectPitch("activating the active one is a no-op", !hub.takeKeysRequest(A), true);
    lumi.events->handleProgramEvent(lumi, {{64, 1, 0}});
    expectPitch("a stale press does not follow a switch", hub.takeColourToggle(A), true);
    lumi.events->handleProgramEvent(lumi, {{64, 1, 0}});
    hub.activate(B);
    expectPitch("a press made before a switch is dropped", !hub.takeColourToggle(B) && !hub.takeColourToggle(A), true);
    hub.activate(C);
    expectPitch("an unknown instance cannot take over", hub.active() == B, true);

    hub.attach(C);
    hub.activate(C);
    hub.detach(C);
    expectPitch("closing the active instance hands over to the previous one", hub.active() == B && hub.takeKeysRequest(B), true);
    hub.detach(A);
    expectPitch("closing an inactive instance changes nothing", hub.active() == B && !hub.takeKeysRequest(B) && hub.instances() == 1, true);
    expectPitch("the device stays loaded", lumi.program != nullptr && lumi.events != nullptr, true);
    hub.detach(B);
    expectPitch("no instance: nobody is active, no output", hub.active() == nullptr && hub.instances() == 0, true);
    hub.sendCommand(B, 44);
    const auto sent = lumi.packets.size();
    lumi.events->handleProgramEvent(lumi, {{4, 9, 0}});
    expectPitch("no instance: events are dropped", lumi.packets.size() == sent && octave(*b) == 4 && octave(*a) == 5, true);
    hub.attach(B);
    expectPitch("a new instance picks the device up again", hub.active() == B && hub.takeKeysRequest(B), true);
    hub.detach(B);
    hub.detach(B);
}

// the lights and buttons are served by the instance, so they work with no window at all.
void testLumiFeed() {
    using namespace scale_remapper::lumi;
    using Hub = DeviceHub<FakeTopology, FakeLumi, FakeLumi::Program>;
    AudioProcessorGraph graph;
    AudioProcessorValueTreeState::ParameterLayout layout;
    layout.add(std::make_unique<AudioParameterInt>("baseOctave", "Base Octave", 0, 10, 4));
    AudioProcessorValueTreeState params(graph, nullptr, "PARAMETERS", std::move(layout));
    TemporaryFile profile(".json");
    Preferences policy(profile.getFile());
    expectPitch("feed test opts in", policy.setAutoLoad(true), true);
    FakeLumi lumi;
    FakeTopology source{{&lumi}};
    Hub hub(source, policy);
    hub.attach(&params);
    if (!lumi.loaded || !lumi.events) { expectPitch("feed device", false, true); return; }
    struct Port {
        Hub& hub;
        AudioProcessorValueTreeState* me;
        void activate() { hub.activate(me); }
        bool takeKeysRequest() { return hub.takeKeysRequest(me); }
        bool sendCommand(int bits) { return hub.sendCommand(me, bits); }
    } port{hub, &params};
    LumiFeed<Port> feed;
    const std::array<int, 12> major{2, 2, 1, 2, 2, 2, 1};
    const std::array<int, 12> pentatonic{2, 2, 3, 2, 3};

    feed.update(port, major, 7, 0, true, true);
    expectPitch("nothing is sent before the program is loaded", lumi.packets.empty(), true);
    lumi.loaded->handleProgramLoaded(lumi);
    feed.update(port, major, 7, 0, true, true);
    expectPitch("the loaded program gets the state with no window", lumi.packets.size() == 1 &&
                lumi.packets[0].values[0] == LumiFeed<Port>::pack(major, 7, 0, true, true), true);
    feed.update(port, major, 7, 0, true, true);
    expectPitch("an unchanged state is not sent again", lumi.packets.size() == 1, true);
    feed.update(port, pentatonic, 5, 0, true, true);
    expectPitch("automation changes the lights", lumi.packets.size() == 2 &&
                lumi.packets[1].values[0] == LumiFeed<Port>::pack(pentatonic, 5, 0, true, true), true);
    feed.update(port, pentatonic, 5, 2, true, true);
    feed.update(port, pentatonic, 5, 2, false, true);
    feed.update(port, pentatonic, 5, 2, false, false);
    expectPitch("root, On and Colors reach the device", lumi.packets.size() == 5 &&
                lumi.packets[4].values[0] == LumiFeed<Port>::pack(pentatonic, 5, 2, false, false), true);
    const auto sent = lumi.packets.size();
    lumi.events->handleProgramEvent(lumi, {{64, 1, 0}});
    expectPitch("the Colors button reaches the instance", hub.takeColourToggle(&params), true);
    lumi.events->handleProgramEvent(lumi, {{4, 1, 0}});
    expectPitch("the octave button reaches the instance", roundToInt(params.getRawParameterValue("baseOctave")->load()) == 5, true);
    expectPitch("the program stays on the device the whole time", lumi.program != nullptr && lumi.events != nullptr &&
                lumi.packets.size() == sent, true);
    hub.detach(&params);

    // An instance that does not own the device must not remember what it could not send.
    AudioProcessorGraph otherGraph;
    AudioProcessorValueTreeState::ParameterLayout otherLayout;
    otherLayout.add(std::make_unique<AudioParameterInt>("baseOctave", "Base Octave", 0, 10, 4));
    AudioProcessorValueTreeState other(otherGraph, nullptr, "PARAMETERS", std::move(otherLayout));
    hub.attach(&params);
    hub.attach(&other);
    hub.activate(&other);  // The activated instance owns the device.
    lumi.loaded->handleProgramLoaded(lumi);
    struct Quiet {
        Hub& hub;
        AudioProcessorValueTreeState* me;
        void activate() {}
        bool takeKeysRequest() { return false; }
        bool sendCommand(int bits) { return hub.sendCommand(me, bits); }
    } quiet{hub, &params};
    LumiFeed<Quiet> idle;
    const auto before = lumi.packets.size();
    idle.update(quiet, major, 7, 0, true, true);
    expectPitch("an inactive instance sends nothing", lumi.packets.size() == before, true);
    hub.activate(&params);
    idle.update(quiet, major, 7, 0, true, true);
    expectPitch("it sends the state it held back once it owns the device", lumi.packets.size() == before + 1, true);
    hub.detach(&params);
    hub.detach(&other);
}

void testLumiPreferences(AudioProcessorValueTreeState& params, const int& writes) {
    using namespace scale_remapper::lumi;
    using Session = DeviceSession<FakeTopology, FakeLumi, FakeLumi::Program>;
    using Status = ProgramStatus;
    TemporaryFile profile(".json");
    Preferences settings(profile.getFile());
    expectPitch("clean profile: Show On, Auto-load Off", settings.showControls() && !settings.autoLoad(), true);
    const int initialWrites = writes;
    FakeLumi a, b;
    a.program = std::make_unique<FakeLumi::Program>(a);
    auto* foreign = a.program.get();
    FakeTopology topology{{&a}};
    Session session(topology, params, settings);
    expectPitch("clean editor leaves existing program untouched", a.getProgram() == foreign &&
                a.attempts == 0 && !a.loaded && !a.events && session.status() == Status::connected, true);
    expectPitch("save hidden LUMI", settings.setShowControls(false), true);
    topology.update({&a});
    expectPitch("hiding does not change foreign program", a.getProgram() == foreign && a.attempts == 0, true);
    topology.update({});
    session.loadProgram();
    expectPitch("manual load without device", session.status() == Status::disconnected && a.attempts == 0, true);
    topology.update({&b});
    expectPitch("auto Off leaves replacement device alone", b.detached() && b.attempts == 0, true);
    b.fail = true;
    session.loadProgram();
    expectPitch("manual load failure is visible", b.attempts == 1 && b.detached() && session.status() == Status::failed, true);
    b.fail = false;
    session.loadProgram();
    expectPitch("manual retry on current device while hidden", b.compilations == 2 && a.attempts == 0 &&
                session.status() == Status::loading, true);
    if (!b.loaded) return;
    session.loadProgram();
    expectPitch("avoid repeated pending manual load", b.attempts, 2);
    b.loaded->handleProgramLoaded(b);
    expectPitch("manual loading becomes ready", session.status() == Status::ready && session.takeKeysRequest(), true);
    expectPitch("save auto On in another instance", Preferences(profile.getFile()).setAutoLoad(true), true);
    topology.update({&b});
    expectPitch("do not reload a ready program", b.attempts, 2);
    topology.update({});
    expectPitch("manual ownership detached on unplug", b.detached(), true);
    topology.update({&b});
    expectPitch("persisted opt-in loads on reconnect even while hidden", b.attempts == 3 &&
                session.status() == Status::loading && !settings.showControls(), true);
    if (!b.loaded) return;
    b.loaded->handleProgramLoaded(b);
    expectPitch("save auto Off in another instance", Preferences(profile.getFile()).setAutoLoad(false), true);
    topology.update({&b});
    session.sendCommand(7);
    expectPitch("auto Off keeps the loaded program working", session.status() == Status::ready &&
                b.attempts == 3 && b.packets.size() == 1 && b.packets.back().values[0] == 7, true);
    b.program.reset(); // Same Block reused after a quick hardware reconnect.
    b.connectedAt = Time(1);
    topology.update({&b});
    expectPitch("auto Off suppresses quick reconnect", b.detached() && b.attempts == 3 &&
                session.status() == Status::connected, true);
    Preferences fresh(profile.getFile());
    expectPitch("reopened profile keeps both preferences", !fresh.showControls() && !fresh.autoLoad(), true);
    expectPitch("enable auto for future connections", fresh.setAutoLoad(true), true);
    topology.update({&b});
    expectPitch("topology refresh is not a connection", b.detached() && b.attempts == 3, true);
    for (const auto* contents : {"{broken", "{\"autoLoad\":\"true\"}", "{\"autoLoad\":1}"}) {
        expectPitch("write invalid profile", profile.getFile().replaceWithText(contents), true);
        topology.update({});
        topology.update({&b});
        expectPitch("invalid profile never authorises loading", !settings.autoLoad() && settings.showControls() &&
                    b.detached() && b.attempts == 3, true);
    }
    expectPitch("policy and manual requests do not write parameters", writes, initialWrites);
}

void testLumiButtons(const Array<uint8>& code) {
    using Runner = roli::littlefoot::Runner<8192, 1024>;
    Runner runner;
    if (static_cast<unsigned>(code.size()) > runner.getMaximumProgramSize()) {
        expectPitch("LittleFoot fits test runner", false, true);
        return;
    }
    std::copy(code.begin(), code.end(), runner.getProgramAndDataStart());

    // Run the compiled device script; substitute only the firmware calls it makes.
    struct Device {
        int octave = 0;
        int writes = 0;
        std::vector<int> messages;
    } device;
    const auto noop = [](void*, const int*) { return 0; };
    const roli::littlefoot::NativeFunction functions[] = {
        {"setUseDefaultKeyHandler/vbb", noop}, {"makeARGB/iiiii", noop},
        {"clamp/iiii", [](void*, const int* a) { return jlimit(a[0], a[1], a[2]); }},
        {"getLocalConfig/ii", [](void* d, const int* a) { return a[0] == 4 ? static_cast<Device*>(d)->octave : 0; }},
        {"setLocalConfig/vii", [](void* d, const int* a) {
            auto& state = *static_cast<Device*>(d);
            ++state.writes;
            if (a[0] == 4) state.octave = a[1];
            return 0;
        }},
        {"sendMessageToHost/viii", [](void* d, const int* a) {
            if (a[0] == 4) static_cast<Device*>(d)->messages.push_back(a[1]);
            return 0;
        }}
    };
    runner.setNativeFunctions(functions, int(std::size(functions)), &device);
    auto run = [&](const char* signature, int button = 0) {
        Runner::FunctionExecutionContext call(runner, signature);
        if (button && call.isValid()) call.setArguments(button);
        int budget = 1000;
        const auto result = call.run([&] { return --budget == 0; });
        expectPitch(String(signature) + ": " + Runner::getErrorDescription(result), result == Runner::ErrorCode::ok, true);
    };
    for (int edge : {-4, 6}) {
        device = {};
        run("initialise/v");
        expectPitch("initial device octave", device.messages == std::vector<int>{0} && device.writes == 0, true);
        const int outward = edge < 0 ? 1 : 2;
        const int step = edge < 0 ? -1 : 1;
        for (int next = step; next != edge + step; next += step) {
            run("handleButtonDown/vi", outward);
            expectPitch("device octave " + String(next), device.octave == next && !device.messages.empty() &&
                        device.messages.back() == next, true);
        }
        device.messages.clear();
        device.writes = 0;
        run("handleButtonDown/vi", outward);
        run("handleButtonDown/vi", outward);
        expectPitch("no writes beyond " + String(edge), device.writes == 0 && device.messages.empty(), true);
        run("handleButtonDown/vi", outward == 1 ? 2 : 1);
        expectPitch("first press back from " + String(edge), device.octave == edge - step &&
                    device.messages == std::vector<int>{edge - step}, true);
    }
    for (int stored : {-5, 8}) {
        device.octave = stored;
        device.messages.clear();
        run("initialise/v");
        const int expected = stored < 0 ? -4 : 6;
        expectPitch("repair stored octave " + String(stored), device.octave == expected &&
                    device.messages == std::vector<int>{expected}, true);
    }
}

void testLumiProtocol() {
    // Pin the device contract independently of the SDK enum values.
    const auto source = CustomProgram::buildSource();
    for (const String declaration : {"rootId = 27", "globalKeyColor = 34", "rootKeyColor = 35",
                                     "octaveId = 4", "colorModeId = 64"}) {
        expectPitch("LittleFoot " + declaration, source.contains("const int " + declaration + ";"), true);
    }
    roli::littlefoot::Compiler compiler;
    compiler.addNativeFunctions(roli::PhysicalTopologySource::getStandardLittleFootFunctions());
    const auto result = compiler.compile(source, 512);
    expectPitch("LittleFoot compilation: " + result.getErrorMessage(), result.wasOk(), true);
    if (result.wasOk()) testLumiButtons(compiler.compiledObjectCode);

    // Put baseOctave first, leaving an unrelated parameter at the device event ID.
    AudioProcessorGraph graph;
    AudioProcessorValueTreeState::ParameterLayout layout;
    layout.add(std::make_unique<AudioParameterInt>("baseOctave", "Base Octave", 0, 10, 4));
    for (int i = 1; i <= 4; ++i) {
        const auto id = "other" + String(i);
        layout.add(std::make_unique<AudioParameterInt>(id, id, 0, 10, 0));
    }
    AudioProcessorValueTreeState params(graph, nullptr, "PARAMETERS", std::move(layout));
    scale_remapper::lumi::ProgramEvents events(params);
    struct Notifications : AudioProcessorParameter::Listener {
        int count = 0, index = -1;
        float value = 0;
        void parameterValueChanged(int id, float raw) override {
            ++count;
            index = id;
            value = raw;
        }
        void parameterGestureChanged(int, bool) override {}
    } writes;
    for (auto* param : graph.getParameters()) param->addListener(&writes);

    events.handle({{4, 1, 0}});
    expectPitch("octave addressed by ID", roundToInt(params.getRawParameterValue("baseOctave")->load()), 5);
    expectPitch("parameter at index 4 untouched", roundToInt(params.getRawParameterValue("other4")->load()), 0);
    expectPitch("single normalised octave notification", writes.count == 1 && writes.index == 0
                    && exactlyEqual(writes.value, 0.5f), true);
    expectPitch("octave does not toggle colour", events.takeColourToggle(), false);
    events.handle({{64, 1, 0}});
    expectPitch("colour toggle delivered", events.takeColourToggle(), true);
    expectPitch("colour toggle consumed", events.takeColourToggle(), false);
    events.handle({{64, 0, 0}});
    events.handle({{64, 1, 0}});
    expectPitch("two colour toggles cancel", events.takeColourToggle(), false);
    events.handle({{99, 3, 0}});
    expectPitch("unknown event ignored", events.takeColourToggle(), false);
    expectPitch("colour and unknown events never write host parameters", writes.count, 1);
    testLumiSession(params, writes.count);
    testLumiHub();
    testLumiFeed();
    testLumiPreferences(params, writes.count);
    auto checkOctave = [&](int octave, int expected) {
        const int before = writes.count;
        events.handle({{4, octave, 0}});
        expectPitch("baseOctave for LUMI " + String(octave),
                    roundToInt(params.getRawParameterValue("baseOctave")->load()), expected);
        expectPitch("host notification for LUMI " + String(octave), writes.count == before + 1 && writes.index == 0 &&
                    exactlyEqual(writes.value, float(expected) / 10.0f), true);
    };
    for (int octave = -4; octave <= 6; ++octave) checkOctave(octave, octave + 4);
    checkOctave(-5, 0);
    checkOctave(7, 10);
    checkOctave(8, 10);
    for (auto* param : graph.getParameters()) param->removeListener(&writes);
}

void testHostNavigation() {
    MidiScaleRemapper p;
    StringArray ids{"transformEnabled", "tonics", "index", "mode", "baseOctave", "root"};
    for (int i = 0; i < 12; ++i) ids.add("interval" + String(i));
    expectPitch("parameter count", p.getParameters().size(), ids.size());
    for (int i = 0; i < ids.size(); ++i) {
        auto* param = dynamic_cast<AudioProcessorParameterWithID*>(p.getParameters()[i]);
        expectPitch("host parameter " + ids[i], param && param->paramID == ids[i], true);
    }
    testScaleState(p);
    p.setNonRealtime(true);
    p.prepareToPlay(48000, 64);
    testScaleState(p);
    p.releaseResources();
}

struct EditorWrites : AudioProcessorParameter::Listener {
    int count = 0;
    String gestures;
    void parameterValueChanged(int id, float) override {
        ++count;
        if (id < 6) gestures << "value" << id << " "; // Ignore derived steps.
    }
    void parameterGestureChanged(int id, bool start) override { gestures << (start ? "begin" : "end") << id << " "; }
};

void pressEditorButton(CustomEditor& editor, const String& id, Component* parent = nullptr) {
    auto* button = dynamic_cast<Button*>((parent ? *parent : editor).findChildWithID(id));
    const bool hit = button && editor.getComponentAt(
        editor.getLocalPoint(button, button->getLocalBounds().getCentre())) == button;
    expectPitch(id + " hit target", hit, true);
    if (hit) button->onClick();
}

Viewport& categoryView(CustomEditor& editor, const String& id = "Categories") {
    return *dynamic_cast<Viewport*>(editor.findChildWithID("CategoryPicker")->findChildWithID(id));
}

void pressCategory(CustomEditor& editor, const String& key, bool suggestion = false) {
    auto& view = categoryView(editor, suggestion ? "Suggestions" : "Categories");
    auto* content = view.getViewedComponent();
    const auto id = (suggestion ? "Suggest:" : "Category:") + key;
    if (auto* button = content->findChildWithID(id)) view.setViewPosition(0, button->getY());
    pressEditorButton(editor, id, content);
}

// Sample *inside* each marker, relative to the face of the clock, not the window.
void expectOrbit(CustomEditor& editor, int tonic, const std::vector<int>& notes) {
    auto* view = editor.findChildWithID("Orbit");
    expectPitch("visible Orbit", view && view->isVisible(), true);
    if (!view || !view->isVisible()) return;
    const auto face = view->getLocalBounds();
    auto image = view->createComponentSnapshot(face);
    for (int pitch = 0; pitch < 12; ++pitch) {
        const auto pt = face.toFloat().getCentre().getPointOnCircumference(
            face.getWidth() * 0.36f, MathConstants<float>::pi * pitch / 6.0f).roundToInt();
        const auto colour = image.getPixelAt(pt.x, pt.y);
        const bool on = std::find(notes.begin(), notes.end(), pitch) != notes.end();
        expectPitch("Orbit tonic " + String(pitch), colour == scale_remapper::accent, pitch == tonic);
        expectPitch("Orbit selected " + String(pitch), colour == scale_remapper::selectedKey, on && pitch != tonic);
    }
}

void testEditorLayout(CustomEditor& editor, EditorWrites& writes) {
    auto* orbit = editor.findChildWithID("Orbit");
    auto* browser = editor.findChildWithID("Browser");
    auto* modes = editor.findChildWithID("Modes");
    auto* original = editor.findChildWithID("Original");
    auto* remapped = editor.findChildWithID("Remapped");
    const bool mounted = orbit && browser && modes && original && remapped;
    expectPitch("layout views mounted", mounted, true);
    if (!mounted) return;
    expectPitch("resizable by host", editor.isResizable(), true);
    auto checkBounds = [&] {
        std::vector<Rectangle<int>> occupied;
        for (auto* child : editor.getChildren()) {
            if (!child->isVisible() || child->getComponentID().isEmpty()) continue;
            const auto box = child->getBounds();
            const bool inside = !box.isEmpty() && editor.getLocalBounds().contains(box);
            if (child == browser) {
                auto* picker = editor.findChildWithID("CategoryPicker");
                expectPitch("browser fits beside categories", inside && picker->getBounds().contains(box) &&
                            categoryView(editor).getRight() < box.getX() - picker->getX(), true);
                continue;
            }
            const bool overlaps = std::any_of(occupied.begin(), occupied.end(),
                                              [box](auto other) { return box.intersects(other); });
            expectPitch(child->getComponentID() + " fits", inside && !overlaps, true);
            occupied.push_back(box);
        }
    };
    for (auto size : {Point<int>{460, 84}, {1440, 95}, {530, 179}, {460, 180}, {460, 204},
                      {810, 319}, {460, 320}, {950, 455}, {500, 619}}) {
        editor.setSize(size.x, size.y);
        expectPitch("compact header replaces full views", editor.findChildWithID("PresetName")->isVisible() &&
                    !orbit->isVisible() && !browser->isVisible() && !modes->isVisible(), true);
        expectPitch("keyboards by height", original->isVisible() == (size.y >= 180) &&
                    remapped->isVisible() == (size.y >= 320), true);
        checkBounds();
    }
    for (auto size : {Point<int>{460, 620}, {510, 620}, {580, 810}, {730, 695}, {841, 680}, {842, 679},
                      {842, 680}, {960, 790}, {550, 750}}) {
        editor.setSize(size.x, size.y);
        const auto input = original->getBounds(), output = remapped->getBounds();
        expectPitch("keyboard deck fills width", input.getWidth() > size.x * 0.85 &&
                    input.getBottom() < output.getY() && output.getBottom() > size.y - 30, true);
        expectPitch("Play preset arrows", editor.findChildWithID("PresetPrev")->isVisible() &&
                    editor.findChildWithID("PresetNext")->isVisible(), true);
        expectPitch("Play view", orbit->isVisible() && !browser->isVisible() && !modes->isVisible(), true);
        checkBounds();
        pressEditorButton(editor, "Explore");
        const bool wide = size.x >= 842 && size.y >= 680;
        const auto details = editor.findChildWithID("Details")->getBounds();
        const auto switchList = editor.findChildWithID("SwitchList")->getBounds();
        auto visible = [&](const String& id) {
            auto* child = editor.findChildWithID(id);
            return child && child->isVisible();
        };
        auto controls = [&](bool expanded) {
            for (auto id : {"Root", "Tones", "Scale", "Mode"})
                for (auto direction : {"Prev", "Next"})
                    expectPitch(String(id) + direction + " visibility", visible(String(id) + direction), expanded);
            expectPitch("actions stay under pointer", editor.findChildWithID("Details")->getBounds() == details &&
                        editor.findChildWithID("SwitchList")->getBounds() == switchList, true);
            if (wide && expanded)
                expectPitch("grid above actions", editor.findChildWithID("ModeNext")->getBottom() <= details.getY(), true);
            expectPitch("Shift stays available", visible("ShiftNext") && visible("ShiftPrev"), true);
            expectPitch("keyboards stay put", original->getBounds() == input && remapped->getBounds() == output, true);
            checkBounds();
        };
        expectPitch("no Play arrows in Explore", !visible("PresetPrev") && !visible("PresetNext"), true);
        auto* picker = editor.findChildWithID("CategoryPicker");
        if (!browser->isVisible()) pressEditorButton(editor, "BrowseAll", picker);
        expectPitch("only presets", browser->isVisible() && !modes->isVisible(), true);
        expectPitch("wide summary beside list", orbit->isVisible() == wide &&
                    (!wide || orbit->getRight() < browser->getX()), true);
        const auto collapsedList = browser->getBounds();
        controls(false);
        pressEditorButton(editor, "Details");
        controls(true);
        expectPitch("space returned to list or orbit", wide ? browser->getBounds() == collapsedList
                    : browser->getHeight() < collapsedList.getHeight(), true);
        pressEditorButton(editor, "SwitchList");
        expectPitch("modes replace presets", modes->isVisible() && !browser->isVisible() &&
                    modes->getBounds().contains(browser->getBounds()), true);
        controls(true);
        pressEditorButton(editor, "Details");
        expectPitch("collapsed list fills area", modes->getBounds().contains(collapsedList), true);
        controls(false);
        pressEditorButton(editor, "SwitchList");
        expectPitch("presets restored", !modes->isVisible() && browser->isVisible(), true);
        pressEditorButton(editor, "Play");
    }
    expectPitch("layout writes nothing", writes.count, 0);
    expectPitch("layout sends no gestures", writes.gestures.isEmpty(), true);
}

void pressKey(CustomEditor& editor, Component& keyboard, float whiteKeys, float depth) {
    const Point<float> pos{keyboard.getWidth() * whiteKeys / 14.0f, keyboard.getHeight() * depth};
    expectPitch("keyboard hit target", editor.getComponentAt(editor.getLocalPoint(&keyboard, pos).roundToInt())
                                           == &keyboard, true);
    keyboard.mouseDown({Desktop::getInstance().getMainMouseSource(), pos, ModifierKeys::leftButtonModifier,
                        1, 0, 0, 0, 0, &keyboard, &keyboard, {}, pos, {}, 1, false});
}

void releaseKey(Component& keyboard) {
    keyboard.mouseUp({Desktop::getInstance().getMainMouseSource(), {-5.0f, -10.0f}, {},
                      0, 0, 0, 0, 0, &keyboard, &keyboard, {}, {}, {}, 1, false});
}

void testEditorCommands(MidiScaleRemapper& p, CustomEditor& editor, EditorWrites& writes) {
    auto* browser = dynamic_cast<scale_remapper::ScaleList*>(editor.findChildWithID("Browser"));
    auto* modes = dynamic_cast<scale_remapper::ScaleList*>(editor.findChildWithID("Modes"));
    auto* original = editor.findChildWithID("Original");
    auto* remapped = editor.findChildWithID("Remapped");
    if (!browser || !modes || !original || !remapped) return; // Mount checked by caller.
    auto press = [&](const String& id) { pressEditorButton(editor, id); };
    auto key = [&](Component& keyboard, float whiteKeys, float depth) {
        pressKey(editor, keyboard, whiteKeys, depth);
    };
    auto colour = [](Component& keyboard, float whiteKeys) {
        return keyboard.createComponentSnapshot(keyboard.getLocalBounds()).getPixelAt(
            roundToInt(keyboard.getWidth() * whiteKeys / 14.0f), keyboard.getHeight() / 7);
    };
    auto second = [&](String name, int note) {
        expect(name, process(p, {on(1, 50), off(2, 50)}), {on(1, note), off(2, note)});
    };
    auto raw = [&](int id) { return p.getParameters()[id]->getValue(); };

    auto selected = [&](scale_remapper::ScaleChoice choice) {
        return browser->getSelectedRow() >= 0 && browser->getSelectedRow() == browser->rowFor(choice);
    };
    expectPitch("Major selected", selected({7, 0, 1}), true);
    expectPitch("Major steps", editor.getDescription() == "Intervals: 2 2 1 2 2 2 1", true);
    expectPitch("root highlighted", colour(*original, 0.5f) == scale_remapper::accent, true);
    expectPitch("remapped palette", colour(*remapped, 0.5f) == Colour(0xffcf3550), true);
    press("Colours");
    expectPitch("remapped two colours", colour(*remapped, 0.5f) == scale_remapper::accent, true);
    key(*remapped, 1.5f, 0.8f);
    expect("Remapped with Colors off", process(p, {}), {on(0, 50, 1, 100)});
    releaseKey(*remapped);
    expect("release Remapped", process(p, {}), {off(0, 50)});
    key(*original, 0.5f, 0.8f);
    expectPitch("palette, preview and root do not write", writes.count, 0);
    expectOrbit(editor, 0, {0, 2, 4, 5, 7, 9, 11});
    press("RootPrev");
    expectOrbit(editor, 11, {11, 1, 3, 4, 6, 8, 10});
    second("root wraps", 61);
    press("transformEnabled");
    second("off bypasses", 50);
    expectPitch("off removes colour", colour(*remapped, 0.5f) == Colour(0xff444444), true);
    press("transformEnabled");
    second("on restores", 61);
    press("RootNext");
    expectPitch("root and enable gestures", writes.gestures == "begin5 value5 end5 begin0 value0 end0 "
                                                             "begin0 value0 end0 begin5 value5 end5 ", true);
    press("ShiftNext");
    expectPitch("shift to D Dorian", modes->getSelectedRow() == 2 && roundToInt(raw(5) * 11) == 2, true);
    press("ShiftPrev");
    second("shift back", 50);
    editor.setSize(960, 790);
    key(*original, 8.0f, 0.2f); // Second octave C#, overlapping white keys.
    expectOrbit(editor, 0, {0, 1, 2, 4, 5, 7, 9, 11});
    second("insert black key", 49);
    expectPitch("both octaves update", colour(*original, 1.0f) == scale_remapper::selectedKey, true);
    key(*original, 1.0f, 0.2f);
    second("remove black key", 50);
    key(*original, 1.5f, 0.8f);
    second("remove white key", 52);
    key(*original, 8.5f, 0.8f);
    press("Explore");
    browser->getViewport()->setViewPosition(0, 910);
    const int top = browser->getViewport()->getViewPositionY();
    expectPitch("scrolled preset list", top > 0, true);
    press("SwitchList");
    expectPitch("major has seven modes", modes->getNumRows(), 7);
    expectPitch("mode row has name and intervals", modes->getNameForRow(2).replace("  ", " ") ==
                "Dorian, intervals 2 1 2 2 2 1 2", true);
    writes.gestures.clear();
    modes->returnKeyPressed(2);
    expectPitch("C Dorian, not Shift", raw(5) == 0 && modes->getSelectedRow() == 2 &&
                editor.getDescription() == "Intervals: 2 1 2 2 2 1 2", true);
    expectPitch("mode gesture only", writes.gestures == "begin3 value3 end3 ", true);
    expect("Dorian minor third", process(p, {on(1, 52), off(2, 52)}), {on(1, 51), off(2, 51)});
    press("SwitchList");
    expectPitch("new highlight without jumping", selected({7, 0, 2}) &&
                browser->getViewport()->getViewPositionY() == top, true);
    press("Play");
    press("Explore");
    expectPitch("play round trip preserves scroll", browser->getViewport()->getViewPositionY(), top);
    browser->returnKeyPressed(browser->rowFor({7, 1, 0})); // Altered Dominant
    expectPitch("name selects family and mode", raw(2) > 0 && modes->getSelectedRow() == 0, true);
    press("SwitchList");
    modes->returnKeyPressed(1); // Melodic Minor
    expectPitch("sibling selects name", selected({7, 1, 1}), true);
    press("Details");
    press("TonesPrev");
    expectPitch("one whole tone mode", modes->getNameForRow(0).replace("  ", " ") ==
                "Whole-tone, intervals 2 2 2 2 2 2", true);
    auto* details = dynamic_cast<Button*>(editor.findChildWithID("Details"));
    expectPitch("tone label follows scale", details && details->getButtonText().startsWith("6 tones"), true);
    expectPitch("six tones reset navigation", modes->getNumRows() == 1 && raw(2) == 0 && raw(3) == 0, true);
    set<AudioParameterFloat>(p, "mode", 0.75f); // Whole tone has only one distinct mode.
    writes.gestures.clear();
    press("ScaleNext");
    expectPitch("preserve unrounded host mode", raw(3) == 0.75f && modes->getSelectedRow() == 4, true);
    expectPitch("only index gesture", writes.gestures == "begin2 value2 end2 ", true);
    press("ScalePrev");
    press("TonesNext");
    set<AudioParameterFloat>(p, "index", 0.5f); // Halfway between families 32 and 33.
    editor.timerCallback();
    writes.gestures.clear();
    modes->returnKeyPressed(1);
    expectPitch("mode list respects host index", raw(2) == 0.5f && modes->getSelectedRow() == 1 &&
                writes.gestures == "begin3 value3 end3 ", true);
    modes->returnKeyPressed(0);
    press("ModeNext");
    expectPitch("preserve unrounded host index", raw(2) == 0.5f && modes->getSelectedRow() == 1, true);
    set<AudioParameterFloat>(p, "index", 0.0f);
    press("ModePrev");
    second("mode back to Locrian", 49);

    // Manual steps can disagree with just one of the two navigation values.
    resetMajor(p); // Stored family matches Major, stored mode still points to Locrian.
    press("ScaleNext");
    expectPitch("use sounding mode when host mode disagrees", selected({7, 1, 1}), true);
    resetMajor(p); // Stored mode matches Major, family still points to Melodic Minor.
    press("ModeNext");
    expectPitch("use sounding family when host index disagrees", selected({7, 0, 2}), true); // Dorian
}

void testCatalogBrowser(int width) {
    using namespace scale_remapper;
    MidiScaleRemapper p;
    p.prepareToPlay(48000, 64);
    set<AudioParameterInt>(p, "root", 2);
    set<AudioParameterInt>(p, "tonics", 5);
    set<AudioParameterFloat>(p, "mode", 0.0f);
    p.syncScale();  // Derived steps are announced to the host from a timer; settle that first.
    EditorWrites writes;
    std::unique_ptr<CustomEditor> editor(static_cast<CustomEditor*>(p.createEditor()));
    editor->setSize(width, width == 460 ? 620 : 750);
    editor->addToDesktop(ComponentPeer::windowIsTemporary);
    editor->setVisible(true);
    pressEditorButton(*editor, "Explore");
    auto* filters = dynamic_cast<PresetFilters*>(editor->findChildWithID("PresetFilters"));
    auto* field = dynamic_cast<TextEditor*>(filters->findChildWithID("Search"));
    auto* picker = dynamic_cast<CategoryPicker*>(editor->findChildWithID("CategoryPicker"));
    auto* browser = dynamic_cast<ScaleList*>(editor->findChildWithID("Browser"));
    auto* panel = dynamic_cast<ScaleInfo*>(editor->findChildWithID("ScaleInfoPanel"));
    auto& side = categoryView(*editor);
    auto* menu = side.getViewedComponent();
    auto filter = [&](const String& id) { pressEditorButton(*editor, id, filters); };
    auto choose = [&](const String& id) { pressCategory(*editor, id); };
    auto search = [&](const String& text) {
        field->grabKeyboardFocus();
        field->setText(text, false);
        field->onTextChange();
    };
    const auto& query = filters->currentQuery();
    const auto before = editor->getDescription();
    for (auto* param : p.getParameters()) param->addListener(&writes);
    expectPitch("initial Atlas with complete hidden list", picker->inAtlas() && !browser->isVisible() &&
                browser->getNumRows() == 494 && !panel->isVisible(), true);
    auto* japan = menu->findChildWithID("Category:group:japanese");
    auto* koto = menu->findChildWithID("Category:koto");
    expectPitch("only domains in Atlas", japan->isVisible() && !koto->isVisible(), true);
    const int atlasY = japan->getY();
    choose("group:japanese");
    expectPitch("Japanese opens directly in navigator", browser->isVisible() && browser->getNumRows() == 18 &&
                koto->isVisible() && side.getViewArea().intersects(japan->getBounds()), true);
    filter("FilterTones");
    filter("Filter5");
    expectPitch("Japanese pentatonics", browser->getNumRows(), 9);
    choose("koto");
    expectPitch("Koto & Shamisen pentatonics", browser->getNumRows(), 5);
    choose("group:japanese");
    expectPitch("return to parent keeps tones", browser->getNumRows(), 9);
    pressEditorButton(*editor, "Atlas", picker);
    expectPitch("Atlas restores scroll and tones", picker->inAtlas() && atlasY > 0 &&
                side.getViewPositionY() == atlasY && query.isSelected(5), true);
    auto* folk = menu->findChildWithID("Category:group:western-folk");
    expectPitch("long Atlas captions fit", folk->getHeight() > 58 && !side.isHorizontalScrollBarShown(), true);
    filter("Reset");
    search("jap");
    expectPitch("suggestions above name matches, typing keeps focus", categoryView(*editor, "Suggestions").isVisible() &&
                field->hasKeyboardFocus(false) && field->keyPressed(KeyPress(KeyPress::returnKey)), true);
    pressCategory(*editor, "group:japanese", true);
    expectPitch("suggestion consumes only text", query.tag == "group:japanese" && field->isEmpty() &&
                browser->getNumRows() == 18, true);
    MemoryBlock state;
    p.getStateInformation(state);
    auto xml = AudioProcessor::getXmlFromBinary(state.getData(), int(state.getSize()));
    auto* savedFilter = xml->getChildByName("PresetFilters");
    expectPitch("only the category survives a suggestion", savedFilter && savedFilter->getStringAttribute("text").isEmpty() &&
                savedFilter->getStringAttribute("tag") == "group:japanese", true);
    choose("koto");
    search("hirajoshi");
    const auto hira = *ScaleChoice::fromId(0x14214);
    const auto other = *ScaleChoice::fromId(0x21414);
    auto name = [&](ScaleChoice c) { return browser->getNameForRow(browser->rowFor(c)).replace("  ", " "); };
    expectPitch("two distinct Hirajoshi rows", browser->getNumRows() == 2 &&
                name(hira).startsWith(String::fromUTF8("Hirajōshi")) && name(hira).endsWith("1 4 2 1 4") &&
                name(other).endsWith("2 1 4 1 4"), true);

    auto inspect = [&](ScaleChoice choice, int dismiss) {
        const int row = browser->rowFor(choice);
        browser->scrollToEnsureRowIsOnscreen(row);
        auto* cell = browser->getComponentForRowNumber(row);
        expectPitch("info target exists on visible row", cell != nullptr, true);
        if (!cell) return;
        auto* button = cell->findChildWithID("ScaleInfo");
        const int selected = browser->getSelectedRow();
        const auto position = browser->getViewport()->getViewPosition();
        const auto menuPosition = side.getViewPosition();
        const auto saved = query;
        pressEditorButton(*editor, "ScaleInfo", cell);
        auto* contexts = dynamic_cast<Viewport*>(panel->findChildWithID("Contexts"));
        const auto text = contexts->getViewedComponent()->getDescription();
        expectPitch("overlay shields results and takes focus", panel->isVisible() && panel->hasKeyboardFocus(true) &&
                    editor->getComponentAt(2, 2) == panel &&
                    editor->getComponentAt(editor->getLocalPoint(button, button->getLocalBounds().getCentre())) != button, true);
        if (choice == hira) {
            expectPitch("selected branch, aliases and independent qualifiers", text.startsWith("Japanese") &&
                        text.contains("Hira-joshi") && text.contains("1/5") && text.contains("2/7"), true);
        } else {
            contexts->setViewPosition(0, 10000);
            expectPitch("all sixteen Major contexts scroll vertically", text.startsWith("Modern Western") &&
                        text.contains("Qingyue") && contexts->getViewPositionY() > 0 &&
                        !contexts->isHorizontalScrollBarShown() && position.y > 0 && menuPosition.y > 0, true);
        }
        if (dismiss == 0) pressEditorButton(*editor, "CloseScaleInfo", panel);
        else if (dismiss == 1) expectPitch("overlay consumes Escape", panel->keyPressed(KeyPress(KeyPress::escapeKey)), true);
        else panel->mouseDown({Desktop::getInstance().getMainMouseSource(), {2, 2}, ModifierKeys::leftButtonModifier,
                               1, 0, 0, 0, 0, panel, panel, {}, {}, {}, 1, false});
        expectPitch("info preserves selection, focus, query and both scroll positions", !panel->isVisible() &&
                    button->hasKeyboardFocus(false) && browser->getSelectedRow() == selected && query == saved &&
                    field->getText() == saved.text && browser->getViewport()->getViewPosition() == position &&
                    side.getViewPosition() == menuPosition, true);
    };
    inspect(hira, 0);
    inspect(hira, 1);
    filter("ClearSearch");
    expectPitch("clear text keeps category", query.tag == "koto" && field->isEmpty(), true);
    choose("group:theory");
    auto* slonimsky = menu->findChildWithID("Category:slonimsky");
    expectPitch("long navigation captions wrap without horizontal scroll", slonimsky->isVisible() &&
                slonimsky->getHeight() > 45 && !side.isHorizontalScrollBarShown() && !koto->isVisible(), true);
    choose("");
    side.setViewPosition(0, 92);
    inspect({7, 0, 1}, 2);
    choose("group:blues");
    filter("FilterTones");
    filter("Filter6");
    filter("Filter7");
    expectPitch("Blues six and seven, playing five", browser->getNumRows() == 12 && browser->getSelectedRow() == -1, true);
    search("absent name");
    auto* emptyAction = browser->findChildWithID("EmptyAction");
    expectPitch("zero results explain how to keep other filters", browser->getNumRows() == 0 &&
                browser->emptyHint.containsIgnoreCase("search") && emptyAction && emptyAction->isVisible(), true);
    pressEditorButton(*editor, "EmptyAction", browser);
    expectPitch("clear recovers Blues", browser->getNumRows(), 12);
    filter("Reset");
    expectPitch("browsing never applies a scale", browser->getNumRows() == 494 && writes.count == 0 &&
                writes.gestures.isEmpty() && editor->getDescription() == before, true);
    search("hirajoshi");
    expectPitch("global Hirajoshi lookup", browser->getNumRows() == 2 && browser->rowFor(other) >= 0 &&
                browser->rowFor(hira) >= 0, true);
    browser->selectRow(browser->rowFor(other));
    browser->keyPressed(KeyPress(KeyPress::returnKey));
    expectPitch("Enter applies catalogue intervals", editor->getDescription() == "Intervals: 2 1 4 1 4", true);
    browser->listBoxItemClicked(browser->rowFor(hira),
        {Desktop::getInstance().getMainMouseSource(), {}, ModifierKeys::leftButtonModifier,
         1, 0, 0, 0, 0, browser, browser, {}, {}, {}, 1, false});
    expectPitch("click applies the other Hirajoshi with the same root", editor->getDescription() == "Intervals: 1 4 2 1 4" &&
                roundToInt(p.getParameters()[5]->getValue() * 11) == 2, true);
    pressEditorButton(*editor, "Atlas", picker);
    const auto next = browser->adjacent(hira, 1);
    pressEditorButton(*editor, "Play");
    pressEditorButton(*editor, "PresetNext");
    expectPitch("hidden Atlas browser still drives Play", next && browser->getSelectedRow() == browser->rowFor(*next), true);
    for (auto* param : p.getParameters()) param->removeListener(&writes);
    p.releaseResources();
}

void testExploreFilters() {
    using namespace scale_remapper;
    const ScaleChoice six{6, 19, 4}, seven{7, 3, 6};
    MidiScaleRemapper p;
    p.prepareToPlay(48000, 64);
    set<AudioParameterInt>(p, "root", 2);
    set<AudioParameterInt>(p, "tonics", 5);
    set<AudioParameterFloat>(p, "mode", 0.0f);
    EditorWrites writes;
    std::unique_ptr<CustomEditor> editor(static_cast<CustomEditor*>(p.createEditor()));
    editor->setVisible(true);
    // The shipping catalogue plus two synthetic contexts that rank first, so the
    // fixture names of the six and seven-tone scales are exactly these.
    auto contexts = factoryClassifications();
    contexts.push_back({"style", "Blues", -2});
    contexts.push_back({"other", "Another", -1});
    auto naming = factoryNamings();
    naming.insert(naming.end(), {{six.id(), "style", "Blues", "test"}, {seven.id(), "style", "Blues", "test"},
                                 {0x32322, "style", "Blues Minor", "test"}, {six.id(), "other", "Six notes", "test"},
                                 {seven.id(), "other", "Seven notes", "test"}});
    const EditorScales library(contexts, naming);
    const int libraryRows = int(library.search({}).size());
    editor->setLibrary(library);
    auto* filters = editor->findChildWithID("PresetFilters");
    auto* browser = dynamic_cast<ScaleList*>(editor->findChildWithID("Browser"));
    auto* field = filters ? dynamic_cast<TextEditor*>(filters->findChildWithID("Search")) : nullptr;
    auto* controls = dynamic_cast<PresetFilters*>(filters);
    auto* picker = editor->findChildWithID("CategoryPicker");
    expectPitch("filter controls mounted", browser && field && controls && picker, true);
    if (!browser || !field || !controls || !picker) return;
    auto press = [&](const String& id) { pressEditorButton(*editor, id); };
    auto filter = [&](const String& id) { pressEditorButton(*editor, id, filters); };
    auto search = [&](const String& text) {
        // Dispatch synchronously rather than timing the platform message queue.
        field->setText(text, false);
        field->onTextChange();
    };
    for (auto* param : p.getParameters()) param->addListener(&writes);
    press("Explore");
    press("Details");
    pressEditorButton(*editor, "BrowseAll", picker);
    filter("FilterTones");
    for (auto size : {Point<int>{960, 790}, {460, 620}}) {
        editor->setSize(size.x, size.y);
        expectPitch("space below filters and a complete row", filters->getBottom() < browser->getY() &&
                    browser->getHeight() >= browser->getRowHeight(), true);
        // One grid: equal heights and gutters, flush with the list column.
        auto box = [&](const String& id) { return filters->findChildWithID(id)->getBounds(); };
        const auto search = box("Search"), tones = box("FilterTones"), reset = box("Reset"), manage = box("ManagePresets");
        expectPitch("filter row shares one grid", search.getY() == 6 && search.getHeight() == 32 &&
                    tones.getY() == 6 && reset.getY() == 6 && manage.getY() == 6 &&
                    tones.getHeight() == 32 && reset.getHeight() == 32 && manage.getHeight() == 32 &&
                    search.getX() == 0 && manage.getRight() == filters->getWidth() &&
                    tones.getX() - search.getRight() == 6 && reset.getX() - tones.getRight() == 6 &&
                    manage.getX() - reset.getRight() == 6, true);
        const auto all = box("AllTones"), twelve = box("Filter12");
        expectPitch("tone row shares the grid", all.getX() == 0 && twelve.getRight() == filters->getWidth() &&
                    all.getY() == 44 && all.getHeight() == 32 && twelve.getY() == 44 &&
                    twelve.getHeight() == 32 && box("Filter1").getX() - all.getRight() == 3, true);
        expectPitch("filters align with Modes and the catalogue", filters->getX() == picker->getX() &&
                    filters->getRight() == picker->getRight() &&
                    (size.x >= 780 || filters->getRight() == editor->findChildWithID("SwitchList")->getRight()), true);
        if (size.x < 780)
            expectPitch("Reset and manage span the Modes column", filters->getX() + reset.getX() ==
                        editor->findChildWithID("SwitchList")->getX(), true);
        const auto image = field->createComponentSnapshot(field->getLocalBounds());
        expectPitch("rounded search field", image.getPixelAt(0, 0).getAlpha() == 0 &&
                    image.getPixelAt(image.getWidth() / 2, 0) == (field->hasKeyboardFocus(true) ? selectedKey : recessedBorder), true);
        field->selectAll();
        expectPitch("Tab leaves search", !field->keyPressed(KeyPress(KeyPress::tabKey)), true);
    }
    filter("Filter12");
    PresetQuery twelveTones;
    twelveTones.toggleTones(12);
    expectPitch("twelve-tone result", browser->getNumRows() == int(library.search(twelveTones).size()) &&
                browser->getNumRows() < libraryRows && browser->getSelectedRow() == -1, true);
    filter("AllTones");
    expectPitch("search takes keyboard input", field->keyPressed(KeyPress('x', {}, 'x')) && field->getText() == "x", true);
    search("missing");
    expectPitch("empty text result", browser->getNumRows(), 0);
    filter("Reset");
    expectPitch("reset restores full list", field->isEmpty() && browser->getNumRows() == libraryRows, true);
    press("Details");
    pressCategory(*editor, "other");
    expectPitch("secondary system available by ID", controls->currentQuery().tag == "other" && browser->getNumRows() == 2 &&
                browser->getNameForRow(browser->rowFor(six)).startsWith("Six notes"), true);
    expectPitch("arrows use one row per scale", browser->adjacent(six, 1) == seven && browser->adjacent(seven, 1) == six, true);
    search("Blues");
    expectPitch("system and search use the same label", browser->getNumRows(), 0);
    search({});
    pressCategory(*editor, "style");
    filter("FilterTones");
    expectPitch("explicit tag only", browser->getNumRows(), 3);
    filter("Filter6");
    filter("Filter7");
    search("LuE");
    expectPitch("five playing, six and seven shown", browser->getNumRows() == 2 && browser->rowFor(six) >= 0 &&
                browser->rowFor(seven) >= 0 && browser->getSelectedRow() == -1, true);
    press("SwitchList");
    press("Play");
    press("Explore");
    press("SwitchList");
    expectPitch("restore tag, field and results", controls->currentQuery().tag == "style" && field->getText() == "LuE" &&
                browser->getNumRows() == 2, true);
    browser->selectRow(browser->rowFor(seven));
    expectPitch("search consumes Enter", field->keyPressed(KeyPress(KeyPress::returnKey)), true);
    expectPitch("filters and focus do not automate", writes.count == 0 && writes.gestures.isEmpty(), true);
    expect("hold D pentatonic second", process(p, {on(1, 50)}), {on(1, 52)});
    browser->selectRow(browser->rowFor(six));
    browser->keyPressed(KeyPress(KeyPress::returnKey));
    expectPitch("Enter applies six", editor->getDescription() == "Intervals: 3 2 1 1 3 2", true);
    expect("release held pitch before new second", process(p, {off(1, 50), on(2, 50)}), {off(1, 52), on(2, 53)});
    browser->listBoxItemClicked(browser->rowFor(seven),
        {Desktop::getInstance().getMainMouseSource(), {}, ModifierKeys::leftButtonModifier,
         1, 0, 0, 0, 0, browser, browser, {}, {}, {}, 1, false});
    expectPitch("click applies seven without changing query", editor->getDescription() == "Intervals: 2 1 2 1 3 1 2" &&
                browser->getNumRows() == 2 && browser->getSelectedRow() == browser->rowFor(seven), true);
    expect("retain root and held Note Off", process(p, {off(1, 50), on(2, 50), off(3, 50)}),
           {off(1, 53), on(2, 52), off(3, 52)});

    press("SwitchList");
    press("Play");
    expect("Play holds the current pitch", process(p, {on(1, 50)}), {on(1, 52)});
    press("PresetNext");
    expectPitch("Play advances from Modes through filtered Blues", browser->getSelectedRow() == browser->rowFor(six) &&
                !browser->isVisible() && editor->getWidth() == 460 && editor->getHeight() == 620, true);
    expect("Play keeps held note and tonic", process(p, {off(1, 50), on(2, 50), off(3, 50)}),
           {off(1, 52), on(2, 53), off(3, 53)});
    press("PresetPrev");
    expectPitch("Play wraps backwards", browser->getSelectedRow() == browser->rowFor(seven), true);
    editor->setSize(460, 84);
    press("PresetNext");
    press("PresetName");
    expectPitch("strip wraps within tag, text and tones", controls->currentQuery().tag == "style" && field->getText() == "LuE" &&
                browser->getNumRows() == 2 && browser->getSelectedRow() == browser->rowFor(six), true);
    expect("strip retains D root", process(p, {on(1, 50), off(2, 50)}), {on(1, 53), off(2, 53)});

    writes.count = 0;
    writes.gestures.clear();
    pressCategory(*editor, "");
    expectPitch("All tags keeps text and tones", browser->getNumRows() > 2 && browser->rowFor({5, 0, 2}) < 0, true);
    search("i");
    const auto rows = browser->getNumRows();
    browser->getViewport()->setViewPosition(0, 152);
    press("Settings");
    pressEditorButton(*editor, "Petals", editor->findChildWithID("Appearance"));
    pressEditorButton(*editor, "Done", editor->findChildWithID("Appearance"));
    editor->setSize(460, 204);
    press("PresetName");
    expectPitch("filtered list survives Settings and Keys", browser->isVisible() && field->getText() == "i" &&
                browser->getNumRows() == rows && browser->getViewport()->getViewPositionY() == 152, true);
    press("SwitchList");
    expectPitch("filters hidden in Modes", !filters->isVisible(), true);
    press("Play");
    editor->setSize(960, 790);
    press("Explore");
    press("SwitchList");
    expectPitch("views do not automate", writes.count == 0 && writes.gestures.isEmpty(), true);
    set<AudioParameterInt>(p, "tonics", 5);
    editor->timerCallback();
    expectPitch("filtered viewport survives views, resize and host tones", filters->isVisible() && field->getText() == "i" &&
                rows > 10 && browser->getNumRows() == rows && browser->rowFor({5, 0, 4}) < 0 &&
                browser->getViewport()->getViewPositionY() == 152 && browser->getSelectedRow() == -1, true);
    for (auto* param : p.getParameters()) param->removeListener(&writes);
    p.releaseResources();
}

Colour miniPixel(const Image& image, Point<float> centre, int size, int pitch, float radius = 16) {
    const auto p = centre.getPointOnCircumference(radius * size / 42.0f, MathConstants<float>::pi * pitch / 6);
    return image.getPixelAt(int(p.x), int(p.y));
}

void testMiniOrbits() {
    using namespace scale_remapper;
    // B crosses C. A two-note diameter must still show both endpoints.
    for (ScaleChoice choice : {ScaleChoice{1, 0, 0}, {2, 0, 0}, {5, 0, 0}, {7, 0, 1}, {12, 0, 0}}) {
        const auto keys = choice.keys(11);
        for (int size : {34, 42}) {
            for (auto style : {MiniStyle::fan, MiniStyle::star, MiniStyle::prism, MiniStyle::pulse,
                               MiniStyle::petals, MiniStyle::spectrum}) {
                Image image(Image::ARGB, size, size, true, SoftwareImageType());
                Graphics g(image);
                drawMiniOrbit(g, image.getBounds(), style, keys);
                const auto centre = image.getBounds().toFloat().getCentre();
                const auto colour = miniPixel(image, centre, size, 11, style == MiniStyle::pulse ? 12 : 16);
                expectPitch("mini tonic " + String(int(style)) + "/" + String(choice.tones),
                            colour == (style == MiniStyle::spectrum ? pitchColour(11) : accent), true);
                if (style == MiniStyle::prism && keys.size() == 2)
                    expectPitch("prism diameter", miniPixel(image, centre, size, keys.back()) == selectedKey, true);
                if (style == MiniStyle::petals && keys.size() > 1) {
                    const auto node = miniPixel(image, centre, size, keys.back());
                    expectPitch("violet Petals", node.getBlue() > node.getGreen() && node.getBlue() > node.getRed(), true);
                }
                if (style == MiniStyle::spectrum)
                    for (int key : keys)
                        expectPitch("wrapped spectrum", miniPixel(image, centre, size, key) == pitchColour(key), true);
            }
        }
    }
}

void testAppearance() {
    using namespace scale_remapper;
    MidiScaleRemapper p;
    p.prepareToPlay(48000, 64);
    std::unique_ptr<CustomEditor> editor(static_cast<CustomEditor*>(p.createEditor()));
    editor->setVisible(true);
    auto* panel = dynamic_cast<AppearanceView*>(editor->findChildWithID("Appearance"));
    auto* browser = dynamic_cast<ScaleList*>(editor->findChildWithID("Browser"));
    auto* modes = dynamic_cast<ScaleList*>(editor->findChildWithID("Modes"));
    auto* remapped = editor->findChildWithID("Remapped");
    expectPitch("appearance controls mounted", panel && browser && modes && remapped, true);
    if (!panel || !browser || !modes || !remapped) return;
    auto press = [&](const String& id) { pressEditorButton(*editor, id); };
    auto choose = [&](const String& id) { pressEditorButton(*editor, id, panel); };
    auto row = [](ScaleList& list, ScaleChoice choice) {
        Image image(Image::ARGB, 440, list.getRowHeight(), true, SoftwareImageType());
        Graphics g(image);
        list.paintListBoxItem(list.rowFor(choice), g, image.getWidth(), image.getHeight(), false);
        return image;
    };
    // Rows centre their miniature vertically.
    const float browserMid = browser->getRowHeight() / 2.0f;
    expectPitch("Fan on open", panel->style() == MiniStyle::fan && !panel->isVisible(), true);
    editor->setSize(510, 620);
    press("Settings");
    auto* spectrum = panel->findChildWithID("Spectrum");
    expectPitch("style previews mounted", spectrum && panel->isVisible(), true);
    if (!spectrum) return;
    const ScaleChoice pentatonic{5, 0, 0}, dorian{7, 0, 2};
    expectPitch("Fan starts in both lists", miniPixel(row(*browser, pentatonic), {33, browserMid}, 34, 0) == accent &&
                miniPixel(row(*modes, dorian), {33, 19}, 34, 0) == accent, true);
    choose("Spectrum");
    for (int root = 0; root < 12; ++root) {
        set<AudioParameterInt>(p, "root", root);
        editor->timerCallback();
        const auto keyboard = remapped->createComponentSnapshot(remapped->getLocalBounds());
        const auto tonic = keyboard.getPixelAt(keyboard.getWidth() / 28, keyboard.getHeight() / 7);
        const auto preview = spectrum->createComponentSnapshot(spectrum->getLocalBounds());
        expectPitch("live Spectrum matches Remapped " + String(root),
                    miniPixel(preview, {spectrum->getWidth() / 2.0f, 29}, 42, root) == tonic, true);
        const auto preset = row(*browser, pentatonic), mode = row(*modes, dorian);
        for (int key : pentatonic.keys(root))
            expectPitch("preset pitches", miniPixel(preset, {33, browserMid}, 34, key) == pitchColour(key), true);
        for (int key : dorian.keys(root))
            expectPitch("mode pitches", miniPixel(mode, {33, 19}, 34, key) == pitchColour(key), true);
    }
    choose("Done");
    expectOrbit(*editor, 11, {11, 1, 3, 4, 6, 8, 10});
    EditorWrites writes;
    for (auto* param : p.getParameters()) param->addListener(&writes);
    expect("hold B Major", process(p, {on(0, 50)}), {on(0, 61)});
    press("Colours");
    expectPitch("Colors leaves spectrum", miniPixel(row(*browser, pentatonic), {33, browserMid}, 34, 11) == pitchColour(11), true);
    press("Explore");
    press("SwitchList");
    const int selected = modes->getSelectedRow();
    press("Settings");
    const auto* power = editor->findChildWithID("transformEnabled");
    expectPitch("settings shields underlying controls", power &&
                editor->getComponentAt(power->getBounds().getCentre()) == panel, true);
    editor->setSize(960, 790);
    for (auto label : {"Fan", "Star", "Prism", "Pulse", "Spectrum", "Petals"}) {
        choose(label);
        auto* button = dynamic_cast<Button*>(panel->findChildWithID(label));
        expectPitch("selected " + String(label), button && button->getToggleState(), true);
    }
    expectPitch("Escape closes Settings", panel->keyPressed(KeyPress(KeyPress::escapeKey)), true);
    expectPitch("back to Modes", !panel->isVisible() && modes->isVisible() && !browser->isVisible() &&
                modes->getSelectedRow() == selected && panel->style() == MiniStyle::petals, true);
    expectPitch("Petals in both lists", miniPixel(row(*browser, pentatonic), {33, browserMid}, 34, 11) == accent &&
                miniPixel(row(*modes, dorian), {33, 19}, 34, 11) == accent, true);
    expectOrbit(*editor, 11, {11, 1, 3, 4, 6, 8, 10});
    expectPitch("appearance is editor-only", writes.count == 0 && writes.gestures.isEmpty(), true);
    expect("unchanged B Major", process(p, {off(0, 50), on(1, 50), off(2, 50)}), {off(0, 61), on(1, 61), off(2, 61)});
    for (auto* param : p.getParameters()) param->removeListener(&writes);
    p.releaseResources();
}

void testCompact() {
    using namespace scale_remapper;
    MidiScaleRemapper p;
    p.prepareToPlay(48000, 64);
    std::unique_ptr<CustomEditor> editor(static_cast<CustomEditor*>(p.createEditor()));
    editor->setVisible(true);
    auto child = [&](const String& id) { return editor->findChildWithID(id); };
    auto press = [&](const String& id) { pressEditorButton(*editor, id); };
    auto* panel = dynamic_cast<AppearanceView*>(child("Appearance"));
    auto* browser = dynamic_cast<ScaleList*>(child("Browser"));
    auto* filters = child("PresetFilters");
    auto* field = filters ? dynamic_cast<TextEditor*>(filters->findChildWithID("Search")) : nullptr;
    auto* original = child("Original");
    auto* remapped = child("Remapped");
    if (!panel || !browser || !field || !original || !remapped) {
        expectPitch("compact views mounted", false, true);
        return;
    }
    auto search = [&](const String& text) {
        field->setText(text, false);
        field->onTextChange();
    };
    auto selected = [&](ScaleChoice c) { return browser->getSelectedRow() >= 0 && browser->getSelectedRow() == browser->rowFor(c); };
    EditorWrites writes;
    for (auto* param : p.getParameters()) param->addListener(&writes);
    editor->setSize(960, 790);
    // Fixed fixture for exact wrap, pitches and host gestures: two Dorians, one
    // Egyptian and a few unrelated names. Synthetic, not the shipping catalogue.
    const auto fixture = EditorScales({{"fixture", "Fixture", 1}},
                                      {{ScaleChoice{5, 8, 4}.id(), "fixture", "Dorian", "test"},
                                       {ScaleChoice{7, 0, 2}.id(), "fixture", "Dorian", "test"},
                                       {ScaleChoice{5, 0, 1}.id(), "fixture", "Egyptian", "test"},
                                       {ScaleChoice{7, 0, 1}.id(), "fixture", "Major", "test"},
                                       {ScaleChoice{6, 0, 0}.id(), "fixture", "Whole Tone", "test"}});
    const int fixtureRows = int(fixture.search({}).size());
    editor->setLibrary(fixture);
    press("Explore");
    search("Dorian");
    const ScaleChoice five{5, 8, 4}, seven{7, 0, 2};
    expectPitch("two Dorians, neither playing", browser->getNumRows() == 2 && browser->getSelectedRow() == -1, true);
    browser->selectRow(browser->rowFor(five)); // Focus must not anchor navigation.
    press("SwitchList");
    editor->setSize(460, 84);
    press("MiniSettings");
    pressEditorButton(*editor, "Star", panel);
    pressEditorButton(*editor, "Done", panel);
    editor->getConstrainer()->setMaximumSize(530, 204);
    press("PresetName");
    expectPitch("host clamp leaves shortcuts", editor->getHeight() == 204 && child("Expand")->isVisible() &&
                child("PresetName")->isVisible() && !browser->isVisible(), true);
    editor->getConstrainer()->setMaximumSize(1440, 1200);
    press("PresetName");
    expectPitch("name restores preset search, not Modes", editor->getWidth() == 960 && editor->getHeight() == 790 &&
                browser->isVisible() && field->getText() == "Dorian" && panel->style() == MiniStyle::star, true);
    editor->setSize(460, 204);
    press("ShowRemapped");
    expectPitch("one Remapped keyboard", remapped->isVisible() && !original->isVisible(), true);
    pressKey(*editor, *remapped, 1.0f, 0.2f);
    editor->setSize(460, 320);
    expectPitch("two keyboards, selected first", original->isVisible() && remapped->getBottom() < original->getY(), true);
    press("ShowOriginal");
    expectPitch("reorder keyboards", original->getBottom() < remapped->getY(), true);
    editor->setSize(1200, 84);
    press("Expand");
    expectPitch("expand restores Play", editor->getWidth() == 960 && editor->getHeight() == 790 &&
                child("Orbit")->isVisible() && !browser->isVisible() && !child("Modes")->isVisible(), true);
    editor->setSize(460, 84);
    expectPitch("compact transitions do not automate", writes.count == 0 && writes.gestures.isEmpty(), true);
    press("PresetNext");
    expectPitch("absent to first, single choice", selected(five) &&
                writes.gestures == "begin1 value1 end1 begin2 value2 end2 begin3 value3 end3 ", true);
    press("PresetPrev");
    expectPitch("first wraps to last", selected(seven), true);
    expect("seven-tone Dorian", process(p, {on(1, 52), off(2, 52)}), {on(1, 51), off(2, 51)});
    press("PresetNext");
    expectPitch("last wraps to first", selected(five), true);
    editor->setSize(460, 204);
    pressKey(*editor, *original, 1.0f, 0.2f);
    expectPitch("compact black key edits Original", browser->getSelectedRow(), -1);
    press("PresetPrev");
    expectPitch("absent to last", selected(seven), true);
    press("ShiftNext");
    expectPitch("compact Shift changes tonic", roundToInt(p.getParameters()[5]->getValue() * 11), 2);
    press("ShiftPrev");
    press("transformEnabled");
    expect("compact bypass", process(p, {on(1, 52), off(2, 52)}), {on(1, 52), off(2, 52)});
    press("transformEnabled");
    press("PresetName");
    search("Egyptian");
    expectPitch("one Play result", browser->getNumRows(), 1);
    press("Play");
    press("PresetPrev");
    writes.count = 0;
    writes.gestures.clear();
    press("PresetNext");
    expectPitch("one row stays selected without extra gesture", browser->getSelectedRow() == 0 &&
                writes.count == 0 && writes.gestures.isEmpty(), true);
    press("Explore");
    search("no matching presets");
    press("Play");
    expectPitch("empty Play arrows disabled", !child("PresetPrev")->isEnabled() && !child("PresetNext")->isEnabled(), true);
    editor->setSize(460, 84);
    writes.count = 0;
    writes.gestures.clear();
    expectPitch("no arrows on empty search", !child("PresetPrev")->isEnabled() && !child("PresetNext")->isEnabled(), true);
    press("PresetName");
    const ScaleChoice egyptian{5, 0, 1};
    search({});
    expectPitch("one match was Egyptian", selected(egyptian), true);
    editor->setSize(460, 84);
    expectPitch("all presets restored", child("PresetPrev")->isEnabled() && child("PresetNext")->isEnabled() &&
                browser->getNumRows() == fixtureRows && writes.count == 0 && writes.gestures.isEmpty(), true);
    const auto next = browser->adjacent(egyptian, 1);
    press("PresetNext");
    expectPitch("unfiltered next", next && selected(*next), true);
    for (auto* param : p.getParameters()) param->removeListener(&writes);
    p.releaseResources();
}

void testPresetReveal() {
    using namespace scale_remapper;
    MidiScaleRemapper p;
    p.prepareToPlay(48000, 64);
    std::unique_ptr<CustomEditor> editor(static_cast<CustomEditor*>(p.createEditor()));
    editor->setVisible(true);
    editor->setSize(460, 620);
    auto press = [&](const String& id) { pressEditorButton(*editor, id); };
    press("Explore");
    press("Details");
    auto* browser = dynamic_cast<ScaleList*>(editor->findChildWithID("Browser"));
    auto* filters = editor->findChildWithID("PresetFilters");
    auto* field = filters ? dynamic_cast<TextEditor*>(filters->findChildWithID("Search")) : nullptr;
    expectPitch("preset reveal controls mounted", browser && field, true);
    if (!browser || !field) return;
    pressEditorButton(*editor, "BrowseAll", editor->findChildWithID("CategoryPicker"));
    auto& list = *browser;
    auto& view = *list.getViewport();
    const ScaleChoice major{7, 0, 1}, dorian{7, 0, 2};
    const int height = list.getRowHeight();
    auto top = [&] { return view.getViewPositionY(); };
    auto start = [&](ScaleChoice c) { return list.rowFor(c) * height; };
    auto bottom = [&](ScaleChoice c) { return start(c) + height - view.getMaximumVisibleHeight(); };
    auto host = [&](ScaleChoice c) {
        // The host parameter snaps to 0.01, so compare the resolved row, not the float.
        p.getParameters()[3]->setValueNotifyingHost(c.rawMode());
        editor->timerCallback();
        expectPitch("host mode resolves in current filter", list.getSelectedRow(), list.rowFor(c));
    };
    view.setViewPosition(0, 0);
    auto* focus = Component::getCurrentlyFocusedComponent();
    press("ModeNext");
    expectPitch("reveal below", list.getSelectedRow() == list.rowFor(dorian) && top() == bottom(dorian), true);
    expectPitch("reveal keeps focus", Component::getCurrentlyFocusedComponent() == focus, true);
    view.setViewPosition(0, start(major) + 4 * height);
    host(major);
    expectPitch("reveal above on automation", top(), start(major));
    view.setViewPosition(0, bottom(dorian) - 3);
    host(dorian);
    expectPitch("partly clipped at bottom", top(), bottom(dorian));
    view.setViewPosition(0, start(major) + 3);
    host(major);
    expectPitch("partly clipped at top", top(), start(major));
    view.setViewPosition(0, start(dorian) - 10);
    const int before = top();
    press("ModeNext");
    expectPitch("visible row stays put", top(), before);
    view.setViewPosition(0, 76);
    editor->timerCallback();
    press("RootNext");
    press("Colours");
    expectPitch("manual scroll survives refresh", top(), 76);
    press("Play");
    press("PresetNext");
    press("Explore");
    expectPitch("hidden Play selection does not scroll", top(), 76);
    field->setText("do", false);
    field->onTextChange();
    pressEditorButton(*editor, "FilterTones", filters);
    pressEditorButton(*editor, "Filter7", filters);
    view.setViewPosition(0, 0);
    expectPitch("Dorian below filtered viewport", bottom(dorian) > 0, true);
    list.returnKeyPressed(list.rowFor(dorian));
    expectPitch("filtered reveal by choice", list.getSelectedRow() == list.rowFor(dorian) &&
                top() == bottom(dorian) && field->getText() == "do", true);
    const auto filtered = top();
    host(major);
    expectPitch("filtered out preserves position", list.getSelectedRow() == -1 && top() == filtered, true);
    p.releaseResources();
}

void testRowNames() {
    using namespace scale_remapper;
    ScaleList modes("Modes", true);
    modes.display({{{7, 0, 1}, "Unknown"}, {{7, 0, 2}, "Unknown example"}}, {7, 0, 1});
    for (bool selected : {false, true}) {
        for (int row : {0, 1}) {
            Image image(Image::ARGB, 440, modes.getRowHeight(), true, SoftwareImageType());
            Graphics g(image);
            modes.paintListBoxItem(row, g, image.getWidth(), image.getHeight(), selected);
            const auto expected = row == 0 ? textColour : (selected ? accent : foreground);
            bool found = false;
            for (int x = 84; x < 155; ++x)
                for (int y = 6; y < 32; ++y)
                    if (image.getPixelAt(x, y) == expected) found = true;
            expectPitch("only Unknown uses secondary ink", found, true);
        }
    }
}

void testOriginalEdges() {
    using namespace scale_remapper;
    ScaleKeyboard keys(true);
    int hit = -1;
    keys.onKey = [&](int key) { hit = key; };
    for (auto size : {Point<int>{460, 204}, {550, 750}, {960, 790}}) {
        const EditorLayout layout({0, 0, size.x, size.y}, false, false);
        keys.setBounds(layout.original);
        const float w = keys.getWidth() / 14.0f;
        const float h = keys.getHeight() * 0.58f;
        for (auto scale : {ScaleChoice{7, 0, 1}, ScaleChoice{12, 0, 0}}) {
            keys.display(scale.keys(11), true, true);
            const auto image = keys.createComponentSnapshot(keys.getLocalBounds());
            for (float seam : {2.0f, 9.0f}) {
                // D# and E are the same shade; the cap must retain a dark edge.
                const int x = int((seam + 0.32f) * w);
                const int y = int(h * 0.2f);
                expectPitch("selected D# and E", image.getPixelAt(x - 4, y) == selectedKey &&
                            image.getPixelAt(x + 4, y) == selectedKey, true);
                auto dark = [&](int px, int py) { return image.getPixelAt(px, py).getBrightness() < 0.65f; };
                expectPitch("cap outline", dark(x - 1, y) && dark(int((seam + 0.19f) * w), int(h) - 1), true);
                for (float offset : {-0.5f, 0.5f}) {
                    const Point<float> pos{(seam + 0.32f) * w + offset, h * 0.2f};
                    keys.mouseDown({Desktop::getInstance().getMainMouseSource(), pos, ModifierKeys::leftButtonModifier,
                                    1, 0, 0, 0, 0, &keys, &keys, {}, pos, {}, 1, false});
                    expectPitch("edge does not change hit area", hit, offset < 0 ? 3 : 4);
                }
            }
        }
    }
}

// Mini Orbit style and keyboards mode persist in appearance.json, never in the real profile.
void testAppearancePersistence() {
    using namespace scale_remapper;
    ProfileFile::useFreshTestProfile();
    const auto file = ProfileFile::path("appearance.json");
    MidiScaleRemapper p;
    p.prepareToPlay(48000, 64);
    auto open = [&] {
        std::unique_ptr<CustomEditor> editor(static_cast<CustomEditor*>(p.createEditor()));
        editor->setVisible(true);
        return editor;
    };
    auto appearanceOf = [](CustomEditor& editor) {
        return dynamic_cast<AppearanceView*>(editor.findChildWithID("Appearance"));
    };
    auto choose = [&](CustomEditor& editor, const String& id) {
        pressEditorButton(editor, "Settings");
        pressEditorButton(editor, id, appearanceOf(editor));
        pressEditorButton(editor, "Done", appearanceOf(editor));
    };

    {
        auto editor = open();
        auto* view = appearanceOf(*editor);
        expectPitch("a fresh profile starts with Fan and Both", view->style() == MiniStyle::fan &&
                    view->keyboards() == AppearanceView::Keyboards::both && !file.existsAsFile(), true);
        choose(*editor, "Petals");
        choose(*editor, "SingleKeyboard");
        expectPitch("choices are written to the test profile", file.existsAsFile() &&
                    file.getParentDirectory().getFullPathName().contains("sr-test-profile"), true);
    }
    {
        auto editor = open();
        auto* view = appearanceOf(*editor);
        expectPitch("a new editor restores the style and keyboards", view->style() == MiniStyle::petals &&
                    view->keyboards() == AppearanceView::Keyboards::single, true);
        expectPitch("restored keyboards reach the layout", !editor->findChildWithID("Remapped")->isVisible() ||
                    !editor->findChildWithID("Original")->isVisible(), true);
        // Another window changes one value; the other key is kept.
        AppearancePreferences other;
        expectPitch("another window saves a style", other.setMiniStyle("spectrum"), true);
        expectPitch("the other value is kept", AppearancePreferences().keyboards() == "single", true);
    }
    {
        auto editor = open();
        expectPitch("the newest style is restored", appearanceOf(*editor)->style() == MiniStyle::spectrum, true);
    }
    // Unknown, wrongly typed and corrupt content falls back to Fan and Both, and does not crash.
    for (const char* text : {"{\"miniStyle\":\"nonsense\",\"keyboards\":\"nope\"}", "{\"miniStyle\":7,\"keyboards\":[1]}",
                             "not json at all", "[]", "", "{\"miniStyle\":\"star\",\"future\":{\"a\":1}}"}) {
        expectPitch("seed " + String(text), file.replaceWithText(text), true);
        auto editor = open();
        auto* view = appearanceOf(*editor);
        const bool star = String(text).contains("star");
        expectPitch("corrupt or foreign file: " + String(text).substring(0, 20),
                    view->style() == (star ? MiniStyle::star : MiniStyle::fan) &&
                    view->keyboards() == AppearanceView::Keyboards::both, true);
    }
    // Saving keeps unrelated keys written by a newer version.
    expectPitch("seed future key", file.replaceWithText("{\"miniStyle\":\"star\",\"future\":{\"a\":1}}"), true);
    expectPitch("save beside a future key", AppearancePreferences().setKeyboards("hidden"), true);
    expectPitch("future key survives", JSON::parse(file).getProperty("future", {}).getProperty("a", 0) == var(1) &&
                AppearancePreferences().miniStyle() == "star", true);
    // One write carries both values and keeps the unrelated key.
    expectPitch("both values in one write", AppearancePreferences().set("prism", "single"), true);
    expectPitch("both values are saved beside the future key", JSON::parse(file).getProperty("miniStyle", {}) == var("prism") &&
                JSON::parse(file).getProperty("keyboards", {}) == var("single") &&
                JSON::parse(file).getProperty("future", {}).getProperty("a", 0) == var(1), true);
    // A read-only destination must not break the window.
    file.deleteFile();
    file.createDirectory();  // A directory in place of the file: every write fails.
    {
        auto editor = open();
        choose(*editor, "Prism");
        expectPitch("a failed save still changes the open window", appearanceOf(*editor)->style() == MiniStyle::prism, true);
    }
    file.deleteRecursively();
    p.releaseResources();
}

// window size, Colors, Explore and the first keyboard belong to the instance.
void testEditorViewState() {
    using namespace scale_remapper;
    ProfileFile::useFreshTestProfile();
    MidiScaleRemapper p;
    p.prepareToPlay(48000, 64);
    auto open = [&](MidiScaleRemapper& processor) {
        std::unique_ptr<CustomEditor> editor(static_cast<CustomEditor*>(processor.createEditor()));
        editor->setVisible(true);
        return editor;
    };
    {
        auto editor = open(p);
        expectPitch("a new instance opens at 550x750", editor->getWidth() == 550 && editor->getHeight() == 750, true);
        editor->setSize(640, 700);
        pressEditorButton(*editor, "Colours");
        pressEditorButton(*editor, "Explore");
        editor->setSize(460, 204);
        pressEditorButton(*editor, "ShowRemapped");
        editor->setSize(960, 790);
    }
    {
        auto editor = open(p);
        expectPitch("the window reopens at its size", editor->getWidth() == 960 && editor->getHeight() == 790, true);
        auto* colours = dynamic_cast<Button*>(editor->findChildWithID("Colours"));
        expectPitch("Colors stays Off", colours && !colours->getToggleState(), true);
        auto* explore = dynamic_cast<Button*>(editor->findChildWithID("Explore"));
        expectPitch("Explore stays open", explore && explore->getToggleState(), true);
        editor->setSize(460, 204);
        auto* output = dynamic_cast<Button*>(editor->findChildWithID("ShowRemapped"));
        expectPitch("the mapped keyboard stays first", output && output->getToggleState(), true);
        editor->setSize(460, 84);  // A Strip; the full size is remembered separately.
    }
    MemoryBlock saved;
    p.getStateInformation(saved);
    {
        auto editor = open(p);
        expectPitch("a Strip stays a Strip", editor->getWidth() == 460 && editor->getHeight() == 84, true);
        pressEditorButton(*editor, "Expand");
        expectPitch("expanding returns to the last full size", editor->getWidth() == 960 && editor->getHeight() == 790, true);
    }
    // A project saved and loaded into another instance.
    MidiScaleRemapper q;
    q.prepareToPlay(48000, 64);
    q.setStateInformation(saved.getData(), static_cast<int>(saved.getSize()));
    {
        auto editor = open(q);
        auto* colours = dynamic_cast<Button*>(editor->findChildWithID("Colours"));
        expectPitch("a loaded project restores the Strip", editor->getWidth() == 460 && editor->getHeight() == 84, true);
        expectPitch("a loaded project restores Colors Off", colours && !colours->getToggleState(), true);
    }
    // A project without the node (older versions): the previous defaults.
    {
        std::unique_ptr<XmlElement> xml(AudioProcessor::getXmlFromBinary(saved.getData(), static_cast<int>(saved.getSize())));
        const auto name = EditorViewState::stateType().toString();
        if (auto* node = xml->getChildByName(name)) xml->removeChildElement(node, true);
        MemoryBlock old;
        AudioProcessor::copyXmlToBinary(*xml, old);
        MidiScaleRemapper r;
        r.setStateInformation(old.getData(), static_cast<int>(old.getSize()));
        auto editor = open(r);
        auto* colours = dynamic_cast<Button*>(editor->findChildWithID("Colours"));
        expectPitch("an old project opens as before", editor->getWidth() == 550 && editor->getHeight() == 750 &&
                    colours && colours->getToggleState(), true);
    }
    // Hostile values are clamped, never trusted.
    for (const auto& [w, h, fw, fh] : {std::tuple{-5, 99999, 1, 1}, {0, 0, 0, 0}, {100000, 50, 2000, 700}, {500, 90, 500, 100}}) {
        ValueTree node(EditorViewState::stateType());
        node.setProperty("version", 1, nullptr);
        node.setProperty("width", w, nullptr);
        node.setProperty("height", h, nullptr);
        node.setProperty("fullWidth", fw, nullptr);
        node.setProperty("fullHeight", fh, nullptr);
        const auto values = EditorViewState::fromState(node);
        const bool sane = values.width >= 460 && values.width <= 1440 && values.height >= 84 && values.height <= 1200 &&
                          values.fullWidth >= 460 && values.fullWidth <= 1440 &&
                          values.fullHeight >= EditorLayout::fullHeight && values.fullHeight <= 1200;
        expectPitch("clamped " + String(w) + "x" + String(h) + " / " + String(fw) + "x" + String(fh), sane, true);
    }
    ValueTree garbage(EditorViewState::stateType());
    garbage.setProperty("version", 1, nullptr);
    garbage.setProperty("width", "wide", nullptr);
    garbage.setProperty("colours", "maybe", nullptr);
    expectPitch("text values fall back", EditorViewState::fromState(garbage).width == 550, true);
    expectPitch("an unknown version is ignored", EditorViewState::fromState(ValueTree("EditorView")) == EditorViewState::Values{}, true);
    // Looking at a window must not touch host parameters.
    {
        EditorWrites writes;
        for (auto* param : p.getParameters()) param->addListener(&writes);
        auto editor = open(p);
        editor->setSize(500, 640);
        pressEditorButton(*editor, "Colours");
        expectPitch("window changes never write parameters", writes.count == 0 && writes.gestures.isEmpty(), true);
        for (auto* param : p.getParameters()) param->removeListener(&writes);
    }
    p.releaseResources();
}

// every instance in the process talks to the same device owner, and an instance
// keeps the device for as long as it exists, with or without a window.
void testSharedLumiOwner() {
    using namespace scale_remapper::lumi;
    SharedResourcePointer<SharedDevice> shared;
    expectPitch("nothing attached yet", shared->hub().instances() == 0, true);
    {
        MidiScaleRemapper p, q;
        {
            std::unique_ptr<CustomEditor> first(static_cast<CustomEditor*>(p.createEditor()));
            expectPitch("an instance attaches when its editor first needs the device", shared->hub().instances() == 1, true);
            expectPitch("opening the window makes its instance active", shared->hub().active() == p.lumiMediator().clientId(), true);
            std::unique_ptr<CustomEditor> second(static_cast<CustomEditor*>(q.createEditor()));
            expectPitch("two instances share one owner", shared->hub().instances() == 2 &&
                        shared->hub().active() == q.lumiMediator().clientId(), true);
            p.syncLumi();
            q.syncLumi();
            expectPitch("an unchanged scale does not steal the device", shared->hub().active() == q.lumiMediator().clientId(), true);
            // Automation in the first instance, with its window open or not, makes it active.
            set<AudioParameterInt>(p, "tonics", 5);
            p.syncLumi();
            expectPitch("a scale change in one instance makes it active", shared->hub().active() == p.lumiMediator().clientId(), true);
            second.reset();
            expectPitch("closing a window keeps the instance on the device", shared->hub().instances() == 2, true);
        }
        expectPitch("closing every window keeps both instances on the device", shared->hub().instances() == 2, true);
        set<AudioParameterInt>(q, "tonics", 9);
        p.syncLumi();
        q.syncLumi();
        expectPitch("a closed instance still takes over on a scale change", shared->hub().active() == q.lumiMediator().clientId(), true);
    }
    expectPitch("destroying the instances releases the device", shared->hub().instances() == 0 &&
                shared->hub().active() == nullptr, true);
}

void testKeyboardOptions() {
    using namespace scale_remapper;
    MidiScaleRemapper p;
    p.prepareToPlay(48000, 64);
    std::unique_ptr<CustomEditor> editor(static_cast<CustomEditor*>(p.createEditor()));
    editor->setVisible(true);
    auto child = [&](const String& id) { return editor->findChildWithID(id); };
    auto press = [&](const String& id) { pressEditorButton(*editor, id); };
    auto choose = [&](const String& id) {
        press("Settings");
        pressEditorButton(*editor, id, child("Appearance"));
        pressEditorButton(*editor, "Done", child("Appearance"));
    };
    EditorWrites writes;
    for (auto* param : p.getParameters()) param->addListener(&writes);
    auto* original = child("Original");
    auto* remapped = child("Remapped");
    const auto start = editor->getDescription();
    expect("hold through view changes", process(p, {on(0, 50)}), {on(0, 50)});
    for (auto size : {Point<int>{460, 620}, {550, 750}, {960, 790}}) {
        editor->setSize(size.x, size.y);
        const int diameter = child("Orbit")->getWidth();
        press("Explore");
        if (!child("Browser")->isVisible()) pressEditorButton(*editor, "BrowseAll", child("CategoryPicker"));
        const int rows = child("Browser")->getHeight();
        choose("SingleKeyboard");
        expectPitch("single keyboard frees list space", child("Browser")->getHeight() > rows &&
                    original->isVisible() && !remapped->isVisible() && !child("Colours")->isVisible(), true);
        press("ShowRemapped");
        press("Play");
        expectPitch("single Remapped in Play", !original->isVisible() && remapped->isVisible() &&
                    child("Colours")->isVisible() && !child("Colours")->getBounds().intersects(child("ShiftPrev")->getBounds()), true);
        pressKey(*editor, *remapped, 1.5f, 0.8f);
        expect("single keyboard shares held note", process(p, {}), {});
        releaseKey(*remapped);
        expect("release preserves external note", process(p, {}), {});
        press("Colours");
        for (bool mapped : {true, false}) {
            press(mapped ? "ShowRemapped" : "ShowOriginal");
            if (!mapped) press("Explore");
            for (int h : {620, 619, 500, 320, 319, 180, 179, 180, 319, 320, 619, 620}) {
                editor->setSize(size.x, h);
                const bool keys = h >= 180;
                expectPitch("single keyboard across resize at " + String(h) + (mapped ? " Remapped" : " Original"),
                            original->isVisible() == (keys && !mapped) && remapped->isVisible() == (keys && mapped) &&
                            child("ShowOriginal")->isVisible() == keys && child("ShowRemapped")->isVisible() == keys &&
                            child("ShiftNext")->isVisible() == keys, true);
            }
        }
        editor->setSize(size.x, size.y);
        press("Play");
        choose("HideKeyboards");
        expectPitch("no keyboards, more Orbit", !original->isVisible() && !remapped->isVisible() &&
                    !child("ShowOriginal")->isVisible() && child("Orbit")->getWidth() > diameter, true);
        for (int h : {84, 204, 320}) {
            editor->setSize(460, h);
            press("MiniSettings");
            pressEditorButton(*editor, "Done", child("Appearance"));
            expectPitch("compact independent of full keyboards", original->isVisible() == (h >= 180) &&
                        remapped->isVisible() == (h >= 320), true);
        }
        press("PresetName");
        expectPitch("hidden retained with Shift", !original->isVisible() && !remapped->isVisible() &&
                    child("ShiftNext")->isVisible() && child("Browser")->getHeight() > rows, true);
        choose("BothKeyboards");
        expectPitch("restore both", original->isVisible() && remapped->isVisible() &&
                    child("Browser")->getHeight() == rows, true);
        press("Play");
    }
    expectPitch("keyboard preferences never automate", writes.count == 0 && writes.gestures.isEmpty(), true);
    expect("keyboard preferences preserve pitch", process(p, {off(1, 50)}), {off(1, 50)});
    for (auto* param : p.getParameters()) param->removeListener(&writes);
    choose("HideKeyboards");
    press("ShiftNext");
    expectPitch("Shift active with no keyboards", editor->getDescription() != start, true);
    press("ShiftPrev");
    choose("SingleKeyboard");
    const auto major = editor->getDescription();
    for (float x : {1.0f, 1.5f}) {
        pressKey(*editor, *original, x, 0.2f);
        expectPitch("single Original edits", editor->getDescription() != major, true);
        pressKey(*editor, *original, x + 7, 0.2f);
        expectPitch("other octave reverses edit", editor->getDescription() == major, true);
    }
    p.releaseResources();
}

void testRemappedClicks() {
    MidiScaleRemapper p;
    p.prepareToPlay(48000, 64);
    std::unique_ptr<CustomEditor> editor(static_cast<CustomEditor*>(p.createEditor()));
    editor->setVisible(true);
    auto press = [&](const String& id) { pressEditorButton(*editor, id); };
    auto& keys = *editor->findChildWithID("Remapped");
    EditorWrites writes;
    for (auto* param : p.getParameters()) param->addListener(&writes);
    pressKey(*editor, keys, 1.0f, 0.2f);
    releaseKey(keys);
    expect("black cap does not play white underneath", process(p, {}), {});
    pressKey(*editor, keys, 7.5f, 0.8f);
    expect("second octave in full Play", process(p, {}), {on(0, 60, 1, 100)});
    releaseKey(keys);
    expect("release outside keyboard", process(p, {}), {off(0, 60)});
    press("Explore");
    pressKey(*editor, keys, 0.5f, 0.8f);
    expect("Explore preview", process(p, {}), {on(0, 48, 1, 100)});
    editor->setSize(460, 84);
    expect("Strip ends preview", process(p, {}), {off(0, 48)});
    editor->setSize(460, 204);
    press("ShowRemapped");
    pressKey(*editor, keys, 1.5f, 0.8f);
    expect("Keys preview", process(p, {}), {on(0, 50, 1, 100)});
    press("ShowOriginal");
    expect("switch ends preview", process(p, {}), {off(0, 50)});
    press("ShowRemapped");
    pressKey(*editor, keys, 2.5f, 0.8f);
    expect("before editor close", process(p, {}), {on(0, 52, 1, 100)});
    editor.reset();
    expect("editor close ends preview", process(p, {}), {off(0, 52)});
    expectPitch("preview never writes automation", writes.count == 0 && writes.gestures.isEmpty(), true);
    for (auto* param : p.getParameters()) param->removeListener(&writes);
    p.releaseResources();
}

// The saved state without the remembered window (size, Colors), which a window legitimately changes.
String stateWithoutWindow(const MemoryBlock& block) {
    std::unique_ptr<XmlElement> xml(AudioProcessor::getXmlFromBinary(block.getData(), static_cast<int>(block.getSize())));
    if (xml == nullptr) return {};
    if (auto* node = xml->getChildByName(scale_remapper::EditorViewState::stateType().toString())) xml->removeChildElement(node, true);
    return xml->toString();
}

void testLumiSettingsView() {
    MidiScaleRemapper p;
    EditorWrites writes;
    for (auto* param : p.getParameters()) param->addListener(&writes);
    MemoryBlock before, after;
    p.getStateInformation(before);
    auto check = [&](bool first) {
        std::unique_ptr<CustomEditor> editor(static_cast<CustomEditor*>(p.createEditor()));
        editor->setVisible(true);
        auto* panel = editor->findChildWithID("Appearance");
        auto press = [&](const String& id) { pressEditorButton(*editor, id, panel); };
        auto* show = dynamic_cast<Button*>(panel->findChildWithID("ShowLumiControls"));
        auto* load = dynamic_cast<Button*>(panel->findChildWithID("LoadLumiProgram"));
        auto* automatic = dynamic_cast<Button*>(panel->findChildWithID("AutoLoadLumi"));
        auto* status = dynamic_cast<Label*>(panel->findChildWithID("LumiStatus"));
        for (const int h : {84, 204, 499, 500, 620, 750}) {
            editor->setSize(460, h);
            pressEditorButton(*editor, h < 620 ? "MiniSettings" : "Settings");
            press("LumiSettings");
            expectPitch("LUMI fits Settings height " + String(h), show->isVisible() &&
                        panel->getLocalBounds().contains(show->getBounds()) &&
                        panel->getLocalBounds().contains(load->getBounds()) &&
                        panel->getLocalBounds().contains(status->getBounds()), true);
            expectPitch("no device disables manual loading", !load->isEnabled() && status->getText() == "No LUMI connected", true);
            expectPitch("LUMI preferences restored", show->getToggleState() == first &&
                        automatic->getToggleState() != first, true);
            expectPitch("no disconnected quick access", !editor->findChildWithID("LumiControls")->isVisible(), true);
            press("AppearanceSettings");
            press("LumiSettings");
            press("Done");
            expectPitch("LUMI Settings closes", !panel->isVisible(), true);
        }
        pressEditorButton(*editor, "Settings");
        press("LumiSettings");
        press("ShowLumiControls");
        press("AutoLoadLumi");
        expectPitch("LUMI switches are independent of connection", show->getToggleState() != first &&
                    automatic->getToggleState() == first && !load->isEnabled(), true);
        press("Done");
    };
    check(true);
    check(false);
    p.getStateInformation(after);
    expectPitch("LUMI Settings leave host state unchanged", stateWithoutWindow(before) == stateWithoutWindow(after) && writes.count == 0 && writes.gestures.isEmpty(), true);
    for (auto* param : p.getParameters()) param->removeListener(&writes);
}

void testPresetFilterPersistence() {
    using namespace scale_remapper;
    MidiScaleRemapper first, second;
    auto open = [](MidiScaleRemapper& processor) {
        auto editor = std::unique_ptr<CustomEditor>(static_cast<CustomEditor*>(processor.createEditor()));
        editor->setVisible(true);
        pressEditorButton(*editor, "Explore");
        return editor;
    };
    auto filters = [](CustomEditor& editor) { return editor.findChildWithID("PresetFilters"); };
    auto search = [&](CustomEditor& editor) -> TextEditor& {
        return *dynamic_cast<TextEditor*>(filters(editor)->findChildWithID("Search"));
    };
    auto tag = [&](CustomEditor& editor) {
        return dynamic_cast<PresetFilters*>(filters(editor))->currentQuery().tag;
    };
    auto rows = [](CustomEditor& editor) {
        return dynamic_cast<ScaleList*>(editor.findChildWithID("Browser"))->getNumRows();
    };
    auto click = [&](CustomEditor& editor, const String& id) { pressEditorButton(editor, id, filters(editor)); };
    auto a = open(first), b = open(second);
    click(*a, "FilterTones");
    click(*a, "Filter6");
    // Save before JUCE dispatches delayed text notifications.
    pressCategory(*a, "group:blues");
    search(*a).insertTextAtCaret("Blues");
    pressCategory(*b, "group:western");
    pressCategory(*b, "diatonic");
    search(*b).insertTextAtCaret("Dorian");
    MemoryBlock stateA, stateB;
    first.getStateInformation(stateA);
    second.getStateInformation(stateB);
    expectPitch("independent live filter results", rows(*a) == 2 && rows(*b) == 1 &&
                tag(*a) == "group:blues" && tag(*b) == "diatonic", true);
    a.reset();
    a = open(first);
    expectPitch("filter survives editor destruction", search(*a).getText() == "Blues" && rows(*a) == 2, true);
    click(*a, "Reset");
    expectPitch("reset is isolated", tag(*a).isEmpty() && rows(*a) == 494 && rows(*b) == 1, true);
    MemoryBlock reset;
    first.getStateInformation(reset);
    first.setStateInformation(stateA.getData(), int(stateA.getSize()));
    a->timerCallback();
    expectPitch("restore refreshes an already open editor", search(*a).getText() == "Blues" && rows(*a) == 2, true);

    MidiScaleRemapper restoredA, restoredB;
    restoredA.prepareToPlay(48000, 64);
    restoredA.setStateInformation(stateA.getData(), int(stateA.getSize()));
    restoredB.setStateInformation(stateB.getData(), int(stateB.getSize()));
    expect("filters do not apply a scale without an editor", process(restoredA, {on(0, 52), off(1, 52)}),
           {on(0, 52), off(1, 52)});
    auto rb = open(restoredB), ra = open(restoredA);
    expectPitch("instances restore in opposite editor order", search(*ra).getText() == "Blues" && rows(*ra) == 2 &&
                search(*rb).getText() == "Dorian" && rows(*rb) == 1, true);
    auto restoreXml = [&](const XmlElement& xml) {
        MemoryBlock state;
        AudioProcessor::copyXmlToBinary(xml, state);
        restoredA.setStateInformation(state.getData(), int(state.getSize()));
        ra->timerCallback();
    };
    auto xml = AudioProcessor::getXmlFromBinary(stateA.getData(), int(stateA.getSize()));
    auto* node = xml->getChildByName("PresetFilters");
    expectPitch("filter state is an optional child", node != nullptr, true);
    if (node == nullptr) return;
    node->setAttribute("tag", "rock");
    restoreXml(*xml);
    expectPitch("unknown tag falls back without losing text or tones", tag(*ra).isEmpty() &&
                search(*ra).getText() == "Blues" && rows(*ra) == 6, true);
    node->setAttribute("tones", "invalid");
    restoreXml(*xml);
    expectPitch("invalid tones fall back to All", rows(*ra) == 31, true);
    node->setAttribute("version", 999);
    restoreXml(*xml);
    expectPitch("unknown filter version is ignored", rows(*ra) == 494 && search(*ra).isEmpty(), true);
    xml->removeChildElement(node, true);
    restoreXml(*xml);
    expectPitch("old state has no filters", rows(*ra) == 494 && tag(*ra).isEmpty(), true);
    restoredA.setStateInformation(reset.getData(), int(reset.getSize()));
    ra->timerCallback();
    expectPitch("reset persists after restore", search(*ra).isEmpty() && rows(*ra) == 494, true);
}

// Delete and Rename of a personal preset from the Manage presets panel.
void testPresetManagement() {
    using namespace scale_remapper;
    ProfileFile::useFreshTestProfile();
    PresetLibrary library;
    PresetLibrary::MergeReport added;
    library.add({"Mine A", {1, 1, 1, 1, 1, 1, 1, 5}}, added);
    library.add({"Mine B", {3, 3, 3, 3}}, added);
    MidiScaleRemapper p;
    p.prepareToPlay(48000, 64);
    std::unique_ptr<CustomEditor> editor(static_cast<CustomEditor*>(p.createEditor()));
    std::unique_ptr<CustomEditor> second(static_cast<CustomEditor*>(p.createEditor()));
    for (auto* e : {editor.get(), second.get()}) e->setVisible(true);
    pressEditorButton(*editor, "Explore");
    pressEditorButton(*editor, "ManagePresets", editor->findChildWithID("PresetFilters"));
    auto* panel = editor->findChildWithID("PresetActions");
    auto* mine = dynamic_cast<ComboBox*>(panel->findChildWithID("UserPresetList"));
    auto* rename = dynamic_cast<Button*>(panel->findChildWithID("RenamePreset"));
    auto* remove = dynamic_cast<Button*>(panel->findChildWithID("DeletePreset"));
    auto* name = dynamic_cast<TextEditor*>(panel->findChildWithID("PresetSaveName"));
    auto* report = dynamic_cast<TextEditor*>(panel->findChildWithID("PresetReport"));
    if (!mine || !rename || !remove || !name || !report) { expectPitch("management controls", false, true); return; }
    EditorWrites writes;
    for (auto* param : p.getParameters()) param->addListener(&writes);
    expectPitch("only personal presets are listed", mine->getNumItems() == 2, true);
    expectPitch("nothing selected: actions disabled", !rename->isEnabled() && !remove->isEnabled(), true);
    mine->setSelectedId(2, sendNotificationSync);
    expectPitch("selected: actions enabled", rename->isEnabled() && remove->isEnabled(), true);

    name->setText("Mine A", false);
    pressEditorButton(*editor, "RenamePreset", panel);
    expectPitch("rename conflict is explained", report->getText().contains("already exists"), true);
    name->setText("Renamed", false);
    pressEditorButton(*editor, "RenamePreset", panel);
    PresetLibrary::Presets stored;
    library.read(stored);
    expectPitch("rename reaches the file and the list", report->getText() == "Renamed" && stored.size() == 2 &&
                stored[1].name == "Renamed" && mine->getItemText(1) == "Renamed", true);

    pressEditorButton(*editor, "DeletePreset", panel);
    library.read(stored);
    expectPitch("first press only asks to confirm", stored.size() == 2 && remove->getButtonText() == "Confirm delete" &&
                report->getText().contains("cannot be undone"), true);
    mine->setSelectedId(1, sendNotificationSync);
    expectPitch("changing the selection cancels the confirmation", remove->getButtonText() == "Delete", true);
    pressEditorButton(*editor, "DeletePreset", panel);
    pressEditorButton(*editor, "DeletePreset", panel);
    library.read(stored);
    expectPitch("confirmed delete", stored.size() == 1 && stored[0].name == "Renamed" && mine->getNumItems() == 1, true);
    expectPitch("report says Deleted", report->getText() == "Deleted", true);

    // The other open window sees the change without being restarted.
    second->timerCallback();
    pressEditorButton(*second, "Explore");
    expectPitch("other window follows", second->findChildWithID("Browser") != nullptr, true);

    // Deleting a preset that another window removed first is reported, and the list refreshes.
    expectPitch("remove behind the UI", library.remove(stored[0]).wasOk(), true);
    mine->setSelectedId(1, sendNotificationSync);
    pressEditorButton(*editor, "DeletePreset", panel);
    pressEditorButton(*editor, "DeletePreset", panel);
    expectPitch("stale delete is reported", report->getText().contains("no longer exists") && mine->getNumItems() == 0, true);
    expectPitch("rename and delete never touch the sounding scale", writes.count == 0 && writes.gestures.isEmpty(), true);
    for (auto* param : p.getParameters()) param->removeListener(&writes);
    p.releaseResources();
}

void testPresetActions() {
    using namespace scale_remapper;
    MidiScaleRemapper p;
    p.prepareToPlay(48000, 64);
    set<AudioParameterInt>(p, "root", 2);
    auto create = [&] {
        auto editor = std::unique_ptr<CustomEditor>(static_cast<CustomEditor*>(p.createEditor()));
        editor->setVisible(true);
        pressEditorButton(*editor, "Explore");
        return editor;
    };
    auto editor = create();
    pressKey(*editor, *editor->findChildWithID("Original"), 2.5f, 0.8f);
    const auto captured = editor->getDescription();
    auto open = [&] {
        pressEditorButton(*editor, "ManagePresets", editor->findChildWithID("PresetFilters"));
        return editor->findChildWithID("PresetActions");
    };
    auto* panel = open();
    for (const auto* action : {"Import", "Export"}) {
        auto* button = panel ? dynamic_cast<Button*>(panel->findChildWithID(String(action) + "Presets")) : nullptr;
        const auto expected = String(action) + String::charToString(0x2026);
        expectPitch(String(action) + " button uses a Unicode ellipsis", button && button->getButtonText() == expected, true);
    }
    auto* name = dynamic_cast<TextEditor*>(panel->findChildWithID("PresetSaveName"));
    auto* report = dynamic_cast<TextEditor*>(panel->findChildWithID("PresetReport"));
    if (!name || !report) { expectPitch("preset operation fields", false, true); return; }
    EditorWrites writes;
    for (auto* param : p.getParameters()) param->addListener(&writes);
    name->setText("My saved test scale", false);
    pressEditorButton(*editor, "SavePreset", panel);
    expectPitch("saved current intervals", report->getText().contains("Added: 1"), true);
    TemporaryFile json(".json"), legacy(".txt"), clean(".json");
    editor->completePresetFileForTest(json.getFile(), true);
    PresetLibrary::MergeReport imported;
    expectPitch("UI export transfers to clean profile", PresetLibrary(clean.getFile()).importFrom(json.getFile(), imported).wasOk() && imported.added == 1, true);
    const auto previousReport = report->getText();
    editor->completePresetFileForTest({}, false);
    expectPitch("file cancellation leaves report unchanged", previousReport == report->getText(), true);
    expectPitch("write legacy migration fixture", legacy.getFile().replaceWithText("2 3 Bad\n12 A unique octave preset\n12 My saved test scale\n"), true);
    editor->completePresetFileForTest(legacy.getFile(), false);
    expectPitch("legacy UI reports invalid line and name conflict", report->getText().contains("Line 1:") &&
                report->getText().contains("Conflicts: 1") && report->getText().contains("Added: 1"), true);
    expectPitch("save, export and import never automate", writes.count == 0 && writes.gestures.isEmpty(), true);
    pressEditorButton(*editor, "ClosePresetActions", panel);
    editor.reset();
    set<AudioParameterFloat>(p, "mode", 1.0f);
    editor = create();
    auto* filters = editor->findChildWithID("PresetFilters");
    auto* search = dynamic_cast<TextEditor*>(filters->findChildWithID("Search"));
    auto* list = dynamic_cast<ScaleList*>(editor->findChildWithID("Browser"));
    search->setText("My saved test scale", false);
    search->onTextChange();
    expectPitch("find saved name after reopening", list->getNumRows(), 1);
    list->selectRow(0);
    list->keyPressed(KeyPress(KeyPress::returnKey));
    AudioParameterInt* root = nullptr;
    for (auto* param : p.getParameters()) {
        auto* candidate = dynamic_cast<AudioParameterInt*>(param);
        if (candidate && candidate->getParameterID() == "root") root = candidate;
    }
    expectPitch("apply restores saved shape", editor->getDescription() == captured, true);
    expectPitch("apply preserves tonic", root && root->getParameterID() == "root" && root->get() == 2, true);
    for (auto* param : p.getParameters()) param->removeListener(&writes);
    panel = open();
    pressEditorButton(*editor, "ImportPresets", panel);
    editor.reset(); // Destroy the chooser while its callback is still pending.
    MessageManager::getInstance()->runDispatchLoopUntil(10);
    p.releaseResources();
}

void testEditorSync() {
    MidiScaleRemapper p;
    p.prepareToPlay(48000, 64);
    const auto saved = legacyState();
    p.setStateInformation(saved.getData(), static_cast<int>(saved.getSize()));
    EditorWrites writes;
    for (auto* parameter : p.getParameters()) parameter->addListener(&writes);
    const auto open = [&] {
        auto editor = std::unique_ptr<CustomEditor>(static_cast<CustomEditor*>(p.createEditor()));
        editor->setVisible(true);
        return editor;
    };
    auto editor = open();
    expectPitch("open reads restored snapshot before another tick", editor->getDescription() == "Intervals: 3 1 3 3 2" && writes.count == 0, true);
    expectOrbit(*editor, 0, {0, 3, 4, 7, 10});
    for (const int root : {3, 7, 2}) set<AudioParameterInt>(p, "root", root);
    for (const int step : {1, 2, 4}) set<AudioParameterInt>(p, "interval0", step);
    const auto previous = editor->getDescription();
    expectPitch("host batch awaits editor tick", previous == "Intervals: 3 1 3 3 2", true);
    const auto writesBeforeTick = writes.count;
    const auto effectivePitch = process(p, {on(1, 50), off(2, 50)});
    editor->timerCallback();
    expectPitch("one tick displays final interval write", editor->getDescription() == "Intervals: 4 1 3 3 1", true);
    expectOrbit(*editor, 2, {1, 2, 6, 7, 10});
    expect("editor refresh preserves final MIDI", process(p, {on(1, 50), off(2, 50)}), effectivePitch);
    const auto finalDescription = editor->getDescription();
    editor.reset();
    editor = open();
    expectPitch("reopen needs no extra host event", editor->getDescription() == finalDescription &&
                writes.count == writesBeforeTick, true);
    for (auto* parameter : p.getParameters()) parameter->removeListener(&writes);
    editor.reset();
    p.releaseResources();
}

void testEditorNavigation() {
    ScopedJuceInitialiser_GUI gui;
    testEditorSync();
    testLumiSettingsView();
    testRemappedClicks();
    testOriginalEdges();
    testRowNames();
    testPresetReveal();
    testKeyboardOptions();
    testAppearancePersistence();
    testEditorViewState();
    testSharedLumiOwner();
    testMiniOrbits();
    testAppearance();
    testCompact();
    testCatalogBrowser(460);
    testCatalogBrowser(550);
    testExploreFilters();
    MidiScaleRemapper p;
    p.prepareToPlay(48000, 64);
    MemoryBlock defaults;
    p.getStateInformation(defaults);
    for (int pass = 0; pass < 2; ++pass) {
        if (pass == 1) {
            const auto saved = legacyState();
            p.setStateInformation(saved.getData(), static_cast<int>(saved.getSize()));
        }
        EditorWrites writes;
        for (auto* param : p.getParameters()) param->addListener(&writes);
        std::unique_ptr<CustomEditor> editor(static_cast<CustomEditor*>(p.createEditor()));
        editor->setVisible(true);
        editor->timerCallback();
        expectPitch("open and poll do not write", writes.count, 0);
        testEditorLayout(*editor, writes);
        auto* browser = dynamic_cast<scale_remapper::ScaleList*>(editor->findChildWithID("Browser"));
        auto* modes = dynamic_cast<scale_remapper::ScaleList*>(editor->findChildWithID("Modes"));
        expectPitch("editor controls mounted", browser && modes && editor->findChildWithID("Original")
                        && editor->findChildWithID("Remapped"), true);
        expectPitch("initial scale browser", browser ? browser->getNumRows() : -1, 494);
        if (pass == 0) expectPitch("initial major mode", modes ? modes->getSelectedRow() : -1, 1);
        const int first = pass == 0 ? 50 : 51;
        expect("opening preserves scale", process(p, {on(1, 50), off(2, 50)}), {on(1, first), off(2, first)});

        if (pass == 0) {
            testEditorCommands(p, *editor, writes);
        } else if (browser && modes) {
            expectPitch("manual steps displayed", editor->getDescription() == "Intervals: 3 1 3 3 2", true);
            expectPitch("manual mode not stored mode", modes->getSelectedRow(), 4);
            expectPitch("manual name unknown", browser->getSelectedRow(), -1);
            expectOrbit(*editor, 0, {0, 3, 4, 7, 10});
            pressEditorButton(*editor, "Explore");
            pressEditorButton(*editor, "SwitchList");
            expectPitch("unknown mode still shown", modes->isVisible() && modes->getNumRows() == 5 &&
                        modes->getNameForRow(4).replace("  ", " ") == "Unknown, intervals 3 1 3 3 2", true);
            pressEditorButton(*editor, "SwitchList");
            expectPitch("viewing legacy modes does not write", writes.count, 0);
            browser->returnKeyPressed(browser->rowFor({5, 0, 0})); // Already stored index=0, mode=0.
            pressEditorButton(*editor, "Play");
            expectPitch("reselect stored navigation", editor->getDescription() == "Intervals: 2 2 3 2 3", true);
            expect("explicit selection plays", process(p, {on(1, 50), off(2, 50)}), {on(1, 50), off(2, 50)});
            set<AudioParameterInt>(p, "interval0", 12);
            editor->timerCallback();
            expectPitch("early octave closure displayed", editor->getDescription() == "Intervals: 12", true);
            expectOrbit(*editor, 0, {0});
            pressEditorButton(*editor, "TonesPrev");
            expectOrbit(*editor, 0, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11});
            pressEditorButton(*editor, "TonesNext");
            pressEditorButton(*editor, "TonesNext");
            expectPitch("navigate from effective tones", editor->getDescription() == "Intervals: 6 6", true);
        }
        const auto beforeEdit = pass == 0 ? defaults : legacyState();
        p.setStateInformation(beforeEdit.getData(), static_cast<int>(beforeEdit.getSize()));
        writes.count = 0;
        writes.gestures.clear();
        set<AudioParameterInt>(p, "interval0", 1);
        editor->timerCallback();
        set<AudioParameterInt>(p, "root", 2);
        editor->timerCallback();
        for (auto* param : p.getParameters()) param->removeListener(&writes);
        expectPitch("manual and root only, no editor echo", writes.count, 2);
        expectPitch("no host gestures on refresh", writes.gestures == "value5 ", true);
        expect("manual step survives root", process(p, {on(1, 50), off(2, 50)}), {on(1, 51), off(2, 51)});
        p.setStateInformation(defaults.getData(), static_cast<int>(defaults.getSize()));
        testScaleState(p, editor.get());
        editor.reset();
        testScaleState(p);
    }
    p.releaseResources();
}

void testUpperBound() {
    const Array<int> major{2, 2, 1, 2, 2, 2, 1};
    const auto notes = scale_remapper::makeNoteMap(48, 11, major);
    expectPitch("117 + 11", notes[117], std::nullopt);
    expectPitch("127 + 11", notes[127], std::nullopt);
    expectPitch("anchor 120 + 11", scale_remapper::makeNoteMap(120, 11, major)[120], std::nullopt);
    expectPitch("anchor 120 + 7", scale_remapper::makeNoteMap(120, 7, major)[120], 127);

    MidiScaleRemapper p;
    resetMajor(p);
    for (const int octave : {0, 4, 10}) {
        set<AudioParameterInt>(p, "baseOctave", octave);
        set<AudioParameterInt>(p, "root", 11);
        for (const int key : {117, 120, 127}) {
            expect("above range: octave " + String(octave) + ", key " + String(key),
                   process(p, {on(1, key), off(7, key)}), {});
        }
        expect("valid key below upper limit", process(p, {on(2, 115), off(5, 115)}), {on(2, 126), off(5, 126)});
        set<AudioParameterInt>(p, "root", 7);
        expect("valid MIDI 127", process(p, {on(2, 120), off(5, 120)}), {on(2, 127), off(5, 127)});
    }
}

void testKeyboard() {
    MidiScaleRemapper p;
    resetMajor(p);
    for (int note = 0; note < 128; ++note) {
        const Events pair{on(0, note, 3, 99), off(63, note, 3, 45)};
        expect("C major, note " + String(note), process(p, pair), MidiMessage::isMidiNoteBlack(note) ? Events{} : pair);
    }
}

// Sparse reference tables, independent of the interval-walking algorithm.
// Every key not listed here must produce neither a mapped pitch nor any MIDI events.
void checkScale(int root, const Array<int>& steps, const std::map<int, int>& playable) {
    MidiScaleRemapper p;
    resetMajor(p);
    set<AudioParameterInt>(p, "root", root);
    set<AudioParameterInt>(p, "tonics", steps.size());
    for (int i = 0; i < steps.size(); ++i) set<AudioParameterInt>(p, "interval" + String(i), steps[i]);

    const auto notes = scale_remapper::makeNoteMap(48, root, steps);
    for (int key = 0; key < 128; ++key) {
        const String name = String(steps.size()) + " tones, key " + String(key);
        const auto found = playable.find(key);
        std::optional<int> pitch;
        Events expected;
        if (found != playable.end()) {
            pitch = found->second;
            expected = {on(11, *pitch), off(23, *pitch)};
        }
        expectPitch(name, notes[key], pitch);
        expect(name, process(p, {on(11, key), off(23, key)}), expected);
    }
}

void testSparseScales() {
    // Key 41 maps to MIDI zero; key 40 is below the playable range.
    checkScale(0, {12}, {{41, 0}, {43, 12}, {45, 24}, {47, 36}, {48, 48}, {50, 60},
                         {52, 72}, {53, 84}, {55, 96}, {57, 108}, {59, 120}});
    // Key 33 is playable only after applying root: -7 + 8 = 1.
    checkScale(8, {5, 7}, {{33, 1}, {35, 8}, {36, 13}, {38, 20}, {40, 25}, {41, 32}, {43, 37},
                           {45, 44}, {47, 49}, {48, 56}, {50, 61}, {52, 68}, {53, 73}, {55, 80},
                           {57, 85}, {59, 92}, {60, 97}, {62, 104}, {64, 109}, {65, 116}, {67, 121}});
}

void testMixedBlock() {
    MidiScaleRemapper p;
    resetMajor(p);
    set<AudioParameterInt>(p, "root", 2);
    const Event cc{5, MidiMessage::controllerEvent(4, 7, 100)};
    const Event bend{11, MidiMessage::pitchWheel(2, 8000)};
    const Event pressure{11, MidiMessage::channelPressureChange(3, 50)};
    const Event sysex{37, MidiMessage::createSysExMessage("\x01\x02\x03", 3)};
    const Events controls{cc, bend, pressure, sysex};
    expect("non-note events", process(p, controls), controls);

    // Both channels hold the same key. Equal offsets must preserve insertion order.
    const Events input{on(1, 60), cc, on(5, 60, 16, 127), bend, pressure, on(20, 61), sysex,
                       on(42, 60, 16, 0), off(53, 61), off(63, 60, 1, 27)};
    const Events expected{on(1, 62), cc, on(5, 62, 16, 127), bend, pressure, sysex,
                          off(42, 62, 16), off(63, 62, 1, 27)};
    expect("mixed block", process(p, input), expected);
}

Event pressure(int offset, int note, int channel = 1) {
    return {offset, MidiMessage::aftertouchChange(channel, note, 83)};
}

void testHeldNotes() {
    MidiScaleRemapper p;
    resetMajor(p);
    set<AudioParameterInt>(p, "root", 2);
    expect("root=2", process(p, {on(11, 60), pressure(17, 60)}), {on(11, 62), pressure(17, 62)});
    set<AudioParameterInt>(p, "root", 0);
    expect("second channel", process(p, {on(5, 60, 16), pressure(17, 60)}), {on(5, 60, 16), pressure(17, 62)});
    set<AudioParameterInt>(p, "tonics", 1);
    expect("release after root and scale change", process(p, {pressure(4, 60, 16), off(7, 60, 1, 39), on(9, 60, 16, 0)}),
           {pressure(4, 60, 16), off(7, 62, 1, 39), off(9, 60, 16)});
    expect("pressure at MIDI 0", process(p, {on(0, 41), pressure(1, 41), off(3, 41)}),
           {on(0, 0), pressure(1, 0), off(3, 0)});
    expect("out of range", process(p, {on(0, 40), on(1, 127), pressure(2, 40), pressure(3, 127)}), {});
    resetMajor(p);
    expect("muted keys stay muted until next press", process(p, {pressure(0, 127), off(1, 127), off(3, 40)}), {});
}

void testBypass(bool hostBypass) {
    MidiScaleRemapper p;
    resetMajor(p);
    set<AudioParameterInt>(p, "root", 2);
    expect("start remapped and muted", process(p, {on(0, 60), on(1, 63)}), {on(0, 62)});
    if (!hostBypass) set<AudioParameterBool>(p, "transformEnabled", false);
    expect("enter bypass", process(p, {pressure(1, 60), off(2, 60), off(3, 63), on(4, 61)}, hostBypass),
           {pressure(1, 62), off(2, 62), on(4, 61)});
    if (!hostBypass) set<AudioParameterBool>(p, "transformEnabled", true);
    expect("leave bypass", process(p, {pressure(9, 61), off(17, 61)}), {pressure(9, 61), off(17, 61)});
}

void testRetrigger() {
    MidiScaleRemapper p;
    resetMajor(p);
    expect("repeat with lost release", process(p, {on(0, 60), on(7, 60, 1, 91), off(9, 60)}),
           {on(0, 60), off(7, 60), on(7, 60, 1, 91), off(9, 60)});
    set<AudioParameterInt>(p, "root", 2);
    expect("initial note", process(p, {on(11, 60)}), {on(11, 62)});
    set<AudioParameterInt>(p, "root", 3);
    expect("repeat after root change", process(p, {on(3, 60), off(5, 60), off(6, 60), pressure(7, 60)}),
           {off(3, 62), on(3, 63), off(5, 63)});
    resetMajor(p);
    expect("top key", process(p, {on(0, 127)}), {on(0, 127)});
    set<AudioParameterInt>(p, "root", 11);
    expect("repeat outside range", process(p, {on(5, 127), off(6, 127)}), {off(5, 127)});
}

void testSharedPitch() {
    MidiScaleRemapper p;
    resetMajor(p);
    for (int first : {60, 62}) {
        set<AudioParameterInt>(p, "root", 2);
        expect("first owner", process(p, {on(0, 60)}), {on(0, 62)});
        set<AudioParameterInt>(p, "root", 0);
        expect("share output", process(p, {on(1, 62), off(2, first)}), {});
        const int last = first == 60 ? 62 : 60;
        expect("last owner", process(p, {pressure(3, last), off(5, last, 1, 19)}),
               {pressure(3, 62), off(5, 62, 1, 19)});
    }
}

void testPanicAndStop() {
    MidiScaleRemapper p;
    resetMajor(p);
    set<AudioParameterInt>(p, "root", 2);
    for (auto panic : {MidiMessage::allNotesOff(1), MidiMessage::allSoundOff(1)}) {
        expect("channel panic", process(p, {on(1, 60), on(2, 60, 2), {8, panic}, off(9, 60), off(10, 60, 2)}),
               {on(1, 62), on(2, 62, 2), {8, panic}, off(10, 62, 2)});
    }
    const Event stop{15, MidiMessage::midiStop()};
    expect("MIDI stop", process(p, {on(0, 60), on(1, 62, 2), stop, off(16, 60)}),
           {on(0, 62), on(1, 64, 2), off(15, 62), off(15, 64, 2), stop});
    expect("before reset", process(p, {on(4, 60)}), {on(4, 62)});
    p.reset();
    expect("reset before new input", process(p, {on(0, 60), off(1, 60)}), {off(0, 62), on(0, 62), off(1, 62)});

    expect("before bypass", process(p, {on(0, 60)}), {on(0, 62)});
    expect("share pitch in bypass", process(p, {on(1, 62), pressure(3, 60)}, true), {pressure(3, 62)});
    p.releaseResources();
    p.prepareToPlay(48000, 64);
    expect("restart releases shared pitch once", process(p, {off(0, 60), pressure(1, 62), off(2, 62)}, true),
           {off(0, 62)});
    expect("restart clears owners", process(p, {on(0, 60), off(1, 60)}), {on(0, 62), off(1, 62)});
}

#if SR_COUNT_ALLOCATIONS
// Initialising thread_local inside a malloc hook can itself allocate on macOS.
const auto measuredThread = std::this_thread::get_id();
int allocations = 0;

void testProcessingCost() {
    // Count only the calling thread, excluding fixture construction and comparisons.
    const std::vector<uint8> payload(16384, 0x42);
    const int baseline = allocations;
    const auto sysex = MidiMessage::createSysExMessage(payload.data(), static_cast<int>(payload.size()));
    expectPitch("allocator probe sees JUCE SysEx storage", allocations > baseline, true);
    MidiBuffer probe;
    const int beforeGrowth = allocations;
    probe.ensureSize(8192);
    expectPitch("allocator probe sees JUCE buffer growth", allocations > beforeGrowth, true);

    MidiScaleRemapper p;
    p.prepareToPlay(48000, 128);
    AudioBuffer<float> audio(2, 128);
    auto* mode = p.getParameters()[3];
    auto run = [&](const String& name, bool automate, bool withSysEx, int blocks, int expectedBuilds) {
        const int initialBuilds = p.mapBuilds;
        int renderAllocations = 0, parameterAllocations = 0;
        bool correct = true;
        for (int i = 0; i < blocks; ++i) {
            // Give each block a fresh host buffer, sometimes much smaller than its predecessor.
            MidiBuffer midi;
            const bool longMessage = withSysEx && i % 2 == 0;
            for (int key : {48, 52, 55}) midi.addEvent(on(0, key).message, 0);
            if (longMessage) midi.addEvent(sysex, 36);
            for (int key : {48, 52, 55}) midi.addEvent(off(127, key).message, 127);

            const bool locrian = automate && i % 2 == 0;
            const int beforeParameters = allocations;
            if (automate) mode->setValueNotifyingHost(locrian ? 0.0f : 0.17f);
            const int beforeRender = allocations;
            p.processBlock(audio, midi);
            renderAllocations += allocations - beforeRender;
            parameterAllocations += beforeRender - beforeParameters;

            const int third = locrian ? 51 : 52, fifth = locrian ? 54 : 55;
            Events expected{on(0, 48), on(0, third), on(0, fifth)};
            if (longMessage) expected.push_back({36, sysex});
            for (int key : {48, third, fifth}) expected.push_back(off(127, key));
            Events actual;
            for (auto e : midi) actual.push_back({e.samplePosition, e.getMessage()});
            correct &= actual == expected;
        }
        const int builds = p.mapBuilds - initialBuilds;
        std::printf("%s: blocks=%d builds=%d render_allocs=%d parameter_allocs=%d\n",
                    name.toRawUTF8(), blocks, builds, renderAllocations, parameterAllocations);
        expectPitch(name + " MIDI", correct, true);
        expectPitch(name + " builds", builds, expectedBuilds);
        expectPitch(name + " render allocations", renderAllocations, 0);
        // The host delivers parameter changes on the audio thread, so the listener runs there too.
        expectPitch(name + " parameter allocations", parameterAllocations, 0);
    };
    run("first chord", false, false, 1, 1);
    run("steady chord", false, false, 128, 0);
    run("mode automation", true, false, 128, 128);
    run("alternating 16 KiB SysEx", false, true, 128, 0);
    // tonics, index and mode changed through the host path inside the measured window.
    {
        auto parameter = [&](const char* id) {
            for (auto* candidate : p.getParameters())
                if (auto* withId = dynamic_cast<AudioProcessorParameterWithID*>(candidate))
                    if (withId->paramID == id) return static_cast<RangedAudioParameter*>(withId);
            return static_cast<RangedAudioParameter*>(nullptr);
        };
        auto* tonics = parameter("tonics");
        auto* index = parameter("index");
        auto* navMode = parameter("mode");
        if (!tonics || !index || !navMode) { expectPitch("navigation parameters exist", false, true); return; }
        struct Selection { int tones; float index, mode; };
        const Selection selections[] = {{5, 0.0f, 0.0f}, {7, 0.0f, 0.17f}, {7, 0.0f, 0.5f}, {12, 0.0f, 0.0f}, {6, 0.5f, 0.0f}, {7, 0.0f, 0.0f}};
        int navigationRender = 0, navigationParameters = 0, events = 0;
        bool sounded = true;
        for (int i = 0; i < 192; ++i) {
            const auto& next = selections[i % std::size(selections)];
            MidiBuffer midi;
            midi.ensureSize(1024);
            for (int key : {48, 52, 55}) midi.addEvent(on(0, key).message, 0);
            for (int key : {48, 52, 55}) midi.addEvent(off(127, key).message, 127);
            const int beforeParameters = allocations;
            tonics->setValueNotifyingHost(tonics->convertTo0to1(static_cast<float>(next.tones)));
            index->setValueNotifyingHost(next.index);
            navMode->setValueNotifyingHost(next.mode);
            const int beforeRender = allocations;
            p.processBlock(audio, midi);
            navigationRender += allocations - beforeRender;
            navigationParameters += beforeRender - beforeParameters;
            events += midi.getNumEvents();
            sounded &= midi.getNumEvents() == 6;
            p.syncScale();  // The message-thread write of derived intervals, outside the measurement.
        }
        std::printf("navigation automation: render_allocs=%d parameter_allocs=%d\n", navigationRender, navigationParameters);
        expectPitch("navigation automation keeps the chord", sounded, true);
        expectPitch("navigation automation render allocations", navigationRender, 0);
        expectPitch("navigation automation parameter allocations", navigationParameters, 0);
    }
    MidiBuffer previews;
    previews.ensureSize(1024);
    int previewAllocations = 0;
    for (int i = 0; i < 128; ++i) {
        p.previewKey(0);
        p.previewKey(std::nullopt);
        previews.clear();
        const int before = allocations;
        p.processBlock(audio, previews);
        previewAllocations += allocations - before;
        expectPitch("quick preview pair", previews.getNumEvents(), 2);
    }
    expectPitch("preview render allocations", previewAllocations, 0);

    // Command keys: parse, state and queue work stay on the message thread.
    p.presetNavigation().set({true, 1, "C#", "D#"});
    int commandAllocations = 0;
    for (int i = 0; i < 128; ++i) {
        MidiBuffer commands;
        commands.ensureSize(1024);
        for (int key : {49, 51, 61, 63}) commands.addEvent(on(0, key).message, 0);
        for (int key : {48, 52}) commands.addEvent(on(1, key).message, 1);
        for (int key : {49, 51, 61, 63, 48, 52}) commands.addEvent(off(100, key).message, 100);
        const int before = allocations;
        p.processBlock(audio, commands);
        commandAllocations += allocations - before;
        p.presetNavigation().pop();  // drain like the UI thread, outside the measurement
        while (p.presetNavigation().pop()) {}
    }
    expectPitch("command key render allocations", commandAllocations, 0);
    p.presetNavigation().set({false, 1, "C#", "D#"});
}
#endif

void testMapCache() {
    MidiScaleRemapper p;
    auto check = [&](const String& label, int builds, int pitch) {
        expect(label, process(p, {on(0, 50), off(1, 50), on(2, 50), off(3, 50)}),
               {on(0, pitch), off(1, pitch), on(2, pitch), off(3, pitch)});
        expectPitch(label + " cumulative builds", p.mapBuilds, builds);
    };
    expect("no white keys", process(p, {on(0, 49), off(1, 49)}), {});
    expectPitch("no map for muted keys", p.mapBuilds, 0);
    check("first block", 1, 50);
    set<AudioParameterFloat>(p, "mode", 0.16f);  // same mode
    set<AudioParameterInt>(p, "interval6", 4);  // final step is implicit
    set<AudioParameterInt>(p, "interval11", 7);
    check("unchanged effective scale", 1, 50);
    MemoryBlock major;
    p.getStateInformation(major);
    set<AudioParameterInt>(p, "interval0", 3);
    check("manual step", 2, 51);
    p.setStateInformation(major.getData(), static_cast<int>(major.getSize()));
    check("restore without changing navigation", 3, 50);
    set<AudioParameterFloat>(p, "mode", 0.0f);
    check("new mode", 4, 49);
    set<AudioParameterFloat>(p, "index", 1.0f);
    check("new family with same first step", 5, 49);
    set<AudioParameterInt>(p, "interval0", 12);
    check("step fills octave", 6, 60);
    set<AudioParameterInt>(p, "interval1", 9);
    check("ignore steps past octave", 6, 60);
    set<AudioParameterInt>(p, "interval0", 5);
    check("overflow closes octave", 7, 53);
    set<AudioParameterInt>(p, "interval1", 7);
    check("exact closure matches overflow", 7, 53);
    set<AudioParameterInt>(p, "baseOctave", 3);
    // Seven white keys from the new anchor to C4, plus one to D4.
    check("octave change", 8, 84);
    expect("start held note", process(p, {on(0, 50)}), {on(0, 84)});
    set<AudioParameterInt>(p, "root", 1);
    expect("pressure and off use old route", process(p, {pressure(0, 50), off(1, 50)}),
           {pressure(0, 84), off(1, 84)});
    expect("bypass after change", process(p, {on(0, 50), off(1, 50)}, true), {on(0, 50), off(1, 50)});
    expectPitch("no rebuild for pressure, release or bypass", p.mapBuilds, 8);
    check("apply pending root", 9, 85);
}

void testBufferGrowth() {
    MidiScaleRemapper p;
    p.prepareToPlay(48000, 64);
    // Together the two dumps exceed the processor reserve; retriggers also
    // expand the event stream beyond the input. Preserve bytes and order.
    std::vector<uint8> bytes(32768, 0x55);
    bytes.back() = 0x33;
    const Event dump{7, MidiMessage::createSysExMessage(bytes.data(), static_cast<int>(bytes.size()))};
    const Events large{on(1, 60), dump, dump, off(11, 60)};
    expect("oversized SysEx block", process(p, large), large);
    Events presses, routed;
    for (int i = 0; i < 64; ++i) {
        presses.push_back(on(i, 60));
        if (i > 0) routed.push_back(off(i, 60));
        routed.push_back(on(i, 60));
    }
    expect("expanded retriggers", process(p, presses), routed);
    p.reset();
    expect("release into empty host buffer", process(p, {}), {off(0, 60)});
    expect("reuse after growth", process(p, large), large);
}

void testPreviewMidi() {
    MidiScaleRemapper p;
    p.prepareToPlay(48000, 64);
    auto up = [&] { p.previewKey(std::nullopt); };
    auto play = [&](int key, int pitch) {
        p.previewKey(key);
        expect("preview on " + String(key), process(p, {}), {on(0, pitch, 1, 100)});
        up();
        expect("preview off " + String(key), process(p, {}), {off(0, pitch)});
    };
    play(0, 48);
    play(12, 60);
    set<AudioParameterInt>(p, "tonics", 5);
    set<AudioParameterFloat>(p, "mode", 0.0f);
    set<AudioParameterInt>(p, "baseOctave", 3);
    set<AudioParameterInt>(p, "root", 11);
    // B major pentatonic, 14 white keys without restarting on the second C.
    const int expected[]{47, 49, 51, 54, 56, 59, 61, 63, 66, 68, 71, 73, 75, 78};
    int i = 0;
    for (int key = 0; key < 24; ++key) {
        if (MidiMessage::isMidiNoteBlack(key)) {
            p.previewKey(key);
            up();
            expect("silent black key", process(p, {}), {});
        } else {
            play(key, expected[i++]);
        }
    }
    p.previewKey(2);
    set<AudioParameterInt>(p, "root", 0);
    set<AudioParameterInt>(p, "baseOctave", 10);
    expect("pitch captured before host change", process(p, {}), {on(0, 49, 1, 100)});
    up();
    expect("old preview address released", process(p, {}), {off(0, 49)});
    play(5, 127);
    p.previewKey(7);
    up();
    expect("no preview past MIDI 127", process(p, {}), {});
    set<AudioParameterInt>(p, "baseOctave", 0);
    play(0, 0);
    set<AudioParameterInt>(p, "baseOctave", 4);
    resetMajor(p);

    expect("external owner first", process(p, {on(1, 48)}), {on(1, 48)});
    p.previewKey(0);
    expect("shared preview does not retrigger", process(p, {}), {});
    up();
    expect("external still held", process(p, {off(6, 48)}), {off(6, 48)});
    p.previewKey(0);
    expect("preview first, independent channel 2", process(p, {on(2, 48), on(3, 48, 2), off(4, 48)}),
           {on(0, 48, 1, 100), on(3, 48, 2)});
    up();
    expect("preview last owner", process(p, {off(4, 48, 2)}), {off(0, 48), off(4, 48, 2)});
    for (bool host : {false, true}) {
        p.previewKey(0);
        expect("before preview bypass", process(p, {}), {on(0, 48, 1, 100)});
        if (!host) set<AudioParameterBool>(p, "transformEnabled", false);
        expect("bypass releases preview", process(p, {}, host), {off(0, 48)});
        up();
        p.previewKey(2);
        expect("bypass ignores preview", process(p, {}, host), {});
        set<AudioParameterBool>(p, "transformEnabled", true);
        up();
        expect("no stale preview", process(p, {}), {});
    }
    p.previewKey(0);
    p.reset();
    expect("reset cancels pending click", process(p, {}), {});
    up();
    const Event panic{8, MidiMessage::allNotesOff(1)}, stop{9, MidiMessage::midiStop()};
    p.previewKey(0);
    expect("panic clears preview", process(p, {panic}), {on(0, 48, 1, 100), panic});
    up();
    p.previewKey(0);
    expect("MIDI stop releases preview", process(p, {stop}), {on(0, 48, 1, 100), off(9, 48), stop});
    up();
    // A stalled host must not lose the release of the last accepted press.
    for (int n = 0; n < 100; ++n) {
        p.previewKey(0);
        up();
    }
    const auto burst = process(p, {});
    bool balanced = !burst.empty() && burst.size() % 2 == 0;
    for (size_t j = 0; j < burst.size(); ++j)
        balanced &= j % 2 == 0 ? burst[j].message.isNoteOn() : burst[j].message.isNoteOff();
    expectPitch("overflow retains complete pairs", balanced, true);
    play(0, 48);
    p.releaseResources();
}

void testHostStop() {
    struct Transport : AudioPlayHead {
        PositionInfo position;
        Optional<PositionInfo> getPosition() const override { return position; }
    } transport;
    MidiScaleRemapper p;
    resetMajor(p);
    p.setPlayHead(&transport);
    transport.position.setIsPlaying(true);
    p.previewKey(0);
    expect("playing", process(p, {on(1, 60)}), {on(0, 48, 1, 100), on(1, 60)});
    transport.position.setIsPlaying(false);
    expect("stopped", process(p, {}), {off(0, 48), off(0, 60)});
    p.previewKey(std::nullopt);
    expect("live input while stopped", process(p, {on(2, 60)}), {on(2, 60)});
    expect("no repeated stop", process(p, {off(4, 60)}), {off(4, 60)});
}

// --- Previous / Next from MIDI keys -------------------------------------------

std::set<int> keySet(const String& text) {
    std::set<int> notes;
    const auto parsed = scale_remapper::parseKeys(text);
    for (int i = 0; i < 128; ++i)
        if (parsed.keys.test(static_cast<size_t>(i))) notes.insert(i);
    return notes;
}

std::optional<scale_remapper::ScaleChoice> soundingChoice(MidiScaleRemapper& p) {
    scale_remapper::ScaleState::Pattern pattern;
    int tones = 0;
    std::array<int, 12> steps{};
    for (auto* parameter : p.getParameters()) {
        auto* number = dynamic_cast<AudioParameterInt*>(parameter);
        if (number == nullptr) continue;
        const auto id = number->paramID;
        if (id == "tonics") tones = number->get();
        if (id.startsWith("interval")) steps[static_cast<size_t>(id.substring(8).getIntValue())] = number->get();
    }
    int remaining = 12;
    for (int i = 0; i < tones - 1; ++i) {
        if (steps[static_cast<size_t>(i)] >= remaining) break;
        pattern.steps[pattern.count++] = steps[static_cast<size_t>(i)];
        remaining -= steps[static_cast<size_t>(i)];
    }
    pattern.steps[pattern.count++] = remaining;
    return scale_remapper::ScaleChoice::find(pattern);
}

int rootOf(MidiScaleRemapper& p) {
    for (auto* parameter : p.getParameters())
        if (auto* number = dynamic_cast<AudioParameterInt*>(parameter); number && number->paramID == "root")
            return number->get();
    return -1;
}

void addFilter(MidiScaleRemapper& p, const scale_remapper::PresetQuery& query) {
    MemoryBlock block;
    p.getStateInformation(block);
    auto xml = AudioProcessor::getXmlFromBinary(block.getData(), static_cast<int>(block.getSize()));
    while (auto* old = xml->getChildByName("PresetFilters")) xml->removeChildElement(old, true);
    xml->addChildElement(query.toState().createXml().release());
    MemoryBlock updated;
    AudioProcessor::copyXmlToBinary(*xml, updated);
    p.setStateInformation(updated.getData(), static_cast<int>(updated.getSize()));
}

void testKeyBindingText() {
    using scale_remapper::parseKeys;
    expectPitch("default previous", keySet(scale_remapper::NavigationSettings{}.previous) == keySet("C#"), true);
    expectPitch("default next", keySet(scale_remapper::NavigationSettings{}.next) == keySet("D#"), true);
    expectPitch("the LUMI notes seen on a real device match the default", keySet("C#").count(37) == 1, true);
    expectPitch("C#4 alone", keySet("C#4") == std::set<int>{61}, true);
    expectPitch("default next", keySet("D#4") == std::set<int>{63}, true);
    expectPitch("every octave", keySet("C#").size() == 11 && keySet("C#").count(1) && keySet("C#").count(121), true);
    expectPitch("octave range", keySet("C#2-5") == std::set<int>{37, 49, 61, 73}, true);
    expectPitch("flats match sharps", keySet("Db4") == keySet("C#4") && keySet("eb4") == keySet("D#4") &&
                keySet("Bb") == keySet("A#"), true);
    expectPitch("exact MIDI numbers", keySet("61, 63") == std::set<int>{61, 63}, true);
    expectPitch("several tokens, any separator", keySet("C# & D#4; 66 F#2-3") ==
                (std::set<int>{1, 13, 25, 37, 49, 61, 73, 85, 97, 109, 121, 63, 66, 42, 54}), true);
    expectPitch("sharp sign and negative octave", keySet(String::fromUTF8("C\xE2\x99\xAF-1")) == std::set<int>{1}, true);
    expectPitch("reversed range", keySet("C#5-2") == keySet("C#2-5"), true);
    for (const auto* bad : {"", "  ", "C4", "E#4", "Cb", "60", "128", "H#", "C#x", "C#4-", "C#99", "C#4-2-1", "G#10", "1000", "C#,,C"})
        expectPitch(String("rejected: ") + bad, parseKeys(bad).ok() ? bad[0] == 'C' && String(bad) == "C#,,C" : true, true);
    expectPitch("white key message", parseKeys("C4").error.contains("white"), true);
    expectPitch("rejected input leaves nothing set", parseKeys("C#4, C4").keys.none(), true);
    using scale_remapper::NavigationSettings;
    NavigationSettings settings;
    expectPitch("defaults are usable and off", settings.problem().isEmpty() && !settings.enabled && settings.channel == 0, true);
    settings.next = "C#";
    expectPitch("overlap is refused", settings.problem().contains("same key"), true);
    settings.next = "D#4";
    settings.channel = 17;
    expectPitch("channel is checked", settings.problem().isNotEmpty(), true);
}

// Runs the message loop in short steps until the condition holds or the time is up.
template <typename Condition>
bool dispatchUntil(Condition&& condition, int timeoutMs = 500) {
    for (int waited = 0; waited < timeoutMs && !condition(); waited += 10)
        MessageManager::getInstance()->runDispatchLoopUntil(10);
    return condition();
}

void testNavigationState() {
    using namespace scale_remapper;
    MidiScaleRemapper a, b;
    expectPitch("new instance has navigation off", !a.presetNavigation().get().enabled, true);
    expectPitch("saves a usable setting", a.presetNavigation().set({true, 3, "C#", "D#2-4"}), true);
    expectPitch("refuses an unusable setting", !a.presetNavigation().set({true, 3, "C#", "C#4"}) &&
                a.presetNavigation().get() == NavigationSettings{true, 3, "C#", "D#2-4"}, true);
    MemoryBlock block;
    a.getStateInformation(block);
    b.setStateInformation(block.getData(), static_cast<int>(block.getSize()));
    expectPitch("settings travel with the project", b.presetNavigation().get() == a.presetNavigation().get(), true);
    expectPitch("restore has no extra state parameters", [&] {
        MemoryBlock again;
        b.getStateInformation(again);
        return again == block;
    }(), true);

    auto restore = [&](MidiScaleRemapper& p, const std::function<void(XmlElement&)>& edit) {
        auto xml = AudioProcessor::getXmlFromBinary(block.getData(), static_cast<int>(block.getSize()));
        edit(*xml);
        MemoryBlock changed;
        AudioProcessor::copyXmlToBinary(*xml, changed);
        p.setStateInformation(changed.getData(), static_cast<int>(changed.getSize()));
    };
    // A host may load state on a background thread: the timer must follow on the message thread.
    {
        MidiScaleRemapper c;
        expectPitch("polling is off by default", !c.isPollingNavigation(), true);
        std::thread([&] { c.setStateInformation(block.getData(), static_cast<int>(block.getSize())); }).join();
        expectPitch("background restore applies settings", c.presetNavigation().get().enabled, true);
        expectPitch("timer is untouched until the message thread runs", !c.isPollingNavigation(), true);
        expectPitch("timer starts on the message thread", dispatchUntil([&] { return c.isPollingNavigation(); }), true);
        std::thread([&] { c.presetNavigation().set({}); }).join();
        expectPitch("timer stops after a background disable", dispatchUntil([&] { return !c.isPollingNavigation(); }), true);
        // A request still pending at destruction must be cancelled safely.
        auto pending = std::make_unique<MidiScaleRemapper>();
        std::thread([&] { pending->setStateInformation(block.getData(), static_cast<int>(block.getSize())); }).join();
        pending.reset();
        MessageManager::getInstance()->runDispatchLoopUntil(50);
        // An instance built off the message thread gets its sync timer from the message thread.
        std::unique_ptr<MidiScaleRemapper> built;
        std::thread([&] { built = std::make_unique<MidiScaleRemapper>(); }).join();
        MessageManager::getInstance()->runDispatchLoopUntil(50);
        built.reset();
        MessageManager::getInstance()->runDispatchLoopUntil(50);
        // The message thread toggles directly, as the UI does.
        c.presetNavigation().set({true, 3, "C#", "D#2-4"});
        expectPitch("UI toggle starts the timer at once", c.isPollingNavigation(), true);
        c.presetNavigation().set({});
        expectPitch("UI toggle stops the timer at once", !c.isPollingNavigation(), true);
    }
    restore(b, [](XmlElement& xml) { xml.removeChildElement(xml.getChildByName("PresetNavigation"), true); });
    expectPitch("old project restores Off", b.presetNavigation().get() == NavigationSettings{}, true);
    restore(b, [](XmlElement& xml) { xml.getChildByName("PresetNavigation")->setAttribute("version", 2); });
    expectPitch("unknown version restores Off", b.presetNavigation().get() == NavigationSettings{}, true);
    a.presetNavigation().set({true, 3, "C#", "D#2-4"});
    restore(b, [](XmlElement& xml) { xml.getChildByName("PresetNavigation")->setAttribute("next", "C4"); });
    expectPitch("unusable keys restore Off", b.presetNavigation().get() == NavigationSettings{}, true);
    restore(b, [](XmlElement& xml) { xml.getChildByName("PresetNavigation")->setAttribute("channel", 17); });
    expectPitch("bad channel restores Off", b.presetNavigation().get() == NavigationSettings{}, true);
    restore(b, [](XmlElement&) {});
    expectPitch("good node restores", b.presetNavigation().get().enabled && b.presetNavigation().get().channel == 3, true);
    restore(b, [](XmlElement& xml) { xml.removeChildElement(xml.getChildByName("PresetNavigation"), true); });
    expectPitch("reloading an old project turns navigation Off", !b.presetNavigation().get().enabled, true);
}

void testNavigationMidi() {
    using namespace scale_remapper;
    MidiScaleRemapper p;
    p.prepareToPlay(48000, 64);
    resetMajor(p);
    expect("Off: black key stays muted", process(p, {on(0, 61), off(1, 61)}), {});
    expectPitch("Off: nothing queued", p.applyNavigation(), 0);

    p.presetNavigation().set({true, 1, "C#4", "D#4"});
    expect("command keys make no sound", process(p, {on(0, 61), pressure(1, 61), off(2, 61), on(3, 63), off(4, 63)}), {});
    expect("other black keys stay muted", process(p, {on(0, 66), off(1, 66), on(2, 49, 1)}), {});
    expectPitch("only command keys are queued", p.applyNavigation(), 2);
    expect("white keys play as before", process(p, {on(0, 60), off(1, 60)}), {on(0, 60), off(1, 60)});
    expect("another channel does not command", process(p, {on(0, 61, 2), off(1, 61, 2)}), {});
    expectPitch("wrong channel queues nothing", p.applyNavigation(), 0);
    expect("other channel white key", process(p, {on(0, 60, 2), off(1, 60, 2)}), {on(0, 60, 2), off(1, 60, 2)});
    expect("other messages pass", process(p, {{0, MidiMessage::controllerEvent(1, 7, 5)}}),
           {{0, MidiMessage::controllerEvent(1, 7, 5)}});

    // Off / bypass pass everything through without commands.
    expect("host bypass passes keys", process(p, {on(0, 61), off(1, 61)}, true), {on(0, 61), off(1, 61)});
    expectPitch("bypass queues nothing", p.applyNavigation(), 0);
    set<AudioParameterBool>(p, "transformEnabled", false);
    expect("Off passes keys", process(p, {on(0, 61), off(1, 61)}), {on(0, 61), off(1, 61)});
    expectPitch("Off queues nothing", p.applyNavigation(), 0);
    set<AudioParameterBool>(p, "transformEnabled", true);

    // A command from the old on-period is not replayed later.
    process(p, {on(0, 63), off(1, 63)});
    p.presetNavigation().set({false, 1, "C#4", "D#4"});
    p.presetNavigation().set({true, 1, "C#4", "D#4"});
    expectPitch("toggling drops stale commands", p.applyNavigation(), 0);

    // Every octave of a pattern, and a custom channel.
    p.presetNavigation().set({true, 5, "C#", "A#2"});
    expect("every-octave binding", process(p, {on(0, 1, 5), on(1, 121, 5), on(2, 46, 5), off(3, 46, 5)}), {});
    expectPitch("three commands", p.applyNavigation(), 3);
    expect("old channel is free again", process(p, {on(0, 61), off(1, 61)}), {});
    expectPitch("and queues nothing", p.applyNavigation(), 0);
}

void testNavigationMpe() {
    using namespace scale_remapper;
    MidiScaleRemapper p;
    p.prepareToPlay(48000, 64);
    resetMajor(p);
    expectPitch("a new instance listens on any channel", p.presetNavigation().get().channel == 0, true);
    p.presetNavigation().set({true, 0, "C#", "D#"});
    // MPE: every note on its own member channel (2-16), master on 1.
    Events mpe;
    for (int channel = 2; channel <= 16; ++channel) {
        mpe.push_back(on(channel, 61, channel));
        mpe.push_back(off(channel + 20, 61, channel));
    }
    mpe.push_back(on(40, 63, 1));
    mpe.push_back(on(41, 49, 9));
    expect("MPE command keys on any channel make no sound", process(p, mpe), {});
    expectPitch("every channel commands", p.applyNavigation() >= 1, true);
    expect("MPE white keys keep their channel", process(p, {on(0, 60, 7), off(1, 60, 7)}), {on(0, 60, 7), off(1, 60, 7)});
    expect("MPE other black keys stay muted", process(p, {on(0, 66, 5), off(1, 66, 5)}), {});
    expectPitch("only command keys are queued", p.applyNavigation(), 0);
    // A specific channel still restricts.
    p.presetNavigation().set({true, 4, "C#", "D#"});
    expect("chosen channel ignores others", process(p, {on(0, 61, 5), off(1, 61, 5)}), {});
    expectPitch("nothing from another channel", p.applyNavigation(), 0);
    expect("chosen channel commands", process(p, {on(0, 61, 4), off(1, 61, 4)}), {});
    expectPitch("one from the chosen channel", p.applyNavigation(), 1);
}

void testNavigationBrowse() {
    using namespace scale_remapper;
    const auto expectedAfter = [](const PresetQuery& query, int direction) {
        auto scales = EditorScales::factory();
        PresetLibrary::Presets saved;
        PresetLibrary().read(saved);
        scales.setUserPresets(saved);
        return adjacentChoice(scales.search(scales.validQuery(query)), ScaleChoice::find({{2, 2, 1, 2, 2, 2, 1}, 7}), direction);
    };
    {
        MidiScaleRemapper p;
        p.prepareToPlay(48000, 64);
        resetMajor(p);
        set<AudioParameterInt>(p, "root", 5);
        p.presetNavigation().set({true, 1, "C#4", "D#4"});
        const auto major = soundingChoice(p);
        expectPitch("starts on major", major.has_value() && major->tones == 7, true);

        // No editor exists in this block: the closed-window path.
        process(p, {on(0, 63), off(1, 63)});
        p.applyNavigation();
        expectPitch("Next steps through the list", soundingChoice(p) == expectedAfter({}, 1), true);
        expectPitch("the tonic is kept", rootOf(p) == 5, true);
        process(p, {on(0, 61), off(1, 61)});
        p.applyNavigation();
        expectPitch("Previous returns", soundingChoice(p) == major, true);
        process(p, {on(0, 61), off(1, 61)});
        p.applyNavigation();
        expectPitch("Previous steps back", soundingChoice(p) == expectedAfter({}, -1), true);
        process(p, {on(0, 63), off(1, 63), on(2, 63), off(3, 63), on(4, 61), off(5, 61)});
        expectPitch("commands run in order", p.applyNavigation(), 3);
        expectPitch("Next, Next, Previous nets one step forward", soundingChoice(p) == major, true);

        // Wrap around the whole list.
        auto scales = EditorScales::factory();
        PresetLibrary::Presets saved;
        PresetLibrary().read(saved);
        scales.setUserPresets(saved);
        const auto count = scales.search({}).size();
        for (size_t i = 0; i < count; ++i) {
            process(p, {on(0, 63), off(1, 63)});
            if (i % 10 == 9) p.applyNavigation(); // Drain before the bounded queue overflows.
        }
        p.applyNavigation();
        expectPitch("one complete catalogue traversal returns to Major", soundingChoice(p) == major, true);
        expectPitch("a held white note is released on its original pitch", [&] {
            expect("held note starts on F", process(p, {on(0, 60)}), {on(0, 65)});
            process(p, {on(0, 63), off(1, 63)});
            p.applyNavigation();
            const auto released = process(p, {off(2, 60)});
            return released.size() == 1 && released[0].message.isNoteOff() && released[0].message.getNoteNumber() == 65;
        }(), true);
    }
    {
        MidiScaleRemapper p;
        p.prepareToPlay(48000, 64);
        resetMajor(p);
        p.presetNavigation().set({true, 1, "C#4", "D#4"});
        const auto nine = *ScaleChoice::fromId(0x1222131), ten = *ScaleChoice::fromId(0x1222212);
        {
            std::unique_ptr<CustomEditor> editor(static_cast<CustomEditor*>(p.createEditor()));
            editor->setVisible(true);
            pressEditorButton(*editor, "Explore");
            pressCategory(*editor, "group:carnatic");
            pressCategory(*editor, "melakarta");
            auto* browser = dynamic_cast<ScaleList*>(editor->findChildWithID("Browser"));
            browser->returnKeyPressed(browser->rowFor(nine));
            pressEditorButton(*editor, "Play");
            pressEditorButton(*editor, "PresetNext");
            expectPitch("Melakarta arrow #9 to #10", soundingChoice(p) == ten, true);
            pressEditorButton(*editor, "PresetPrev");
            expectPitch("Melakarta arrow returns to #9", soundingChoice(p) == nine, true);
        }
        process(p, {on(0, 63), off(1, 63)});
        p.applyNavigation();
        expectPitch("closed editor uses same Melakarta order", soundingChoice(p) == ten, true);
        PresetQuery retired;
        retired.tag = "rock";
        retired.text = "hirajoshi";
        retired.toggleTones(5);
        addFilter(p, retired);
        process(p, {on(0, 63), off(1, 63)});
        p.applyNavigation();
        expectPitch("closed editor clears retired tag but keeps search and tones", soundingChoice(p) == expectedAfter(retired, 1), true);
    }
    {
        // The result list of this instance, not the whole library.
        PresetQuery six;
        six.toggleTones(6);
        MidiScaleRemapper p;
        p.prepareToPlay(48000, 64);
        resetMajor(p);
        addFilter(p, six);
        p.presetNavigation().set({true, 1, "C#4", "D#4"});
        process(p, {on(0, 63), off(1, 63)});
        p.applyNavigation();
        const auto next = soundingChoice(p);
        expectPitch("an unlisted scale starts at the first entry", next == expectedAfter(six, 1) && next && next->tones == 6, true);
        MidiScaleRemapper q;
        q.prepareToPlay(48000, 64);
        resetMajor(q);
        addFilter(q, six);
        q.presetNavigation().set({true, 1, "C#4", "D#4"});
        process(q, {on(0, 61), off(1, 61)});
        q.applyNavigation();
        const auto last = soundingChoice(q);
        expectPitch("an unlisted scale goes back to the last entry", last == expectedAfter(six, -1) && last && last->tones == 6, true);

        PresetQuery nothing;
        nothing.text = "no such preset anywhere";
        MidiScaleRemapper empty;
        empty.prepareToPlay(48000, 64);
        resetMajor(empty);
        addFilter(empty, nothing);
        empty.presetNavigation().set({true, 1, "C#4", "D#4"});
        const auto before = soundingChoice(empty);
        process(empty, {on(0, 63), off(1, 63), on(2, 61), off(3, 61)});
        empty.applyNavigation();
        expectPitch("an empty list changes nothing", soundingChoice(empty) == before, true);
    }
    {
        // Two instances: different channel, keys and filters, one shared host block.
        PresetQuery blues;
        blues.text = "Blues";
        MidiScaleRemapper a, b;
        for (auto* p : {&a, &b}) {
            p->prepareToPlay(48000, 64);
            resetMajor(*p);
        }
        addFilter(b, blues);
        a.presetNavigation().set({true, 1, "C#4", "D#4"});
        b.presetNavigation().set({true, 2, "F#", "G#"});
        const auto start = soundingChoice(a);
        process(a, {on(0, 66, 2), off(1, 66, 2), on(2, 63, 1), off(3, 63, 1)});
        process(b, {on(0, 68, 2), off(1, 68, 2), on(2, 63, 1), off(3, 63, 1)});
        a.applyNavigation();
        b.applyNavigation();
        expectPitch("instance A answers its own channel", soundingChoice(a) == expectedAfter({}, 1), true);
        expectPitch("instance B answers its own keys and filter", soundingChoice(b) == expectedAfter(blues, 1), true);
        expectPitch("A did not move B", !(soundingChoice(a) == start) && !(soundingChoice(b) == start), true);
        const auto bBefore = soundingChoice(b);
        process(a, {on(0, 63, 1)});
        a.applyNavigation();
        expectPitch("A moves on its own", soundingChoice(b) == bBefore, true);
    }
    {
        // The queue is bounded and the audio thread never waits for the UI.
        MidiScaleRemapper p;
        p.prepareToPlay(48000, 64);
        p.presetNavigation().set({true, 1, "C#4", "D#4"});
        Events burst;
        for (int i = 0; i < 100; ++i) burst.push_back(on(i % 64, 63));
        process(p, burst);
        expectPitch("a burst is bounded", p.applyNavigation() <= 16, true);
    }
}

void testNavigationTimer() {
    using namespace scale_remapper;
    MidiScaleRemapper p;
    p.prepareToPlay(48000, 64);
    resetMajor(p);
    p.presetNavigation().set({true, 1, "C#4", "D#4"});
    const auto before = soundingChoice(p);
    process(p, {on(0, 63), off(1, 63)});
    MessageManager::getInstance()->runDispatchLoopUntil(200);
    expectPitch("closed editor: the timer applies the command", !(soundingChoice(p) == before), true);
    p.presetNavigation().set({false, 1, "C#4", "D#4"});
    const auto mid = soundingChoice(p);
    process(p, {on(0, 63), off(1, 63)});
    MessageManager::getInstance()->runDispatchLoopUntil(120);
    expectPitch("Off: no timer and no command", soundingChoice(p) == mid, true);
}

// one factory index per process, personal presets cached and shared, no I/O on a command key.
// one write path for tonics/index/mode, shared by the editor and the closed-window navigator.
void testScaleStateNavigate() {
    // A bare processor with the plug-in's parameter layout, and a ScaleState of its own on top.
    struct Bare : AudioProcessor {
        Bare() : AudioProcessor(BusesProperties()), apvts(*this, nullptr, "PARAMETERS", createParameterLayout()) {}
        const String getName() const override { return "Bare"; }
        void prepareToPlay(double, int) override {}
        void releaseResources() override {}
        void processBlock(AudioBuffer<float>&, MidiBuffer&) override {}
        double getTailLengthSeconds() const override { return 0; }
        bool acceptsMidi() const override { return true; }
        bool producesMidi() const override { return true; }
        AudioProcessorEditor* createEditor() override { return nullptr; }
        bool hasEditor() const override { return false; }
        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram(int) override {}
        const String getProgramName(int) override { return {}; }
        void changeProgramName(int, const String&) override {}
        void getStateInformation(MemoryBlock&) override {}
        void setStateInformation(const void*, int) override {}
        AudioProcessorValueTreeState apvts;
    } host;
    scale_remapper::ScaleState scale(host.apvts);
    EditorWrites writes;
    for (auto* param : host.getParameters()) param->addListener(&writes);
    scale.navigate(7, 0.0f, 0.17f);  // The default Major: nothing changes.
    expectPitch("same values: no gesture, no write", writes.count == 0 && writes.gestures.isEmpty(), true);
    scale.navigate(5, 1.0f, 0.0f);
    expectPitch("each changed parameter gets one gesture", writes.gestures == "begin1 value1 end1 begin2 value2 end2 begin3 value3 end3 ", true);
    writes.gestures.clear();
    scale.navigate(5, 1.0f, 0.0f);
    expectPitch("a repeat writes no navigation parameter", writes.gestures.isEmpty(), true);
    // A repeat after a manual edit is still an explicit selection: it derives the steps again.
    auto& first = *static_cast<AudioParameterInt*>(host.apvts.getParameter("interval0"));
    first = 6;
    expectPitch("manual first step", scale.interval(0), 6);
    scale.navigate(5, 1.0f, 0.0f);
    expectPitch("repeat re-derives the steps", scale.interval(0) != 6 && scale.effectiveSteps().count == 5, true);
    for (auto* param : host.getParameters()) param->removeListener(&writes);
}

void testSharedPresetIndex() {
    using namespace scale_remapper;
    ProfileFile::useFreshTestProfile();
    UserPresets::checkIntervalMs = 0;  // Notice a changed file on the next look, not a second later.

    MidiScaleRemapper p;  // Warms the factory index and reads the (missing) personal file once.
    p.prepareToPlay(48000, 64);
    resetMajor(p);
    p.presetNavigation().set({true, 1, "C#4", "D#4"});
    const int builds = EditorScales::indexBuilds, reads = UserPresets::fileReads;

    // AC1: copies and new instances share the factory index; none builds another.
    { auto a = EditorScales::factory(); auto b = EditorScales::factory(); MidiScaleRemapper q; (void) a; (void) b; }
    expectPitch("one factory index per process", EditorScales::indexBuilds == builds, true);

    // AC2: pressing a command key neither reads the file nor builds an index. A changed file is
    // noticed by the throttled check (a stat, then one read), never by every key press.
    UserPresets::checkIntervalMs = 60000;
    for (int i = 0; i < 20; ++i) {
        process(p, {on(0, 63), off(1, 63)});
        p.applyNavigation();
    }
    expectPitch("command keys read no file", UserPresets::fileReads == reads, true);
    expectPitch("command keys build no index", EditorScales::indexBuilds == builds, true);

    // AC3: a save in one window is visible in another without reopening it.
    UserPresets::checkIntervalMs = 0;
    p.prepareToPlay(48000, 64);
    std::unique_ptr<CustomEditor> first(static_cast<CustomEditor*>(p.createEditor()));
    std::unique_ptr<CustomEditor> second(static_cast<CustomEditor*>(p.createEditor()));
    first->setVisible(true);
    second->setVisible(true);
    for (auto* editor : {first.get(), second.get()}) pressEditorButton(*editor, "Explore");
    auto rows = [](CustomEditor& editor) {
        auto* browser = dynamic_cast<ScaleList*>(editor.findChildWithID("Browser"));
        return browser ? browser->getNumRows() : -1;
    };
    const int before = rows(*second);
    PresetLibrary::MergeReport report;
    expectPitch("save in the first window", PresetLibrary().add({"Shared sevens", {1, 1, 1, 1, 1, 1, 6}}, report).wasOk() && report.added == 1, true);
    second->timerCallback();
    expectPitch("second window sees the saved preset", rows(*second) == before + 1, true);
    first->timerCallback();
    expectPitch("first window sees it too", rows(*first) == before + 1, true);
    const int readsAfterSave = UserPresets::fileReads;
    for (int i = 0; i < 5; ++i) { first->timerCallback(); second->timerCallback(); }
    expectPitch("an unchanged file is not read again", UserPresets::fileReads == readsAfterSave, true);
    // The navigator uses the same cached layer: the only entry matching the text is the saved one.
    PresetQuery named;
    named.text = "shared sevens";
    addFilter(p, named);
    p.presetNavigation().set({true, 1, "C#4", "D#4"});
    process(p, {on(0, 63), off(1, 63)});
    p.applyNavigation();
    const auto landed = soundingChoice(p);
    expectPitch("navigation lands on the saved preset", landed && landed->id() == ScaleChoice::fromId(0x1111116)->id(), true);
    UserPresets::checkIntervalMs = 1000;
    p.releaseResources();
}

void testNavigationSettings() {
    using namespace scale_remapper;
    MidiScaleRemapper a, b;
    for (auto* p : {&a, &b}) p->prepareToPlay(48000, 64);
    EditorWrites writes;
    for (auto* param : a.getParameters()) param->addListener(&writes);
    MemoryBlock before;
    a.getStateInformation(before);
    auto editor = std::unique_ptr<CustomEditor>(static_cast<CustomEditor*>(a.createEditor()));
    editor->setVisible(true);
    auto* panel = editor->findChildWithID("Appearance");
    auto press = [&](const String& id) { pressEditorButton(*editor, id, panel); };
    for (const int height : {84, 204, 500, 750}) {
        editor->setSize(460, height);
        pressEditorButton(*editor, height < 620 ? "MiniSettings" : "Settings");
        press("KeysSettings");
        auto* enable = dynamic_cast<Button*>(panel->findChildWithID("KeyCommands"));
        auto* previous = dynamic_cast<TextEditor*>(panel->findChildWithID("KeyPrevious"));
        auto* next = dynamic_cast<TextEditor*>(panel->findChildWithID("KeyNext"));
        auto* channel = dynamic_cast<ComboBox*>(panel->findChildWithID("KeyChannel"));
        auto* status = dynamic_cast<Label*>(panel->findChildWithID("KeysStatus"));
        const String label = "keys page at " + String(height);
        expectPitch(label + " fits", enable && previous && next && channel && status &&
                    panel->getLocalBounds().contains(enable->getBounds()) &&
                    panel->getLocalBounds().contains(previous->getBounds()) &&
                    panel->getLocalBounds().contains(next->getBounds()) &&
                    panel->getLocalBounds().contains(channel->getBounds()), true);
        if (!enable || !previous || !next || !channel) return;
        expectPitch(label + " shows defaults", previous->getText() == "C#" && next->getText() == "D#" &&
                    channel->getSelectedId() == 1 && !enable->getToggleState(), true);
        press("AppearanceSettingsFromKeys");
        press("Done");
    }
    editor->setSize(460, 750);
    pressEditorButton(*editor, "Settings");
    press("KeysSettings");
    auto* enable = dynamic_cast<Button*>(panel->findChildWithID("KeyCommands"));
    auto* previous = dynamic_cast<TextEditor*>(panel->findChildWithID("KeyPrevious"));
    auto* next = dynamic_cast<TextEditor*>(panel->findChildWithID("KeyNext"));
    auto* channel = dynamic_cast<ComboBox*>(panel->findChildWithID("KeyChannel"));
    auto* status = dynamic_cast<Label*>(panel->findChildWithID("KeysStatus"));
    press("KeyCommands");
    expectPitch("switch turns navigation on", a.presetNavigation().get().enabled && status->getText() == "On", true);
    previous->setText("C#2-5, F#", false);
    previous->onReturnKey();
    expectPitch("valid keys are saved", a.presetNavigation().get().previous == "C#2-5, F#", true);
    next->setText("C#4", false);
    next->onReturnKey();
    expectPitch("overlap is refused and explained", a.presetNavigation().get().next == "D#" &&
                status->getText().contains("same key") && status->getText().contains("Not saved"), true);
    next->setText("C4", false);
    next->onReturnKey();
    expectPitch("white key is refused", a.presetNavigation().get().next == "D#" && status->getText().contains("white"), true);
    next->setText("", false);
    next->onFocusLost();
    expectPitch("empty list is refused", a.presetNavigation().get().next == "D#", true);
    next->setText("D#", false);
    next->onReturnKey();
    channel->setSelectedId(10, sendNotificationSync);  // item id = channel + 1
    expectPitch("channel and keys are saved", a.presetNavigation().get() == NavigationSettings{true, 9, "C#2-5, F#", "D#"}, true);
    press("KeyCommands");
    expectPitch("switch turns navigation off", !a.presetNavigation().get().enabled &&
                a.presetNavigation().get().channel == 9, true);
    press("Done");
    expectPitch("other instance is untouched", b.presetNavigation().get() == NavigationSettings{}, true);
    expectPitch("settings write no host parameters", writes.count == 0 && writes.gestures.isEmpty(), true);
    editor.reset();
    editor.reset(static_cast<CustomEditor*>(a.createEditor()));
    editor->setVisible(true);
    pressEditorButton(*editor, "Settings");
    pressEditorButton(*editor, "KeysSettings", editor->findChildWithID("Appearance"));
    expectPitch("a new editor shows the stored keys", dynamic_cast<TextEditor*>(editor->findChildWithID("Appearance")
                    ->findChildWithID("KeyPrevious"))->getText() == "C#2-5, F#", true);
    for (auto* param : a.getParameters()) param->removeListener(&writes);
}

void testPresetNavigation() {
    testKeyBindingText();
    testNavigationState();
    testNavigationMidi();
    testNavigationMpe();
    testNavigationBrowse();
    testNavigationTimer();
    testSharedPresetIndex();
    testScaleStateNavigate();
    testNavigationSettings();
}

}  // namespace

// Manual visual review: `ScaleRemapperTests --snapshots <dir>` writes PNGs of
// the Explore states at both reference widths and every keyboard choice.
void writeExploreSnapshots(const File& folder) {
    using namespace scale_remapper;
    ScopedJuceInitialiser_GUI gui;
    folder.createDirectory();
    for (const char* keys : {"BothKeyboards", "SingleKeyboard", "HideKeyboards"}) {
        for (int width : {460, 550, 960}) {
            MidiScaleRemapper p;
            p.prepareToPlay(48000, 64);
            std::unique_ptr<CustomEditor> editor(static_cast<CustomEditor*>(p.createEditor()));
            editor->setSize(width, width == 460 ? 620 : width == 550 ? 750 : 790);
            editor->addToDesktop(ComponentPeer::windowIsTemporary);
            editor->setVisible(true);
            auto child = [&](const String& id) { return editor->findChildWithID(id); };
            pressEditorButton(*editor, "Settings");
            pressEditorButton(*editor, keys, child("Appearance"));
            pressEditorButton(*editor, "Done", child("Appearance"));
            pressEditorButton(*editor, "Explore");
            auto* filters = child("PresetFilters");
            auto* field = dynamic_cast<TextEditor*>(filters->findChildWithID("Search"));
            auto* browser = dynamic_cast<ScaleList*>(child("Browser"));
            const auto prefix = String(keys).upToFirstOccurrenceOf("Keyboard", false, false).toLowerCase()
                                + "-" + String(width) + "-";
            auto shot = [&](const String& name) {
                editor->timerCallback();
                const auto image = editor->createComponentSnapshot(editor->getLocalBounds(), true, 2.0f);
                auto file = folder.getChildFile(prefix + name + ".png");
                file.deleteFile();
                FileOutputStream out(file);
                PNGImageFormat().writeImageToStream(image, out);
            };
            auto infoButton = [&](ScaleChoice choice) -> Button* {
                const int row = browser->rowFor(choice);
                browser->scrollToEnsureRowIsOnscreen(row);
                auto* cell = browser->getComponentForRowNumber(row);
                return cell ? dynamic_cast<Button*>(cell->findChildWithID("ScaleInfo")) : nullptr;
            };
            shot("atlas");
            pressCategory(*editor, "group:japanese");
            pressCategory(*editor, "koto");
            shot("koto");
            pressEditorButton(*editor, "FilterTones", filters);
            pressEditorButton(*editor, "Filter5", filters);
            shot("tones");
            pressEditorButton(*editor, "AllTones", filters);
            pressEditorButton(*editor, "FilterTones", filters);
            pressCategory(*editor, "group:theory");
            shot("theory");
            pressCategory(*editor, "");
            field->setText("hirajoshi", false);
            field->onTextChange();
            browser->returnKeyPressed(browser->rowFor(*ScaleChoice::fromId(0x14214)));
            shot("hirajoshi");
            if (auto* button = infoButton(*ScaleChoice::fromId(0x14214))) {
                button->setState(Button::buttonOver);
                shot("hirajoshi-hover");
                button->setState(Button::buttonNormal);
                button->onClick();
                shot("hirajoshi-info");
                pressEditorButton(*editor, "CloseScaleInfo", child("ScaleInfoPanel"));
            }
            field->setText("jap", false);
            field->onTextChange();
            shot("suggest");
            field->setText({}, false);
            field->onTextChange();
            if (auto* button = infoButton({7, 0, 1})) {
                button->onClick();
                shot("major-info");
                auto* contexts = dynamic_cast<Viewport*>(child("ScaleInfoPanel")->findChildWithID("Contexts"));
                contexts->setViewPosition(0, 10000);
                shot("major-info-end");
            }
            editor.reset();
            p.releaseResources();
        }
    }
}

void testPr10HeadlessRegressions() {
    // #01: Concurrent getStateInformation + syncScale never produces mismatched mode/steps.
    {
        MidiScaleRemapper p;
        p.prepareToPlay(48000, 64);
        int mismatches = 0;
        for (int iter = 0; iter < 400; ++iter) {
            const float targetMode = (iter % 2 == 0) ? 0.0f : 0.17f;
            std::thread writer([&] {
                auto* param = p.getParameters()[3];
                param->setValue(targetMode);
                param->sendValueChangedMessageToListeners(targetMode);
            });
            writer.join();
            MemoryBlock saved;
            std::thread syncer([&] { p.syncScale(); });
            p.getStateInformation(saved);
            syncer.join();

            MidiScaleRemapper q;
            q.setStateInformation(saved.getData(), static_cast<int>(saved.getSize()));
            q.prepareToPlay(48000, 64);
            const auto expectedPitch = (iter % 2 == 0) ? 49 : 50;
            const auto played = process(q, {on(1, 50), off(5, 50)});
            if (played.size() != 2 || played[0].message.getNoteNumber() != expectedPitch) ++mismatches;
            q.releaseResources();
        }
        expectPitch("concurrent save + syncScale never loses intervals", mismatches, 0);
        p.releaseResources();
    }

    // #02: Same automation gives identical notes with or without a 20 Hz syncScale tick in between.
    {
        auto runSequence = [](bool tickBetween) {
            MidiScaleRemapper p;
            p.prepareToPlay(48000, 64);
            // Off-message-thread mode = 0 (Locrian: interval0 = 1)
            std::thread([&] {
                p.getParameters()[3]->setValue(0.0f);
                p.getParameters()[3]->sendValueChangedMessageToListeners(0.0f);
            }).join();
            if (tickBetween) p.syncScale();
            // Simulate VST3 wrapper's equality check before setValueNotifyingHost(1/11) for interval0 = 2.
            auto* interval0 = p.getParameters()[6];
            const float twoNorm = 1.0f / 11.0f;
            if (!approximatelyEqual(interval0->getValue(), twoNorm)) {
                std::thread([&] { interval0->setValueNotifyingHost(twoNorm); }).join();
            }
            p.syncScale();
            const auto out = process(p, {on(1, 50), off(5, 50)});
            p.releaseResources();
            return out.empty() ? -1 : out[0].message.getNoteNumber();
        };
        const int withoutTick = runSequence(false);
        const int withTick = runSequence(true);
        expectPitch("mode=0 then interval0=2 without tick plays 50", withoutTick, 50);
        expectPitch("mode=0 then interval0=2 with tick matches without tick", withTick, withoutTick);

        // Reverse order: interval0=2 (already 2 on Major) then mode=0 -> Locrian wins (49).
        MidiScaleRemapper rev;
        rev.prepareToPlay(48000, 64);
        std::thread([&] {
            rev.getParameters()[6]->setValueNotifyingHost(1.0f / 11.0f);
            rev.getParameters()[3]->setValue(0.0f);
            rev.getParameters()[3]->sendValueChangedMessageToListeners(0.0f);
        }).join();
        rev.syncScale();
        const auto revOut = process(rev, {on(1, 50), off(5, 50)});
        expectPitch("interval0=2 then mode=0 lets mode win", revOut.empty() ? -1 : revOut[0].message.getNoteNumber(), 49);
        rev.releaseResources();
    }

    // #05: Queued Next/Previous commands are invalidated by restore (even with identical settings)
    // and never popped from a background thread.
    {
        MidiScaleRemapper p;
        p.prepareToPlay(48000, 64);
        p.presetNavigation().set({true, 0, "C#", "D#"});
        MemoryBlock saved;
        p.getStateInformation(saved);
        // Queue Next (D#4 = 63) on audio thread, then restore identical state before applyNavigation().
        process(p, {on(0, 63), off(4, 63)});
        p.setStateInformation(saved.getData(), static_cast<int>(saved.getSize()));
        expectPitch("restore invalidates stale queued navigation command", p.applyNavigation(), 0);
        const auto afterRestore = process(p, {on(0, 50), off(4, 50)});
        expectPitch("scale stays Major after restore + applyNavigation", afterRestore.empty() ? -1 : afterRestore[0].message.getNoteNumber(), 50);

        // Channel change while enabled also invalidates stale commands.
        process(p, {on(0, 63), off(4, 63)});
        p.presetNavigation().set({true, 2, "C#", "D#"});
        expectPitch("channel change invalidates stale queued navigation command", p.applyNavigation(), 0);

        // Background disable + re-enable keeps single-reader discipline and drops stale commands.
        process(p, {on(0, 63, 2), off(4, 63, 2)});
        std::thread([&] { p.presetNavigation().set({false, 2, "C#", "D#"}); }).join();
        p.presetNavigation().set({true, 2, "C#", "D#"});
        expectPitch("disable/re-enable drops prior queued command", p.applyNavigation(), 0);
        p.releaseResources();
    }

    // #08: PresetLibrary::importFromJson supports stream-based import (used on iOS).
    {
        scale_remapper::ProfileFile::useFreshTestProfile();
        scale_remapper::PresetLibrary lib;
        scale_remapper::PresetLibrary::MergeReport report;
        const String json = R"({"version":1,"presets":[{"name":"StreamScale","intervals":[3,2,2,3,2]}]})";
        expectPitch("importFromJson succeeds", lib.importFromJson(json, report).wasOk(), true);
        expectPitch("importFromJson added 1 preset", report.added, 1);
    }

    // #13: NavigationSettings::fromState rejects missing/non-numeric fields instead of enabling Any channel.
    {
        using Settings = scale_remapper::NavigationSettings;
        auto makeValid = [] { return Settings{true, 3, "C#", "D#"}.toState(); };
        {
            auto s = makeValid();
            s.removeProperty("channel", nullptr);
            expectPitch("missing channel falls back to Off", Settings::fromState(s).enabled, false);
        }
        {
            auto s = makeValid();
            s.setProperty("channel", "abc", nullptr);
            expectPitch("non-numeric channel falls back to Off", Settings::fromState(s).enabled, false);
        }
        {
            auto s = makeValid();
            s.setProperty("enabled", "2", nullptr);
            expectPitch("enabled outside 0/1 falls back to Off", Settings::fromState(s).enabled, false);
        }
        {
            auto s = makeValid();
            s.setProperty("channel", 0, nullptr);
            const auto parsed = Settings::fromState(s);
            expectPitch("explicit channel 0 stays valid Any", parsed.enabled && parsed.channel == 0, true);
        }
    }
}

// Re-review of PR #10 (R01-R03, R07): restore before a sync tick, lock order, a tick that races a
// manual edit, and a navigation command recognised under the old rules.
void testPr10Rereview() {
    auto pitchOf = [](MidiScaleRemapper& p) {
        const auto out = process(p, {on(1, 50), off(5, 50)});
        return out.empty() ? -1 : out[0].message.getNoteNumber();
    };
    auto setModeOffThread = [](MidiScaleRemapper& p, float value) {
        std::thread([&] { p.getParameters()[3]->setValue(value); p.getParameters()[3]->sendValueChangedMessageToListeners(value); }).join();
    };
    auto interval0 = [](MidiScaleRemapper& p) { return static_cast<AudioParameterInt*>(p.getParameters()[6])->get(); };

    // R01: loading a saved Major while a Locrian selection waits for its tick must play Major, and
    // again after the tick, in the same instance and in a fresh one.
    for (const bool tickBefore : {false, true}) {
        MidiScaleRemapper p;
        p.prepareToPlay(48000, 64);
        MemoryBlock major;
        p.getStateInformation(major);
        setModeOffThread(p, 0.0f);
        if (tickBefore) p.syncScale();
        expectPitch("R01 Locrian before restore", pitchOf(p), 49);
        p.setStateInformation(major.getData(), static_cast<int>(major.getSize()));
        expectPitch(tickBefore ? "R01 restore after tick plays Major" : "R01 restore before tick plays Major", pitchOf(p), 50);
        p.syncScale();
        expectPitch("R01 Major survives the next tick", pitchOf(p), 50);
        expectPitch("R01 interval0 is the saved one", interval0(p), 2);
        MemoryBlock again;
        p.getStateInformation(again);
        MidiScaleRemapper q;
        q.setStateInformation(again.getData(), static_cast<int>(again.getSize()));
        q.prepareToPlay(48000, 64);
        expectPitch("R01 saving after restore plays Major elsewhere", pitchOf(q), 50);
        p.releaseResources();
        q.releaseResources();
    }

    // The body runs on this thread (the message thread inside a GUI scope). A watchdog fails the run
    // instead of hanging the suite when it never finishes.
    auto finishesWithin = [](const char* name, const std::function<void()>& body) {
        auto done = std::make_shared<std::atomic<bool>>(false);
        std::thread([done, name] {
            for (int i = 0; i < 100 && !*done; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if (*done) return;
            std::printf("FAIL  %s (did not finish in 10 s)\nPASS=%d FAIL=%d\n", name, passes, failures + 1);
            std::fflush(stdout);
            std::_Exit(1);
        }).detach();
        body();
        *done = true;
        expectPitch(name, true, true);
    };

    // R02: a UI-thread parameter change that is inside its listener callback must not wait for the
    // lock a concurrent restore holds while it notifies the same parameter.
    {
    ScopedJuceInitialiser_GUI gui;  // This thread becomes the message thread: the UI change below runs on it.
    finishesWithin("R02 restore and a UI mode change do not deadlock", [&] {
        MidiScaleRemapper donor;
        donor.getParameters()[3]->setValueNotifyingHost(0.45f);
        MemoryBlock saved;
        donor.getStateInformation(saved);
        MidiScaleRemapper p;
        std::atomic<bool> entered{false}, resume{false};
        scale_remapper::ScaleState::afterDeriveHook = [&] {
            if (entered.exchange(true)) return;
            while (!resume) std::this_thread::yield();
        };
        auto* mode = p.getParameters()[3];
        std::thread loader([&] {
            while (!entered) std::this_thread::yield();
            p.setStateInformation(saved.getData(), static_cast<int>(saved.getSize()));
        });
        std::thread release([&] {
            while (!entered || mode->getValue() < 0.4f) std::this_thread::yield();
            resume = true;
        });
        mode->setValueNotifyingHost(0.0f);
        loader.join();
        release.join();
        scale_remapper::ScaleState::afterDeriveHook = nullptr;
    });
    }

    // R03: a manual interval edit that lands while a tick is about to announce the previous
    // derived step wins, in this instance and in a saved copy.
    {
        MidiScaleRemapper p;
        p.prepareToPlay(48000, 64);
        setModeOffThread(p, 0.0f);  // Locrian: interval0 = 1 waits for its announcement
        expectPitch("R03 Locrian pending", pitchOf(p), 49);
        std::atomic<bool> edited{false};
        scale_remapper::ScaleState::beforeAnnounceHook = [&](size_t slot) {
            if (slot != 0 || edited.exchange(true)) return;
            std::thread([&] { p.getParameters()[6]->setValueNotifyingHost(1.0f / 11.0f); }).join();
        };
        p.syncScale();
        scale_remapper::ScaleState::beforeAnnounceHook = nullptr;
        p.syncScale();
        expectPitch("R03 the edit ran inside the tick", edited.load(), true);
        expectPitch("R03 the later manual edit wins", pitchOf(p), 50);
        expectPitch("R03 interval0 stays 2", interval0(p), 2);
        MemoryBlock saved;
        p.getStateInformation(saved);
        MidiScaleRemapper q;
        q.setStateInformation(saved.getData(), static_cast<int>(saved.getSize()));
        q.prepareToPlay(48000, 64);
        expectPitch("R03 the saved copy agrees", pitchOf(q), 50);
        p.releaseResources();
        q.releaseResources();
    }

    // Save and restore may run after the scale listener, before APVTS has seen Mode.
    for (bool loading : {false, true}) {
        MidiScaleRemapper p, q;
        p.prepareToPlay(48000, 64);
        q.prepareToPlay(48000, 64);
        MemoryBlock major, during;
        p.getStateInformation(major);
        finishesWithin("state transfer inside Mode listener completes", [&] {
            scale_remapper::ScaleState::afterDeriveHook = [&] {
                std::thread([&] {
                    if (loading) p.setStateInformation(major.getData(), static_cast<int>(major.getSize()));
                    else p.getStateInformation(during);
                }).join();
            };
            p.getParameters()[3]->setValueNotifyingHost(0.0f);
            scale_remapper::ScaleState::afterDeriveHook = nullptr;
        });
        p.syncScale();
        if (loading) p.getStateInformation(during);
        q.setStateInformation(during.getData(), static_cast<int>(during.getSize()));
        for (auto* instance : {&p, &q}) {
            expectPitch("Mode and intervals transfer together",
                        approximatelyEqual(instance->getParameters()[3]->getValue(), loading ? 0.17f : 0.0f), true);
            expectPitch("state transfer plays the selected scale", pitchOf(*instance), loading ? 50 : 49);
        }
        p.releaseResources();
        q.releaseResources();
    }

    {
        MidiScaleRemapper p;
        std::atomic<bool> stop{false};
        std::thread writer([&] {
            while (!stop) {
                p.getParameters()[3]->setValueNotifyingHost(0.0f);
                p.getParameters()[3]->setValueNotifyingHost(0.17f);
            }
        });
        int mixed = 0;
        for (int i = 0; i < 500; ++i) {
            MemoryBlock data;
            p.getStateInformation(data);
            const auto xml = AudioProcessor::getXmlFromBinary(data.getData(), static_cast<int>(data.getSize()));
            const auto tree = ValueTree::fromXml(*xml);
            const float mode = tree.getChildWithProperty("id", "mode")["value"];
            const int first = tree.getChildWithProperty("id", "interval0")["value"];
            if (first != (mode < 0.1f ? 1 : 2)) ++mixed;
        }
        stop = true;
        writer.join();
        expectPitch("concurrent automation and save never mix two selections", mixed, 0);
    }

    // An edit after reading the value to announce must not suppress the NEXT selection.
    {
        MidiScaleRemapper p, q;
        p.prepareToPlay(48000, 64);
        q.prepareToPlay(48000, 64);
        setModeOffThread(p, 0.0f);
        bool edited = false;
        scale_remapper::ScaleState::afterReadHook = [&](size_t slot) {
            if (slot != 0 || edited) return;
            edited = true;
            std::thread([&] { p.getParameters()[6]->setValueNotifyingHost(2.0f / 11.0f); }).join();
        };
        p.syncScale();
        scale_remapper::ScaleState::afterReadHook = nullptr;
        auto checkRoundTrip = [&](int pitch) {
            MemoryBlock data;
            p.getStateInformation(data);
            q.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
            expectPitch("interval edit and subsequent navigation sound correctly", pitchOf(p), pitch);
            expectPitch("interval edit and subsequent navigation survive save", pitchOf(q), pitch);
        };
        checkRoundTrip(51);
        setModeOffThread(p, 0.01f);
        checkRoundTrip(49);
        p.syncScale();
        p.syncScale();
        checkRoundTrip(49);
        expectPitch("APVTS received the next selection", p.scaleIntervalCacheForTest(), 1);
        p.releaseResources();
        q.releaseResources();
    }

    // R07: a command recognised under the old rules is stale once the rules change, however late it is queued.
    {
        scale_remapper::PresetNavigation navigation;
        navigation.set({true, 0, "C#", "D#"});
        const auto detected = navigation.detect(1, 63);
        expectPitch("R07 Next detected", detected.direction, 1);
        navigation.set({true, 2, "C#", "D#"});
        navigation.push(detected);
        expectPitch("R07 stale detection is dropped", navigation.pop().has_value(), false);
        const auto fresh = navigation.detect(2, 63);
        navigation.push(fresh);
        const auto popped = navigation.pop();
        expectPitch("R07 fresh detection is kept", popped.has_value() && *popped == 1, true);
    }

    // The 12 -> 5 tone path: the custom tail is overwritten by the 12-tone scale, with or without a tick between.
    for (const bool tick : {false, true}) {
        MidiScaleRemapper p;
        auto step6 = [&] { return static_cast<AudioParameterInt*>(p.getParameters()[12])->get(); };
        p.getParameters()[12]->setValueNotifyingHost(3.0f / 11);
        std::thread([&] { p.getParameters()[1]->setValue(1.0f); p.getParameters()[1]->sendValueChangedMessageToListeners(1.0f); }).join();
        if (tick) p.syncScale();
        std::thread([&] { p.getParameters()[1]->setValue(4.0f / 11); p.getParameters()[1]->sendValueChangedMessageToListeners(4.0f / 11); }).join();
        p.syncScale();
        expectPitch(tick ? "tail after 12 then 5 tones, ticked" : "tail after 12 then 5 tones, unticked", step6(), 1);
    }
}

void testPr10EditorRegressions() {
    auto findById = [](Component& root, const String& id) -> Component* {
        if (root.getComponentID() == id) return &root;
        for (int i = 0; i < root.getNumChildComponents(); ++i) {
            auto* child = root.getChildComponent(i);
            if (child->getComponentID() == id) return child;
            if (auto* nested = child->findChildWithID(id)) return nested;
        }
        return nullptr;
    };

    // #03: Export overwrite confirmation for existing JSON, missing ext, other ext, cancel, and active profile protection.
    {
        scale_remapper::ProfileFile::useFreshTestProfile();
        MidiScaleRemapper p;
        std::unique_ptr<AudioProcessorEditor> base(p.createEditor());
        auto* editor = dynamic_cast<CustomEditor*>(base.get());
        editor->setVisible(true);
        pressEditorButton(*editor, "Explore");
        pressEditorButton(*editor, "ManagePresets", editor->findChildWithID("PresetFilters"));

        const auto tempDir = File::getSpecialLocation(File::tempDirectory)
                                 .getChildFile("sr-export-test-" + Uuid().toDashedString());
        tempDir.createDirectory();
        const auto mixJson = tempDir.getChildFile("mix.json");
        mixJson.replaceWithText("prior");

        // Existing .json without dialog confirmation -> arms overwrite, leaves bytes untouched.
        editor->completePresetFileForTest(mixJson, true);
        expectPitch("existing json untouched before confirmation", mixJson.loadFileAsString() == "prior", true);
        // Cancel via ClosePresetActions leaves bytes untouched.
        pressEditorButton(*editor, "ClosePresetActions", editor->findChildWithID("PresetActions"));
        expectPitch("cancel overwrite leaves bytes untouched", mixJson.loadFileAsString() == "prior", true);

        // Input without extension -> normalizes to mix.json, arms overwrite, leaves bytes untouched.
        pressEditorButton(*editor, "ManagePresets", editor->findChildWithID("PresetFilters"));
        editor->completePresetFileForTest(tempDir.getChildFile("mix"), true);
        expectPitch("missing ext does not silently overwrite existing json", mixJson.loadFileAsString() == "prior", true);

        // Input with different extension -> normalizes to mix.json, arms overwrite, leaves bytes untouched.
        editor->completePresetFileForTest(tempDir.getChildFile("mix.txt"), true);
        expectPitch("other ext does not silently overwrite existing json", mixJson.loadFileAsString() == "prior", true);

        // Confirm overwrite by clicking ExportPresets while armed.
        pressEditorButton(*editor, "ExportPresets", editor->findChildWithID("PresetActions"));
        expectPitch("confirmed overwrite writes json", mixJson.loadFileAsString().contains("\"presets\""), true);

        // Active profile presets.json cannot be overwritten as an export side effect.
        scale_remapper::PresetLibrary profileLib;
        scale_remapper::PresetLibrary::MergeReport mr;
        profileLib.add({"KeepMe", {2, 2, 1, 2, 2, 2, 1}}, mr);
        const auto beforeProfile = profileLib.path().loadFileAsString();
        editor->completePresetFileForTest(profileLib.path().withFileExtension(""), true);
        expectPitch("active profile file refused as export target", profileLib.path().loadFileAsString() == beforeProfile, true);

        tempDir.deleteRecursively();
    }

    // #06: Open editor applies restored view state and does not write old view back on resize.
    {
        scale_remapper::ProfileFile::useFreshTestProfile();
        MidiScaleRemapper p;
        std::unique_ptr<AudioProcessorEditor> base(p.createEditor());
        auto* editor = dynamic_cast<CustomEditor*>(base.get());
        editor->setVisible(true);
        pressEditorButton(*editor, "Explore");
        editor->setSize(800, 800);
        editor->timerCallback();
        MemoryBlock exploreState;
        p.getStateInformation(exploreState);

        pressEditorButton(*editor, "Play");
        editor->setSize(550, 750);
        editor->timerCallback();

        // Restore Explore 800x800 while editor stays open.
        p.setStateInformation(exploreState.getData(), static_cast<int>(exploreState.getSize()));
        editor->timerCallback();
        expectPitch("open editor restores size from state", editor->getWidth() == 800 && editor->getHeight() == 800, true);
        editor->setSize(560, 750);
        editor->timerCallback();
        MemoryBlock afterResize;
        p.getStateInformation(afterResize);
        auto xml = AudioProcessor::getXmlFromBinary(afterResize.getData(), static_cast<int>(afterResize.getSize()));
        auto* viewXml = xml ? xml->getChildByName("EditorView") : nullptr;
        expectPitch("resize after restore preserves restored exploring=1",
                    viewXml != nullptr && viewXml->getIntAttribute("exploring", 0) == 1, true);
    }

    // R08: a layout pass between a restore and the next timer tick must not write the stale view back.
    {
        scale_remapper::ProfileFile::useFreshTestProfile();
        MidiScaleRemapper p;
        std::unique_ptr<AudioProcessorEditor> base(p.createEditor());
        auto* editor = dynamic_cast<CustomEditor*>(base.get());
        editor->setVisible(true);
        pressEditorButton(*editor, "Explore");
        editor->setSize(800, 800);
        editor->timerCallback();
        MemoryBlock exploreState;
        p.getStateInformation(exploreState);
        pressEditorButton(*editor, "Play");
        editor->setSize(550, 750);
        editor->timerCallback();

        p.setStateInformation(exploreState.getData(), static_cast<int>(exploreState.getSize()));
        editor->setSize(560, 750);  // Before the tick that applies the restored view.
        editor->timerCallback();
        MemoryBlock after;
        p.getStateInformation(after);
        auto xml = AudioProcessor::getXmlFromBinary(after.getData(), static_cast<int>(after.getSize()));
        auto* view = xml ? xml->getChildByName("EditorView") : nullptr;
        expectPitch("R08 restored Explore view survives an early resize",
                    view != nullptr && view->getIntAttribute("exploring", 0) == 1 && view->getIntAttribute("width", 0) == 800, true);
        expectPitch("R08 editor shows the restored view", editor->getWidth() == 800 && editor->getHeight() == 800, true);
    }

    // #07: Host receives nonParameterStateChanged notifications for user edits, not open/restore.
    {
        scale_remapper::ProfileFile::useFreshTestProfile();
        struct DirtyListener final : AudioProcessorListener {
            int dirtyCount = 0;
            void audioProcessorParameterChanged(AudioProcessor*, int, float) override {}
            void audioProcessorChanged(AudioProcessor*, const ChangeDetails& details) override {
                if (details.nonParameterStateChanged) ++dirtyCount;
            }
        } listener;
        MidiScaleRemapper p;
        p.addListener(&listener);
        std::unique_ptr<AudioProcessorEditor> base(p.createEditor());
        auto* editor = dynamic_cast<CustomEditor*>(base.get());
        editor->setVisible(true);
        editor->timerCallback();
        expectPitch("opening editor does not mark host dirty", listener.dirtyCount, 0);

        MemoryBlock clean;
        p.getStateInformation(clean);
        p.setStateInformation(clean.getData(), static_cast<int>(clean.getSize()));
        editor->timerCallback();
        expectPitch("restore does not mark host dirty", listener.dirtyCount, 0);

        // Enable preset keys in Settings -> Keys.
        pressEditorButton(*editor, "Settings");
        auto* appearance = editor->findChildWithID("Appearance");
        pressEditorButton(*editor, "KeysSettings", appearance);
        pressEditorButton(*editor, "KeyCommands", appearance);
        expectPitch("enabling preset keys notifies host dirty", listener.dirtyCount >= 1, true);

        const int beforeColours = listener.dirtyCount;
        pressEditorButton(*editor, "Done", appearance);
        pressEditorButton(*editor, "Colours");
        expectPitch("toggling Colours notifies host dirty", listener.dirtyCount > beforeColours, true);
        p.removeListener(&listener);
    }

    // #09: Minimum window size 460x620 with Details + FilterTones + "blues" keeps >= 1 full result row.
    {
        scale_remapper::ProfileFile::useFreshTestProfile();
        MidiScaleRemapper p;
        std::unique_ptr<AudioProcessorEditor> base(p.createEditor());
        auto* editor = dynamic_cast<CustomEditor*>(base.get());
        editor->setVisible(true);
        editor->setSize(460, 620);
        pressEditorButton(*editor, "Explore");
        pressEditorButton(*editor, "Details");
        pressEditorButton(*editor, "FilterTones", editor->findChildWithID("PresetFilters"));
        auto* search = dynamic_cast<TextEditor*>(findById(*editor, "Search"));
        if (search != nullptr) {
            search->setText("blues", false);
            search->onTextChange();
        }
        editor->resized();
        auto* browser = findById(*editor, "Browser");
        expectPitch("460x620 Explore search reserves at least one full row (46px)",
                    browser != nullptr && browser->getHeight() >= 46, true);
        editor->setSize(460, 680);
        editor->resized();
        expectPitch("460x680 Explore search reserves at least one full row (46px)",
                    browser != nullptr && browser->getHeight() >= 46, true);
    }

    // #14: Unnamed presets and explicit "Untitled scale" are distinguishable in ComboBox and delete confirmation.
    {
        scale_remapper::ProfileFile::useFreshTestProfile();
        scale_remapper::PresetLibrary lib;
        scale_remapper::PresetLibrary::MergeReport mr;
        lib.add({"", {6, 6}}, mr);
        lib.add({"", {4, 4, 4}}, mr);
        lib.add({"Untitled scale", {2, 2, 1, 2, 2, 2, 1}}, mr);

        MidiScaleRemapper p;
        std::unique_ptr<AudioProcessorEditor> base(p.createEditor());
        auto* editor = dynamic_cast<CustomEditor*>(base.get());
        editor->setVisible(true);
        pressEditorButton(*editor, "Explore");
        pressEditorButton(*editor, "ManagePresets", editor->findChildWithID("PresetFilters"));
        auto* actions = editor->findChildWithID("PresetActions");
        auto* combo = dynamic_cast<ComboBox*>(findById(*actions, "UserPresetList"));
        expectPitch("all 3 presets listed", combo != nullptr && combo->getNumItems() == 3, true);
        if (combo != nullptr && combo->getNumItems() == 3) {
            const auto a = combo->getItemText(0), b = combo->getItemText(1), c = combo->getItemText(2);
            expectPitch("unnamed presets have distinct labels with intervals",
                        a != b && b != c && a != c && a.contains("6 6") && b.contains("4 4 4") && c.contains("2 2 1 2 2 2 1"), true);
            combo->setSelectedId(1, sendNotificationSync);
            pressEditorButton(*editor, "DeletePreset", actions);
            auto* report = dynamic_cast<TextEditor*>(findById(*actions, "PresetReport"));
            expectPitch("delete confirmation includes intervals", report != nullptr && report->getText().contains("6 6"), true);
        }
    }

    // #15: Changing style in window B does not overwrite keyboard layout chosen in window A.
    {
        scale_remapper::ProfileFile::useFreshTestProfile();
        MidiScaleRemapper pA, pB;
        std::unique_ptr<AudioProcessorEditor> baseA(pA.createEditor());
        std::unique_ptr<AudioProcessorEditor> baseB(pB.createEditor());
        auto* edA = dynamic_cast<CustomEditor*>(baseA.get());
        auto* edB = dynamic_cast<CustomEditor*>(baseB.get());
        edA->setVisible(true);
        edB->setVisible(true);

        pressEditorButton(*edA, "Settings");
        pressEditorButton(*edA, "SingleKeyboard", edA->findChildWithID("Appearance"));

        pressEditorButton(*edB, "Settings");
        pressEditorButton(*edB, "Star", edB->findChildWithID("Appearance"));

        scale_remapper::AppearancePreferences prefs;
        expectPitch("independent window edits keep both Star and Single",
                    prefs.miniStyle() == "star" && prefs.keyboards() == "single", true);
    }
}

int main(int argc, char** argv) {
    if (argc == 3 && String(argv[1]) == "--snapshots") {
        writeExploreSnapshots(File::getCurrentWorkingDirectory().getChildFile(argv[2]));
        return 0;
    }
    if (argc == 2 && String(argv[1]) == "--editor") {
        testEditorNavigation();
        { ScopedJuceInitialiser_GUI gui; testPresetFilterPersistence(); testPresetActions(); testPresetManagement(); testPresetNavigation(); testPr10EditorRegressions(); }
        std::printf("PASS=%d FAIL=%d\n", passes, failures);
        return failures == 0 ? 0 : 1;
    }
   #if SR_COUNT_ALLOCATIONS
    if (!__sanitizer_install_malloc_and_free_hooks(
            [](const volatile void*, size_t) {
                if (std::this_thread::get_id() == measuredThread) ++allocations;
            }, [](const volatile void*) {})) {
        std::fprintf(stderr, "Could not install allocator counter\n");
        return 1;
    }
    testProcessingCost();
   #endif
    testScaleCatalogue();
    testEditorScales();
    testPresetLibrary();
    testPresetLibraryEditing();
    testLegacyScaleImport();
    testPresetQuery();
    testFactoryCatalog();
    testNamingPriority();
    testIntervalDefaults();
    testLumiProtocol();
    testHostNavigation();
    testConcurrentRestore();
    testAudioThreadNavigation();
    testPendingSteps();
    testKeyboard();
    testUpperBound();
    testSparseScales();
    testMixedBlock();
    testHeldNotes();
    testBypass(false);
    testBypass(true);
    testRetrigger();
    testSharedPitch();
    testPanicAndStop();
    testMapCache();
    testBufferGrowth();
    testPreviewMidi();
    testHostStop();
    testPr10HeadlessRegressions();
    testPr10Rereview();
    std::printf("PASS=%d FAIL=%d\n", passes, failures);
    return failures == 0 ? 0 : 1;
}
