#pragma once

#include <cstring>

#include "editor/AppearanceView.h"
#include "editor/CompactView.h"
#include "editor/ExploreView.h"
#include "lumi/Mediator.h"

namespace scale_remapper {
// What an instance remembers about its window: size, Colors, Explore and which keyboard is first.
// Lives in the processor so closing the editor loses nothing, and goes into the plug-in state as
// one optional child node. Shared by the editor and the state callbacks, never by processBlock.
class EditorViewState {
   public:
    static constexpr int minWidth = 460, maxWidth = 1440, minHeight = 84, maxHeight = 1200;

    struct Values {
        int width = 550, height = 750;          // The window as it is now (may be a Strip or Keys size).
        int fullWidth = 550, fullHeight = 750;  // The last full-layout size, for Play/Explore.
        bool colours = true, exploring = false, mappedFirst = false;

        bool operator==(const Values& other) const {
            return width == other.width && height == other.height && fullWidth == other.fullWidth &&
                   fullHeight == other.fullHeight && colours == other.colours && exploring == other.exploring &&
                   mappedFirst == other.mappedFirst;
        }
    };

    static juce::Identifier stateType() { return "EditorView"; }

    Values get() const {
        const juce::ScopedLock lock(mutex);
        return values;
    }
    // Returns true when the sanitised values actually changed.
    bool set(Values next) {
        const juce::ScopedLock lock(mutex);
        next = sanitised(next);
        if (values == next) return false;
        values = next;
        return true;
    }
    // The editor's own write. Refused while a restored view is waiting for it to be applied, so a
    // layout pass made before the next timer tick cannot overwrite the restored view with its stale one.
    bool setIfCurrent(Values next, uint64_t appliedVersion) {
        const juce::ScopedLock lock(mutex);
        if (externalRevision != appliedVersion) return false;
        next = sanitised(next);
        if (values == next) return false;
        values = next;
        return true;
    }
    // Called from setStateInformation. Bumps externalRevision so an open editor applies the restored view.
    void restore(Values next) {
        const juce::ScopedLock lock(mutex);
        values = sanitised(next);
        ++externalRevision;
    }
    uint64_t externalVersion() const {
        const juce::ScopedLock lock(mutex);
        return externalRevision;
    }
    // The Colors button on a LUMI keyboard acts on the instance, with or without a window.
    void toggleColours() {
        const juce::ScopedLock lock(mutex);
        values.colours = !values.colours;
    }

    juce::ValueTree toState() const {
        const auto current = get();
        juce::ValueTree state(stateType());
        state.setProperty("version", 1, nullptr);
        state.setProperty("width", current.width, nullptr);
        state.setProperty("height", current.height, nullptr);
        state.setProperty("fullWidth", current.fullWidth, nullptr);
        state.setProperty("fullHeight", current.fullHeight, nullptr);
        state.setProperty("colours", current.colours ? 1 : 0, nullptr);
        state.setProperty("exploring", current.exploring ? 1 : 0, nullptr);
        state.setProperty("mappedFirst", current.mappedFirst ? 1 : 0, nullptr);
        return state;
    }

    // A missing, unknown or unusable node gives the defaults, as before this node existed.
    static Values fromState(const juce::ValueTree& state) {
        if (!state.hasType(stateType()) || state.getProperty("version").toString() != "1") return {};
        auto number = [&](const char* key, int fallback) {
            const auto text = state.getProperty(key).toString().trim();
            return text.containsOnly("-0123456789") && text.isNotEmpty() ? text.getIntValue() : fallback;
        };
        Values result;
        result.width = number("width", result.width);
        result.height = number("height", result.height);
        result.fullWidth = number("fullWidth", result.fullWidth);
        result.fullHeight = number("fullHeight", result.fullHeight);
        result.colours = number("colours", 1) != 0;
        result.exploring = number("exploring", 0) != 0;
        result.mappedFirst = number("mappedFirst", 0) != 0;
        return sanitised(result);
    }

    // Sizes stay inside what the editor accepts; the full size must be a full layout (not Strip or Keys).
    static Values sanitised(Values next) {
        const Values defaults;
        auto inside = [](int value, int low, int high) { return value >= low && value <= high; };
        if (!inside(next.fullWidth, minWidth, maxWidth) || !inside(next.fullHeight, EditorLayout::fullHeight, maxHeight)) {
            next.fullWidth = defaults.fullWidth;
            next.fullHeight = defaults.fullHeight;
        }
        if (!inside(next.width, minWidth, maxWidth) || !inside(next.height, minHeight, maxHeight)) {
            next.width = next.fullWidth;
            next.height = next.fullHeight;
        }
        return next;
    }

   private:
    mutable juce::CriticalSection mutex;
    Values values;
    uint64_t externalRevision = 0;
};
}  // namespace scale_remapper

class CustomEditor final : public juce::AudioProcessorEditor, private juce::Timer {
    using Layout = scale_remapper::EditorLayout;
    using Choice = scale_remapper::ScaleChoice;
    using Scales = scale_remapper::EditorScales;
    using Scale = scale_remapper::ScaleState;
    using Button = scale_remapper::EditorButton;

   public:
    CustomEditor(juce::AudioProcessor& proc, juce::AudioProcessorValueTreeState& parameters, Scale& state,
                 scale_remapper::PresetFilterState& filterState, scale_remapper::PresetNavigation& keys,
                 scale_remapper::EditorViewState& viewState, Mediator& lumi,
                 std::function<void(std::optional<int>)> preview)
        : AudioProcessorEditor(proc), params(parameters), scale(state), savedFilters(filterState), navigation(keys),
          savedView(viewState), mediator(lumi) {
        mediator.activate();  // A window just opened for this instance: it owns the device now.
        appliedViewVersion = savedView.externalVersion();
        const auto remembered = savedView.get();
        colours = lastColours = remembered.colours;
        fullSize = {remembered.fullWidth, remembered.fullHeight};
        exploring = remembered.exploring;
        compact.mappedFirst = remembered.mappedFirst;
        addChildComponent(picker);
        addChildComponent(browser);
        picker.onChoose = [this](juce::String tag, scale_remapper::CategoryPicker::Action action) {
            filters.choose(std::move(tag), action);
        };
        browser.onInfo = [this](const Scales::Entry& entry, juce::Button& button) {
            remapped.stopPreview();
            infoPanel.open(scales, entry, button, appearance.style(), root);
        };
        addChildComponent(modes);
        addChildComponent(filters);
        filters.onChange = [this](const scale_remapper::PresetQuery& query) {
            const bool changed = !(query == savedFilters.get());
            savedFilters.set(query);
            observedQuery = query;
            refreshFilteredPresets();
            if (changed) notifyNonParameterStateChanged();
        };
        filters.onResize = [this] { resized(); };
        browser.onChoice = [this](Choice next) { select(next); };
        modes.onChoice = [this](Choice next) { selectMode(next); };
        addAndMakeVisible(orbit);
        bind(playButton, "Play", [this] { showExplore(false); });
        bind(exploreButton, "Explore", [this] { showExplore(true); });
        bind(detailsButton, "Details", [this] {
            expanded = !expanded;
            showExplore(true);
        });
        bind(listButton, "SwitchList", [this] {
            showingModes = !showingModes;
            showExplore(true);
        });
        addAndMakeVisible(original);
        addAndMakeVisible(remapped);
        remapped.onPreview = std::move(preview);
        original.onKey = [this](int key) {
            timerCallback();
            if (key != root) select(choice.toggleKey(root, key));
        };
        bind(enabledButton, "transformEnabled", [this] { write("transformEnabled", !enabled); });
        bind(coloursButton, "Colours", [this] {
            colours = !colours;
            auto now = savedView.get();
            now.colours = colours;
            if (savedView.set(now)) notifyNonParameterStateChanged();
        });
        bindPair(rootButtons, "Root", [this](int delta) { write("root", (root + delta + 12) % 12); });
        bindPair(tonesButtons, "Tones", [this](int delta) { select({(choice.tones - 1 + delta + 12) % 12 + 1, 0, 0}); });
        bindPair(indexButtons, "Scale", [this](int delta) {
            auto next = choice;
            const int count = next.families();
            next.index = (next.index + delta + count) % count;
            // Preserve the host's normalised mode across families, even when
            // the current family has only one mode. Manual steps take priority.
            const float mode = params.getParameter("mode")->getValue();
            const bool matches = choice.family().intervals(mode) == choice.intervals();
            navigate(next.tones, next.rawIndex(), matches ? mode : choice.rawMode());
        });
        bindPair(modeButtons, "Mode", [this](int delta) {
            auto next = choice;
            const int count = next.family().modes;
            next.mode = (next.mode + delta + count) % count;
            selectMode(next);
        });
        bindPair(shiftButtons, "Shift", [this](int delta) {
            int nextRoot = root;
            const auto next = choice.shifted(nextRoot, delta);
            write("root", nextRoot);
            selectMode(next);
        });
        bind(compact.mini, "MiniSettings", [this] { showAppearance(); });
        bind(compact.name, "PresetName", [this] { openFull(true); });
        bind(compact.expand, "Expand", [this] { openFull(false); });
        bind(compact.prev, "PresetPrev", [this] { stepPreset(-1); });
        bind(compact.next, "PresetNext", [this] { stepPreset(1); });
        bind(compact.input, "ShowOriginal", [this] { showMappedFirst(false); });
        bind(compact.output, "ShowRemapped", [this] { showMappedFirst(true); });
        bind(settingsButton, "Settings", [this] { showAppearance(); });
        bind(lumiButton, "LumiControls", [this] { showAppearance(true); });
        appearance.onShowLumi = [this](bool show) {
            lumiSaveFailed = !mediator.settings().setShowControls(show);
            refreshLumi();
        };
        appearance.onAutoLoad = [this](bool load) {
            lumiSaveFailed = !mediator.settings().setAutoLoad(load);
            refreshLumi();
        };
        appearance.onLoad = [this] {
            lumiSaveFailed = false;
            mediator.loadProgram();
            timerCallback();
        };
        appearance.onKeys = [this](const scale_remapper::NavigationSettings& next) {
            const bool changed = !(next == navigation.get());
            if (!navigation.set(next)) return false;
            if (changed) notifyNonParameterStateChanged();
            return true;
        };
        appearance.currentKeys = [this] { return navigation.get(); };
        appearance.restore(appearancePreferences);
        appearance.onChange = [this](scale_remapper::AppearanceView::Change what) {
            // Best effort: a read-only profile must not stop the window from changing.
            // Write only the changed field so another open window's choice is preserved.
            if (what == scale_remapper::AppearanceView::Change::style)
                appearancePreferences.setMiniStyle(appearance.styleName(appearance.style()));
            else
                appearancePreferences.setKeyboards(appearance.keyboardsName(appearance.keyboards()));
            updateMiniOrbits();
            resized();
            repaint();
        };
        appearance.onClose = [this] {
            appearance.setVisible(false);
            if (isShowing()) {
                auto& target = compact.mini.isVisible() ? compact.mini
                    : fromLumiShortcut && lumiButton.isVisible() ? lumiButton : settingsButton;
                target.grabKeyboardFocus();
            }
        };
        addChildComponent(appearance);
        filters.onManage = [this] { remapped.stopPreview(); refreshPresetActions(); presetActions.open(); };
        presetActions.onClose = [this] { closePresetActions(); };
        presetActions.onSave = [this](juce::String name) {
            const auto pattern = scale.effectiveSteps();
            PresetStore::MergeReport report;
            const auto result = presetStore.add({std::move(name), {pattern.steps.begin(), pattern.steps.begin() + pattern.count}}, report);
            finishPresetOperation(result, report);
        };
        presetActions.onFile = [this](bool exporting) { choosePresetFile(exporting); };
        presetActions.onConfirmOverwrite = [this](const juce::File& target) { exportPresetFile(target); };
        presetActions.onRename = [this](const PresetStore::Preset& target, juce::String newName) {
            changeUserPreset(presetStore.rename(target, newName), "Renamed");
        };
        presetActions.onDelete = [this](const PresetStore::Preset& target) {
            changeUserPreset(presetStore.remove(target), "Deleted");
        };
        addChildComponent(presetActions);
        addChildComponent(infoPanel);
        picker.setCategories(scales.classifications());
        observedQuery = savedFilters.get();
        filters.restore(scales.validQuery(observedQuery));
        reloadUserPresets();
        setResizable(true, true);
        setResizeLimits(460, 84, 1440, 1200);
        setSize(remembered.width, remembered.height);
        showExplore(exploring);
        timerCallback();
        remember = true;
        rememberView();
        startTimerHz(30);
    }
    ~CustomEditor() override {
        stopTimer();
        discardStagedExport();
        remapped.stopPreview();
    }

    void visibilityChanged() override {
        if (!isVisible()) remapped.stopPreview();
    }

   #if defined(SR_TEST_BUILD)
    void completePresetFileForTest(const juce::File& file, bool exporting) { completePresetFile(file, exporting); }
   #endif

    void setLibrary(Scales library) {
        scales = std::move(library);
        picker.setCategories(scales.classifications());
        filters.restore(scales.validQuery(observedQuery));
        refreshFilteredPresets();
        if (lastSteps.front() != 0) updateModes();
        if (appearance.isVisible()) appearance.display(choice.keys(root), scaleName());
        repaint();
    }

    // Poll the processor directly. A refresh neither writes parameters nor
    // clears a dirty flag that could race with the last automation event.
    void timerCallback() override {
        if (pendingHostNotify) {
            pendingHostNotify = false;
            notifyNonParameterStateChanged();
        }
        reloadUserPresets(false);  // A save or import in another window or process.
        const auto query = savedFilters.get();
        if (!(query == observedQuery)) {
            observedQuery = query;
            filters.restore(scales.validQuery(query));
            refreshFilteredPresets();
        }
        refreshLumi();
        const auto viewVersion = savedView.externalVersion();
        if (viewVersion != appliedViewVersion) {
            appliedViewVersion = viewVersion;
            const auto restored = savedView.get();
            const juce::ScopedValueSetter<bool> quiet(remember, false);
            colours = restored.colours;
            fullSize = {restored.fullWidth, restored.fullHeight};
            compact.mappedFirst = restored.mappedFirst;
            showExplore(restored.exploring);
            if (getWidth() != restored.width || getHeight() != restored.height)
                setBoundsConstrained(getBounds().withSize(restored.width, restored.height));
        } else {
            colours = savedView.get().colours;  // The LUMI button changes it in the processor.
        }
        const auto pattern = scale.effectiveSteps();
        const int pitch = rootParameter.get();
        const bool active = enabledParameter.get();
        const bool scaleChanged = pattern.steps != lastSteps;
        if (!scaleChanged && root == pitch && enabled == active && colours == lastColours) return;
        if (scaleChanged) {
            const auto resolved = Choice::find(pattern);
            jassert(resolved.has_value());
            if (!resolved) return;
            choice = *resolved;
            lastSteps = pattern.steps;
            browser.highlight(choice, true);
            if (browser.isVisible() && !infoPanel.isVisible() && browser.getSelectedRow() >= 0)
                browser.scrollToEnsureRowIsOnscreen(browser.getSelectedRow());
            updateDetailsText();
            updateModes();
            intervals.clear();
            for (size_t i = 0; i < pattern.count; ++i) {
                if (i > 0) intervals << " ";
                intervals << pattern.steps[i];
            }
            setDescription("Intervals: " + intervals);
        }
        if (!active) remapped.stopPreview();
        enabled = active;
        root = pitch;
        lastColours = colours;
        enabledButton.setButtonText(enabled ? "On" : "Off");
        enabledButton.setToggleState(enabled, juce::dontSendNotification);
        coloursButton.setToggleState(colours, juce::dontSendNotification);
        const auto keys = choice.keys(root);
        orbit.display(keys);
        updateMiniOrbits();
        if (appearance.isVisible()) appearance.display(keys, scaleName());
        original.display(keys, enabled, colours);
        remapped.display(keys, enabled, colours);
        repaint();
    }

    void resized() override {
        const auto layout = currentLayout();
        const bool full = !layout.compact;
        if ((!full || !exploring) && presetActions.isVisible()) closePresetActions();
        presetActions.setBounds(getLocalBounds());
        if (full) fullSize = {getWidth(), getHeight()};
        rememberView();
        for (auto* button : {&playButton, &exploreButton, &settingsButton}) button->setVisible(full);
        coloursButton.setVisible(!layout.colors.isEmpty());
        const bool presets = full && exploring && !showingModes;
        filters.setVisible(presets);
        picker.setVisible(presets);
        browser.setVisible(presets && !filters.inAtlas());
        if (!presets && infoPanel.isVisible()) infoPanel.close();
        infoPanel.setBounds(getLocalBounds());
        modes.setVisible(full && exploring && showingModes);
        detailsButton.setVisible(full && exploring);
        listButton.setVisible(full && exploring);
        orbit.setVisible(!layout.orbit.isEmpty());
        orbit.setBounds(layout.orbit);
        appearance.setBounds(getLocalBounds());
        refreshLumi();
        compact.place(layout, enabledButton);
        rootButtons.place(layout.root);
        tonesButtons.place(layout.tones);
        indexButtons.place(layout.scale);
        modeButtons.place(layout.mode);
        const auto rail = layout.originalRail;
        shiftButtons.place(rail.isEmpty() ? Layout::Rect{} : rail.withWidth(120).withRightX(rail.getRight()), false);
        original.setVisible(!layout.original.isEmpty());
        remapped.setVisible(!layout.remapped.isEmpty());
        original.setBounds(layout.original);
        remapped.setBounds(layout.remapped);
        if (!full) return;

        auto tabs = layout.tabs.reduced(3);
        playButton.setBounds(tabs.removeFromLeft(68));
        exploreButton.setBounds(tabs);
        enabledButton.setBounds(layout.header.withWidth(70).withRightX(layout.header.getRight()).withSizeKeepingCentre(70, 32));
        settingsButton.setBounds(enabledButton.getX() - 40, enabledButton.getY(), 32, 32);
        lumiButton.setBounds(layout.header.getX() + 32, layout.header.getY() + 28, 62, 24);
        if (exploring) {
            detailsButton.setBounds(layout.details);
            listButton.setBounds(layout.switchList);
            filters.setBounds(layout.listHeader.withHeight(filters.preferredHeight()));
            picker.setBounds(layout.list.withTop(filters.getBottom() + 6));
            for (auto* list : {&browser, &modes}) {
                const bool firstLayout = list->getBounds().isEmpty();
                list->setBounds(list == &browser ? picker.listBounds() : layout.list);
                if (firstLayout && list->getSelectedRow() >= 0)
                    list->scrollToEnsureRowIsOnscreen(list->getSelectedRow());
            }
        }
        if (coloursButton.isVisible()) coloursButton.setBounds(layout.colors.withSizeKeepingCentre(96, 32));
    }

    void paint(juce::Graphics& g) override {
        using namespace scale_remapper;
        const auto layout = currentLayout();
        g.fillAll(background);
        if (layout.compact) {
            compact.paint(g, layout, choice, root, scaleName(), appearance.style());
            if (!layout.originalRail.isEmpty()) shiftButtons.paint(g, {}, "Shift");
            return;
        }
        g.setColour(card);
        g.fillRoundedRectangle(layout.tabs.toFloat(), 9);
        g.setColour(surface);
        g.fillRect(0, layout.header.getBottom() - 1, getWidth(), 1);
        auto brand = lumiButton.isVisible() ? layout.header.withTrimmedBottom(24) : layout.header;
        g.setColour(accent);
        for (int length : {6, 18, 12, 24, 10}) {
            auto bar = brand.removeFromLeft(5).withSizeKeepingCentre(3, length);
            g.fillRoundedRectangle(bar.toFloat(), 1.5f);
        }
        label(g, "ScaleRemapper", brand.withTrimmedLeft(8), getWidth() < 510 ? 16 : 18, foreground);

        if (exploring)
            paintExplore(g, layout);
        else
            paintSummary(g, layout);
        if (!exploring || expanded) {
            auto position = [](int index, int count) { return juce::String(index + 1) + " / " + juce::String(count); };
            rootButtons.paint(g, "ROOT", noteNames[root], accent);
            tonesButtons.paint(g, "TONES", juce::String(choice.tones));
            indexButtons.paint(g, "SCALE GROUP", position(choice.index, choice.families()));
            modeButtons.paint(g, "MODE", position(choice.mode, choice.family().modes));
        }
        shiftButtons.paint(g, {}, "Shift");
        if (!layout.keyboardTabs.isEmpty()) {
            g.setColour(card);
            g.fillRoundedRectangle(layout.keyboardTabs.toFloat(), 8);
        } else if (!layout.original.isEmpty()) {
            label(g, "Original", layout.originalRail, 17, foreground);
            label(g, "Click keys to edit", layout.originalRail.withTrimmedLeft(80), 14, textColour, false);
            label(g, "Remapped", layout.remappedRail, 17, foreground);
        }
    }

   private:
    using PresetStore = scale_remapper::PresetLibrary;

    void refreshFilteredPresets() {
        browser.getViewport()->setViewPosition(0, 0);
        displayPresets(scales.search(filters.currentQuery()));
    }

    // Applies the shared personal presets to this editor's view. `force` re-checks the file at once
    // (after this window's own import or save); otherwise the shared layer only stats it now and then.
    void reloadUserPresets(bool force = true) {
        userPresets->refresh(presetStore, force);
        if (!force && appliedPresets == userPresets->version()) return;
        appliedPresets = userPresets->version();
        if (const auto latest = userPresets->presets()) scales.setUserPresets(*latest);
        displayPresets(scales.search(filters.currentQuery()));
        if (lastSteps.front() != 0) updateModes();
        if (appearance.isVisible()) appearance.display(choice.keys(root), scaleName());
        if (presetActions.isVisible()) refreshPresetActions();
        repaint();
    }

    void changeUserPreset(const juce::Result& result, const juce::String& done) {
        // Always re-read: a failure usually means another window changed the file first.
        reloadUserPresets();
        refreshPresetActions();
        presetActions.display(result.wasOk() ? done : result.getErrorMessage());
    }

    void refreshPresetActions() {
        const auto pattern = scale.effectiveSteps();
        const auto latest = userPresets->presets();
        presetActions.setPresets(latest ? *latest : PresetStore::Presets{}, {pattern.steps.begin(), pattern.steps.begin() + pattern.count});
    }

    void finishPresetOperation(const juce::Result& result, const PresetStore::MergeReport& counts,
                               const juce::String& detail = {}) {
        if (result.failed()) {
            presetActions.display(result.getErrorMessage() + detail);
            return;
        }
        reloadUserPresets();
        refreshPresetActions();
        presetActions.display("Added: " + juce::String(counts.added) + "   Duplicates: " + juce::String(counts.duplicates) +
                              "   Conflicts: " + juce::String(counts.conflicts) +
                              (counts.reason.isEmpty() ? juce::String() : "\n" + counts.reason) + detail);
    }

    void importTextContent(const juce::String& content) {
        PresetStore::MergeReport counts;
        auto parsed = scale_remapper::ScaleImport::parse(content);
        using Reason = scale_remapper::ScaleImport::Reason;
        juce::StringArray errors;
        for (const auto& error : parsed.errors) {
            const auto* reason = error.reason == Reason::missingName ? "missing name"
                : error.reason == Reason::invalidInterval ? "invalid interval" : "intervals do not close the octave";
            errors.add("Line " + juce::String(error.line) + ": " + reason);
        }
        PresetStore::Presets entries;
        for (auto& entry : parsed.entries) {
            if (entry.name.length() > 128) errors.add("Line " + juce::String(entry.line) + ": name exceeds 128 characters");
            else entries.push_back({std::move(entry.name), std::move(entry.intervals)});
        }
        const auto detail = errors.isEmpty() ? juce::String() : "\n\nSkipped lines: " + juce::String(errors.size()) + "\n" + errors.joinIntoString("\n");
        const auto result = presetStore.importPresets(std::move(entries), counts);
        finishPresetOperation(result, counts, detail);
    }

    void importPresetFile(const juce::File& file) {
        PresetStore::MergeReport counts;
        if (!file.hasFileExtension("txt")) {
            const auto result = presetStore.importFrom(file, counts);
            finishPresetOperation(result, counts);
            return;
        }
        if (!file.existsAsFile() || file.getSize() > 4 * 1024 * 1024) {
            presetActions.display("Cannot read scales.txt or file exceeds size limit");
            return;
        }
        juce::FileInputStream stream(file);
        if (!stream.openedOk()) {
            presetActions.display("Cannot read scales.txt");
            return;
        }
        importTextContent(stream.readEntireStreamAsString());
    }

    void importPresetURL(const juce::URL& url) {
        if (url.isEmpty()) return;
       #if !JUCE_IOS
        // On iOS the URL carries the security-scoped access: always read through it.
        if (url.isLocalFile()) {
            const auto local = url.getLocalFile();
            if (local.existsAsFile()) {
                importPresetFile(local);
                return;
            }
        }
       #endif
        auto stream = url.createInputStream(juce::URL::InputStreamOptions(juce::URL::ParameterHandling::inAddress));
        if (stream == nullptr) {
            presetActions.display("Cannot read preset document");
            return;
        }
        juce::MemoryBlock bytes;
        constexpr size_t maxBytes = 4 * 1024 * 1024;
        stream->readIntoMemoryBlock(bytes, static_cast<ssize_t>(maxBytes + 1));
        if (bytes.getSize() == 0 || bytes.getSize() > maxBytes) {
            presetActions.display("Cannot read preset document or file exceeds size limit");
            return;
        }
        if (std::memchr(bytes.getData(), 0, bytes.getSize()) != nullptr ||
            !juce::CharPointer_UTF8::isValidString(static_cast<const char*>(bytes.getData()), static_cast<int>(bytes.getSize()))) {
            presetActions.display("Incomplete or invalid UTF-8 preset file");
            return;
        }
        const auto content = juce::String::fromUTF8(static_cast<const char*>(bytes.getData()), static_cast<int>(bytes.getSize()));
        if (url.getFileName().endsWithIgnoreCase(".txt")) {
            importTextContent(content);
            return;
        }
        PresetStore::MergeReport counts;
        const auto result = presetStore.importFromJson(content, counts);
        finishPresetOperation(result, counts);
    }

    void exportPresetFile(const juce::File& target) {
        const auto result = presetStore.exportTo(target);
        presetActions.display(result.wasOk() ? "Library exported" : result.getErrorMessage());
    }

    void choosePresetFile(bool exporting) {
        if (fileDialogActive) return;
        presetActions.disarmOverwrite();
        juce::File initialFile;
       #if JUCE_IOS
        if (exporting) {
            discardStagedExport();
            // A directory of its own per export: two windows exporting at once cannot share or delete each other's file.
            const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                    .getChildFile("ScaleRemapper-export-" + juce::Uuid().toDashedString());
            stagedExportFile = folder.getChildFile("ScaleRemapper-presets.json");
            const auto staged = folder.createDirectory().wasOk() ? presetStore.exportTo(stagedExportFile)
                                                                   : juce::Result::fail("Cannot stage the export");
            if (staged.failed()) {
                discardStagedExport();
                presetActions.display(staged.getErrorMessage());
                return;
            }
            initialFile = stagedExportFile;
        }
       #endif
        fileDialogActive = true;
       #if defined(SR_TEST_BUILD)
        const bool useNativeDialog = false; // Exercise teardown without creating a native OS dialog in CTest.
       #else
        const bool useNativeDialog = true;
       #endif
        fileChooser = std::make_unique<juce::FileChooser>(exporting ? "Export presets" : "Import presets",
            initialFile, exporting ? "*.json" : "*.json;*.txt", useNativeDialog, false, this);
        using Browser = juce::FileBrowserComponent;
        const int flags = Browser::canSelectFiles |
                          (exporting ? (Browser::saveMode | Browser::warnAboutOverwriting) : Browser::openMode);
        fileChooser->launchAsync(flags,
            [safe = juce::Component::SafePointer<CustomEditor>(this), exporting, useNativeDialog](const juce::FileChooser& chooser) {
                (void) useNativeDialog;  // Only the desktop branch reads it.
                if (safe == nullptr) return;
                safe->fileDialogActive = false;
               #if JUCE_IOS
                safe->discardStagedExport();
                if (exporting) {
                    if (safe->presetActions.isVisible() && !chooser.getURLResult().isEmpty())
                        safe->presetActions.display("Library exported");
                    return;
                }
                if (safe->presetActions.isVisible()) safe->importPresetURL(chooser.getURLResult());
                return;
               #else
                const auto result = chooser.getResult();
                const bool confirmedByDialog = exporting && useNativeDialog && result.hasFileExtension("json");
                safe->completePresetFile(result, exporting, confirmedByDialog);
               #endif
            });
    }

    void completePresetFile(const juce::File& file, bool exporting, bool confirmedByDialog = false) {
        if (!presetActions.isVisible() || file == juce::File{}) return;
        if (exporting) {
            const auto target = file.hasFileExtension("json") ? file : file.withFileExtension("json");
            if (target == presetStore.path()) {
                presetActions.display("Choose a destination outside the active preset library");
                return;
            }
            if (target.exists() && !confirmedByDialog) {
                presetActions.armOverwrite(target);
                return;
            }
            exportPresetFile(target);
        } else importPresetFile(file);
    }

    void discardStagedExport() {
        if (stagedExportFile == juce::File{}) return;
        stagedExportFile.getParentDirectory().deleteRecursively();
        stagedExportFile = juce::File{};
    }

    void closePresetActions() {
        presetActions.disarmOverwrite();
        presetActions.setVisible(false);
        fileChooser.reset();
        fileDialogActive = false;
        discardStagedExport();
        if (auto* manage = filters.findChildWithID("ManagePresets"); manage != nullptr && manage->isShowing())
            manage->grabKeyboardFocus();
    }

    Layout currentLayout() const {
        return {getLocalBounds(), exploring, expanded, compact.mappedFirst, appearance.keyboards()};
    }

    void displayPresets(std::vector<Scales::Entry> entries) {
        const auto& query = filters.currentQuery();
        picker.display(query, scales.counts(query), scales.counts({})[{}].count, filters.inAtlas());
        if (query.text.isNotEmpty()) {
            browser.emptyHint = "Clear the search text.";
            browser.setEmptyAction("Clear search", [this] { filters.clearSearch(); });
        } else if (!query.allTones()) {
            browser.emptyHint = "Choose All tones.";
            browser.setEmptyAction("All tones", [this] { filters.clearTones(); });
        } else {
            browser.emptyHint = "Remove the category.";
            browser.setEmptyAction("All scales", [this] {
                filters.choose({}, scale_remapper::CategoryPicker::Action::select);
            });
        }
        if (exploring) resized();
        compact.setHasPresets(!entries.empty());
        browser.display(std::move(entries), choice);
    }

    void stepPreset(int direction) {
        if (const auto next = browser.adjacent(choice, direction)) select(*next);
    }

    void notifyNonParameterStateChanged() {
        processor.updateHostDisplay(juce::AudioProcessor::ChangeDetails{}.withNonParameterStateChanged(true));
    }

    // Copies what this window shows into the instance, so the next window (or a saved project) opens the same.
    // Not before construction has finished: the first layouts are not the user's choice.
    void rememberView(bool immediateNotify = false) {
        if (!remember) return;
        auto now = savedView.get();
        now.width = getWidth();
        now.height = getHeight();
        now.fullWidth = fullSize.x;
        now.fullHeight = fullSize.y;
        now.exploring = exploring;
        now.mappedFirst = compact.mappedFirst;
        if (!savedView.setIfCurrent(now, appliedViewVersion)) return;
        if (immediateNotify) {
            pendingHostNotify = false;
            notifyNonParameterStateChanged();
        } else {
            pendingHostNotify = true;
        }
    }

    void showMappedFirst(bool mapped) {
        compact.mappedFirst = mapped;
        rememberView(true);
        resized();
        repaint();
    }

    void refreshLumi() {
        const auto& preferences = mediator.settings();
        const auto status = mediator.status();
        const bool show = getHeight() >= Layout::fullHeight && preferences.showControls()
            && status != scale_remapper::lumi::ProgramStatus::disconnected;
        if (lumiButton.isVisible() != show) {
            lumiButton.setVisible(show);
            repaint();
        }
        if (appearance.isVisible())
            appearance.updateLumi(preferences.showControls(), preferences.autoLoad(), status, lumiSaveFailed);
    }

    void showAppearance(bool lumi = false, bool keys = false) {
        remapped.stopPreview();
        fromLumiShortcut = lumi;
        lumiSaveFailed = false;
        mediator.settings().reload();
        appearance.display(choice.keys(root), scaleName());
        appearance.setVisible(true);
        refreshLumi();
        if (keys) appearance.showKeys();
        else appearance.showLumi(lumi);
    }

    void openFull(bool library) {
        if (library) showingModes = false;
        showExplore(library);
        // Request once. A host may clamp or reject it; resized() only lays out
        // the space we actually get, leaving both shortcuts available.
        setBoundsConstrained(getBounds().withSize(fullSize.x, fullSize.y));
    }

    void showExplore(bool show) {
        exploring = show;
        rememberView(true);
        playButton.setToggleState(!show, juce::dontSendNotification);
        exploreButton.setToggleState(show, juce::dontSendNotification);
        detailsButton.setToggleState(expanded, juce::dontSendNotification);
        listButton.setToggleState(showingModes, juce::dontSendNotification);
        listButton.setButtonText(juce::String::fromUTF8(showingModes ? "‹ Presets" : "Modes ›"));
        updateDetailsText();
        resized();
        repaint();
    }

    void updateMiniOrbits() {
        browser.setMiniOrbit(appearance.style(), root);
        modes.setMiniOrbit(appearance.style(), root);
    }

    void updateModes() {
        std::vector<Scales::Entry> siblings;
        for (int mode = 0; mode < choice.family().modes; ++mode) {
            const Choice sibling{choice.tones, choice.index, mode};
            siblings.push_back({sibling, scales.name(sibling)});
        }
        modes.display(std::move(siblings), choice);
    }

    void updateDetailsText() {
        detailsButton.setButtonText(juce::String(choice.tones) + " tones " + juce::String::fromUTF8(expanded ? "▴" : "▾"));
    }

    static void label(juce::Graphics& g, const juce::String& text, Layout::Rect bounds, float height,
                      juce::Colour colour, bool bold = true) {
        g.setColour(colour);
        g.setFont(juce::FontOptions(height, bold ? juce::Font::bold : juce::Font::plain));
        g.drawText(text, bounds, juce::Justification::centredLeft);
    }

    juce::String scaleName() const {
        const auto name = scales.name(choice);
        return name == "Unknown" ? juce::String(choice.tones) + " tones" : name;
    }

    void paintExplore(juce::Graphics& g, const Layout& layout) const {
        using namespace scale_remapper;
        auto info = layout.summary.withSizeKeepingCentre(layout.summary.getWidth(), 56);
        auto title = info.removeFromTop(30);
        const juce::Font tonicFont(juce::FontOptions(22.0f, juce::Font::bold));
        label(g, noteNames[root], title.removeFromLeft(tonicWidth(tonicFont, noteNames[root], 6)), 22, lime);
        label(g, scaleName(), title, 22, foreground);
        label(g, "INTERVALS", info.removeFromLeft(82), 13, textColour);
        g.setFont(15.0f);
        g.setColour(foreground);
        g.drawFittedText(intervals, info, juce::Justification::centredLeft, 1);
        if (layout.wide) {
            g.setColour(surface);
            g.fillRect(layout.list.getX() - 11, layout.listHeader.getY(), 1,
                       layout.list.getBottom() - layout.listHeader.getY());
        }
        if (!showingModes) return;
        label(g, "Modes", layout.listHeader, 17, foreground);
        g.setFont(13.0f);
        g.setColour(textColour);
        g.drawText("INTERVALS", layout.listHeader.withTrimmedRight(14), juce::Justification::centredRight);
    }

    void paintSummary(juce::Graphics& g, const Layout& layout) const {
        using namespace scale_remapper;
        const float size = layout.titleSize;
        const int titleHeight = layout.titleHeight;
        auto info = layout.summary;
        auto badge = info.removeFromTop(36).withRight(layout.presetArrows.getX());
        g.setColour(card);
        g.fillRoundedRectangle(layout.presetArrows.toFloat(), 7);
        const auto colour = enabled ? accent : textColour;
        g.setColour(colour);
        g.fillEllipse(badge.removeFromLeft(8).withSizeKeepingCentre(7, 7).toFloat());
        label(g, enabled ? "PLAYING" : "BYPASSED", badge.withTrimmedLeft(6), 13, colour);

        auto title = info.removeFromTop(titleHeight);
        const juce::Font font(juce::FontOptions(size, juce::Font::bold));
        const auto tonic = noteNames[root];
        const auto name = scaleName();
        const auto width = juce::GlyphArrangement::getStringWidthInt(font, tonic);
        const bool wraps = width + 8 + juce::GlyphArrangement::getStringWidthInt(font, name) > title.getWidth();
        auto rootBox = title.removeFromLeft(width + 8);
        if (wraps) rootBox = rootBox.withHeight(titleHeight / 2);
        label(g, tonic, rootBox, size, accent);
        g.setFont(font);
        g.setColour(foreground);
        g.drawFittedText(name, title, juce::Justification::centredLeft, 2, 0.75f);
        label(g, "INTERVALS", info.removeFromTop(24), 13, textColour);
        g.setColour(foreground);
        g.setFont(18.0f);
        g.drawFittedText(intervals, info,
                         juce::Justification::centredLeft, 1);
    }

    struct Pair {
        Button prev{"<"}, next{">"};
        Layout::Rect bounds;

        void place(Layout::Rect area, bool labelled = true) {
            prev.setVisible(!area.isEmpty());
            next.setVisible(!area.isEmpty());
            if (area.isEmpty()) return;
            bounds = labelled ? area.withTrimmedTop(22) : area.withSizeKeepingCentre(area.getWidth(), 32);
            prev.setBounds(bounds.withWidth(28));
            next.setBounds(bounds.withWidth(28).withRightX(bounds.getRight()));
        }

        void paint(juce::Graphics& g, const juce::String& name, const juce::String& value,
                   juce::Colour colour = scale_remapper::foreground) const {
            if (name.isNotEmpty())
                label(g, name, {bounds.getX(), bounds.getY() - 24, bounds.getWidth(), 22}, 13, scale_remapper::textColour);
            g.setColour(scale_remapper::card);
            g.fillRoundedRectangle(bounds.toFloat(), 7);
            g.setFont(juce::FontOptions(16.0f, juce::Font::bold));
            g.setColour(colour);
            g.drawFittedText(value, bounds.reduced(28, 0), juce::Justification::centred, 1);
        }
    };

    void bind(Button& button, const juce::String& id, std::function<void()> action) {
        button.setComponentID(id);
        button.setTitle(id);
        button.onClick = [this, action] {
            timerCallback();
            action();
            timerCallback();
        };
        addAndMakeVisible(button);
    }
    void bindPair(Pair& pair, const juce::String& id, std::function<void(int)> move) {
        bind(pair.prev, id + "Prev", [move] { move(-1); });
        bind(pair.next, id + "Next", [move] { move(1); });
    }
    bool write(const char* id, float value) {
        auto* parameter = params.getParameter(id);
        const float raw = parameter->convertTo0to1(value);
        if (juce::exactlyEqual(raw, parameter->getValue())) return false;
        parameter->beginChangeGesture();
        parameter->setValueNotifyingHost(raw);
        parameter->endChangeGesture();
        return true;
    }
    void select(Choice next) { navigate(next.tones, next.rawIndex(), next.rawMode()); }
    void selectMode(Choice next) {
        const float index = params.getParameter("index")->getValue();
        const auto& family = scale_remapper::ScaleCatalogue::instance().family(next.tones, index);
        navigate(next.tones, &family == &next.family() ? index : next.rawIndex(), next.rawMode());
    }
    void navigate(int tones, float index, float mode) {
        scale.navigate(tones, index, mode);
        timerCallback();
    }

    juce::AudioProcessorValueTreeState& params;
    Scale& scale;
    scale_remapper::PresetFilterState& savedFilters;
    scale_remapper::PresetNavigation& navigation;
    scale_remapper::PresetQuery observedQuery;
    juce::AudioParameterInt& rootParameter = *static_cast<juce::AudioParameterInt*>(params.getParameter("root"));
    juce::AudioParameterBool& enabledParameter = *static_cast<juce::AudioParameterBool*>(params.getParameter("transformEnabled"));
    Scales scales = Scales::factory();
    scale_remapper::CategoryPicker picker;
    scale_remapper::ScaleInfo infoPanel;
    PresetStore presetStore;
    juce::SharedResourcePointer<scale_remapper::UserPresets> userPresets;
    unsigned appliedPresets = 0;
    scale_remapper::PresetFilters filters;
    scale_remapper::PresetActions presetActions;
    bool fileDialogActive = false;
    std::unique_ptr<juce::FileChooser> fileChooser;
    juce::File stagedExportFile;
    Choice choice{7, 0, 1};
    int root = 0;
    scale_remapper::EditorViewState& savedView;
    uint64_t appliedViewVersion = 0;
    bool remember = false, pendingHostNotify = false;
    bool enabled = true, colours = true, lastColours = true;
    std::array<int, 12> lastSteps{};
    juce::String intervals;
    scale_remapper::OrbitView orbit;
    scale_remapper::AppearanceView appearance;
    scale_remapper::AppearancePreferences appearancePreferences;  // appearance.json, shared by all windows
    Button settingsButton{"Settings", Button::gear}, lumiButton{"LUMI", Button::disclosure};
    bool lumiSaveFailed = false, fromLumiShortcut = false;
    scale_remapper::CompactView compact;
    juce::Point<int> fullSize{550, 750};
    bool exploring = false, expanded = false, showingModes = false;
    Button playButton{"Play", Button::tab}, exploreButton{"Explore", Button::tab};
    Button detailsButton{"Tones", Button::raised}, listButton{"Modes", Button::raised};
    Button enabledButton{"On", Button::power}, coloursButton{"Colors", Button::power};
    Pair rootButtons, tonesButtons, indexButtons, modeButtons, shiftButtons;
    scale_remapper::ScaleList browser{"Browser"}, modes{"Modes", true};
    scale_remapper::ScaleKeyboard original{true}, remapped{false};
    Mediator& mediator;  // Owned by the processor: it outlives this window.
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(CustomEditor)
};
