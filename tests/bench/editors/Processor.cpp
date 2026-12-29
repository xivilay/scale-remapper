#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>

static_assert(JUCE_MAJOR_VERSION == 9 && JUCE_MINOR_VERSION == 0 && JUCE_BUILDNUMBER == 7);

namespace {
using namespace juce;

// Only the benchmark workload: complete On/Off pairs within each block.
// Not the product's scale mapping or a router for held notes across changes.
void transpose(const MidiBuffer& input, MidiBuffer& output, int shift) {
    output.clear();
    for (auto event : input) {
        auto message = event.getMessage();
        if (message.isNoteOnOrOff()) {
            const int pitch = message.getNoteNumber() + shift;
            if (pitch > 127) continue;
            message.setNoteNumber(pitch);
        }
        output.addEvent(message, event.samplePosition);
    }
}

class Processor final : public AudioProcessor {
public:
    Processor() : AudioProcessor(BusesProperties{}) {}
    int currentRoot() const { return root.load(); }
    void advance() { root.store((currentRoot() + 1) % 12); }

    void prepareToPlay(double, int) override { output.ensureSize(1024); }
    void releaseResources() override {}
    void processBlock(AudioBuffer<float>& audio, MidiBuffer& midi) override {
        audio.clear();
        transpose(midi, output, currentRoot());
        output.swapWith(midi);
    }

    void getStateInformation(MemoryBlock& dest) override {
        const auto value = static_cast<uint8>(currentRoot());
        dest.replaceAll(&value, sizeof(value));
    }
    void setStateInformation(const void* data, int size) override {
        if (size != 1 || data == nullptr) return;
        const auto value = *static_cast<const uint8*>(data);
        if (value < 12) root.store(value);
    }

    AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return true; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const String getProgramName(int) override { return {}; }
    void changeProgramName(int, const String&) override {}

private:
    std::atomic<int> root{0};
    MidiBuffer output;
};

#if JUCE_WEB_BROWSER
#include "WebEditor.h"
#else
#include "NativeEditor.h"
#endif

class Editor final : public AudioProcessorEditor, private Timer {
public:
    explicit Editor(Processor& p) : AudioProcessorEditor(p), model(p), panel(p) {
        setSize(480, 240);
        addAndMakeVisible(panel);
        timerCallback();
        startTimerHz(30);
    }
    void resized() override { panel.setBounds(getLocalBounds()); }

private:
    void timerCallback() override {
        const int value = model.currentRoot();
        if (value != displayed) {
            panel.showRoot(value);
            displayed = value;
        }
    }
    Processor& model;
    Panel panel;
    int displayed = -1;
};

AudioProcessorEditor* Processor::createEditor() { return new Editor(*this); }
} // namespace

AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Processor; }
