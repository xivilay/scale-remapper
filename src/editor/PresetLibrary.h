#pragma once

#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>
#include <filesystem>
#include <system_error>
#include <utility>
#include <vector>
#include <juce_core/juce_core.h>

namespace scale_remapper {
// Per-user files shared by every instance and host process: where they live and how to
// replace them safely. A new file is built next to the target and renamed over it, so a
// reader sees the old or the new content, never a partial one.
class ProfileFile {
   public:
    // `name` is a plain file name such as "presets.json". Empty when there is no profile directory.
    static juce::File path(const juce::String& name) {
        const auto directory = profileDirectory();
        return directory == juce::File{} ? juce::File{} : directory.getChildFile(name);
    }

    // Serializes writers in this process. Hold it across a read-modify-write.
    static juce::CriticalSection& mutex() {
        static juce::CriticalSection lock;
        return lock;
    }

    // Serializes writers of one file across threads and processes. Hold it across a read-modify-write.
    // Always the in-process lock first, then the inter-process one, so two holders cannot deadlock.
    struct WriteLock {
        // InterProcessLock alone doesn't serialize threads in the same process on all platforms.
        const juce::ScopedLock local{mutex()};
        juce::InterProcessLock remote;
        const bool acquired;

        explicit WriteLock(const juce::File& target)
            : remote("ScaleRemapper-Profile-" + juce::String::toHexString(target.getFullPathName().hashCode64())),
              acquired(remote.enter(250)) {}
        ~WriteLock() { if (acquired) remote.exit(); }
    };

    // Replaces `target` atomically; creates the parent directory. Leaves no temporary file behind.
    static juce::Result write(const juce::File& target, const juce::String& text) {
        if (target == juce::File{} || target.isDirectory() || target.isSymbolicLink())
            return juce::Result::fail("Destination is unavailable");
        const juce::ScopedLock lock(mutex());
        if (auto result = target.getParentDirectory().createDirectory(); result.failed()) return result;
        juce::TemporaryFile pending(target, juce::TemporaryFile::useHiddenFile);
        {
            juce::FileOutputStream stream(pending.getFile());
            if (!stream.openedOk() || !stream.write(text.toRawUTF8(), text.getNumBytesAsUTF8()))
                return juce::Result::fail("Cannot write data");
            stream.flush();
            if (stream.getStatus().failed()) return stream.getStatus();
        }
        const auto from = std::filesystem::u8path(pending.getFile().getFullPathName().toRawUTF8());
        const auto to = std::filesystem::u8path(target.getFullPathName().toRawUTF8());
        std::error_code error;
        std::filesystem::rename(from, to, error);
        if (error) return juce::Result::fail("Cannot save file: " + juce::String(error.message()));
        return juce::Result::ok();
    }

   #if defined(SR_TEST_BUILD)
    // Tests never touch the real profile. Start a test from an empty directory of its own.
    static void useFreshTestProfile() {
        testDirectory().deleteRecursively();
        testDirectory() = makeTestDirectory();
    }
   #endif

   private:
   #if defined(SR_TEST_BUILD)
    struct TestDirectory {
        juce::File current;
        ~TestDirectory() { current.deleteRecursively(); }
    };

    static juce::File makeTestDirectory() {
        // Two test processes may start in the same millisecond: the name must be unique per call.
        return juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getChildFile("sr-test-profile-" + juce::Uuid().toDashedString());
    }

    static juce::File& testDirectory() {
        static TestDirectory directory{makeTestDirectory()};
        return directory.current;
    }
   #endif

    static juce::File profileDirectory() {
       #if defined(SR_TEST_BUILD)
        const auto directory = testDirectory();
        directory.createDirectory();
        return directory;
       #else
        auto directory = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory);
        if (directory == juce::File{}) return {};
       #if JUCE_MAC || JUCE_IOS
        directory = directory.getChildFile("Application Support");
       #endif
        return directory.getChildFile("ScaleRemapper");
       #endif
    }
};

// File-backed model for the editor only. Never load it when restoring host state.
class PresetLibrary {
   public:
    struct Preset {
        juce::String name;
        std::vector<int> intervals;

        bool operator==(const Preset& other) const { return name == other.name && intervals == other.intervals; }
    };
    using Presets = std::vector<Preset>;
    struct MergeReport {
        int added = 0, duplicates = 0, conflicts = 0;
        juce::String reason;  // Plain-language explanation of the first duplicate or conflict.
    };

    explicit PresetLibrary(juce::File profile = defaultFile()) : file(std::move(profile)) {}

    const juce::File& path() const { return file; }

    juce::Result read(Presets& output) const { return readFile(file, output, true); }

    juce::Result add(Preset preset, MergeReport& report) const {
        return merge({std::move(preset)}, report);
    }

    juce::Result importFrom(const juce::File& source, MergeReport& report) const {
        report = {};
        Presets incoming;
        if (auto result = readFile(source, incoming, false); result.failed()) return result;
        return merge(std::move(incoming), report);
    }

    juce::Result importFromJson(const juce::String& doc, MergeReport& report) const {
        report = {};
        Presets incoming;
        if (auto result = parseJson(doc, incoming, false); result.failed()) return result;
        return merge(std::move(incoming), report);
    }

    juce::Result importPresets(Presets incoming, MergeReport& report) const {
        return merge(std::move(incoming), report);
    }

    // Removes the entry with this exact name and intervals. Fails if another window already did.
    juce::Result remove(const Preset& target) const {
        WriteLock lock(file);
        if (!lock.acquired) return juce::Result::fail("Preset library is busy");
        Presets entries;
        if (auto result = read(entries); result.failed()) return result;
        const auto found = std::find(entries.begin(), entries.end(), target);
        if (found == entries.end()) return juce::Result::fail("That preset no longer exists");
        entries.erase(found);
        return writeFile(file, entries);
    }

    // Renames one entry. The intervals stay. An empty name is allowed (shown as "Untitled scale").
    juce::Result rename(const Preset& target, const juce::String& newName) const {
        const auto name = newName.trim();
        if (name.length() > maxNameLength) return juce::Result::fail("Name is longer than 128 characters");
        WriteLock lock(file);
        if (!lock.acquired) return juce::Result::fail("Preset library is busy");
        Presets entries;
        if (auto result = read(entries); result.failed()) return result;
        const auto found = std::find(entries.begin(), entries.end(), target);
        if (found == entries.end()) return juce::Result::fail("That preset no longer exists");
        const Preset renamed{name, found->intervals};
        for (auto it = entries.begin(); it != entries.end(); ++it)
            if (it != found && sameSlot(*it, renamed))
                return juce::Result::fail(name.isEmpty() ? "An unnamed preset with these intervals already exists"
                                                         : "A preset named \"" + it->name + "\" already exists");
        found->name = name;
        return writeFile(file, entries);
    }

    juce::Result exportTo(const juce::File& destination) const {
        Presets entries;
        if (auto result = read(entries); result.failed()) return result;
        WriteLock lock(destination);
        if (!lock.acquired) return juce::Result::fail("Preset file is busy");
        return writeFile(destination, entries);
    }

   private:
    static constexpr int version = 1;
    static constexpr int maxBytes = 4 * 1024 * 1024;
    static constexpr size_t maxEntries = 4096;
    static constexpr int maxNameLength = 128;

    using WriteLock = ProfileFile::WriteLock;

    static juce::File defaultFile() { return ProfileFile::path("presets.json"); }

    static bool valid(const Preset& entry) {
        if (entry.name.length() > maxNameLength || entry.intervals.empty() || entry.intervals.size() > 12) return false;
        int total = 0;
        for (const int step : entry.intervals) {
            if (step < 1 || step > 12 - total) return false;
            total += step;
        }
        return total == 12;
    }

    static bool sameSlot(const Preset& a, const Preset& b) {
        return a.name.equalsIgnoreCase(b.name) && (a.name.isNotEmpty() || a.intervals == b.intervals);
    }

    static auto find(const Presets& entries, const Preset& entry) {
        return std::find_if(entries.begin(), entries.end(), [&](const auto& existing) { return sameSlot(existing, entry); });
    }

    static juce::Result readFile(const juce::File& source, Presets& output, bool allowMissing) {
        if (source == juce::File{}) return juce::Result::fail("No preset file path");
        if (!source.exists() && !source.isSymbolicLink() && allowMissing) {
            output.clear();
            return juce::Result::ok();
        }
        if (!source.existsAsFile()) return juce::Result::fail("Cannot read preset file");
        juce::FileInputStream stream(source);
        const auto length = stream.getTotalLength();
        if (!stream.openedOk() || length <= 0 || length > maxBytes)
            return juce::Result::fail("Cannot read preset file or invalid file size");
        auto bytes = juce::HeapBlock<char>(static_cast<size_t>(length));
        if (stream.read(bytes.get(), static_cast<int>(length)) != length ||
            std::memchr(bytes.get(), 0, static_cast<size_t>(length)) != nullptr ||
            !juce::CharPointer_UTF8::isValidString(bytes.get(), static_cast<int>(length)))
            return juce::Result::fail("Incomplete or invalid UTF-8 preset file");
        const auto doc = juce::String::fromUTF8(bytes.get(), static_cast<int>(length));
        return parseJson(doc, output, allowMissing);
    }

    static juce::Result parseJson(const juce::String& doc, Presets& output, bool rejectDuplicates) {
        if (doc.isEmpty() || doc.getNumBytesAsUTF8() > maxBytes)
            return juce::Result::fail("Cannot read preset file or invalid file size");
        juce::var parsed;
        // JUCE's parser reads just the first value. Wrap it to check for extra content.
        if (juce::JSON::parse("[" + doc + "]", parsed).failed() || !parsed.isArray() || parsed.size() != 1)
            return juce::Result::fail("Invalid preset JSON");
        const auto& root = parsed[0];
        const auto schema = root.getProperty("version", {});
        if (!schema.isInt() || static_cast<int>(schema) != version)
            return juce::Result::fail("Unsupported preset file version");
        const auto array = root.getProperty("presets", {});
        if (!array.isArray() || static_cast<size_t>(array.size()) > maxEntries) return juce::Result::fail("Invalid preset list");
        Presets entries;
        for (const auto& item : *array.getArray()) {
            const auto name = item.getProperty("name", {});
            const auto steps = item.getProperty("intervals", {});
            if (!name.isString() || !steps.isArray() || steps.size() > 12) return juce::Result::fail("Invalid preset record");
            Preset entry{name.toString().trim(), {}};
            for (const auto& step : *steps.getArray()) {
                if (!step.isInt()) return juce::Result::fail("Expected whole-number intervals");
                entry.intervals.push_back(static_cast<int>(step));
            }
            if (!valid(entry)) return juce::Result::fail("Invalid name or octave intervals");
            if (rejectDuplicates && find(entries, entry) != entries.end()) return juce::Result::fail("Conflicting entries in preset library");
            entries.push_back(std::move(entry));
        }
        output = std::move(entries);
        return juce::Result::ok();
    }

    // Publishes through a temporary file next to the target and a rename, which replaces an
    // existing file atomically and works on filesystems without hard links (FAT32, exFAT).
    // Overwrite confirmation belongs to the system save dialog.
    static juce::Result writeFile(const juce::File& target, const Presets& entries) {
        if (target == juce::File{} || target.isDirectory() || target.isSymbolicLink())
            return juce::Result::fail("Preset destination is unavailable");
        juce::Array<juce::var> records;
        for (const auto& entry : entries) {
            juce::var item(new juce::DynamicObject());
            auto* object = item.getDynamicObject();
            object->setProperty("name", entry.name);
            juce::Array<juce::var> steps;
            for (int step : entry.intervals) steps.add(step);
            object->setProperty("intervals", steps);
            records.add(std::move(item));
        }
        juce::var root(new juce::DynamicObject());
        root.getDynamicObject()->setProperty("version", version);
        root.getDynamicObject()->setProperty("presets", records);
        const auto json = juce::JSON::toString(root, true);
        if (json.getNumBytesAsUTF8() > maxBytes) return juce::Result::fail("Preset library exceeds size limit");
        return ProfileFile::write(target, json);
    }

    juce::Result merge(Presets incoming, MergeReport& report) const {
        report = {};
        WriteLock lock(file);
        if (!lock.acquired) return juce::Result::fail("Preset library is busy");
        Presets entries;
        if (auto result = read(entries); result.failed()) return result;
        MergeReport merged;
        for (auto& entry : incoming) {
            entry.name = entry.name.trim();
            if (!valid(entry)) return juce::Result::fail("Invalid name or octave intervals");
            const auto existing = find(entries, entry);
            if (existing == entries.end()) {
                if (entries.size() == maxEntries) return juce::Result::fail("Preset library is full");
                entries.push_back(std::move(entry));
                ++merged.added;
            } else if (existing->intervals == entry.intervals) {
                ++merged.duplicates;
                if (merged.reason.isEmpty())
                    merged.reason = "\"" + (existing->name.isEmpty() ? juce::String("Untitled scale") : existing->name) +
                                    "\" is already saved with these intervals.";
            } else {
                ++merged.conflicts;
                if (merged.reason.isEmpty())
                    merged.reason = "The name \"" + existing->name + "\" is already used for different intervals. Rename or delete that preset first.";
            }
        }
        if (merged.added != 0)
            if (auto result = writeFile(file, entries); result.failed()) return result;
        report = merged;
        return juce::Result::ok();
    }

    const juce::File file;
};

// One copy of the personal presets per process, shared by every editor and navigator through
// juce::SharedResourcePointer. The file is read again only when its identity, size or time changes
// (an import in another window, another host process, an edit by hand). Readers compare version()
// with the one they last applied. Message thread only; nothing here is meant for the audio thread.
class UserPresets {
   public:
    using Presets = PresetLibrary::Presets;

    // How often the file is looked at without being asked. A stat call, never a read.
    static inline std::atomic<int> checkIntervalMs{1000};
   #if defined(SR_TEST_BUILD)
    static inline std::atomic<int> fileReads{0};
   #endif

    unsigned version() const { return currentVersion.load(); }

    std::shared_ptr<const Presets> presets() const {
        const juce::ScopedLock lock(guard);
        return cached;
    }

    // `force` skips the interval; the caller just changed the file or wants the truth now.
    // Returns true when the shared copy changed.
    bool refresh(const PresetLibrary& library, bool force = false) {
        const juce::ScopedLock lock(guard);
        const auto now = juce::Time::getMillisecondCounter();
        const bool samePath = loaded && source == library.path();
        if (!force && samePath && now - lastCheck < static_cast<juce::uint32>(juce::jmax(0, checkIntervalMs.load())))
            return false;
        lastCheck = now;
        const auto current = signatureOf(library.path());
        if (samePath && current == signature) return false;
        source = library.path();
        signature = current;
        loaded = true;
        Presets entries;
       #if defined(SR_TEST_BUILD)
        ++fileReads;
       #endif
        // A failed read keeps the previous presets; the signature stops it from retrying every tick.
        if (library.read(entries).failed()) return false;
        if (cached != nullptr && *cached == entries) return false;
        cached = std::make_shared<const Presets>(std::move(entries));
        ++currentVersion;
        return true;
    }

   private:
    struct Signature {
        bool exists = false;
        juce::int64 size = 0, modified = 0;
        juce::uint64 identity = 0;
        bool operator==(const Signature& other) const {
            return exists == other.exists && size == other.size && modified == other.modified && identity == other.identity;
        }
    };

    static Signature signatureOf(const juce::File& file) {
        if (file == juce::File{} || !file.existsAsFile()) return {};
        return {true, file.getSize(), file.getLastModificationTime().toMilliseconds(), file.getFileIdentifier()};
    }

    mutable juce::CriticalSection guard;
    std::shared_ptr<const Presets> cached;
    juce::File source;
    Signature signature;
    juce::uint32 lastCheck = 0;
    bool loaded = false;
    std::atomic<unsigned> currentVersion{0};
};
} // namespace scale_remapper
