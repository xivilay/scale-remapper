#pragma once

#include "CategoryPicker.h"

namespace scale_remapper {
// Only explicit list activation changes the playing scale. These controls
// mirror the per-instance query; the Atlas itself is transient.
class PresetFilters final : public juce::Component {
   public:
    PresetFilters() {
        setComponentID("PresetFilters");
        search.setComponentID("Search");
        search.setTitle("Search presets");
        search.setTextToShowWhenEmpty("Scales or categories", textColour.withAlpha(0.8f));
        search.setLookAndFeel(&searchStyle);
        search.setIndents(28, 7);
        search.setBorder(juce::BorderSize<int>(0, 0, 0, 6));
        search.setColour(juce::TextEditor::backgroundColourId, recessed);
        search.setColour(juce::TextEditor::outlineColourId, recessedBorder);
        search.setColour(juce::TextEditor::textColourId, foreground);
        search.setColour(juce::TextEditor::focusedOutlineColourId, selectedKey);
        search.setFont(juce::Font(juce::FontOptions(14.0f)));
        search.setReturnKeyStartsNewLine(false);
        search.setEscapeAndReturnKeysConsumed(true);
        search.getTextValue().referTo(searchValue);
        searchValueSource->onWrite = [this] { inputChanged(); };
        search.onTextChange = [this] { inputChanged(); };
        addAndMakeVisible(search);

        bind(clearText, "ClearSearch", [this] {
            clearSearch();
            if (isShowing()) search.grabKeyboardFocus();
        });
        clearText.setTitle("Clear search");
        search.onEscapeKey = [this] { clearSearch(); };
        bind(manage, "ManagePresets", [this] { onManage(); });
        manage.setTooltip("Manage presets");
        bind(reset, "Reset", [this] {
            open = false;
            setQuery({});
            onChange(query);
        });
        bind(disclosure, "FilterTones", [this] {
            open = !open;
            updateButtons();
            onResize();
        });
        bind(all, "AllTones", [this] {
            query.clearTones();
            changed();
        });
        for (int n = 1; n <= 12; ++n) {
            auto* button = counts.add(new EditorButton(juce::String(n), EditorButton::filter));
            bind(*button, "Filter" + juce::String(n), [this, n] {
                query.toggleTones(n);
                changed();
            });
        }
    }

    ~PresetFilters() override {
        searchValueSource->onWrite = nullptr;
        search.setLookAndFeel(nullptr);
    }

    std::function<void(const PresetQuery&)> onChange;
    std::function<void()> onResize, onManage;
    const PresetQuery& currentQuery() const { return query; }

    void setQuery(PresetQuery next) {
        const juce::ScopedValueSetter<bool> quiet(updating, true);
        query = std::move(next);
        search.setText(query.text, false);
        updateButtons();
    }

    void choose(juce::String tag, CategoryPicker::Action action) {
        atlas = action == CategoryPicker::Action::atlas;
        auto next = query;
        next.tag = std::move(tag);
        if (action != CategoryPicker::Action::select) next.text.clear();
        open = false;
        setQuery(std::move(next));
        onChange(query);
    }

    void clearSearch() {
        if (query.text.isEmpty()) return;
        auto next = query;
        next.text.clear();
        setQuery(std::move(next));
        onChange(query);
    }

    void clearTones() {
        if (query.allTones()) return;
        auto next = query;
        next.clearTones();
        setQuery(std::move(next));
        onChange(query);
    }

    bool inAtlas() const { return atlas; }
    void restore(PresetQuery next) {
        atlas = next.tag.isEmpty() && next.text.isEmpty();
        setQuery(std::move(next));
    }

    // Each row is a 6 px gap plus 32 px controls, flush with the columns above
    // and the catalogue below, with one 6 px gutter between controls.
    static constexpr int gap = 6, controlHeight = 32;
    int preferredHeight() const { return (open ? 2 : 1) * (gap + controlHeight); }

    void resized() override {
        auto area = getLocalBounds();
        area.removeFromTop(gap);
        auto row = area.removeFromTop(controlHeight);
        auto place = [&row](juce::Component& c, int width) {
            c.setBounds(row.removeFromRight(width));
            row.removeFromRight(gap);
        };
        // Reset + ⋯ fill exactly the 110 px Modes column above them.
        place(manage, 34);
        place(reset, 110 - gap - 34);
        place(disclosure, 128);
        search.setBounds(row);
        if (clearText.isVisible())
            clearText.setBounds(row.withWidth(26).withRightX(row.getRight() - 2).reduced(0, 3));
        if (open) {
            area.removeFromTop(gap);
            row = area.removeFromTop(controlHeight);
            // Spread the remainder so both outer edges stay flush.
            all.setBounds(row.removeFromLeft(44));
            for (int i = 0; i < counts.size(); ++i) {
                row.removeFromLeft(3);
                const int remaining = counts.size() - i;
                counts[i]->setBounds(row.removeFromLeft((row.getWidth() - 3 * (remaining - 1)) / remaining));
            }
        }
    }

   private:
    void bind(EditorButton& button, const juce::String& id, std::function<void()> action) {
        button.setComponentID(id);
        button.setTitle(id);
        button.onClick = std::move(action);
        addAndMakeVisible(button);
    }

    void inputChanged() {
        if (updating) return;
        auto next = query;
        next.text = search.getText().trim();
        if (next == query) return;
        if (atlas) next.tag.clear();
        atlas = false;
        query = std::move(next);
        changed();
    }

    void changed() {
        updateButtons();
        onChange(query);
    }

    void updateButtons() {
        const bool hasText = query.text.isNotEmpty();
        clearText.setVisible(hasText);
        search.setBorder(juce::BorderSize<int>(0, 0, 0, hasText ? 26 : 6));
        reset.setToggleState(!(query == PresetQuery{}), juce::dontSendNotification);
        resized();
        all.setVisible(open);
        all.setToggleState(query.allTones(), juce::dontSendNotification);
        juce::StringArray selected;
        for (int i = 0; i < counts.size(); ++i) {
            const bool active = query.isSelected(i + 1);
            counts[i]->setVisible(open);
            counts[i]->setToggleState(active, juce::dontSendNotification);
            if (active) selected.add(juce::String(i + 1));
        }
        const auto summary = selected.size() > 3 ? juce::String(selected.size()) + " selected"
            : query.allTones() ? juce::String("All tones")
            : selected.joinIntoString(", ") + (query.isSelected(1) && selected.size() == 1 ? " tone" : " tones");
        disclosure.setButtonText(summary + juce::String::fromUTF8(open ? " ▴" : " ▾"));
        disclosure.setToggleState(!query.allTones(), juce::dontSendNotification);
    }

    // JUCE posts text callbacks. Capture the value synchronously so a
    // host save or editor teardown before the next message still sees it.
    struct InputValue final : juce::Value::ValueSource {
        juce::var getValue() const override { return value; }
        void setValue(const juce::var& next) override {
            if (next.equalsWithSameType(value)) return;
            value = next;
            sendChangeMessage(false);
            if (onWrite) onWrite();
        }
        std::function<void()> onWrite;
        juce::var value;
    };
    InputValue* searchValueSource = new InputValue;
    juce::Value searchValue{searchValueSource};
    PresetQuery query;
    bool open = false, updating = false, atlas = true;
    struct SearchStyle final : juce::LookAndFeel_V4 {
        void fillTextEditorBackground(juce::Graphics& g, int, int, juce::TextEditor& field) override {
            g.setColour(field.findColour(juce::TextEditor::backgroundColourId));
            g.fillRoundedRectangle(field.getLocalBounds().toFloat(), 7);
            const float cy = field.getHeight() * 0.5f;
            g.setColour(textColour.withAlpha(0.72f));
            g.drawEllipse(9.5f, cy - 5.5f, 9.5f, 9.5f, 1.35f);
            g.drawLine(17.6f, cy + 2.6f, 21.0f, cy + 6.0f, 1.45f);
        }
        void drawTextEditorOutline(juce::Graphics& g, int, int, juce::TextEditor& field) override {
            const bool focused = field.hasKeyboardFocus(true);
            const float width = focused ? 2.0f : 1.0f;
            g.setColour(field.findColour(focused ? juce::TextEditor::focusedOutlineColourId
                                                 : juce::TextEditor::outlineColourId));
            g.drawRoundedRectangle(field.getLocalBounds().toFloat().reduced(width / 2), 7 - width / 2, width);
        }
    } searchStyle;
    juce::TextEditor search;
    EditorButton clearText{juce::String::fromUTF8("×"), EditorButton::ghost};
    EditorButton reset{"Reset", EditorButton::quiet}, disclosure{"", EditorButton::filter},
                 all{"All", EditorButton::filter}, manage{juce::String::fromUTF8("⋯"), EditorButton::raised};
    juce::OwnedArray<EditorButton> counts;
};

class PresetActions final : public juce::Component {
   public:
    PresetActions() {
        setComponentID("PresetActions");
        setTitle("Manage presets");
        setFocusContainerType(FocusContainerType::keyboardFocusContainer);
        name.setComponentID("PresetSaveName");
        name.setTitle("Preset name");
        name.setTextToShowWhenEmpty("Preset name (optional)", textColour);
        name.setInputRestrictions(128);
        addAndMakeVisible(name);
        report.setComponentID("PresetReport");
        report.setTitle("Preset operation report");
        report.setMultiLine(true);
        report.setReadOnly(true);
        report.setScrollbarsShown(true);
        addAndMakeVisible(report);
        bind(save, "SavePreset", [this] { disarmOverwrite(); onSave(name.getText()); });
        bind(import, "ImportPresets", [this] { disarmOverwrite(); onFile(false); });
        bind(exportButton, "ExportPresets", [this] {
            if (pendingOverwrite != juce::File{}) {
                auto target = std::exchange(pendingOverwrite, juce::File{});
                disarmOverwrite();
                if (onConfirmOverwrite) onConfirmOverwrite(target);
                return;
            }
            onFile(true);
        });
        bind(done, "ClosePresetActions", [this] { disarmOverwrite(); onClose(); });
        mine.setComponentID("UserPresetList");
        mine.setTitle("Your presets");
        mine.setTextWhenNothingSelected("No saved presets");
        mine.setColour(juce::ComboBox::backgroundColourId, card);
        mine.setColour(juce::ComboBox::outlineColourId, surface);
        mine.setColour(juce::ComboBox::textColourId, foreground);
        mine.onChange = [this] { disarm(); disarmOverwrite(); updateEditing(); };
        addAndMakeVisible(mine);
        bind(rename, "RenamePreset", [this] {
            disarm();
            disarmOverwrite();
            if (const auto* target = selected()) onRename(*target, name.getText());
        });
        bind(remove, "DeletePreset", [this] {
            disarmOverwrite();
            const auto* target = selected();
            if (target == nullptr) return;
            if (!armed) {
                armed = true;
                remove.setButtonText("Confirm delete");
                display("Delete \"" + displayLabel(*target) + "\"? Press Confirm delete again. This cannot be undone.");
                return;
            }
            disarm();
            onDelete(*target);
        });
        updateEditing();
    }

    std::function<void(juce::String)> onSave;
    std::function<void(bool)> onFile;
    std::function<void(const juce::File&)> onConfirmOverwrite;
    std::function<void()> onClose;
    std::function<void(const PresetLibrary::Preset&, juce::String)> onRename;
    std::function<void(const PresetLibrary::Preset&)> onDelete;

    void armOverwrite(const juce::File& target) {
        pendingOverwrite = target;
        exportButton.setButtonText("Confirm overwrite");
        display("File \"" + target.getFileName() + "\" already exists. Press Confirm overwrite to replace it, or Done to cancel.");
    }

    void disarmOverwrite() {
        pendingOverwrite = juce::File{};
        exportButton.setButtonText(juce::String::fromUTF8("Export\xe2\x80\xa6"));
    }

    // Only the user's own presets are listed; factory scales cannot be changed here.
    // `current` is the sounding interval pattern, preselected when it is one of them.
    void setPresets(const PresetLibrary::Presets& presets, const std::vector<int>& current) {
        const auto previous = selected() != nullptr ? std::optional<PresetLibrary::Preset>(*selected()) : std::nullopt;
        list = presets;
        mine.clear(juce::dontSendNotification);
        int choose = 0;
        for (size_t i = 0; i < list.size(); ++i) mine.addItem(displayLabel(list[i]), static_cast<int>(i) + 1);
        auto find = [&](auto&& same) {
            const auto it = std::find_if(list.begin(), list.end(), same);
            return it == list.end() ? 0 : static_cast<int>(it - list.begin()) + 1;
        };
        // Keep the selection across a rename (same intervals), else preselect the sounding scale.
        if (previous) {
            choose = find([&](const auto& e) { return e == *previous; });
            if (choose == 0) choose = find([&](const auto& e) { return e.intervals == previous->intervals; });
        } else {
            choose = find([&](const auto& e) { return e.intervals == current; });
        }
        mine.setSelectedId(choose, juce::dontSendNotification);
        disarm();
        updateEditing();
    }

    void open() {
        name.clear();
        disarm();
        disarmOverwrite();
        display("Save the current intervals or transfer your preset library. Import accepts JSON and legacy scales.txt.");
        setVisible(true);
        if (isShowing()) name.grabKeyboardFocus();
    }

    void display(const juce::String& message) { report.setText(message, false); report.setCaretPosition(0); }

    bool keyPressed(const juce::KeyPress& key) override {
        if (key != juce::KeyPress::escapeKey) return false;
        onClose();
        return true;
    }

    void resized() override {
        auto area = panel().reduced(16);
        done.setBounds(area.removeFromTop(30).removeFromRight(66));
        area.removeFromTop(8);
        auto row = area.removeFromTop(34);
        save.setBounds(row.removeFromRight(116));
        name.setBounds(row.withTrimmedRight(8));
        area.removeFromTop(8);
        row = area.removeFromTop(34);
        import.setBounds(row.removeFromLeft(116));
        row.removeFromLeft(8);
        exportButton.setBounds(row.removeFromLeft(116));
        area.removeFromTop(10);
        row = area.removeFromTop(30);
        mine.setBounds(row);
        area.removeFromTop(8);
        row = area.removeFromTop(34);
        rename.setBounds(row.removeFromLeft(150));
        row.removeFromLeft(8);
        remove.setBounds(row.removeFromLeft(150));
        area.removeFromTop(10);
        report.setBounds(area);
    }

    void paint(juce::Graphics& g) override {
        g.fillAll(juce::Colour(0xbc0d151a));
        auto box = panel();
        g.setColour(background);
        g.fillRoundedRectangle(box.toFloat(), 14);
        g.setColour(foreground);
        g.setFont(18.0f);
        g.drawText("Manage presets", box.reduced(16).removeFromTop(30), juce::Justification::centredLeft);
    }

   private:
    juce::Rectangle<int> panel() const { return getLocalBounds().withSizeKeepingCentre(420, 420); }
    void bind(EditorButton& button, const char* id, std::function<void()> action) {
        button.setComponentID(id);
        button.onClick = std::move(action);
        addAndMakeVisible(button);
    }
    const PresetLibrary::Preset* selected() const {
        const int id = mine.getSelectedId();
        return id >= 1 && static_cast<size_t>(id) <= list.size() ? &list[static_cast<size_t>(id) - 1] : nullptr;
    }
    static juce::String baseLabel(const PresetLibrary::Preset& preset) {
        return preset.name.isEmpty() ? juce::String("Untitled scale") : preset.name;
    }
    static juce::String intervalsText(const std::vector<int>& steps) {
        juce::String out;
        for (size_t i = 0; i < steps.size(); ++i) {
            if (i > 0) out << " ";
            out << steps[i];
        }
        return out;
    }
    // Appends intervals whenever a preset is unnamed or shares its displayed label with another entry
    // (for example, an unnamed preset alongside one explicitly named "Untitled scale").
    juce::String displayLabel(const PresetLibrary::Preset& preset) const {
        const auto base = baseLabel(preset);
        int matches = 0;
        for (const auto& entry : list)
            if (baseLabel(entry).equalsIgnoreCase(base)) ++matches;
        if (preset.name.isEmpty() || matches > 1) return base + " (" + intervalsText(preset.intervals) + ")";
        return base;
    }
    void disarm() {
        armed = false;
        remove.setButtonText("Delete");
    }
    void updateEditing() {
        const bool any = selected() != nullptr;
        rename.setEnabled(any);
        remove.setEnabled(any);
        mine.setEnabled(!list.empty());
    }

    PresetLibrary::Presets list;
    bool armed = false;
    juce::File pendingOverwrite;
    juce::ComboBox mine;
    juce::TextEditor name, report;
    EditorButton rename{"Rename to field", EditorButton::disclosure}, remove{"Delete", EditorButton::disclosure};
    EditorButton save{"Save current", EditorButton::disclosure},
                 import{juce::String::fromUTF8("Import\xe2\x80\xa6"), EditorButton::disclosure},
                 exportButton{juce::String::fromUTF8("Export\xe2\x80\xa6"), EditorButton::disclosure},
                 done{"Done", EditorButton::disclosure};
};
}  // namespace scale_remapper
