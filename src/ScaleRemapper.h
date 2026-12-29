#pragma once

#include <array>
#include <atomic>
#include <optional>

#include "CustomEditor.h"
#include "PresetNavigation.h"
#include "ScaleState.h"
#include "lumi/Protocol.h"

const int scaleLength = 12;

namespace scale_remapper {
using NoteMap = std::array<std::optional<int>, 128>;

// Missing entries are unplayable. In particular, MIDI note 0 is not a sentinel.
inline NoteMap makeNoteMap(int baseNote, int root, Span<const int> intervals) {
    NoteMap notes{};
    const int count = static_cast<int>(intervals.size());
    if (intervals.empty() || !isPositiveAndBelow(baseNote, 128)) return notes;

    // Walk from the transposed anchor. Even if it is too high, lower keys can still be playable.
    const int anchor = baseNote + root;
    if (isPositiveAndBelow(anchor, 128)) notes[static_cast<size_t>(baseNote)] = anchor;
    for (int direction : {-1, 1}) {
        int pitch = anchor;
        int step = direction < 0 ? count - 1 : 0;
        for (int key = baseNote + direction; isPositiveAndBelow(key, 128); key += direction) {
            if (MidiMessage::isMidiNoteBlack(key)) continue;
            pitch += direction * intervals[static_cast<size_t>(step)];
            if (isPositiveAndBelow(pitch, 128)) notes[static_cast<size_t>(key)] = pitch;
            step = (step + direction + count) % count;
        }
    }
    return notes;
}
}  // namespace scale_remapper

static AudioProcessorValueTreeState::ParameterLayout createParameterLayout() {
    const int defaultTonics = 7;
    const float defaultIndex = 0.0f;
    const float defaultMode = 0.17f;
    // All twelve host parameters need valid defaults, even beyond the major scale.
    constexpr std::array<int, scaleLength> defaultScaleIntervals{2, 2, 1, 2, 2, 2, 1, 1, 1, 1, 1, 1};

    AudioProcessorValueTreeState::ParameterLayout p;

    p.add(std::make_unique<AudioParameterBool>("transformEnabled", "Enable transform", true));
    p.add(std::make_unique<AudioParameterInt>("tonics", "Tonics Count", 1, scaleLength, defaultTonics));
    p.add(std::make_unique<AudioParameterFloat>("index", "Scale Index", 0.0f, 1.0f, defaultIndex));
    p.add(std::make_unique<AudioParameterFloat>("mode", "Mode Index", 0.0f, 1.0f, defaultMode));
    p.add(std::make_unique<AudioParameterInt>(scale_remapper::baseOctaveId, "Base Octave", 0, 10, 4));
    p.add(std::make_unique<AudioParameterInt>("root", "Root Note", 0, 11, 0));

    for (int i = 0; i < scaleLength; i++) {
        auto istr = std::to_string(i);
        auto defaultInterval = defaultScaleIntervals[i];
        p.add(std::make_unique<AudioParameterInt>("interval" + istr, "Scale Interval " + istr, 1, scaleLength,
                                                  defaultInterval));
    }

    return p;
}

class MidiScaleRemapper : public AudioProcessor, private Timer, private AsyncUpdater {
   public:
    MidiScaleRemapper()
        : AudioProcessor(BusesProperties()), parameters(*this, nullptr, "PARAMETERS", createParameterLayout()) {
        // Announce derived interval changes outside the host automation callback.
        scaleSync.callback = [this] {
            scale.syncSteps();
            syncLumi();
        };
        // A Timer belongs to the message thread. A host may build the instance elsewhere (plug-in
        // scanning, background project load): then the message thread starts it. Without a
        // MessageManager (a headless test) there is nothing to start it on.
        if (onMessageThread()) scaleSync.start();
        else if (MessageManager::getInstanceWithoutCreating() != nullptr) {
            scaleSyncRequested = true;
            triggerAsyncUpdate();
        }
        // Poll for commands only while navigation is on; no timer by default.
        // The host may load state on any thread, but a Timer belongs to the message thread.
        navigation.onEnabledChanged = [this](bool) {
            if (onMessageThread()) syncNavigationTimer();
            else if (MessageManager::getInstanceWithoutCreating() != nullptr) triggerAsyncUpdate();
        };
    }
    ~MidiScaleRemapper() override {
        scaleSync.stopTimer();
        stopTimer();
        cancelPendingUpdate();
        lumi.reset();  // Last one out unloads the program from the device.
    }

    // Message thread. Deliver derived interval notifications to the host.
    void syncScale() { scale.syncSteps(); }
   #if defined(SR_TEST_BUILD)
    int scaleIntervalCacheForTest() { return static_cast<int>(parameters.getRawParameterValue("interval0")->load()); }
   #endif

    // Message thread. This instance's view of the shared LUMI device. Made on first use (the first
    // sync tick or the first editor) and kept as long as the instance, not as long as the window.
    // The detector itself is one per process (SharedResourcePointer) and is released with the last instance.
    Mediator &lumiMediator() {
        if (!lumi) lumi = std::make_unique<Mediator>(parameters);
        return *lumi;
    }

    // Message thread, with or without a window. Answers the device's buttons and sends the lights:
    // the Colors button changes the instance, a changed scale/root/on-off/colours goes to the device.
    // Only the active instance (see DeviceHub) is heard or answered.
    void syncLumi() {
        auto &device = lumiMediator();
        if (device.takeColourToggle()) {
            viewState.toggleColours();
            updateHostDisplay(ChangeDetails{}.withNonParameterStateChanged(true));
        }
        const auto pattern = scale.effectiveSteps();
        lumiFeed.update(device, pattern.steps, pattern.count, rootNote.get(), transformEnabled.get(),
                        viewState.get().colours);
    }

    // Message thread. True while navigation commands are being polled.
    bool isPollingNavigation() const { return isTimerRunning(); }

    scale_remapper::PresetNavigation &presetNavigation() { return navigation; }
    // Message thread. Applies queued Previous / Next commands, also with no editor open.
    int applyNavigation() {
        if (restoringState.load(std::memory_order_acquire)) return 0;
        const int taken = navigator.drain(navigation, filterState.get(), parameters, scale);
        scale.syncSteps();  // Outside any parameter callback: the host sees the new intervals.
        return taken;
    }

   #if defined(SR_TEST_BUILD)
    int mapBuilds = 0;
   #endif

    void prepareToPlay(double, int) override {
        // Room for a full 16-channel panic or a 16 KiB dump plus notes.
        // A reserve, not a limit: larger blocks must still pass through.
        output.ensureSize(32 * 1024);
        reset();
    }
    void releaseResources() override { reset(); }

    // These callbacks have no MIDI output. Release held pitches before the next input.
    void reset() override { ++resetGeneration; }

    // Message thread only. Capture the pitch at mouse-down, independent of
    // later changes to the scale, root and octave. A missing key is mouse-up.
    void previewKey(std::optional<int> key) {
        const auto generation = resetGeneration.load();
        if (previewPressed) {
            enqueuePreview({generation, std::nullopt});
            previewPressed = false;
        }
        // Always leave room for the matching release, even if the host stalls.
        if (!key || !isPositiveAndBelow(*key, 24) || !transformEnabled.get() || previewQueue.getFreeSpace() < 2)
            return;
        const auto pattern = scale.effectiveSteps();
        const auto pitches = scale_remapper::makeNoteMap(0, rootNote.get(), {pattern.steps.data(), pattern.count});
        const auto relative = pitches[static_cast<size_t>(*key)];
        if (!relative) return;
        const int pitch = baseOctave.get() * scaleLength + *relative;
        if (!isPositiveAndBelow(pitch, 128)) return;
        enqueuePreview({generation, pitch});
        previewPressed = true;
    }

    void processBlock(AudioBuffer<float> &buffer, MidiBuffer &midiMessages) override {
        buffer.clear();
        processMidi(midiMessages, transformEnabled.get());
    }

    using AudioProcessor::processBlockBypassed;
    void processBlockBypassed(AudioBuffer<float> &buffer, MidiBuffer &midiMessages) override {
        buffer.clear();
        processMidi(midiMessages, false);
    }

    AudioProcessorEditor *createEditor() override {
        return new CustomEditor(*this, parameters, scale, filterState, navigation, viewState, lumiMediator(), [this](std::optional<int> key) { previewKey(key); });
    }

    const String getName() const override { return ProjectInfo::projectName; }

    bool hasEditor() const override { return true; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return true; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const String getProgramName(int) override { return {}; }
    void changeProgramName(int, const String &) override {}

    double getTailLengthSeconds() const override { return 0; }

    void getStateInformation(MemoryBlock &destData) override {
        // Use the published scale even when APVTS has not received its callbacks yet.
        auto state = scale.copyState();
        state.addChild(filterState.get().toState(), -1, nullptr);
        state.addChild(navigation.get().toState(), -1, nullptr);
        state.addChild(viewState.toState(), -1, nullptr);
        std::unique_ptr<XmlElement> xml(state.createXml());
        copyXmlToBinary(*xml, destData);
    }

    void setStateInformation(const void *data, int sizeInBytes) override {
        std::unique_ptr<XmlElement> xmlState(getXmlFromBinary(data, sizeInBytes));

        if (xmlState == nullptr || !xmlState->hasTagName(parameters.state.getType())) return;
        restoringState.store(true, std::memory_order_release);
        const struct RestoreGuard {
            std::atomic<bool> &flag;
            ~RestoreGuard() { flag.store(false, std::memory_order_release); }
        } restoreGuard{restoringState};

        auto snapshot = ValueTree::fromXml(*xmlState);
        const auto type = scale_remapper::PresetQuery::stateType();
        filterState.set(scale_remapper::PresetQuery::fromState(snapshot.getChildWithName(type)));
        // A missing, unknown or unusable node restores the default: navigation Off.
        const auto navigationType = scale_remapper::NavigationSettings::stateType();
        navigation.restore(scale_remapper::NavigationSettings::fromState(snapshot.getChildWithName(navigationType)));
        // A missing or unusable node leaves the defaults (the size and modes older projects always had).
        const auto viewType = scale_remapper::EditorViewState::stateType();
        viewState.restore(scale_remapper::EditorViewState::fromState(snapshot.getChildWithName(viewType)));
        // The optional UI state is not part of APVTS or scale restoration.
        for (const auto &optional : {type, navigationType, viewType})
            for (auto node = snapshot.getChildWithName(optional); node.isValid(); node = snapshot.getChildWithName(optional))
                snapshot.removeChild(node, nullptr);
        scale.restore(snapshot);
        navigation.invalidate();
    }

   private:
    struct MapKey {
        int baseNote, root;
        std::array<int, scaleLength> steps{};
    };

    void updateNoteMap() {
        const auto pattern = scale.effectiveSteps();
        MapKey current{baseOctave.get() * scaleLength, rootNote.get(), pattern.steps};

        if (cached.baseNote == current.baseNote && cached.root == current.root && cached.steps == current.steps)
            return;

       #if defined(SR_TEST_BUILD)
        ++mapBuilds;
       #endif
        notesMap = scale_remapper::makeNoteMap(current.baseNote, current.root, {current.steps.data(), pattern.count});
        cached = current;
    }

    std::optional<int> getTransformedNote(int noteIndex) {
        if (MidiMessage::isMidiNoteBlack(noteIndex)) return std::nullopt;
        if (!mapCheckedThisBlock) {
            updateNoteMap();
            mapCheckedThisBlock = true;
        }
        return notesMap[static_cast<size_t>(noteIndex)];
    }

    struct ChannelNotes {
        scale_remapper::NoteMap pitchForKey{};
        std::array<int, 128> owners{};

        int &ownerCount(int pitch) { return owners[static_cast<size_t>(pitch)]; }

        void releasePitch(int pitch, int channel, uint8 velocity, int offset, MidiBuffer &dest) {
            if (--ownerCount(pitch) == 0) dest.addEvent(MidiMessage::noteOff(channel, pitch, velocity), offset);
        }

        void release(int key, int channel, uint8 velocity, int offset, MidiBuffer &dest) {
            auto &pitch = pitchForKey[static_cast<size_t>(key)];
            if (!pitch) return;
            releasePitch(*pitch, channel, velocity, offset, dest);
            pitch.reset();
        }
    };

    ChannelNotes &notesForChannel(int channel) { return channels[static_cast<size_t>(channel - 1)]; }

    void routeNote(MidiMessage message, int offset, bool transform) {
        const int channel = message.getChannel();
        const int key = message.getNoteNumber();
        if (!isPositiveAndBelow(key, 128)) return;

        auto &notes = notesForChannel(channel);
        auto &pitch = notes.pitchForKey[static_cast<size_t>(key)];
        if (message.isNoteOn()) {
            // A repeated key releases its old route even if the new press is muted.
            notes.release(key, channel, 0, offset, output);
            // Command keys act only while remapping, never sound, and release silently.
            if (const auto detected = transform ? navigation.detect(channel, key) : decltype(navigation.detect(0, 0)){};
                detected.direction != 0) {
                navigation.push(detected);
                return;
            }
            pitch = transform ? getTransformedNote(key) : key;
            // Different keys can converge on one sounding pitch after a parameter change.
            if (!pitch || ++notes.ownerCount(*pitch) > 1) return;
        } else if (message.isNoteOff()) {
            notes.release(key, channel, message.getVelocity(), offset, output);
            return;
        } else if (!pitch) {
            return;  // Poly pressure on an inactive key.
        }

        message.setNoteNumber(*pitch);
        output.addEvent(message, offset);
    }

    struct PreviewEvent {
        unsigned generation;
        std::optional<int> pitch;
    };

    void enqueuePreview(PreviewEvent event) {
        const auto slot = previewQueue.write(1);
        jassert(slot.blockSize1 == 1);
        previewEvents[static_cast<size_t>(slot.startIndex1)] = event;
    }

    // Audio thread only. Preview owns a pitch, never an external input key.
    void setPreviewPitch(std::optional<int> pitch) {
        auto &notes = notesForChannel(1);
        if (previewPitch) notes.releasePitch(*previewPitch, 1, 0, 0, output);
        previewPitch = pitch;
        if (pitch && ++notes.ownerCount(*pitch) == 1)
            output.addEvent(MidiMessage::noteOn(1, *pitch, uint8(100)), 0);
    }

    void processPreview(bool transform, bool stopped) {
        const auto pending = previewQueue.read(previewQueue.getNumReady());
        const auto generation = resetGeneration.load();
        if (processedGeneration != generation || stopped) {
            releaseAll(0);
            processedGeneration = generation;
        }
        if (!transform || stopped) {
            if (previewPitch) setPreviewPitch(std::nullopt);
            return; // consume pending clicks without playing them after bypass
        }
        pending.forEach([&](int index) {
            const auto &event = previewEvents[static_cast<size_t>(index)];
            if (event.generation == generation) setPreviewPitch(event.pitch);
        });
    }

    void releaseAll(int offset) {
        previewPitch.reset();
        for (int channel = 1; channel <= 16; ++channel) {
            auto &notes = notesForChannel(channel);
            for (int pitch = 0; pitch < 128; ++pitch) {
                if (notes.ownerCount(pitch) > 0) output.addEvent(MidiMessage::noteOff(channel, pitch), offset);
            }
            notes = {};
        }
    }

    bool transportStopped() {
        auto *playHead = getPlayHead();
        if (playHead == nullptr) return false;
        const auto position = playHead->getPosition();
        if (!position) return false;
        const bool stopped = wasPlaying && !position->getIsPlaying();
        wasPlaying = position->getIsPlaying();
        return stopped;
    }

    void processMidi(MidiBuffer &input, bool transform) {
        mapCheckedThisBlock = false;
        output.clear();
        processPreview(transform, transportStopped());

        for (const auto metadata : input) {
            const int offset = metadata.samplePosition;
            if (metadata.numBytes > 3) {
                // No routed message is longer than three bytes. Avoid constructing
                // an owning MidiMessage (and a heap allocation) for SysEx.
                output.addEvent(metadata.data, metadata.numBytes, offset);
                continue;
            }
            const auto message = metadata.getMessage();
            if (message.isNoteOnOrOff() || message.isAftertouch()) {
                routeNote(message, offset, transform);
                continue;
            }

            if (message.isAllSoundOff() || message.isAllNotesOff()) {
                if (message.getChannel() == 1) previewPitch.reset();
                notesForChannel(message.getChannel()) = {};
            } else if (message.isMidiStop())
                releaseAll(offset);

            output.addEvent(message, offset);
        }
        // swapWith would give away our reserve on every block. Copy the packed
        // bytes intact, keeping both capacities. Only an expanded result (e.g.
        // retriggers or a panic) may require more room in the host buffer.
        input.clear();
        input.data.addArray(output.data.begin(), output.data.size());
    }

    std::array<ChannelNotes, 16> channels{};
    MidiBuffer output;
    // Single producer (editor), single consumer (audio). The editor can be
    // destroyed between blocks, so the processor owns the queue and routing.
    std::array<PreviewEvent, 33> previewEvents{};
    AbstractFifo previewQueue{static_cast<int>(previewEvents.size())};
    bool previewPressed = false; // message thread
    std::optional<int> previewPitch; // audio thread
    std::atomic<unsigned> resetGeneration{0};
    unsigned processedGeneration = 0;
    bool wasPlaying = false;
    bool mapCheckedThisBlock = false;
    MapKey cached{};
    scale_remapper::NoteMap notesMap{};

    // A slow message-thread timer: the audio thread cannot post messages safely.
    struct ScaleSync : Timer {
        std::function<void()> callback;
        void start() {
            if (!isTimerRunning()) startTimerHz(20);
        }
        void timerCallback() override { callback(); }
    };

    void timerCallback() override { applyNavigation(); }
    static bool onMessageThread() {
        auto *manager = MessageManager::getInstanceWithoutCreating();
        return manager != nullptr && manager->isThisTheMessageThread();
    }

    void handleAsyncUpdate() override {
        if (scaleSyncRequested.exchange(false)) scaleSync.start();
        syncNavigationTimer();
    }
    // Follows the latest settings, so a stale or repeated request is harmless.
    void syncNavigationTimer() {
        if (navigation.get().enabled) {
            if (!isTimerRunning()) startTimerHz(30);
        } else stopTimer();
    }

    scale_remapper::PresetFilterState filterState;
    scale_remapper::PresetNavigation navigation;
    scale_remapper::EditorViewState viewState;
    scale_remapper::PresetNavigator navigator;
    AudioProcessorValueTreeState parameters;
    scale_remapper::ScaleState scale{parameters};
    ScaleSync scaleSync;
    std::atomic<bool> scaleSyncRequested{false};
    std::atomic<bool> restoringState{false};
    std::unique_ptr<Mediator> lumi;
    scale_remapper::lumi::LumiFeed<Mediator> lumiFeed;
    const AudioParameterBool& transformEnabled = *static_cast<AudioParameterBool*>(parameters.getParameter("transformEnabled"));
    const AudioParameterInt& baseOctave =
        *static_cast<AudioParameterInt*>(parameters.getParameter(scale_remapper::baseOctaveId));
    const AudioParameterInt& rootNote = *static_cast<AudioParameterInt*>(parameters.getParameter("root"));

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MidiScaleRemapper)
};
