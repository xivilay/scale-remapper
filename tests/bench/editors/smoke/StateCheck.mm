// Outside timed runs: restore snapshots with a live editor, then reopen it.
#include <juce_audio_processors/juce_audio_processors.h>
#import <Cocoa/Cocoa.h>
#include <stdexcept>

namespace {
using namespace juce;

void require(bool ok, const char* error) {
    if (!ok) throw std::runtime_error(error);
}

void check(AudioPluginInstance& plugin, int root, int delay = 500) {
    MessageManager::getInstance()->runDispatchLoopUntil(delay);
    AudioBuffer<float> audio(2, 128);
    audio.clear();
    MidiBuffer midi;
    for (int note : {48, 52, 55}) {
        midi.addEvent(MidiMessage::noteOn(1, note, uint8(80)), 0);
        midi.addEvent(MidiMessage::noteOff(1, note), 96);
    }
    plugin.processBlock(audio, midi);
    require(midi.getNumEvents() == 6, "wrong MIDI count");
    int i = 0;
    const int pitches[] = {48, 52, 55};
    for (auto event : midi) {
        const auto msg = event.getMessage();
        require(msg.getNoteNumber() == pitches[i % 3] + root && msg.getChannel() == 1 &&
                (i < 3 ? msg.isNoteOn() && event.samplePosition == 0
                       : msg.isNoteOff() && event.samplePosition == 96), "wrong MIDI after restore/click");
        ++i;
    }
}

void run(const File& path) {
    VST3PluginFormat format;
    OwnedArray<PluginDescription> types;
    format.findAllTypesForFile(types, path.getFullPathName());
    require(types.size() == 1, "expected one VST3");
    String error;
    auto plugin = format.createInstanceFromDescription(*types[0], 48000, 128, error);
    require(plugin != nullptr, error.toRawUTF8());
    plugin->prepareToPlay(48000, 128);
    auto open = [&] {
        std::unique_ptr<AudioProcessorEditor> editor(plugin->createEditorIfNeeded());
        require(editor && editor->getWidth() == 480 && editor->getHeight() == 240, "unexpected editor");
        editor->addToDesktop(ComponentPeer::windowHasTitleBar);
        editor->centreWithSize(480, 240);
        editor->setVisible(true);
        editor->toFront(true);
        MessageManager::getInstance()->runDispatchLoopUntil(3000);
        return editor;
    };
    MemoryBlock zero, one;
    plugin->getStateInformation(zero);
    check(*plugin, 0);
    auto editor = open();
    auto* view = static_cast<NSView*>(editor->getWindowHandle());
    const auto point = [view convertPoint:NSMakePoint(72, view.flipped ? 76 : view.bounds.size.height - 76) toView:nil];
    for (int step = 1; step <= 37; ++step) {
        @autoreleasepool {
            const auto screen = [view.window convertPointToScreen:point];
            const auto hit = [NSWindow windowNumberAtPoint:screen belowWindowWithWindowNumber:0];
            if (hit != view.window.windowNumber)
                std::fprintf(stderr, "Step %d: another window covers the button\n", step);
            for (auto type : {NSEventTypeLeftMouseDown, NSEventTypeLeftMouseUp}) {
                auto* event = [NSEvent mouseEventWithType:type location:point modifierFlags:0
                                          timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:view.window.windowNumber
                                            context:nil eventNumber:0 clickCount:1 pressure:1];
                [view.window sendEvent:event];
            }
            check(*plugin, step % 12, 137);
        }
    }
    plugin->getStateInformation(one);
    for (bool visible : {true, false}) {
        if (!visible) editor.reset();
        plugin->setStateInformation(zero.getData(), (int) zero.getSize());
        check(*plugin, 0);
        plugin->setStateInformation(one.getData(), (int) one.getSize());
        check(*plugin, 1);
    }
    editor = open();
    check(*plugin, 1);
    editor.reset();
    plugin->releaseResources();
}
} // namespace

int main(int argc, char** argv) {
    @autoreleasepool {
        try {
            require(argc == 2, "usage: EditorSmoke plugin.vst3");
            ScopedJuceInitialiser_GUI init;
            [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
            [NSApp finishLaunching];
            run(File::getCurrentWorkingDirectory().getChildFile(argv[1]));
            std::puts("PASS: click, restore 0/1 open and closed, reopen");
        } catch (const std::exception& e) {
            std::fprintf(stderr, "%s\n", e.what());
            return 1;
        }
    }
}
