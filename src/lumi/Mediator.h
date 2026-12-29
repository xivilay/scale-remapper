#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <utility>
#include <vector>
#include "CustomProgram.h"
#include "Preferences.h"

namespace scale_remapper::lumi {
class ProgramEvents {
   public:
    explicit ProgramEvents(juce::AudioProcessorValueTreeState* parameters = nullptr) { setTarget(parameters); }
    explicit ProgramEvents(juce::AudioProcessorValueTreeState& parameters) { setTarget(&parameters); }

    // The instance whose octave the device controls. None: events are dropped.
    void setTarget(juce::AudioProcessorValueTreeState* parameters) {
        baseOctave = parameters != nullptr ? parameters->getParameter(baseOctaveId) : nullptr;
        colourToggles = 0;  // A press meant for the previous instance is not ours.
    }

    void handle(const roli::Block::ProgramEventMessage& event) {
        if (baseOctave == nullptr) return;
        if (event.values[0] == octaveId) {
            const int octave = juce::jlimit(minOctave, maxOctave, event.values[1]);
            baseOctave->setValueNotifyingHost(baseOctave->convertTo0to1(static_cast<float>(octave - minOctave)));
        } else if (event.values[0] == colorModeId) {
            ++colourToggles;
        }
    }

    bool takeColourToggle() { return colourToggles.exchange(0) % 2 != 0; }

   private:
    juce::RangedAudioParameter* baseOctave = nullptr;
    std::atomic<unsigned> colourToggles{0};
};

// Topology, program callbacks and editor polling run on the message thread.
// Only the small subset of the ROLI API used here is needed by a test device.
template <typename Source, typename Device, typename Program>
class DeviceSession final : private roli::TopologySource::Listener,
                            private Device::ProgramEventListener,
                            private Device::ProgramLoadedListener {
   public:
    DeviceSession(Source& topology, Preferences& policy, juce::AudioProcessorValueTreeState* target = nullptr)
        : source(topology), events(target), preferences(policy) {
        source.addListener(this);
        topologyChanged();
    }

    DeviceSession(Source& topology, juce::AudioProcessorValueTreeState& parameters, Preferences& policy)
        : DeviceSession(topology, policy, &parameters) {}

    ~DeviceSession() override {
        source.removeListener(this);
        disconnect();
    }

    ProgramStatus status() const {
        if (active == nullptr) return ProgramStatus::disconnected;
        if (hasProgram()) return ready ? ProgramStatus::ready : ProgramStatus::loading;
        return loadFailed ? ProgramStatus::failed : ProgramStatus::connected;
    }

    void loadProgram() { updateDevice(true); }

    // Hands the device to another instance (or to none). A loaded program is told the new
    // instance's state on the next keys request.
    void retarget(juce::AudioProcessorValueTreeState* target) {
        events.setTarget(target);
        keysRequested = ready && hasProgram() && target != nullptr;
    }

    bool takeColourToggle() { return events.takeColourToggle(); }
    bool takeKeysRequest() { return std::exchange(keysRequested, false) && hasProgram(); }

    // True only when the device got the command.
    bool sendCommand(int bits) {
        if (!ready || !hasProgram()) return false;
        active->sendProgramEvent({{bits, 0, 0}});
        return true;
    }

   private:
    using Ptr = typename Device::Ptr;

    bool hasProgram() const { return installed != nullptr && active->getProgram() == installed; }
    bool isCurrent(const Device& block) const { return hasProgram() && &*active == &block; }

    void handleProgramEvent(Device& block, const roli::Block::ProgramEventMessage& event) override {
        // LittleFoot's initialise sends the octave before the loaded notification.
        if (isCurrent(block)) events.handle(event);
    }

    void handleProgramLoaded(Device& block) override {
        if (!isCurrent(block) || ready) return;
        ready = true;
        keysRequested = true;
    }

    void disconnect() {
        if (active == nullptr) return;
        auto previous = std::exchange(active, nullptr);
        ready = keysRequested = loadFailed = false;
        if (installed == nullptr) return; // discovered, but never subscribed
        previous->removeProgramLoadedListener(this);
        previous->removeProgramEventListener(this);
        if (ownsProgram && previous->getProgram() == installed) previous->setProgram(nullptr);
        installed = nullptr;
        ownsProgram = false;
    }

    Ptr firstLumi() const {
        for (auto* block : source.getBlocks())
            if (block->getType() == Device::lumiKeysBlock) return block;
        return nullptr;
    }

    void topologyChanged() override { updateDevice(false); }

    void updateDevice(bool manual) {
        auto next = firstLumi();
        const auto nextConnection = next != nullptr ? next->getConnectionTime() : juce::Time{};
        if (active == next) {
            if (next == nullptr || hasProgram()) return;
            if (!manual && nextConnection == connection) {
                // Leave an unrelated program alone, and don't treat an ordinary
                // topology update as a fresh connection after opting in.
                if (!loadFailed || next->getProgram() != nullptr) return;
            }
        }
        disconnect();
        active = next;
        connection = nextConnection;
        if (next == nullptr) return;
        if (!manual) {
            preferences.reload();
            if (!preferences.autoLoad()) return;
        }

        auto program = std::make_unique<Program>(*next);
        typename Device::Program* candidate = program.get();
        if (next->setProgram(std::move(program)).failed()) {
            // A failed compilation can leave the source cached, preventing a real retry.
            if (next->getProgram() == candidate) next->setProgram(nullptr);
            loadFailed = true;
            return;
        }

        // ROLI may keep an existing identical program instead of taking ours.
        installed = next->getProgram();
        if (installed == nullptr) {
            loadFailed = true;
            return;
        }
        ownsProgram = installed == candidate;
        active->addProgramLoadedListener(this);
        active->addProgramEventListener(this);
    }

    Source& source;
    ProgramEvents events;
    Preferences& preferences;
    Ptr active = nullptr;
    juce::Time connection;
    bool loadFailed = false;
    typename Device::Program* installed = nullptr; // Identity only; owned by the device.
    bool ownsProgram = false;
    bool ready = false;
    bool keysRequested = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DeviceSession)
};

// One owner of the device for the whole process, shared by every plug-in instance. Instances are
// identified by their parameter tree. Exactly one of them is active: it receives the device's
// octave and Colors buttons and is the only one whose state is sent to the lights.
//
// Who is active: the instance whose editor opened last, or whose scale changed last (by the
// editor, automation or preset navigation), or which asked to load the program. When the active
// instance goes away, the one that was active before it takes over. With no instance left, the
// owner (and with it the program on the device) is released.
template <typename Source, typename Device, typename Program>
class DeviceHub {
   public:
    using Client = juce::AudioProcessorValueTreeState*;
    using Session = DeviceSession<Source, Device, Program>;

    DeviceHub(Source& topology, Preferences& policy) : session(topology, policy) {}

    // Registers an instance. Becomes active automatically only when no other instance owns the device.
    void attach(Client client) {
        if (client == nullptr) return;
        if (std::find(clients.begin(), clients.end(), client) != clients.end()) return;
        if (clients.empty()) {
            clients.push_back(client);
            session.retarget(client);
        } else {
            clients.insert(clients.begin(), client);
        }
    }

    void detach(Client client) {
        const auto wasActive = active() == client;
        clients.erase(std::remove(clients.begin(), clients.end(), client), clients.end());
        if (wasActive) session.retarget(active());
    }

    // Used on every scale change; does nothing if the instance is already the active one.
    void activate(Client client) {
        if (client == nullptr || active() == client) return;
        const auto found = std::find(clients.begin(), clients.end(), client);
        if (found == clients.end()) return;
        clients.erase(found);
        clients.push_back(client);
        session.retarget(client);
    }

    Client active() const { return clients.empty() ? nullptr : clients.back(); }
    size_t instances() const { return clients.size(); }

    ProgramStatus status() const { return session.status(); }
    void loadProgram(Client client) {
        activate(client);
        session.loadProgram();
    }

    // The three calls an instance makes about the device; only the active instance gets an answer.
    bool takeColourToggle(Client client) { return client == active() && session.takeColourToggle(); }
    bool takeKeysRequest(Client client) { return client == active() && session.takeKeysRequest(); }
    bool sendCommand(Client client, int bits) { return client == active() && session.sendCommand(bits); }

   private:
    std::vector<Client> clients;  // Least recently active first.
    Session session;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DeviceHub)
};

// Decides what the instance tells the device and when, without a window. `Port` is a Mediator or
// anything with activate(), takeKeysRequest() and sendCommand(bits), which says whether it was delivered. A request for the keys (the
// program just loaded, or this instance just became active) always answers with the current state.
template <typename Port>
class LumiFeed {
   public:
    static int pack(const std::array<int, 12>& steps, size_t count, int root, bool enabled, bool colours) {
        int bits = (int(enabled) << 17) | (int(colours) << 16) | (root << 12);
        int key = root;
        for (size_t i = 0; i < count; ++i) {
            bits |= 1 << (11 - key);
            key = (key + steps[i]) % 12;
        }
        return bits;
    }

    void update(Port& port, const std::array<int, 12>& steps, size_t count, int root, bool enabled, bool colours) {
        if (seen && steps != lastSteps) port.activate();  // The newest scale owns the lights.
        seen = true;
        lastSteps = steps;
        const int bits = pack(steps, count, root, enabled, colours);
        const bool requested = port.takeKeysRequest();
        if (requested || bits != sent) {
            // Remember only what the device got: a command to an inactive instance is dropped.
            if (port.sendCommand(bits)) sent = bits;
        }
    }

   private:
    std::array<int, 12> lastSteps{};
    int sent = -1;
    bool seen = false;
};

// What juce::SharedResourcePointer shares: the one topology source and the hub on top of it.
class SharedDevice {
   public:
    using Hub = DeviceHub<roli::PhysicalTopologySource, roli::Block, CustomProgram>;

    Hub& hub() { return device; }
    Preferences& settings() { return *preferences; }

   private:
    juce::SharedResourcePointer<Preferences> preferences;
   #if defined(SR_TEST_BUILD)
    roli::PhysicalTopologySource source{true};  // Test hardware via FakeTopology only.
   #else
    roli::PhysicalTopologySource source;
   #endif
    Hub device{source, *preferences};
};
}  // namespace scale_remapper::lumi

// An editor's view of the shared device.
class Mediator {
   public:
    explicit Mediator(juce::AudioProcessorValueTreeState& parameters) : client(&parameters) {
        shared->hub().attach(client);
    }
    ~Mediator() { shared->hub().detach(client); }

    scale_remapper::lumi::Preferences& settings() { return shared->settings(); }
    scale_remapper::lumi::ProgramStatus status() const { return shared->hub().status(); }
    void loadProgram() { shared->hub().loadProgram(client); }
    void activate() { shared->hub().activate(client); }
    juce::AudioProcessorValueTreeState* clientId() const { return client; }

    bool takeColourToggle() { return shared->hub().takeColourToggle(client); }
    bool takeKeysRequest() { return shared->hub().takeKeysRequest(client); }
    bool sendCommand(int bits) { return shared->hub().sendCommand(client, bits); }

   private:
    juce::SharedResourcePointer<scale_remapper::lumi::SharedDevice> shared;
    juce::AudioProcessorValueTreeState* client;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Mediator)
};
