#pragma once

#include <array>
#include <atomic>
#include <mutex>

#include "ScaleCatalogue.h"

namespace scale_remapper {
// Navigation is a command, not a permanent link. The interval parameters remain
// the playable, editable and serialisable scale, even for an unknown preset.
//
// A navigation change may arrive on the audio thread (host automation). There it only
// records the derived steps in `pending` (atomics, no allocation, no locks, no parameter
// writes) and effectiveSteps() already plays them. syncSteps() later copies them into the
// interval parameters from the message thread, outside the VST3 wrapper's
// parameter-changed callback, so the controller and the host see the new values.
class ScaleState final : private juce::AudioProcessorParameter::Listener {
   public:
    explicit ScaleState(juce::AudioProcessorValueTreeState& parameters)
        : state(parameters),
          tonics(*static_cast<juce::AudioParameterInt*>(state.getParameter("tonics"))),
          index(*static_cast<juce::AudioParameterFloat*>(state.getParameter("index"))),
          mode(*static_cast<juce::AudioParameterFloat*>(state.getParameter("mode"))) {
        for (size_t i = 0; i < steps.size(); ++i)
            steps[i] = static_cast<juce::AudioParameterInt*>(state.getParameter("interval" + juce::String(i)));
        for (size_t i = 0; i < steps.size(); ++i) {
            stepPrevious[i] = steps[i]->get();
            pending[i] = unset;
            steps[i]->addListener(this);
        }
        for (auto& control : navigation) control.parameter.addListener(this);
    }

    ~ScaleState() override {
        for (auto& control : navigation) control.parameter.removeListener(this);
        for (auto* step : steps) step->removeListener(this);
    }

    int size() const { return tonics.get(); }
    // The step that sounds: a navigation selection not yet written to the parameter wins.
    int interval(int i) const {
        const auto slot = static_cast<size_t>(i);
        const int derived = pending[slot].load();
        return derived != unset ? derived : steps[slot]->get();
    }

    struct Pattern {
        std::array<int, 12> steps{};
        size_t count = 0;
    };

    // Both the keyboard and the MIDI map use the steps that actually sound.
    // A manual edit can close the octave before the requested number of tones.
    Pattern effectiveSteps() const {
        Pattern result;
        int remaining = 12;
        const int tones = size();
        for (int i = 0; i < tones - 1; ++i) {
            const int step = interval(i);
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
    // Message thread, outside any parameter callback: derives and writes right away.
    void applySelection() {
        derive();
        writePending(false);
    }

    // Message thread. Writes derived steps left by the audio thread to the interval parameters and
    // repeats notifications that the VST3 wrapper may have swallowed. Never overwrite the unused tail.
    void syncSteps() {
        writePending(false);
        renotify();
    }

    // Any thread. Puts the steps still waiting in `pending` into a copy of the saved state, so a save
    // carries a selection the host just made. Touches neither the parameters nor `pending`.
    void applyPendingToSnapshot(juce::ValueTree& snapshot) const {
        for (size_t i = 0; i < pending.size(); ++i) {
            const int derived = pending[i].load();
            if (derived == unset) continue;
            const auto id = "interval" + juce::String(static_cast<int>(i));
            for (auto node : snapshot)
                if (node.getProperty("id").toString() == id) node.setProperty("value", static_cast<float>(derived), nullptr);
        }
    }

    bool hasPendingSteps() const {
        for (const auto& slot : pending)
            if (slot.load() != unset) return true;
        return false;
    }

    void restore(const juce::ValueTree& snapshot) {
        // replaceState delivers parameter callbacks in XML order. Remember the
        // navigation values but never derive steps from them during restore.
        restoringOnThisThread = this;
        // The snapshot being restored replaces any selection still waiting to be written.
        for (auto& slot : pending) slot = unset;
        restoring = true;
        state.replaceState(snapshot);
        restoring = false;
        restoringOnThisThread = nullptr;
        // Navigation changed by another thread meanwhile was not the restore:
        // derive the steps from it now instead of dropping the event.
        if (deferred.exchange(false)) deriveNow();
    }

   private:
    static constexpr int unset = -1;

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

    // The message thread has no real-time constraint, so write at once as before. The VST3 wrapper
    // drops notifications raised inside its own parameter callback (which can run on this thread
    // too), so the same values are announced again from the timer, outside that scope.
    void deriveNow() {
        derive();
        // Inside an editor gesture the wrapper is not in its callback, so one write is enough.
        if (onMessageThread()) writePending(gestures.load() <= 0);
    }

    void writePending(bool markForRenotify) {
        const std::lock_guard<std::recursive_mutex> guard(syncLock);
        for (size_t i = 0; i < steps.size(); ++i) {
            int value = pending[i].load();
            if (value == unset) continue;
            const bool changed = steps[i]->get() != value;
            mirroringOnThisThread = this;
            *steps[i] = value;  // Notifies only on change.
            mirroringOnThisThread = nullptr;
            if (changed && markForRenotify) renotifyMask |= 1u << i;
            // A newer selection or a manual edit replaced it meanwhile: keep that one.
            pending[i].compare_exchange_strong(value, unset);
        }
    }

    void renotify() {
        const std::lock_guard<std::recursive_mutex> guard(syncLock);
        const auto mask = renotifyMask.exchange(0);
        for (size_t i = 0; i < steps.size(); ++i) {
            if ((mask & (1u << i)) == 0) continue;
            mirroringOnThisThread = this;
            steps[i]->setValueNotifyingHost(steps[i]->getNormalisableRange().convertTo0to1(float(steps[i]->get())));
            mirroringOnThisThread = nullptr;
        }
    }

    // Audio-thread safe: reads atomics and the constant catalogue, writes atomics only.
    void derive() {
        const auto& family = catalogue.family(size(), index.get());
        const auto intervals = family.intervals(mode.get());
        for (int i = 0; i < family.tones; ++i) pending[static_cast<size_t>(i)] = intervals[static_cast<size_t>(i)];
        // A smaller scale leaves the unused tail as the user set it.
        for (size_t i = static_cast<size_t>(family.tones); i < pending.size(); ++i) pending[i] = unset;
    }

    void parameterGestureChanged(int parameterIndex, bool starting) override {
        for (auto& control : navigation)
            if (control.parameter.getParameterIndex() == parameterIndex) gestures += starting ? 1 : -1;
    }
    void parameterValueChanged(int parameterIndex, float) override {
        for (size_t i = 0; i < steps.size(); ++i) {
            if (steps[i]->getParameterIndex() != parameterIndex) continue;
            const int value = steps[i]->get();
            if (stepPrevious[i].exchange(value) == value) return;
            // Our own write of a derived step is not a manual edit; a real edit comes later and wins.
            if (mirroringOnThisThread != this) pending[i] = unset;
            return;
        }
        for (auto& control : navigation) {
            if (control.parameter.getParameterIndex() != parameterIndex) continue;
            const float value = control.parameter.getValue();
            // The audio thread, the message thread and the host's loader may all
            // report changes. Compare and publish in one atomic step.
            if (juce::exactlyEqual(control.previous.exchange(value), value)) return;
            if (restoring) {
                // Our own restore must never derive steps. A change from any other
                // thread is real: apply it once the restore has finished. If that
                // already happened, nobody else will, so apply it here.
                if (restoringOnThisThread != this) {
                    deferred = true;
                    if (!restoring && deferred.exchange(false)) deriveNow();
                }
                return;
            }

            deriveNow();
            return;
        }
    }

    struct Control {
        juce::AudioProcessorParameter& parameter;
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
    Control navigation[3]{{tonics}, {index}, {mode}};
    std::array<juce::AudioParameterInt*, 12> steps{};
    std::array<std::atomic<int>, 12> stepPrevious{};
    std::array<std::atomic<int>, 12> pending{};
    std::atomic<unsigned> renotifyMask{0};
    std::atomic<int> gestures{0};
    std::recursive_mutex syncLock;  // Never taken on the audio thread.
    std::atomic<bool> restoring{false};
    std::atomic<bool> deferred{false};
};
}  // namespace scale_remapper
