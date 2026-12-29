#pragma once

#include <initializer_list>
#include <utility>
#include <juce_core/juce_core.h>
#include "../editor/PresetLibrary.h"  // ProfileFile

namespace scale_remapper::lumi {
enum class ProgramStatus { disconnected, connected, loading, ready, failed };

// Shared by open editors, never part of the processor state. Only the message
// thread reads the file (open, connection, Settings) or writes it (user action).
class Preferences {
   public:
    explicit Preferences(juce::File path = defaultFile()) : file(std::move(path)) { reload(); }

    bool showControls() const { return show; }
    bool autoLoad() const { return automatic; }

    void reload() {
        const auto values = juce::JSON::parse(file);
        const auto visible = values.getProperty("showControls", true);
        const auto load = values.getProperty("autoLoad", false);
        show = !visible.isBool() || static_cast<bool>(visible);
        // Never infer permission from a string, number or corrupt file.
        automatic = load.isBool() && static_cast<bool>(load);
    }

    bool setShowControls(bool value) { return save("showControls", value); }
    bool setAutoLoad(bool value) { return save("autoLoad", value); }

   private:
    static juce::File defaultFile() { return ProfileFile::path("lumi.json"); }

    bool save(const char* key, bool value) {
        // Preserve the other preference if a different host changed it.
        const ProfileFile::WriteLock lock(file);
        if (!lock.acquired) return false;
        reload();
        juce::var values(new juce::DynamicObject());
        values.getDynamicObject()->setProperty("showControls", show);
        values.getDynamicObject()->setProperty("autoLoad", automatic);
        values.getDynamicObject()->setProperty(key, value);
        if (ProfileFile::write(file, juce::JSON::toString(values)).failed()) return false;
        show = static_cast<bool>(values["showControls"]);
        automatic = static_cast<bool>(values["autoLoad"]);
        return true;
    }

    const juce::File file;
    bool show = true, automatic = false;
};
} // namespace scale_remapper::lumi

namespace scale_remapper {
// Editor appearance shared by every instance and window of this user: appearance.json in the
// profile. Never part of the processor state. Values are plain names so that a missing, corrupt
// or foreign file only ever yields "unset" and the caller falls back to its defaults.
// Other keys in the file (another version) are kept when one value is saved.
class AppearancePreferences {
   public:
    explicit AppearancePreferences(juce::File path = defaultFile()) : file(std::move(path)) { reload(); }

    // Empty when unset or not a string.
    const juce::String& miniStyle() const { return style; }
    const juce::String& keyboards() const { return keyboardMode; }

    void reload() {
        const auto values = juce::JSON::parse(file);
        style = stringOf(values, "miniStyle");
        keyboardMode = stringOf(values, "keyboards");
    }

    bool setMiniStyle(const juce::String& name) { return save({{"miniStyle", name}}); }
    bool setKeyboards(const juce::String& name) { return save({{"keyboards", name}}); }
    // Both values in one write.
    bool set(const juce::String& styleName, const juce::String& keyboardsName) {
        return save({{"miniStyle", styleName}, {"keyboards", keyboardsName}});
    }

   private:
    static juce::File defaultFile() { return ProfileFile::path("appearance.json"); }

    static juce::String stringOf(const juce::var& values, const char* key) {
        const auto value = values.getProperty(key, {});
        return value.isString() ? value.toString() : juce::String();
    }

    bool save(std::initializer_list<std::pair<const char*, juce::String>> changes) {
        const ProfileFile::WriteLock lock(file);
        if (!lock.acquired) return false;
        const auto existing = juce::JSON::parse(file);
        juce::var values(new juce::DynamicObject());
        if (auto* old = existing.getDynamicObject())
            for (const auto& property : old->getProperties()) values.getDynamicObject()->setProperty(property.name, property.value);
        for (const auto& [key, value] : changes) values.getDynamicObject()->setProperty(key, value);
        if (ProfileFile::write(file, juce::JSON::toString(values)).failed()) return false;
        reload();
        return true;
    }

    const juce::File file;
    juce::String style, keyboardMode;
};
} // namespace scale_remapper
