#pragma once

#include <array>
#include <atomic>
#include <bitset>
#include <functional>
#include <memory>
#include <optional>
#include <juce_audio_processors/juce_audio_processors.h>

#include "ScaleState.h"
#include "editor/EditorScales.h"

namespace scale_remapper {
using KeySet = std::bitset<128>;

struct KeyParse {
    KeySet keys;
    juce::String error;
    bool ok() const { return error.isEmpty(); }
};

// Black keys as a list of tokens, separated by commas, spaces, ';', '&', '+' or '/':
//   C#      every octave          C#4     one octave (C4 = MIDI 60)
//   C#2-5   octaves 2 to 5        61      an exact MIDI note
// Flats are accepted (Db = C#). White keys are rejected: they always play.
inline KeyParse parseKeys(const juce::String& text) {
    KeyParse result;
    const auto fail = [&](const juce::String& message) {
        result.keys.reset();
        result.error = message;
        return result;
    };
    auto tokens = juce::StringArray::fromTokens(
        text.replace(juce::String::fromUTF8("\xE2\x99\xAF"), "#").replace(juce::String::fromUTF8("\xE2\x99\xAD"), "b"),
        " \t\r\n,;&+/", "");
    tokens.removeEmptyStrings();
    if (tokens.isEmpty()) return fail("Enter at least one black key, e.g. C#");

    for (const auto& token : tokens) {
        if (token.containsOnly("0123456789")) {
            if (token.length() > 3 || token.getIntValue() > 127) return fail(token + " is not a MIDI note (0-127)");
            const int note = token.getIntValue();
            if (!juce::MidiMessage::isMidiNoteBlack(note)) return fail(token + " is a white key");
            result.keys.set(static_cast<size_t>(note));
            continue;
        }

        static constexpr int natural[] = {9, 11, 0, 2, 4, 5, 7};  // A..G
        const auto letter = juce::CharacterFunctions::toUpperCase(token[0]);
        if (letter < 'A' || letter > 'G') return fail("Unknown key " + token);
        int pitchClass = natural[letter - 'A'];
        int position = 1;
        if (token[position] == '#') {
            ++pitchClass;
            ++position;
        } else if (token[position] == 'b') {
            --pitchClass;
            ++position;
        }
        pitchClass = (pitchClass + 12) % 12;
        if (!juce::MidiMessage::isMidiNoteBlack(pitchClass)) return fail(token + " is a white key");

        const auto octaves = token.substring(position);
        int low = -1, high = 9;
        if (octaves.isNotEmpty()) {
            const auto number = [&](int& at, int& value) {
                bool negative = false;
                if (octaves[at] == '-') {
                    negative = true;
                    ++at;
                }
                if (!juce::CharacterFunctions::isDigit(octaves[at])) return false;
                int digits = 0;
                value = 0;
                for (; juce::CharacterFunctions::isDigit(octaves[at]); ++at) {
                    if (++digits > 2) return false;
                    value = value * 10 + (octaves[at] - '0');
                }
                if (negative) value = -value;
                return true;
            };
            int at = 0;
            if (!number(at, low)) return fail("Cannot read the octave in " + token);
            high = low;
            if (octaves[at] == '-') {
                ++at;
                if (!number(at, high)) return fail("Cannot read the octave range in " + token);
            }
            if (at != octaves.length()) return fail("Cannot read the octave in " + token);
            if (high < low) std::swap(low, high);
        }
        bool any = false;
        for (int octave = low; octave <= high; ++octave) {
            const int note = 12 * (octave + 1) + pitchClass;
            if (!juce::isPositiveAndBelow(note, 128)) continue;
            result.keys.set(static_cast<size_t>(note));
            any = true;
        }
        if (!any) return fail(token + " is outside the MIDI range");
    }
    return result;
}

// Owned by one plugin instance and saved with its state, never shared by profile.
struct NavigationSettings {
    bool enabled = false;
    int channel = 0;  // 0 = any channel (MPE keyboards play every note on its own channel)
    // Every octave by default: a controller's octave buttons move the notes it sends.
    juce::String previous = "C#", next = "D#";

    bool operator==(const NavigationSettings& other) const {
        return enabled == other.enabled && channel == other.channel && previous == other.previous && next == other.next;
    }

    // Why these settings cannot be used, or an empty string.
    juce::String problem() const {
        if (!juce::isPositiveAndBelow(channel, 17)) return "Channel must be Any or 1-16";
        const auto before = parseKeys(previous), after = parseKeys(next);
        if (!before.ok()) return "Previous: " + before.error;
        if (!after.ok()) return "Next: " + after.error;
        if ((before.keys & after.keys).any()) return "Previous and Next use the same key";
        return {};
    }

    static juce::Identifier stateType() { return "PresetNavigation"; }

    juce::ValueTree toState() const {
        juce::ValueTree state(stateType());
        state.setProperty("version", 1, nullptr);
        state.setProperty("enabled", enabled ? 1 : 0, nullptr);
        state.setProperty("channel", channel, nullptr);
        state.setProperty("previous", previous, nullptr);
        state.setProperty("next", next, nullptr);
        return state;
    }

    // Anything missing, unknown or unusable restores the safe default: Off.
    static NavigationSettings fromState(const juce::ValueTree& state) {
        if (!state.hasType(stateType()) || state.getProperty("version").toString() != "1") return {};
        if (!state.hasProperty("enabled") || !state.hasProperty("channel") ||
            !state.hasProperty("previous") || !state.hasProperty("next"))
            return {};
        const auto enabledText = state.getProperty("enabled").toString().trim();
        if (enabledText != "0" && enabledText != "1") return {};
        const auto channelText = state.getProperty("channel").toString().trim();
        if (channelText.isEmpty() || !channelText.containsOnly("0123456789") || channelText.length() > 2) return {};
        NavigationSettings result;
        result.enabled = enabledText == "1";
        result.channel = channelText.getIntValue();
        result.previous = state.getProperty("previous").toString().trim();
        result.next = state.getProperty("next").toString().trim();
        return result.problem().isEmpty() ? result : NavigationSettings{};
    }
};

// The only data the audio thread reads: a role per key, the channel and a
// small queue of commands. Everything else waits for the message thread.
class PresetNavigation {
   public:
    PresetNavigation() { publish(settings); }

    // Message thread, called when the on/off state changes.
    std::function<void(bool)> onEnabledChanged;

    NavigationSettings get() const {
        const juce::ScopedLock lock(mutex);
        return settings;
    }

    // Unusable settings are refused and leave the current ones in place.
    bool set(NavigationSettings next) {
        next.previous = next.previous.trim();
        next.next = next.next.trim();
        if (next.problem().isNotEmpty()) return false;
        bool toggled = false;
        {
            const juce::ScopedLock lock(mutex);
            if (settings == next) return true;
            toggled = settings.enabled != next.enabled;
            settings = next;
            // Commands queued under previous bindings/channel/enabled state must not apply later.
            // Only the message thread reads the FIFO; invalidate by generation instead of popping here.
            // After publishing: the audio thread reads the generation before the roles, so a command
            // recognised under the old rules always carries a generation that is dropped now.
            publish(settings);
            invalidate();
        }
        if (toggled && onEnabledChanged) onEnabledChanged(next.enabled);
        return true;
    }

    // Restores settings from host state and always invalidates any previously queued commands,
    // even when the restored settings match the current ones.
    void restore(NavigationSettings next) {
        next.previous = next.previous.trim();
        next.next = next.next.trim();
        if (next.problem().isNotEmpty()) next = {};
        bool toggled = false;
        {
            const juce::ScopedLock lock(mutex);
            toggled = settings.enabled != next.enabled;
            settings = next;
            publish(settings);
            invalidate();
        }
        if (toggled && onEnabledChanged) onEnabledChanged(next.enabled);
    }

    // Any thread. Marks every command currently in the FIFO as stale so the message-thread consumer drops it.
    void invalidate() noexcept { generation.fetch_add(1, std::memory_order_acq_rel); }

    // What the audio thread recognised, stamped with the generation read before the rules were.
    struct Detected {
        int direction = 0;  // -1 = Previous, +1 = Next, 0 = an ordinary key.
        uint64_t generation = 0;
    };

    // Audio thread. The generation is read first: rules published after it make the stamp stale.
    Detected detect(int channel, int key) const noexcept {
        const auto gen = generation.load(std::memory_order_acquire);
        if (!active.load() || !juce::isPositiveAndBelow(key, 128)) return {0, gen};
        const int wanted = controlChannel.load();
        if (wanted != 0 && wanted != channel) return {0, gen};
        const auto role = roles[static_cast<size_t>(key)].load();
        return {role == previousRole ? -1 : role == nextRole ? 1 : 0, gen};
    }
    int command(int channel, int key) const noexcept { return detect(channel, key).direction; }
    bool enabled() const noexcept { return active.load(); }

    // Audio thread only (single producer). A full queue drops the newest command.
    void push(const Detected& detected) noexcept {
        const auto slot = queue.write(1);
        if (slot.blockSize1 == 1)
            commands[static_cast<size_t>(slot.startIndex1)] = {detected.generation, static_cast<int8_t>(detected.direction)};
    }
    void push(int direction) noexcept { push(Detected{direction, generation.load(std::memory_order_acquire)}); }

    // Message thread only (single consumer). Drops commands from invalidated generations.
    std::optional<int> pop() {
        for (;;) {
            const auto slot = queue.read(1);
            if (slot.blockSize1 != 1) return {};
            const auto entry = commands[static_cast<size_t>(slot.startIndex1)];
            if (entry.generation == generation.load(std::memory_order_acquire)) return entry.direction;
        }
    }

   private:
    static constexpr uint8_t previousRole = 1, nextRole = 2;

    struct Command {
        uint64_t generation = 0;
        int8_t direction = 0;
    };

    void publish(const NavigationSettings& next) {
        active = false;
        const auto before = parseKeys(next.previous).keys, after = parseKeys(next.next).keys;
        for (size_t key = 0; key < roles.size(); ++key)
            roles[key] = before.test(key) ? previousRole : after.test(key) ? nextRole : uint8_t(0);
        controlChannel = next.channel;
        active = next.enabled;
    }

    mutable juce::CriticalSection mutex;
    NavigationSettings settings;
    std::atomic<uint64_t> generation{1};
    std::atomic<bool> active{false};
    std::atomic<int> controlChannel{0};
    std::array<std::atomic<uint8_t>, 128> roles{};
    std::array<Command, 16> commands{};
    juce::AbstractFifo queue{static_cast<int>(commands.size())};
};

// Message thread. Walks the same sorted result list as the arrows in the editor.
class PresetNavigator {
   public:
    // Applies every queued command in order and returns how many were taken.
    // The parameters argument is no longer needed (ScaleState owns the writes); the signature
    // stays until the caller outside this change can drop it.
    int drain(PresetNavigation& source, const PresetQuery& query, juce::AudioProcessorValueTreeState&,
              ScaleState& scale) {
        auto command = source.pop();
        if (!command) return 0;
        // The editor, another instance or an import may have changed the library. This is a
        // throttled file check (no read unless the file changed) and a cached factory index.
        sync();
        const auto entries = scales.search(scales.validQuery(query));
        int taken = 0;
        for (; command; command = source.pop()) {
            ++taken;
            if (!source.enabled()) continue;
            const auto next = adjacentChoice(entries, ScaleChoice::find(scale.effectiveSteps()), *command);
            if (next) select(scale, *next);
        }
        return taken;
    }

    // The tonic is a separate parameter and stays as it is.
    static void select(ScaleState& scale, ScaleChoice choice) {
        scale.navigate(choice.tones, choice.rawIndex(), choice.rawMode());
    }

    // Warm up when the instance is created, never on a key press: the factory index is built once
    // per process and the personal presets are read once.
    PresetNavigator() { sync(true); }

   private:
    void sync(bool force = false) {
        presets->refresh(library, force);
        if (applied == presets->version()) return;
        applied = presets->version();
        if (const auto latest = presets->presets()) scales.setUserPresets(*latest);
    }

    juce::SharedResourcePointer<UserPresets> presets;
    EditorScales scales = EditorScales::factory();  // Shares the process-wide factory index.
    unsigned applied = 0;
    PresetLibrary library;
};
}  // namespace scale_remapper
