#pragma once

#include "CompactView.h"
#include "EditorLayout.h"
#include "ScaleViews.h"
#include "../PresetNavigation.h"
#include "../lumi/Preferences.h"

namespace scale_remapper {
// An editor-local overlay. No native dialog, nested event loop or host state.
class AppearanceView final : public juce::Component {
   public:
    using Keyboards = EditorLayout::Keyboards;

    AppearanceView() {
        setComponentID("Appearance");
        setTitle("Settings: Appearance");
        setFocusContainerType(FocusContainerType::keyboardFocusContainer);
        done.setComponentID("Done");
        done.onClick = [this] { onClose(); };
        addAndMakeVisible(done);
        addStyle(MiniStyle::fan, "Fan");
        addStyle(MiniStyle::star, "Star");
        addStyle(MiniStyle::prism, "Prism");
        addStyle(MiniStyle::pulse, "Pulse");
        addStyle(MiniStyle::petals, "Petals");
        addStyle(MiniStyle::spectrum, "Spectrum");
        addKeyboardOption(both, "BothKeyboards", Keyboards::both);
        addKeyboardOption(single, "SingleKeyboard", Keyboards::single);
        addKeyboardOption(hidden, "HideKeyboards", Keyboards::hidden);
        addControl(lumiPage, "LumiSettings", [this] { showLumi(true); });
        addControl(appearancePage, "AppearanceSettings", [this] { showLumi(false); });
        addControl(lumiVisible, "ShowLumiControls", [this] { onShowLumi(!lumiVisible.getToggleState()); });
        addControl(lumiAuto, "AutoLoadLumi", [this] { onAutoLoad(!lumiAuto.getToggleState()); });
        for (auto* toggle : {&lumiVisible, &lumiAuto}) {
            toggle->setTitle(toggle->getButtonText());
            toggle->setTooltip(toggle->getButtonText());
            toggle->setToggleable(true);
        }
        addControl(load, "LoadLumiProgram", [this] { onLoad(); });
        addControl(keysPage, "KeysSettings", [this] { showKeys(); });
        addControl(lumiPageFromKeys, "LumiSettingsFromKeys", [this] { showLumi(true); });
        addControl(appearancePageFromKeys, "AppearanceSettingsFromKeys", [this] { showLumi(false); });
        addControl(keysEnabled, "KeyCommands", [this] { applyKeys(!keysEnabled.getToggleState()); });
        keysEnabled.setTitle("Preset keys");
        keysEnabled.setToggleable(true);
        keysStatus.setComponentID("KeysStatus");
        keysStatus.setColour(juce::Label::textColourId, textColour);
        addChildComponent(keysStatus);
        keyChannel.setComponentID("KeyChannel");
        keyChannel.setTitle("Control channel");
        // Item id = channel + 1, so "Any" (0) is id 1. MPE keyboards use a channel per note.
        keyChannel.addItem("Any channel", 1);
        for (int channel = 1; channel <= 16; ++channel) keyChannel.addItem("Channel " + juce::String(channel), channel + 1);
        keyChannel.setColour(juce::ComboBox::backgroundColourId, card);
        keyChannel.setColour(juce::ComboBox::outlineColourId, surface);
        keyChannel.setColour(juce::ComboBox::textColourId, foreground);
        keyChannel.onChange = [this] { applyKeys(keysEnabled.getToggleState()); };
        addChildComponent(keyChannel);
        for (auto* caption : {&previousCaption, &nextCaption}) {
            caption->setColour(juce::Label::textColourId, textColour);
            caption->setInterceptsMouseClicks(false, false);
            addChildComponent(caption);
        }
        setupKeyField(previousKeys, "KeyPrevious", "Previous keys", "Previous: C#4, 61, C#2-5");
        setupKeyField(nextKeys, "KeyNext", "Next keys", "Next: D#4, 63, D#");
        statusLabel.setComponentID("LumiStatus");
        statusLabel.setColour(juce::Label::textColourId, textColour);
        addChildComponent(statusLabel);
    }

    enum class Change { style, keyboards };

    std::function<void()> onClose, onLoad;
    std::function<void(Change)> onChange;
    std::function<void(bool)> onShowLumi, onAutoLoad;
    // Returns false and leaves the instance untouched when the settings are unusable.
    std::function<bool(const NavigationSettings&)> onKeys;
    std::function<NavigationSettings()> currentKeys;

    void showLumi(bool show) {
        keysShown = false;
        lumi = show;
        setTitle(lumi ? "Settings: LUMI" : "Settings: Appearance");
        resized();
        repaint();
        if (isShowing()) (lumi ? appearancePage : lumiPage).grabKeyboardFocus();
    }

    void showKeys() {
        if (currentKeys) saved = currentKeys();
        keysShown = true;
        lumi = false;
        setTitle("Settings: Preset keys");
        keysEnabled.setToggleState(saved.enabled, juce::dontSendNotification);
        keyChannel.setSelectedId(saved.channel + 1, juce::dontSendNotification);
        previousKeys.setText(saved.previous, false);
        nextKeys.setText(saved.next, false);
        keysStatus.setText(saved.enabled ? "On" : "Off", juce::dontSendNotification);
        resized();
        repaint();
        if (isShowing()) appearancePageFromKeys.grabKeyboardFocus();
    }


    void updateLumi(bool show, bool autoLoad, lumi::ProgramStatus status, bool saveFailed) {
        using Status = lumi::ProgramStatus;
        lumiVisible.setToggleState(show, juce::dontSendNotification);
        lumiAuto.setToggleState(autoLoad, juce::dontSendNotification);
        load.setEnabled(status == Status::connected || status == Status::failed);
        const char* message = "No LUMI connected";
        switch (status) {
            case Status::disconnected: break;
            case Status::connected: message = "LUMI connected"; break;
            case Status::loading: message = "Loading program..."; break;
            case Status::ready: message = "Program ready"; break;
            case Status::failed: message = "Load failed. Try again."; break;
        }
        statusLabel.setText(saveFailed ? "Could not save settings" : message, juce::dontSendNotification);
    }
    MiniStyle style() const { return selected; }
    Keyboards keyboards() const { return keyboardMode; }

    // Names stored in appearance.json. Unknown or empty names leave the defaults (Fan, Both).
    static juce::String styleName(MiniStyle type) {
        switch (type) {
            case MiniStyle::fan: return "fan";
            case MiniStyle::star: return "star";
            case MiniStyle::prism: return "prism";
            case MiniStyle::pulse: return "pulse";
            case MiniStyle::petals: return "petals";
            case MiniStyle::spectrum: return "spectrum";
        }
        return "fan";
    }
    static juce::String keyboardsName(Keyboards mode) {
        return mode == Keyboards::single ? "single" : mode == Keyboards::hidden ? "hidden" : "both";
    }

    // Applies saved choices without calling onChange (the editor is still being built).
    void restore(const AppearancePreferences& saved) {
        selected = defaultMiniStyle;
        for (auto* choice : choices)
            if (styleName(choice->style) == saved.miniStyle()) selected = choice->style;
        for (auto* choice : choices) choice->setToggleState(choice->style == selected, juce::dontSendNotification);
        const auto mode = saved.keyboards();
        keyboardMode = mode == "single" ? Keyboards::single : mode == "hidden" ? Keyboards::hidden : Keyboards::both;
        both.setToggleState(keyboardMode == Keyboards::both, juce::dontSendNotification);
        single.setToggleState(keyboardMode == Keyboards::single, juce::dontSendNotification);
        hidden.setToggleState(keyboardMode == Keyboards::hidden, juce::dontSendNotification);
        repaint();
    }

    void display(const std::vector<int>& pitches, const juce::String& name) {
        keys = pitches;
        scaleName = name;
        repaint();
    }

    bool keyPressed(const juce::KeyPress& key) override {
        if (key != juce::KeyPress::escapeKey) return false;
        onClose();
        return true;
    }

    void resized() override {
        const auto panel = dialog();
        const bool appearanceShown = !lumi && !keysShown;
        for (auto* button : {&both, &single, &hidden}) button->setVisible(appearanceShown && !condensed());
        for (auto* button : choices) button->setVisible(appearanceShown);
        lumiPage.setVisible(appearanceShown);
        keysPage.setVisible(lumi || appearanceShown);
        for (auto* button : {&appearancePage, &lumiVisible, &lumiAuto, &load}) button->setVisible(lumi);
        statusLabel.setVisible(lumi);
        for (auto* item : std::initializer_list<juce::Component*>{&appearancePageFromKeys, &lumiPageFromKeys, &keysEnabled,
                                                                  &keysStatus, &keyChannel, &previousKeys, &nextKeys,
                                                                  &previousCaption, &nextCaption})
            item->setVisible(keysShown);
        if (keysShown) {
            const bool tight = condensed();
            auto area = tight ? panel.reduced(6, 4) : panel.reduced(20, 14);
            auto top = area.removeFromTop(34);
            done.setBounds(top.removeFromRight(58));
            appearancePageFromKeys.setBounds(top.removeFromLeft(tight ? 86 : 110));
            top.removeFromLeft(4);
            lumiPageFromKeys.setBounds(top.removeFromLeft(tight ? 50 : 62));
            keysStatus.setBounds(top.reduced(6, 0));
            area.removeFromTop(6);
            if (tight) {
                keysEnabled.setBounds(area.removeFromLeft(120));
                keyChannel.setBounds(area.removeFromLeft(124).withSizeKeepingCentre(118, 30));
                auto left = area.removeFromLeft(area.getWidth() / 2);
                previousCaption.setText("Prev", juce::dontSendNotification);
                nextCaption.setText("Next", juce::dontSendNotification);
                previousCaption.setBounds(left.removeFromLeft(34));
                previousKeys.setBounds(left.reduced(3, 5));
                nextCaption.setBounds(area.removeFromLeft(34));
                nextKeys.setBounds(area.reduced(3, 5));
            } else {
                keysEnabled.setBounds(area.removeFromTop(34));
                area.removeFromTop(6);
                keyChannel.setBounds(area.removeFromTop(32).removeFromLeft(160));
                area.removeFromTop(8);
                previousCaption.setText("Previous", juce::dontSendNotification);
                nextCaption.setText("Next", juce::dontSendNotification);
                auto first = area.removeFromTop(32);
                previousCaption.setBounds(first.removeFromLeft(72));
                previousKeys.setBounds(first);
                area.removeFromTop(8);
                auto second = area.removeFromTop(32);
                nextCaption.setBounds(second.removeFromLeft(72));
                nextKeys.setBounds(second);
            }
            return;
        }
        if (lumi) {
            auto area = condensed() ? panel.reduced(6, 4) : panel.reduced(20, 14);
            auto top = area.removeFromTop(34);
            appearancePage.setBounds(top.removeFromLeft(110));
            done.setBounds(top.removeFromRight(58));
            keysPage.setBounds(top.removeFromRight(condensed() ? 52 : 62).withTrimmedRight(4));
            statusLabel.setBounds(top.reduced(4, 0));
            area.removeFromTop(6);
            lumiVisible.setButtonText(condensed() ? "Show controls" : "Show LUMI controls");
            lumiAuto.setButtonText(condensed() ? "Auto-load program" : "Auto-load LUMI program");
            if (condensed()) {
                load.setBounds(area.removeFromRight(104));
                lumiVisible.setBounds(area.removeFromLeft(156).withTrimmedRight(4));
                lumiAuto.setBounds(area.withTrimmedRight(4));
            } else {
                lumiVisible.setBounds(area.removeFromTop(34));
                area.removeFromTop(6);
                lumiAuto.setBounds(area.removeFromTop(34));
                area.removeFromTop(6);
                load.setBounds(area.removeFromTop(34));
            }
            return;
        }
        if (condensed()) {
            auto row = panel.reduced(4, 2);
            auto top = row.removeFromTop(30);
            done.setBounds(top.removeFromRight(58));
            lumiPage.setBounds(top.removeFromRight(62).withTrimmedRight(4));
            keysPage.setBounds(top.removeFromRight(52).withTrimmedRight(4));
            row.removeFromTop(4);
            for (int i = 0; i < choices.size(); ++i)
                choices[i]->setBounds(row.removeFromLeft(row.getWidth() / (choices.size() - i)).reduced(1, 0));
            return;
        }
        const auto row = panel.reduced(20).removeFromBottom(34);
        both.setBounds(row.withWidth(132));
        single.setBounds(row.withSizeKeepingCentre(132, 34));
        hidden.setBounds(row.withWidth(132).withRightX(row.getRight()));
        done.setBounds(panel.getRight() - 94, panel.getY() + 22, 74, 34);
        lumiPage.setBounds(done.getX() - 76, done.getY(), 70, 34);
        keysPage.setBounds(lumiPage.getX() - 66, done.getY(), 60, 34);
        for (int i = 0; i < choices.size(); ++i)
            choices[i]->setBounds(panel.getX() + 20 + (i % 3) * 142, panel.getY() + 78 + (i / 3) * 96, 132, 88);
    }

    void paint(juce::Graphics& g) override {
        g.fillAll(juce::Colour(0xbc0d151a));
        const auto panel = dialog();
        g.setColour(background);
        g.fillRoundedRectangle(panel.toFloat(), 14);
        g.setColour(juce::Colour(0xff556167));
        g.drawRoundedRectangle(panel.toFloat(), 14, 1);
        if (condensed() || lumi || keysShown) return;
        auto content = panel.reduced(20);
        g.setColour(textColour);
        g.setFont(14.0f);
        g.drawText(juce::String::fromUTF8("Settings  ·  Appearance"), content.removeFromTop(18),
                   juce::Justification::centredLeft);
        g.setColour(foreground);
        g.setFont(juce::FontOptions(22.0f, juce::Font::bold));
        g.drawText("Mini Orbit", content.removeFromTop(30), juce::Justification::centredLeft);

        content.removeFromBottom(34);
        g.setColour(textColour);
        g.setFont(14.0f);
        g.drawText(juce::String::fromUTF8("Keyboards  ·  Play & Explore"), content.removeFromBottom(38),
                   juce::Justification::centredLeft);
        auto preview = content.removeFromBottom(104);
        g.setColour(textColour);
        g.setFont(14.0f);
        g.drawText(juce::String::fromUTF8("Preview  ·  Current scale"), content.removeFromBottom(32),
                   juce::Justification::centredLeft);
        g.setColour(card);
        g.fillRoundedRectangle(preview.toFloat(), 8);
        preview.reduce(12, 0);
        g.setColour(surface);
        g.fillRect(preview.withSizeKeepingCentre(preview.getWidth(), 1));
        for (int size : {42, 34}) {
            auto row = preview.removeFromTop(52);
            drawMiniOrbit(g, row.removeFromLeft(50).withSizeKeepingCentre(size, size), selected, keys);
            row.removeFromLeft(8);
            g.setColour(textColour);
            g.setFont(13.0f);
            g.drawText(size == 42 ? "Strip" : "Presets", row.removeFromRight(62), juce::Justification::centredRight);
            const juce::Font tonicFont(juce::FontOptions(17.0f, juce::Font::bold));
            g.setFont(tonicFont);
            if (size == 42) {
                g.setColour(accent);
                const auto tonic = noteNames[keys.front()];
                g.drawText(tonic, row.removeFromLeft(tonicWidth(tonicFont, tonic)), juce::Justification::centredLeft);
            }
            g.setColour(foreground);
            g.drawFittedText(scaleName, row, juce::Justification::centredLeft, 1);
        }
    }

   private:
    struct StyleButton final : juce::Button {
        StyleButton(const juce::String& label, MiniStyle type, const std::vector<int>& notes)
            : Button(label), style(type), keys(notes) {
            setComponentID(label);
            setToggleable(true);
        }
        void paintButton(juce::Graphics& g, bool over, bool down) override {
            auto box = getLocalBounds();
            const bool active = getToggleState();
            g.setColour(active ? accent.withAlpha(0.08f) : (over || down ? surface : card));
            g.fillRoundedRectangle(box.toFloat(), 8);
            if (active || hasKeyboardFocus(false)) {
                g.setColour(hasKeyboardFocus(false) ? selectedKey : accent);
                g.drawRoundedRectangle(box.toFloat().reduced(1), 8, 1.5f);
            }
            const bool small = box.getHeight() < 78;
            const int diameter = small ? 26 : 42;
            drawMiniOrbit(g, box.removeFromTop(small ? 28 : 58).withSizeKeepingCentre(diameter, diameter), style, keys);
            g.setColour(active ? accent : foreground);
            g.setFont(juce::FontOptions(small ? 12.0f : 15.0f, juce::Font::bold));
            g.drawFittedText(getButtonText(), box.withHeight(small ? 17 : 20), juce::Justification::centred, 1);
        }
        const MiniStyle style;
        const std::vector<int>& keys;
    };

    bool condensed() const { return getHeight() < panelHeight || getWidth() < 456; }
    juce::Rectangle<int> dialog() const {
        if (condensed()) return getLocalBounds().withSizeKeepingCentre(juce::jmin(620, getWidth()), 84);
        return getLocalBounds().withSizeKeepingCentre(456, keysShown ? 236 : lumi ? 194 : panelHeight);
    }

    void addControl(EditorButton& button, const char* id, std::function<void()> action) {
        button.setComponentID(id);
        button.onClick = std::move(action);
        addChildComponent(button);
    }

    void setupKeyField(juce::TextEditor& field, const char* id, const char* title, const char* hint) {
        field.setComponentID(id);
        field.setTitle(title);
        field.setTextToShowWhenEmpty(hint, textColour);
        field.setIndents(8, 7);
        field.setMultiLine(false);
        field.setReturnKeyStartsNewLine(false);
        field.setColour(juce::TextEditor::backgroundColourId, card);
        field.setColour(juce::TextEditor::outlineColourId, surface);
        field.setColour(juce::TextEditor::textColourId, foreground);
        field.setColour(juce::TextEditor::focusedOutlineColourId, selectedKey);
        field.setFont(juce::Font(juce::FontOptions(15.0f)));
        field.onReturnKey = [this] { applyKeys(keysEnabled.getToggleState()); };
        field.onFocusLost = [this] { applyKeys(keysEnabled.getToggleState()); };
        field.onEscapeKey = [this] { showKeys(); };
        addChildComponent(field);
    }

    // Take the whole form as one change; refuse it all if any part is unusable.
    void applyKeys(bool enabled) {
        if (!keysShown || !onKeys) return;
        NavigationSettings next{enabled, keyChannel.getSelectedId() - 1, previousKeys.getText(), nextKeys.getText()};
        next.previous = next.previous.trim();
        next.next = next.next.trim();
        if (next == saved) return;
        if (const auto problem = next.problem(); problem.isNotEmpty()) {
            keysStatus.setText(problem + ". Not saved.", juce::dontSendNotification);
            keysEnabled.setToggleState(saved.enabled, juce::dontSendNotification);
            return;
        }
        if (!onKeys(next)) {
            keysStatus.setText("Could not save the keys", juce::dontSendNotification);
            return;
        }
        saved = next;
        previousKeys.setText(next.previous, false);
        nextKeys.setText(next.next, false);
        keysEnabled.setToggleState(enabled, juce::dontSendNotification);
        keysStatus.setText(enabled ? "On" : "Off", juce::dontSendNotification);
    }

    void addStyle(MiniStyle type, const juce::String& label) {
        auto* button = choices.add(new StyleButton(label, type, keys));
        button->setToggleState(type == selected, juce::dontSendNotification);
        button->onClick = [this, type] {
            selected = type;
            for (auto* choice : choices)
                choice->setToggleState(choice->style == selected, juce::dontSendNotification);
            repaint();
            if (onChange) onChange(Change::style);
        };
        addAndMakeVisible(button);
    }

    void addKeyboardOption(EditorButton& button, const juce::String& id, Keyboards mode) {
        button.setComponentID(id);
        button.setToggleState(mode == keyboardMode, juce::dontSendNotification);
        button.onClick = [this, mode] {
            keyboardMode = mode;
            both.setToggleState(mode == Keyboards::both, juce::dontSendNotification);
            single.setToggleState(mode == Keyboards::single, juce::dontSendNotification);
            hidden.setToggleState(mode == Keyboards::hidden, juce::dontSendNotification);
            if (onChange) onChange(Change::keyboards);
        };
        addAndMakeVisible(button);
    }

    static constexpr int panelHeight = 500;
    EditorButton both{"Both", EditorButton::tab}, single{"One + switch", EditorButton::tab},
                 hidden{"Hide both", EditorButton::tab};
    Keyboards keyboardMode = Keyboards::both;
    MiniStyle selected = defaultMiniStyle;
    std::vector<int> keys{0};
    juce::String scaleName;
    bool lumi = false, keysShown = false;
    NavigationSettings saved;
    EditorButton keysPage{"Keys", EditorButton::disclosure}, lumiPageFromKeys{"LUMI", EditorButton::disclosure},
                 appearancePageFromKeys{"Appearance", EditorButton::disclosure},
                 keysEnabled{"Preset keys", EditorButton::power};
    juce::Label keysStatus, previousCaption, nextCaption;
    juce::ComboBox keyChannel;
    juce::TextEditor previousKeys, nextKeys;
    EditorButton done{"Done", EditorButton::disclosure}, lumiPage{"LUMI", EditorButton::disclosure},
                 appearancePage{"Appearance", EditorButton::disclosure},
                 lumiVisible{"Show LUMI controls", EditorButton::power},
                 lumiAuto{"Auto-load LUMI program", EditorButton::power},
                 load{"Load program", EditorButton::disclosure};
    juce::Label statusLabel;
    juce::OwnedArray<StyleButton> choices;
};
}  // namespace scale_remapper
