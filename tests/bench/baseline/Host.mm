#include <juce_audio_processors/juce_audio_processors.h>
#import <Cocoa/Cocoa.h>
#include <mach/mach.h>
#include <sys/resource.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {
using namespace juce;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr int rate = 48000, blockSize = 128;

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void dispatch(int ms) {
    MessageManager::getInstance()->runDispatchLoopUntil(ms);
}

double cpuSeconds() {
    rusage usage{};
    require(getrusage(RUSAGE_SELF, &usage) == 0, "getrusage failed");
    return usage.ru_utime.tv_sec + usage.ru_stime.tv_sec +
           (usage.ru_utime.tv_usec + usage.ru_stime.tv_usec) * 1.0e-6;
}

uint64_t residentKiB() {
    mach_task_basic_info_data_t info{};
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    require(task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info), &count)
                == KERN_SUCCESS, "task_info failed");
    return info.resident_size / 1024;
}

// Read all three pitches from VST3 output, not a parameter callback.
struct Chords {
    AudioBuffer<float> audio{2, blockSize};
    MidiBuffer midi;
    std::array<int, 3> notes{};

    int process(AudioPluginInstance& plugin, int previous = -1) {
        audio.clear();
        midi.clear();
        for (int key : {48, 52, 55}) {
            midi.addEvent(MidiMessage::noteOn(1, key, uint8(80)), 0);
            midi.addEvent(MidiMessage::noteOff(1, key), 96);
        }
        plugin.processBlock(audio, midi);
        if (midi.getNumEvents() != 6) return -1;
        int i = 0;
        for (auto event : midi) {
            const auto msg = event.getMessage();
            if (msg.getChannel() != 1) return -1;
            if (i < 3) {
                if (!msg.isNoteOn() || event.samplePosition != 0) return -1;
                notes[i] = msg.getNoteNumber();
            } else if (!msg.isNoteOff() || event.samplePosition != 96 || msg.getNoteNumber() != notes[i - 3]) {
                return -1;
            }
            ++i;
        }
        // The old processor reads root for each Note On. A command can land between
        // notes. Keep that first changed block, but accept only an old prefix and
        // a new suffix. All subsequent blocks must agree on the new root.
        const int root = notes[2] - 55;
        const auto shifts = std::array<int, 3>{notes[0] - 48, notes[1] - 52, root};
        bool changed = false;
        for (int shift : shifts) {
            if (shift == root) changed = true;
            else if (changed || previous < 0 || root == previous || shift != previous) return -1;
        }
        return root;
    }
};

// A paced worker, not an audio device. Only the worker reads/writes the event log until join.
struct Stream {
    struct Change { Clock::time_point time; int root; std::array<int, 3> pitches; };
    std::vector<Change> changes;
    std::atomic<bool> running{true};
    std::atomic<int> blocks{0};
    std::thread worker;

    explicit Stream(AudioPluginInstance* plugin) : worker([this, plugin] {
        Chords chords;
        int last = -1;
        const auto period = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(blockSize / double(rate)));
        auto next = Clock::now();
        while (running) {
            if (plugin != nullptr) {
                const auto root = chords.process(*plugin, last);
                if (root < 0 || root != last) {
                    changes.push_back({Clock::now(), root, chords.notes});
                    if (root < 0 || root > 11) break;
                    last = root;
                }
                blocks.fetch_add(1, std::memory_order_relaxed);
            }
            next += period;
            if (next < Clock::now()) next = Clock::now();
            std::this_thread::sleep_until(next);
        }
    }) {}

    void stop() {
        running = false;
        if (!worker.joinable()) return;
        worker.join();
        if (!changes.empty() && changes.back().root < 0) {
            const auto& p = changes.back().pitches;
            std::fprintf(stderr, "Invalid MIDI block (pitch buffer: %d %d %d)\n", p[0], p[1], p[2]);
        }
    }
    ~Stream() { stop(); }
};

void measure(const char* phase, AudioPluginInstance* plugin, int expectedRoot) {
    Stream stream(plugin);
    dispatch(12000);
    const auto start = Clock::now();
    const auto initialCPU = cpuSeconds();
    const int initialBlocks = stream.blocks.load();
    for (int n = 1; n <= 5; ++n) {
        dispatch(1000);
        const double elapsed = std::chrono::duration<double>(Clock::now() - start).count();
        const int count = stream.blocks.load() - initialBlocks;
        std::printf("%s,%d,%llu,%.6f,%.6f,%d,,,,,\n", phase, n, (unsigned long long) residentKiB(), elapsed,
                    cpuSeconds() - initialCPU, count);
    }
    stream.stop();
    if (plugin != nullptr)
        require(stream.changes.size() == 1 && stream.changes[0].root == expectedRoot, "unexpected MIDI in steady state");
    std::fflush(stdout);
}

// Dispatch into this editor window only. No cursor movement, global input or host parameter writes.
void click(AudioProcessorEditor& editor, int x, int y) {
    auto* view = static_cast<NSView*>(editor.getWindowHandle());
    auto* window = view.window;
    require(window.visible, "editor has no visible window");
    const auto point = [view convertPoint:NSMakePoint(x, view.flipped ? y : view.bounds.size.height - y) toView:nil];
    for (const auto type : {NSEventTypeLeftMouseDown, NSEventTypeLeftMouseUp}) {
        auto* event = [NSEvent mouseEventWithType:type location:point modifierFlags:0
                                      timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:window.windowNumber
                                        context:nil eventNumber:0 clickCount:1 pressure:1];
        [window sendEvent:event];
    }
}

int measureClicks(AudioPluginInstance& plugin, AudioProcessorEditor& editor, int x, int y) {
    Stream stream(&plugin);
    dispatch(200);
    std::vector<Clock::time_point> commands;
    commands.reserve(37);
    for (int n = 0; n < 37; ++n) {
        commands.push_back(Clock::now());
        @autoreleasepool {
            click(editor, x, y);
            dispatch(137);
        }
    }
    stream.stop();
    const auto& changes = stream.changes;
    std::fprintf(stderr, "Observed %zu MIDI root changes including initial value\n", changes.size());
    require(changes.size() == commands.size() + 1 && changes[0].root == 0, "missing or extra root changes");
    for (size_t i = 0; i < commands.size(); ++i) {
        const auto& change = changes[i + 1];
        require(change.root == int((i + 1) % 12) && change.time >= commands[i] &&
                (i + 1 == commands.size() || change.time < commands[i + 1]), "wrong root or command order");
        const double ms = std::chrono::duration<double, std::milli>(change.time - commands[i]).count();
        const auto& p = change.pitches;
        std::printf("click,%zu,,,,,%d,%.6f,%d,%d,%d\n", i + 1, change.root, ms, p[0], p[1], p[2]);
    }
    return changes.back().root;
}

void writeGraph(const File& file, const PluginDescription& desc, const MemoryBlock& state) {
    XmlElement graph("FILTERGRAPH");
    auto* node = graph.createNewChildElement("FILTER");
    node->setAttribute("uid", 1);
    node->setAttribute("x", 0.5);
    node->setAttribute("y", 0.5);
    node->setAttribute("uiopen_Normal", 1);
    node->addChildElement(desc.createXml().release());
    node->createNewChildElement("STATE")->addTextElement(state.toBase64Encoding());
    require(graph.writeTo(file), "could not write AudioPluginHost graph");
}

// Keep the same host executable and plug-in path between capture and replay.
// Keep the .ids sidecar with the graph. These are VST3 IDs, not APVTS keys.
void checkGraph(const File& vst, const File& file, bool capture) {
    VST3PluginFormat format;
    OwnedArray<PluginDescription> types;
    format.findAllTypesForFile(types, vst.getFullPathName());
    require(types.size() == 1, "expected one VST3");
    auto desc = *types[0];
    MemoryBlock state;
    if (!capture) {
        auto graph = parseXML(file);
        auto* node = graph ? graph->getChildByName("FILTER") : nullptr;
        auto* info = node ? node->getChildByName("PLUGIN") : nullptr;
        auto* data = node ? node->getChildByName("STATE") : nullptr;
        require(info && desc.loadFromXml(*info) && desc.isDuplicateOf(*types[0]), "VST3 identity changed");
        require(data && state.fromBase64Encoding(data->getAllSubText()) && !state.isEmpty(), "missing state");
    }
    String error;
    auto plugin = format.createInstanceFromDescription(desc, rate, blockSize, error);
    if (!plugin) throw std::runtime_error(error.toStdString());
    plugin->prepareToPlay(rate, blockSize);
    const auto ids = file.withFileExtension("ids");
    String manifest;
    manifest << "UID " << String::toHexString(types[0]->uniqueId) << "\n";
    const auto& params = plugin->getParameters();
    require(params.size() >= 18, "missing parameters");
    for (int i = 0; i < params.size(); ++i) {
        auto* p = plugin->getHostedParameter(i);
        require(p != nullptr, "missing hosted parameter");
        manifest << i << " " << p->getParameterID() << " " << int(p->isAutomatable())
                 << " " << p->getName(128) << "\n";
    }
    if (capture) {
        require(!file.exists() && !ids.exists(), "refusing to overwrite graph or IDs");
        // 0.7.6 does not derive steps from mode without the editor. Supply both.
        params[3]->setValue(0.0f);
        params[5]->setValue(2.0f / 11);
        const int steps[]{1, 2, 2, 1, 2, 2, 2};
        for (int i = 0; i < 7; ++i) params[6 + i]->setValue((steps[i] - 1) / 11.0f);
    } else {
        require(ids.loadFileAsString() == manifest, "VST3 parameter manifest missing or changed");
        plugin->setStateInformation(state.getData(), int(state.getSize()));
    }
    auto check = [&](int root) {
        AudioBuffer<float> audio(2, blockSize);
        audio.clear();
        MidiBuffer midi;
        for (int key : {48, 50, 52, 53, 55, 57, 59, 60}) {
            midi.addEvent(MidiMessage::noteOn(1, key, uint8(80)), 0);
            midi.addEvent(MidiMessage::noteOff(1, key), 96);
        }
        plugin->processBlock(audio, midi);
        require(midi.getNumEvents() == 16, "wrong MIDI event count");
        int i = 0;
        const int pitches[]{48, 49, 51, 53, 54, 56, 58, 60};
        for (auto event : midi) {
            auto msg = event.getMessage();
            require((i < 8 ? msg.isNoteOn() : msg.isNoteOff()) && event.samplePosition == (i < 8 ? 0 : 96)
                        && msg.getNoteNumber() == pitches[i % 8] + root, "wrong scale or automation");
            ++i;
        }
    };
    check(2);
    if (capture) {
        plugin->getStateInformation(state);
        require(!state.isEmpty(), "empty state");
        writeGraph(file, desc, state);
        require(ids.replaceWithText(manifest, false, false, "\n"), "could not write parameter IDs");
    } else {
        auto automate = [&] {
            for (int root : {5, 0, 2}) {
                params[5]->setValue(root / 11.0f);
                check(root);
            }
        };
        automate();
        for (int i = 0; i < 2; ++i) {
            std::unique_ptr<AudioProcessorEditor> editor(plugin->createEditorIfNeeded());
            require(editor != nullptr, "missing editor");
            editor->addToDesktop(ComponentPeer::windowHasTitleBar);
            editor->setVisible(true);
            dispatch(1500);
            check(2);
            automate();
            editor.reset();
            dispatch(200);
            check(2);
            automate();
        }
    }
    std::fprintf(stderr, "%s: UID %x, %d parameters, MIDI OK\n", capture ? "capture" : "replay",
                 unsigned(desc.uniqueId), params.size());
    plugin->releaseResources();
}

// Host automation of tonics/index/mode must reach interval0..11 in the VST3 EditController.
// The hosted parameters read the controller, not the processor. processBlock runs on a worker
// thread, like a real audio thread; the controller values are read after the message loop ran.
void automate(const File& vst) {
    VST3PluginFormat format;
    OwnedArray<PluginDescription> types;
    format.findAllTypesForFile(types, vst.getFullPathName());
    require(types.size() == 1, "expected one VST3");
    String error;
    auto plugin = format.createInstanceFromDescription(*types[0], rate, blockSize, error);
    if (!plugin) throw std::runtime_error(error.toStdString());
    plugin->prepareToPlay(rate, blockSize);
    const auto& params = plugin->getParameters();
    require(params.size() >= 18, "missing parameters");

    auto controllerSteps = [&] {
        std::array<int, 7> result{};
        for (int i = 0; i < 7; ++i) result[size_t(i)] = roundToInt(params[6 + i]->getValue() * 11.0f) + 1;
        return result;
    };
    auto pitches = [&] {
        // Key 50 is the second white key: the pitch tells which scale is playing.
        AudioBuffer<float> audio(2, blockSize);
        MidiBuffer midi;
        midi.addEvent(MidiMessage::noteOn(1, 50, uint8(80)), 0);
        midi.addEvent(MidiMessage::noteOff(1, 50), 96);
        plugin->processBlock(audio, midi);
        for (auto event : midi) return event.getMessage().getNoteNumber();
        return -1;
    };
    auto audioBlock = [&] {
        std::thread worker([&] { pitches(); });
        worker.join();
    };
    auto expectSteps = [&](const char* what, std::array<int, 7> expected, int pitch) {
        audioBlock();  // The host delivers the queued parameter change on the audio thread.
        dispatch(400);  // The processor writes derived parameters from the message thread.
        const auto got = controllerSteps();
        for (int i = 0; i < 7; ++i)
            require(got[size_t(i)] == expected[size_t(i)], what);
        require(pitches() == pitch, "processor pitch does not follow the controller");
    };

    expectSteps("initial major steps", {2, 2, 1, 2, 2, 2, 1}, 50);
    params[3]->setValue(0.0f);  // mode -> first rotation (Locrian of the major family)
    expectSteps("controller lost interval0..6 after mode automation", {1, 2, 2, 1, 2, 2, 2}, 49);
    params[3]->setValue(0.17f);
    expectSteps("controller lost interval0..6 after mode returned", {2, 2, 1, 2, 2, 2, 1}, 50);
    params[3]->setValue(1.0f);
    params[2]->setValue(1.0f);  // index and mode together
    audioBlock();
    dispatch(400);
    // The controller must show whatever the processor now plays.
    const auto shown = controllerSteps();
    MemoryBlock state;
    plugin->getStateInformation(state);
    require(!state.isEmpty(), "empty state");
    require(shown == std::array<int, 7>({6, 1, 1, 1, 1, 1, 1}) && pitches() == 54,
            "controller steps differ from the scale the processor plays");
    std::fprintf(stderr, "automate: controller steps %d %d %d %d %d %d %d\n", shown[0], shown[1], shown[2],
                 shown[3], shown[4], shown[5], shown[6]);
    plugin->releaseResources();
    std::fprintf(stderr, "automate: interval parameters reach the VST3 EditController\n");
}

void run(const String& path, int x, int y, const File& output) {
    const bool preview = x < 0;
    VST3PluginFormat format;
    if (!preview) measure("empty", nullptr, 0);
    OwnedArray<PluginDescription> descriptions;
    format.findAllTypesForFile(descriptions, path);
    require(descriptions.size() == 1, "expected one VST3");
    String error;
    auto plugin = format.createInstanceFromDescription(*descriptions[0], rate, blockSize, error);
    if (!plugin) throw std::runtime_error(error.toStdString());
    plugin->prepareToPlay(rate, blockSize);
    MemoryBlock initial, changed;
    plugin->getStateInformation(initial);
    require(!initial.isEmpty(), "empty initial state");
    if (!preview) measure("closed", plugin.get(), 0);
    std::unique_ptr<AudioProcessorEditor> editor(plugin->createEditorIfNeeded());
    require(editor != nullptr, "missing editor");
    editor->addToDesktop(ComponentPeer::windowHasTitleBar);
    editor->centreWithSize(editor->getWidth(), editor->getHeight());
    editor->setVisible(true);
    editor->toFront(true);
    if (preview) {
        dispatch(6000);
        auto* view = static_cast<NSView*>(editor->getWindowHandle());
        auto* bitmap = [view bitmapImageRepForCachingDisplayInRect:view.bounds];
        [view cacheDisplayInRect:view.bounds toBitmapImageRep:bitmap];
        auto* png = [bitmap representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
        require(output.replaceWithData(png.bytes, png.length), "could not write editor preview");
        std::fprintf(stderr, "Editor: %d x %d points\n", editor->getWidth(), editor->getHeight());
        editor.reset();
        plugin->releaseResources();
        return;
    }
    measure("open", plugin.get(), 0);
    const int lastRoot = measureClicks(*plugin, *editor, x, y);
    editor.reset();
    require(plugin->getActiveEditor() == nullptr, "editor still active");
    measure("reclosed", plugin.get(), lastRoot);
    plugin->getStateInformation(changed);
    require(!changed.isEmpty() && changed != initial, "state did not change");
    Chords chords;
    plugin->setStateInformation(initial.getData(), (int) initial.getSize());
    require(chords.process(*plugin) == 0, "initial state did not restore root 0");
    plugin->setStateInformation(changed.getData(), (int) changed.getSize());
    require(chords.process(*plugin) == lastRoot, "changed state did not restore root");
    writeGraph(output, *descriptions[0], changed);
    plugin->releaseResources();
}
} // namespace

int main(int argc, char** argv) {
    @autoreleasepool {
        try {
            const bool capture = argc == 4 && String(argv[2]) == "--capture";
            const bool replay = argc == 4 && String(argv[2]) == "--replay";
            const bool automation = argc == 3 && String(argv[2]) == "--automate";
            require(argc == 3 || argc == 5 || capture || replay,
                    "usage: MidiBaseline plugin.vst3 (preview.png | rootNextX rootNextY output.filtergraph | "
                    "--capture|--replay file.filtergraph | --automate)");
            if (automation) {
                ScopedJuceInitialiser_GUI init;
                [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
                [NSApp finishLaunching];
                automate(File::getCurrentWorkingDirectory().getChildFile(argv[1]));
                return 0;
            }
            const auto output = File::getCurrentWorkingDirectory().getChildFile(argv[argc - 1]);
            require(output.hasFileExtension(argc == 3 ? "png" : "filtergraph"), "wrong output extension");
            const int x = argc == 5 ? std::stoi(argv[2]) : -1;
            const int y = argc == 5 ? std::stoi(argv[3]) : -1;
            require(argc != 5 || (x >= 0 && y >= 0), "invalid Root > coordinates");
            ScopedJuceInitialiser_GUI init;
            [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
            [NSApp finishLaunching];
            const auto cwd = File::getCurrentWorkingDirectory();
            if (capture || replay) checkGraph(cwd.getChildFile(argv[1]), output, capture);
            else run(cwd.getChildFile(argv[1]).getFullPathName(), x, y, output);
            return 0;
        } catch (const std::exception& ex) {
            std::fprintf(stderr, "%s\n", ex.what());
            return 1;
        }
    }
}
