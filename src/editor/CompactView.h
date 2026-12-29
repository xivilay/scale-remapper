#pragma once

#include "EditorLayout.h"
#include "ScaleViews.h"

namespace scale_remapper {
// Width of a tonic name ("C", "G#") in the font it is drawn with, plus a small gap.
// Measured rather than guessed: system fonts differ, notably on Linux.
inline int tonicWidth(const juce::Font& font, const juce::String& tonic, int gap = 4) {
    return juce::GlyphArrangement::getStringWidthInt(font, tonic) + gap;
}

// Like the full-size step controls, these buttons live directly in the editor.
// The power switch, Shift and both keyboards are shared with the full view.
struct CompactView {
    EditorButton mini{"Mini Orbit settings", EditorButton::link}, name{"Explore presets", EditorButton::link};
    EditorButton prev{"<"}, next{">"}, expand{juce::String::fromUTF8("↗"), EditorButton::disclosure};
    EditorButton input{"Original", EditorButton::tab}, output{"Remapped", EditorButton::tab};
    bool mappedFirst = false;

    void setHasPresets(bool available) {
        prev.setEnabled(available);
        next.setEnabled(available);
    }

    void place(const EditorLayout& layout, EditorButton& power) {
        for (auto* button : {&mini, &name, &expand}) button->setVisible(layout.compact);
        const bool arrows = layout.compact || !layout.presetArrows.isEmpty();
        prev.setVisible(arrows);
        next.setVisible(arrows);
        const bool keys = !layout.keyboardTabs.isEmpty();
        input.setVisible(keys);
        output.setVisible(keys);
        if (keys) {
            auto tabs = layout.keyboardTabs.reduced(3);
            input.setBounds(tabs.removeFromLeft(tabs.getWidth() * 47 / 100));
            output.setBounds(tabs);
            input.setToggleState(!mappedFirst, juce::dontSendNotification);
            output.setToggleState(mappedFirst, juce::dontSendNotification);
        }
        if (!layout.compact) {
            if (arrows) placeArrows(layout.presetArrows);
            return;
        }

        auto row = layout.header.withSizeKeepingCentre(juce::jmin(layout.header.getWidth(), 760), 52);
        expand.setBounds(row.removeFromRight(38).withSizeKeepingCentre(34, 34));
        power.setBounds(row.removeFromRight(80).withSizeKeepingCentre(70, 32));
        placeArrows(row.removeFromRight(72));
        mini.setBounds(row.removeFromLeft(48));
        name.setBounds(row.reduced(4, 0));
    }

    void placeArrows(EditorLayout::Rect row) {
        next.setBounds(row.removeFromRight(36).withSizeKeepingCentre(34, 34));
        prev.setBounds(row.withSizeKeepingCentre(34, 34));
    }

    void paint(juce::Graphics& g, const EditorLayout& layout, ScaleChoice choice, int root,
               const juce::String& title, MiniStyle style) const {
        drawMiniOrbit(g, mini.getBounds().withSizeKeepingCentre(42, 42), style, choice.keys(root));
        auto info = name.getBounds().reduced(4, 2);
        g.setColour(textColour);
        g.setFont(13.0f);
        g.drawFittedText(juce::String::fromUTF8("ScaleRemapper  ·  ") + juce::String(choice.tones) +
                         (choice.tones == 1 ? " tone" : " tones"), info.removeFromTop(20),
                         juce::Justification::centredLeft, 1);
        const juce::Font tonicFont(juce::FontOptions(19.0f, juce::Font::bold));
        g.setFont(tonicFont);
        g.setColour(accent);
        g.drawText(noteNames[root], info.removeFromLeft(tonicWidth(tonicFont, noteNames[root])), juce::Justification::centredLeft);
        g.setColour(foreground);
        g.drawFittedText(title, info, juce::Justification::centredLeft, 1, 0.8f);
        if (layout.originalRail.isEmpty()) return;
        g.setColour(card);
        g.fillRoundedRectangle(layout.keyboardTabs.toFloat(), 8);
        if (!layout.remappedRail.isEmpty()) {
            g.setFont(juce::FontOptions(14.0f, juce::Font::bold));
            g.setColour(textColour);
            g.drawText(mappedFirst ? "Original" : "Remapped", layout.remappedRail, juce::Justification::centredLeft);
        }
    }
};
}  // namespace scale_remapper
