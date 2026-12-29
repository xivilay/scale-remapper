#pragma once

#include <array>
#include <atomic>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

#include "ScaleCatalogue.h"

namespace scale_remapper {
// Navigation is a command, not a permanent link. The interval parameters remain
// the playable, editable and serialisable scale, even for an unknown preset.
//
// The sounding scale is a single packed word. A save also needs the exact host index and mode;
// read those from the same publication, not from APVTS (whose listener may not have run yet).
// Derived parameters change silently for the host wrapper's equality check. Only the message
// thread announces them to listeners, outside the host's automation callback when necessary.
class ScaleState final : private juce::AudioProcessorParameter::Listener {
   public:
    explicit ScaleState(juce::AudioProcessorValueTreeState& parameters)
        : state(parameters),
          tonics(*static_cast<juce::AudioParameterInt*>(state.getParameter("tonics"))),
          index(*static_cast<juce::AudioParameterFloat*>(state.getParameter("index"))),
          mode(*static_cast<juce::AudioParameterFloat*>(state.getParameter("mode"))) {
        for (size_t i = 0; i < steps.size(); ++i) {
            const auto id = "interval" + juce::String(i);
            steps[i] = static_cast<juce::AudioParameterInt*>(state.getParameter(id));
            cachedSteps[i] = state.getRawParameterValue(id);
            steps[i]->addListener(this);
        }
        for (auto& control : navigation) control.parameter.addListener(this);
        publish(tonics.get(), index.get(), mode.get());
    }

    ~ScaleState() override {
        for (auto& control : navigation) control.parameter.removeListener(this);
        for (auto* step : steps) step->removeListener(this);
    }

    int interval(int i) const { return unpack(sounding.load(), static_cast<size_t>(i)); }

    struct Pattern {
        std::array<int, 12> steps{};
        size_t count = 0;
    };

    // Both the keyboard and the MIDI map use the steps that actually sound.
    // A manual edit can close the octave before the requested number of tones.
    Pattern effectiveSteps() const {
        const uint64_t packed = sounding.load();
        Pattern result;
        int remaining = 12;
        const int tones = unpack(packed, steps.size());
        for (int i = 0; i < tones - 1; ++i) {
            const auto slot = static_cast<size_t>(i);
            const int step = unpack(packed, slot);
            if (step >= remaining) break;
            result.steps[result.count++] = step;
            remaining -= step;
        }
        result.steps[result.count++] = remaining;
        return result;
    }

    // The one way to select a scale from the message thread: tonics, index and mode as plain values
    // (tonics) and normalised ones (index, mode). Each changed parameter gets its own host gesture.
    // Repeating the current values is still an explicit selection: the steps are derived again.
    void navigate(int tones, float rawIndex, float rawMode) {
        bool changed = write(tonics, tonics.convertTo0to1(static_cast<float>(tones)));
        changed |= write(index, rawIndex);
        changed |= write(mode, rawMode);
        if (!changed) applySelection();
    }

    // An explicit editor selection may target the existing navigation values
    // after manual steps. Host repetitions still leave those steps alone.
    void applySelection() {
        requestSelection();
        announceChanges(false);
    }

    void syncSteps() {
        announceChanges(false);
        const std::lock_guard<std::recursive_mutex> guard(syncLock);
        const auto mask = std::exchange(renotifyMask, 0u);
        for (size_t i = 0; i < steps.size(); ++i)
            if ((mask & (1u << i)) != 0) announce(i);
    }

    // Non-audio thread only. APVTS still supplies the other parameters and the original XML layout.
    juce::ValueTree copyState() const {
        const std::lock_guard<std::recursive_mutex> guard(syncLock);
        auto snapshot = state.copyState();
        const auto scale = readPublished();
        auto set = [&](const juce::String& id, float value) {
            auto node = snapshot.getChildWithProperty("id", id);
            if (node.isValid()) node.setProperty("value", value, nullptr);
        };
        set("tonics", static_cast<float>(unpack(scale.pattern, steps.size())));
        set("index", scale.index);
        set("mode", scale.mode);
        for (size_t i = 0; i < steps.size(); ++i)
            set("interval" + juce::String(i), static_cast<float>(unpack(scale.pattern, i)));
        return snapshot;
    }

    void restore(const juce::ValueTree& snapshot) {
        const std::lock_guard<std::recursive_mutex> guard(syncLock);
        // Own the publisher across replaceState. Other threads queue their changes without waiting.
        // An ordinary publisher never calls listeners or acquires a lock while it owns this flag.
        uint64_t idle = 0;
        while (!updates.compare_exchange_weak(idle, publishing)) {
            idle = 0;
            std::this_thread::yield();
        }
        const juce::ScopedValueSetter<const ScaleState*> scope(restoringOnThisThread, this);
        state.replaceState(snapshot);
        // replaceState skips values already in its cache. That cache can differ from a silent
        // step or a navigation callback still in flight. Never wait for that callback's listener
        // lock to reconcile navigation: its APVTS listener will read the corrected parameter.
        for (auto& control : navigation) {
            const auto value = control.parameter.convertTo0to1(control.cached.load());
            if (!juce::exactlyEqual(control.parameter.getValue(), value))
                static_cast<juce::AudioProcessorParameter&>(control.parameter).setValue(value);
            control.previous = control.parameter.getValue();
        }
        for (size_t i = 0; i < steps.size(); ++i) {
            const auto value = cachedSteps[i]->load();
            if (steps[i]->get() != juce::roundToInt(value))
                steps[i]->setValueNotifyingHost(steps[i]->convertTo0to1(value));
        }
        renotifyMask = 0;
        finishPublication(true);
    }

   #if defined(SR_TEST_BUILD)
    // Test hooks: run inside the listener callback right after the steps were derived, and
    // just before a derived step is announced. They let a test force a thread interleaving.
    static inline std::function<void()> afterDeriveHook;
    static inline std::function<void(size_t)> beforeAnnounceHook, afterReadHook;
   #endif

   private:
    static int unpack(uint64_t packed, size_t slot) noexcept {
        return static_cast<int>((packed >> (slot * 4)) & 0xFu);
    }

    static uint64_t pack(size_t slot, int value) noexcept {
        return (static_cast<uint64_t>(value) & 0xFu) << (slot * 4);
    }

    struct Snapshot {
        uint64_t pattern;
        float index, mode;
    };

    // Only the non-RT save retries. The audio map always reads one complete pattern, including
    // the tone count in nibble 12. All fields are atomic, also during overlapping reads.
    Snapshot readPublished() const noexcept {
        for (;;) {
            const auto before = revision.load();
            if ((before & 1u) != 0) continue;
            const Snapshot result{sounding.load(), publishedIndex.load(), publishedMode.load()};
            if (revision.load() == before) return result;
        }
    }

    void publish(int tones, float rawIndex, float rawMode) noexcept {
        uint64_t pattern = pack(steps.size(), tones);
        for (size_t i = 0; i < steps.size(); ++i) pattern |= pack(i, steps[i]->get());
        ++revision;
        publishedIndex = rawIndex;
        publishedMode = rawMode;
        sounding = pattern;
        ++revision;
    }

    // The lower 12 nibbles contain queued manual steps (0 = untouched). A selection
    // supersedes earlier edits in its range, not later edits or the unused tail.
    static constexpr uint64_t selection = uint64_t{1} << 48, publishing = selection << 1;
    void requestSelection() noexcept {
        const auto replaced = (uint64_t{1} << (4 * tonics.get())) - 1;
        request(selection, replaced);
    }

    // Exactly one writer drains changes. Competing callbacks hand off without waiting,
    // including when restore owns the publisher. No listener calls in the drain loop.
    void request(uint64_t change, uint64_t replaced) noexcept {
        auto prior = updates.load();
        while (!updates.compare_exchange_weak(prior, (prior & ~replaced) | change)) {}
        if (prior == 0) finishPublication();
    }

    void finishPublication(bool loading = false) noexcept {
        for (;;) {
            const auto changes = updates.exchange(publishing);
            const bool select = (changes & selection) != 0;
            const bool readControls = select || loading;
            const int tones = readControls ? tonics.get() : unpack(sounding.load(), steps.size());
            const float rawIndex = readControls ? index.get() : publishedIndex.load();
            const float rawMode = readControls ? mode.get() : publishedMode.load();
            std::array<std::uint8_t, 12> derived{};
            if (select) derived = catalogue.family(tones, rawIndex).intervals(rawMode);
            for (size_t i = 0; i < steps.size(); ++i) {
                const int manual = unpack(changes, i);
                const int next = manual != 0 ? manual : derived[i];
                if (next != 0 && steps[i]->get() != next)
                    static_cast<juce::AudioProcessorParameter*>(steps[i])
                        ->setValue(steps[i]->convertTo0to1(static_cast<float>(next)));
            }
            publish(tones, rawIndex, rawMode);
            loading = false;
            uint64_t expected = publishing;
            if (updates.compare_exchange_strong(expected, 0)) return;
        }
    }

    // Normalised value; false when it equals the current one (no gesture, no notification).
    static bool write(juce::RangedAudioParameter& parameter, float raw) {
        if (juce::exactlyEqual(raw, parameter.getValue())) return false;
        parameter.beginChangeGesture();
        parameter.setValueNotifyingHost(raw);
        parameter.endChangeGesture();
        return true;
    }

    bool onMessageThread() const {
        auto* manager = juce::MessageManager::getInstanceWithoutCreating();
        return manager != nullptr && manager->isThisTheMessageThread();
    }

    // APVTS itself acknowledges delivery. A second, independently maintained last-notified
    // value can go stale while listeners run and suppress a subsequent navigation event.
    void announceChanges(bool repeat) {
        const std::lock_guard<std::recursive_mutex> guard(syncLock);
        for (size_t i = 0; i < steps.size(); ++i) {
            if (steps[i]->get() == juce::roundToInt(cachedSteps[i]->load())) continue;
           #if defined(SR_TEST_BUILD)
            if (beforeAnnounceHook) beforeAnnounceHook(i);
           #endif
            announce(i);
            if (repeat) renotifyMask |= 1u << i;
        }
    }

    void announce(size_t slot) {
        auto& step = *steps[slot];
        const int sent = step.get();
       #if defined(SR_TEST_BUILD)
        if (afterReadHook) afterReadHook(slot);
       #endif
        const juce::ScopedValueSetter<const ScaleState*> scope(mirroringOnThisThread, this);
        step.sendValueChangedMessageToListeners(step.convertTo0to1(static_cast<float>(sent)));
        const int now = step.get();
        if (now != sent) step.sendValueChangedMessageToListeners(step.convertTo0to1(static_cast<float>(now)));
    }

    void parameterGestureChanged(int parameterIndex, bool starting) override {
        for (auto& control : navigation)
            if (control.parameter.getParameterIndex() == parameterIndex) gestures += starting ? 1 : -1;
    }
    void parameterValueChanged(int parameterIndex, float) override {
        if (restoringOnThisThread == this) return;
        for (size_t i = 0; i < steps.size(); ++i) {
            if (steps[i]->getParameterIndex() != parameterIndex) continue;
            if (mirroringOnThisThread != this) request(pack(i, steps[i]->get()), pack(i, 0xf));
            return;
        }
        for (auto& control : navigation) {
            if (control.parameter.getParameterIndex() != parameterIndex) continue;
            const float value = control.parameter.getValue();
            if (juce::exactlyEqual(control.previous.exchange(value), value)) return;
            requestSelection();
           #if defined(SR_TEST_BUILD)
            if (afterDeriveHook) afterDeriveHook();
           #endif
            if (!onMessageThread()) return;
            // Never wait for restore while holding JUCE's parameter listener lock.
            const std::unique_lock<std::recursive_mutex> guard(syncLock, std::try_to_lock);
            if (guard.owns_lock()) announceChanges(gestures.load() <= 0);
            return;
        }
    }

    struct Control {
        juce::RangedAudioParameter& parameter;
        std::atomic<float>& cached;
        std::atomic<float> previous{parameter.getValue()};
    };

    // Constant-initialised: reading it in the audio thread never allocates.
    static inline thread_local const ScaleState* restoringOnThisThread = nullptr;
    static inline thread_local const ScaleState* mirroringOnThisThread = nullptr;

    const ScaleCatalogue& catalogue = ScaleCatalogue::instance();
    juce::AudioProcessorValueTreeState& state;
    juce::AudioParameterInt& tonics;
    juce::AudioParameterFloat& index;
    juce::AudioParameterFloat& mode;
    Control navigation[3]{{tonics, *state.getRawParameterValue("tonics")},
                          {index, *state.getRawParameterValue("index")},
                          {mode, *state.getRawParameterValue("mode")}};
    std::array<juce::AudioParameterInt*, 12> steps{};
    std::array<std::atomic<float>*, 12> cachedSteps{};
    std::atomic<uint64_t> sounding{0}, revision{0};
    std::atomic<float> publishedIndex{0}, publishedMode{0};
    std::atomic<uint64_t> updates{0};
    std::atomic<int> gestures{0};
    mutable std::recursive_mutex syncLock;
    unsigned renotifyMask = 0;
};
}  // namespace scale_remapper
