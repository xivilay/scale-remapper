#pragma once

#include "EditorScales.h"
#include "OrbitView.h"

namespace scale_remapper {

// Explore palette: lavender marks a chosen category, green the sounding scale.
inline const juce::Colour iris{0xffb6bbff}, lavender{0xff464d70}, lavenderText{0xffeef0ff},
    lime{0xffa6d649}, recessed{0xff1c272c}, recessedBorder{0xff303d43},
    buttonSurface{0xff354249}, buttonHover{0xff3f4e56},
    rule{0xff414d53}, stripe{0xff222d32}, sidebar{0xff202a30}, scrollThumb{0xff58686f};

inline juce::FontOptions monoFont(float height) {
    return juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), height, juce::Font::plain);
}
inline juce::FontOptions kickerFont(float height = 11.0f) {
    return juce::FontOptions(height, juce::Font::bold).withKerningFactor(0.12f);
}
inline void thinScrollBar(juce::Viewport& view) {
    view.setScrollBarThickness(6);
    view.getVerticalScrollBar().setColour(juce::ScrollBar::thumbColourId, scrollThumb);
    view.getVerticalScrollBar().setColour(juce::ScrollBar::trackColourId, juce::Colours::transparentBlack);
}

class EditorButton final : public juce::Button {
   public:
    // text: an inline iris link; round: a circular close button; ghost/quiet:
    // low-key actions; raised/filter: elevated Explore controls.
    enum Style { arrow, tab, power, disclosure, raised, filter, quiet, gear, link, info, text, round, ghost };
    explicit EditorButton(const juce::String& label, Style style = arrow) : Button(label), kind(style) {}
    juce::Justification textAlign = juce::Justification::centredLeft;

    void showKeyFocus() {
        grabKeyboardFocus();
        keyFocus = hasKeyboardFocus(false);
        repaint();
    }

    void focusGained(FocusChangeType cause) override {
        Button::focusGained(cause);
        keyFocus = cause == focusChangedByTabKey;
        repaint();
    }

    void focusLost(FocusChangeType cause) override {
        Button::focusLost(cause);
        keyFocus = false;
        repaint();
    }

    void paintButton(juce::Graphics& g, bool over, bool down) override {
        auto r = getLocalBounds().toFloat();
        const bool on = getToggleState();
        const bool focused = keyFocus && hasKeyboardFocus(false);
        if (kind == info) {
            // Same geometry as the TasteLab glyph: a 13 px ring with a stem and dot.
            if (over || down || focused) {
                g.setColour(down ? lavender.brighter(0.15f) : lavender);
                g.fillRoundedRectangle(r.withSizeKeepingCentre(28, juce::jmin(32.0f, r.getHeight() - 6)), 7);
            }
            if (focused) {
                g.setColour(iris);
                g.drawRoundedRectangle(r.withSizeKeepingCentre(28, juce::jmin(32.0f, r.getHeight() - 6)).reduced(1), 6, 1.5f);
            }
            const auto c = r.getCentre();
            g.setColour(over || down || focused ? lavenderText : juce::Colour(0xff9eadb2));
            g.drawEllipse(juce::Rectangle<float>(13, 13).withCentre(c), 1.1f);
            g.drawLine(c.x, c.y - 1.0f, c.x, c.y + 3.6f, 1.5f);
            g.fillEllipse(juce::Rectangle<float>(1.7f, 1.7f).withCentre({c.x, c.y - 3.3f}));
            return;
        }
        if (kind == round) {
            auto circle = r.withSizeKeepingCentre(30, 30);
            g.setColour(down ? outline : over ? juce::Colour(0xff46555d) : buttonSurface);
            g.fillEllipse(circle);
            if (focused) {
                g.setColour(iris);
                g.drawEllipse(circle.reduced(1), 2);
            }
            const auto c = circle.getCentre();
            g.setColour(foreground);
            g.drawLine(c.x - 5, c.y - 5, c.x + 5, c.y + 5, 1.8f);
            g.drawLine(c.x - 5, c.y + 5, c.x + 5, c.y - 5, 1.8f);
            return;
        }
        if (kind == text || kind == ghost || kind == quiet) {
            if (over || down) {
                g.setColour(foreground.withAlpha(down ? 0.12f : 0.07f));
                g.fillRoundedRectangle(r, kind == quiet ? 7.0f : 6.0f);
            }
            if (focused) {
                g.setColour(iris);
                g.drawRoundedRectangle(r.reduced(1), 5, 1.5f);
            }
            if (kind == ghost) {
                g.setColour(over ? foreground : textColour);
                g.setFont(juce::FontOptions(15.0f, juce::Font::bold));
                g.drawText(getButtonText(), r, juce::Justification::centred);
                return;
            }
            if (kind == quiet) {
                g.setColour(over ? foreground : on ? foreground.withAlpha(0.88f) : textColour.withAlpha(0.76f));
                g.setFont(juce::FontOptions(14.0f, juce::Font::bold));
                g.drawText(getButtonText(), r, juce::Justification::centred);
                return;
            }
            g.setColour(iris);
            auto label = getButtonText();
            auto area = r.reduced(10, 0);
            const auto drawChevron = [&](float cx, float dx) {
                const float cy = area.getCentreY();
                juce::Path chevron;
                chevron.startNewSubPath(cx - dx, cy - 4.0f);
                chevron.lineTo(cx + dx, cy);
                chevron.lineTo(cx - dx, cy + 4.0f);
                g.strokePath(chevron, juce::PathStrokeType(1.6f, juce::PathStrokeType::curved,
                                                           juce::PathStrokeType::rounded));
            };
            if (label.startsWithChar(0x2039)) {
                drawChevron(area.getX() + 3.0f, -2.2f);
                area.removeFromLeft(11.0f);
                label = label.substring(1).trimStart();
            }
            if (label.endsWithChar(0x203a)) {
                drawChevron(area.getRight() - 3.0f, 2.2f);
                area.removeFromRight(10.0f);
                label = label.dropLastCharacters(1).trimEnd();
            }
            g.setFont(juce::FontOptions(13.5f, juce::Font::bold));
            g.drawText(label, area, textAlign);
            return;
        }
        if (kind == filter || kind == raised) {
            const auto fill = down ? outline
                : kind == filter && on ? (over ? lavender.brighter(0.08f) : lavender)
                : kind == raised && on ? (over ? juce::Colour(0xff455760) : juce::Colour(0xff3c4c54))
                : over ? buttonHover : buttonSurface;
            g.setColour(fill);
            g.fillRoundedRectangle(r, 7);
            if (kind == filter && on) {
                g.setColour(juce::Colour(0xff8f96ea));
                g.drawRoundedRectangle(r.reduced(0.5f), 6.5f, 1.0f);
            }
            if (focused) {
                g.setColour(selectedKey);
                g.drawRoundedRectangle(r.reduced(1), 6, 1.5f);
            }
            g.setColour(kind == filter && on ? lavenderText : kind == raised && on ? lime : foreground);
            g.setFont(juce::FontOptions(kind == filter ? 14.0f : 14.5f, juce::Font::bold));
            g.drawText(getButtonText(), r, juce::Justification::centred);
            return;
        }
        if (kind != link && (over || down || kind == disclosure || (kind == tab && on))) {
            g.setColour(down ? outline : (over || on ? surface : card));
            g.fillRoundedRectangle(r, 6);
        }
        if (focused) {
            g.setColour(selectedKey);
            g.drawRoundedRectangle(r.reduced(1), 5, 1);
        }
        if (kind == link) {
            if (over || down) {
                g.setColour(foreground.withAlpha(down ? 0.12f : 0.06f));
                g.fillRoundedRectangle(r, 6);
            }
            return;
        }
        if (kind == gear) {
            const auto centre = r.getCentre();
            g.setColour(over ? foreground : textColour);
            g.drawEllipse(r.withSizeKeepingCentre(14, 14), 3);
            for (int i = 0; i < 8; ++i) {
                const float angle = juce::MathConstants<float>::pi * i / 4;
                g.drawLine({centre.getPointOnCircumference(7, angle), centre.getPointOnCircumference(11, angle)}, 3);
            }
            return;
        }
        if (kind == arrow) {
            const auto p = r.getCentre();
            const float dx = getButtonText() == "<" ? -2.5f : 2.5f;
            g.setColour(!isEnabled() ? surface : (over ? foreground : textColour));
            g.drawLine(p.x - dx, p.y - 5, p.x + dx, p.y, 1.7f);
            g.drawLine(p.x + dx, p.y, p.x - dx, p.y + 5, 1.7f);
            return;
        }
        if (kind == power) {
            const auto track = r.removeFromRight(36).withSizeKeepingCentre(30, 18);
            g.setColour(on ? accent : muted);
            g.fillRoundedRectangle(track, 9);
            g.setColour(card);
            g.fillEllipse(track.getX() + (on ? 15 : 3), track.getY() + 3, 12, 12);
        }
        g.setColour((kind == tab || kind == disclosure) && on ? accent : foreground);
        g.setFont(juce::FontOptions(15.0f, juce::Font::bold));
        g.drawText(getButtonText(), r, juce::Justification::centred);
    }

   private:
    const Style kind;
    bool keyFocus = false;
};

class ScaleList final : private juce::ListBoxModel, public juce::ListBox {
   public:
    explicit ScaleList(const juce::String& title, bool numberModes = false)
        : ListBox(title, this), showModeNumbers(numberModes) {
        setComponentID(title);
        setRowHeight(numberModes ? 38 : 46);
        setColour(backgroundColourId, numberModes ? card : background);
        if (!numberModes) thinScrollBar(*getViewport());
        setClickingTogglesRowSelection(false);
        emptyButton.setComponentID("EmptyAction");
        addChildComponent(emptyButton);
    }
    ~ScaleList() override { setModel(nullptr); }

    std::function<void(ScaleChoice)> onChoice;
    std::function<void(const EditorScales::Entry&, juce::Button&)> onInfo;
    juce::String emptyHint;

    void setEmptyAction(const juce::String& label, std::function<void()> action) {
        emptyButton.setButtonText(label);
        emptyButton.setTitle(label);
        emptyButton.onClick = std::move(action);
        layoutEmpty();
    }

    // A transparent row component leaves all hits except the info button to
    // ListBox. JUCE recycles it, so bind the current row on every refresh.
    juce::Component* refreshComponentForRow(int row, bool, juce::Component* existing) override {
        if (showModeNumbers) return nullptr;
        auto* cell = existing ? static_cast<InfoCell*>(existing) : new InfoCell;
        const bool valid = juce::isPositiveAndBelow(row, getNumRows());
        cell->button.setVisible(valid);
        cell->button.setTitle("Scale info: " + getNameForRow(row));
        cell->button.onClick = [this, cell, row] {
            if (onInfo && juce::isPositiveAndBelow(row, getNumRows()))
                onInfo(entries[static_cast<size_t>(row)], cell->button);
        };
        return cell;
    }

    void setMiniOrbit(MiniStyle style, int root) {
        if (miniStyle == style && tonic == root) return;
        miniStyle = style;
        tonic = root;
        repaint();
    }

    void display(std::vector<EditorScales::Entry> items, ScaleChoice current) {
        entries = std::move(items);
        updateContent();
        highlight(current, false);
        layoutEmpty();
    }

    void resized() override {
        ListBox::resized();
        layoutEmpty();
    }

    // A mode change can move the highlight in the hidden preset list. Don't
    // move its viewport or activate a row when synchronising from the scale.
    void highlight(ScaleChoice current, bool keepScroll) {
        deselectAllRows();
        const int row = rowFor(current);
        if (row >= 0) selectRow(row, keepScroll);
        repaint();
    }

    int rowFor(ScaleChoice choice) const {
        for (size_t i = 0; i < entries.size(); ++i)
            if (entries[i].choice == choice) return static_cast<int>(i);
        return -1;
    }

    // The sounding scale, not keyboard focus, anchors compact navigation.
    std::optional<ScaleChoice> adjacent(ScaleChoice current, int direction) const {
        return adjacentChoice(entries, current, direction);
    }

    int getNumRows() override { return static_cast<int>(entries.size()); }
    juce::String getNameForRow(int row) override {
        if (!juce::isPositiveAndBelow(row, getNumRows())) return {};
        const auto& entry = entries[static_cast<size_t>(row)];
        const auto tones = showModeNumbers ? juce::String() : ", " + toneText(entry.choice);
        return entry.name + tones + ", intervals " + intervalText(entry.choice);
    }

    void paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool selected) override {
        if (!juce::isPositiveAndBelow(row, getNumRows())) return;
        const auto& entry = entries[static_cast<size_t>(row)];
        juce::Rectangle<int> line(width, height);
        if (selected) {
            if (showModeNumbers) {
                g.setColour(accent.withAlpha(0.12f));
                g.fillRect(line);
                g.setColour(accent);
            } else {
                g.setGradientFill(juce::ColourGradient(lime.withAlpha(0.10f), 0.0f, 0.0f,
                                                       lime.withAlpha(0.015f), float(width), 0.0f, false));
                g.fillRect(line);
                g.setColour(lime);
            }
            g.fillRect(0, 0, 3, height);
        }
        if (showModeNumbers) {
            line.reduce(12, 0);
            g.setColour(surface);
            g.fillRect(line.withHeight(1));
        } else {
            g.setColour(juce::Colours::white.withAlpha(0.055f));
            g.fillRect(line.withTop(height - 1));
            line.reduce(width < 380 ? 6 : 12, 0);
        }
        const auto icon = line.removeFromLeft(42).withSizeKeepingCentre(34, 34);
        drawMiniOrbit(g, icon, miniStyle, entry.choice.keys(tonic));
        g.setColour(selected ? accent : textColour);
        if (!showModeNumbers) {
            // Name above, monospaced steps below: siblings with one name differ
            // only in their steps, so those stay legible without tone-count clutter.
            line.removeFromRight(32);
            auto text = line.withSizeKeepingCentre(line.getWidth(), 34);
            auto name = text.removeFromTop(18), steps = text.withTrimmedTop(2);
            g.setFont(monoFont(11.5f));
            g.setColour(selected ? lime.withAlpha(0.86f) : juce::Colour(0xffa4b4b9));
            g.drawFittedText(intervalText(entry.choice, false), steps, juce::Justification::centredLeft, 1, 0.8f);
            g.setColour(selected ? lime : foreground);
            g.setFont(juce::FontOptions(14.8f, juce::Font::bold));
            g.drawFittedText(entry.name, name, juce::Justification::centredLeft, 1, 0.78f);
            return;
        }
        g.setFont(14.0f);
        g.drawText(juce::String(entry.choice.mode + 1), line.removeFromLeft(30), juce::Justification::centredLeft);
        g.drawFittedText(intervalText(entry.choice), line.removeFromRight(158), juce::Justification::centredRight, 1);
        g.setColour(entry.name == "Unknown" ? textColour : (selected ? accent : foreground));
        g.setFont(juce::FontOptions(17.0f, selected ? juce::Font::bold : juce::Font::plain));
        g.drawFittedText(entry.name, line.withTrimmedRight(6), juce::Justification::centredLeft, 1, 0.8f);
    }

    void paintOverChildren(juce::Graphics& g) override {
        if (entries.empty()) {
            const bool compact = getHeight() < 96;
            auto box = getLocalBounds().reduced(12, compact ? 4 : 12);
            if (emptyButton.isVisible()) box.removeFromBottom(compact ? 30 : 34);
            g.setColour(textColour);
            g.setFont(compact ? 13.0f : 14.0f);
            g.drawFittedText("No matching scales.\n" + emptyHint,
                             box.withSizeKeepingCentre(box.getWidth(), compact ? 34 : 40),
                             juce::Justification::centred, 2);
        }
    }

    void listBoxItemClicked(int row, const juce::MouseEvent&) override { returnKeyPressed(row); }
    void returnKeyPressed(int row) override {
        if (juce::isPositiveAndBelow(row, getNumRows())) onChoice(entries[static_cast<size_t>(row)].choice);
    }

    static juce::String toneText(ScaleChoice choice) {
        return juce::String(choice.tones) + (choice.tones == 1 ? " tone" : " tones");
    }

    static juce::String intervalText(ScaleChoice choice, bool wide = true) {
        const auto steps = choice.intervals();
        juce::String result;
        for (int i = 0; i < choice.tones; ++i) {
            if (i > 0) result << (wide ? "  " : " ");
            result << static_cast<int>(steps[static_cast<size_t>(i)]);
        }
        return result;
    }

   private:
    void layoutEmpty() {
        const bool show = entries.empty() && emptyButton.getButtonText().isNotEmpty() && getWidth() > 100 && getHeight() >= 64;
        emptyButton.setVisible(show);
        if (!show) return;
        const bool compact = getHeight() < 96;
        const int h = compact ? 26 : 30;
        const int w = juce::jmax(102, juce::GlyphArrangement::getStringWidthInt(juce::Font(juce::FontOptions(14.5f, juce::Font::bold)),
                                                                                emptyButton.getButtonText()) + 26);
        emptyButton.setBounds(getLocalBounds().withSizeKeepingCentre(w, h).translated(0, compact ? 18 : 22));
        emptyButton.toFront(false);
    }

    struct InfoCell final : juce::Component {
        InfoCell() {
            setInterceptsMouseClicks(false, true);
            button.setComponentID("ScaleInfo");
            button.setTooltip("All names and contexts");
            addAndMakeVisible(button);
        }
        void resized() override { button.setBounds(getLocalBounds().removeFromRight(32)); }
        EditorButton button{"i", EditorButton::info};
    };

    EditorButton emptyButton{"", EditorButton::raised};
    MiniStyle miniStyle = defaultMiniStyle;
    int tonic = 0;
    const bool showModeNumbers;
    std::vector<EditorScales::Entry> entries;
};

class ScaleInfo final : public juce::Component {
   public:
    ScaleInfo() {
        setComponentID("ScaleInfoPanel");
        setFocusContainerType(FocusContainerType::keyboardFocusContainer);
        closeButton.setComponentID("CloseScaleInfo");
        closeButton.setTitle("Close scale info");
        closeButton.onClick = [this] { close(); };
        addAndMakeVisible(closeButton);
        view.setComponentID("Contexts");
        view.setScrollBarsShown(true, false);
        thinScrollBar(view);
        view.setViewedComponent(&body, false);
        view.onScroll = [this] { pinStripe(); };
        addAndMakeVisible(view);
        pinned.setInterceptsMouseClicks(false, false);
        pinned.body = &body;
        addChildComponent(pinned);
    }

    void open(const EditorScales& library, const EditorScales::Entry& entry, juce::Button& button,
              MiniStyle style, int root) {
        origin = &button;
        name = entry.name;
        kicker = "SCALE INFO" + juce::String::fromUTF8("  ·  ") + ScaleList::toneText(entry.choice).toUpperCase();
        steps = ScaleList::intervalText(entry.choice);
        pitches = entry.choice.keys(root);
        mini = style;
        body.blocks.clear();
        body.others = -1;
        const auto& labels = library.labels(entry.choice.id());
        // Labels are already grouped by rank. Keep entities and their own
        // qualifiers together, moving the selected branch (not just name) first.
        juce::String description;
        for (bool current : {true, false}) {
            size_t previous = library.classifications().size();
            for (const auto& label : labels) {
                const auto& system = library.classifications()[label.rank];
                if ((entry.contextId == system.id) != current) continue;
                if (previous != label.rank) {
                    if (!current && body.others < 0) body.others = int(body.blocks.size());
                    auto& block = body.blocks.emplace_back();
                    block.heading.setLineSpacing(2.0f);
                    const auto domain = system.domain.isEmpty() ? system.label : system.domain;
                    block.heading.append(domain, juce::FontOptions(13.0f, juce::Font::bold), current ? lime : iris);
                    if (system.domain.isNotEmpty())
                        block.heading.append(juce::String::fromUTF8(" · ") + system.label, juce::FontOptions(13.0f), textColour);
                    previous = label.rank;
                }
                const bool matched = current && label.name == entry.name;
                auto& item = body.blocks.back().items.emplace_back();
                item.text.setLineSpacing(2.0f);
                item.text.append(label.name, juce::FontOptions(matched ? 15.8f : 14.8f, juce::Font::bold),
                                 matched ? juce::Colour(0xffffffff) : juce::Colour(0xffe9efec));
                if (label.aliases.isNotEmpty())
                    item.text.append(juce::String::fromUTF8(" · ") + label.aliases, juce::FontOptions(13.5f),
                                     juce::Colour(0xffb8c3c9));
                if (label.qualifier.isNotEmpty())
                    item.text.append(" " + label.qualifier, juce::FontOptions(12.0f), juce::Colour(0xff84939a));
            }
        }
        if (body.blocks.empty()) {
            auto& item = body.blocks.emplace_back().items.emplace_back();
            item.text.append("User preset", juce::FontOptions(15.0f), textColour);
        }
        for (auto& block : body.blocks) {
            if (!description.isEmpty()) description << "\n\n";
            description << block.heading.getText();
            for (auto& item : block.items) description << (block.heading.getText().isEmpty() ? "" : "\n") << item.text.getText();
        }
        body.count = body.others < 0 ? 0 : int(body.blocks.size()) - body.others;
        body.setDescription(description);
        resized();
        view.setViewPosition(0, 0);
        pinStripe();
        setVisible(true);
        if (isShowing()) closeButton.grabKeyboardFocus();
    }

    void close() {
        setVisible(false);
        if (origin && origin->isShowing()) origin->grabKeyboardFocus();
        origin = nullptr;
    }

    bool keyPressed(const juce::KeyPress& key) override {
        if (key == juce::KeyPress::escapeKey) close();
        else if (key == juce::KeyPress::tabKey) {
            if (closeButton.hasKeyboardFocus(false)) view.grabKeyboardFocus();
            else closeButton.showKeyFocus();
        } else return view.keyPressed(key);
        return true;
    }

    void mouseDown(const juce::MouseEvent& e) override {
        if (!panel.contains(e.getPosition())) close();
    }

    void resized() override {
        if (getWidth() < 200 || getHeight() < 200) return;
        const bool small = getWidth() < 370 || getHeight() < 440;
        const int width = juce::jmin(460, getWidth() - 28), pad = small ? 10 : 16;
        // Measure the title so a long name wraps inside the header instead of
        // pushing the steps under the contexts.
        const int textWidth = width - 2 * pad - (small ? 47 : 70) - 8 - 30 - 2;
        juce::AttributedString title;
        title.append(name, juce::FontOptions(small ? 17.0f : 21.0f, juce::Font::bold), foreground);
        juce::TextLayout measure;
        measure.createLayout(title, float(textWidth));
        titleLines = juce::jlimit(1, 2, measure.getNumLines());
        const int titleHeight = titleLines * (small ? 21 : 25);
        const int headHeight = 2 * pad + juce::jmax(small ? 38 : 58, 16 + titleHeight + 22);
        body.layout(width - 2 - 6); // leave the scrollbar lane free
        const int full = headHeight + 1 + body.getHeight() + 8;
        panel = getLocalBounds().withSizeKeepingCentre(width, juce::jmin(full + 2, juce::jmin(630, getHeight() - 44)));
        auto content = panel.reduced(1);
        header = content.removeFromTop(headHeight);
        auto inner = header.reduced(pad);
        closeButton.setBounds(inner.removeFromRight(30).removeFromTop(30));
        icon = inner.removeFromLeft(small ? 38 : 58).withSizeKeepingCentre(small ? 38 : 58, small ? 38 : 58);
        inner.removeFromLeft(small ? 9 : 12);
        inner.removeFromRight(8);
        text = inner.withSizeKeepingCentre(inner.getWidth(), 16 + titleHeight + 22);
        content.removeFromTop(1);
        pinned.setBounds(content.withHeight(Body::stripeHeight));
        view.setBounds(content.withTrimmedBottom(8).withTrimmedRight(2));
        pinStripe();
    }

    void paint(juce::Graphics& g) override {
        g.fillAll(juce::Colour(0xa6081114));
        const auto box = panel.toFloat();
        juce::Path shape;
        shape.addRoundedRectangle(box, 15);
        juce::DropShadow(juce::Colour(0x99050a0e), 40, {0, 16}).drawForPath(g, shape);
        g.setColour(background);
        g.fillPath(shape);
        {
            const juce::Graphics::ScopedSaveState save(g);
            g.reduceClipRegion(shape);
            g.setColour(card);
            g.fillRect(header.withTop(panel.getY()));
            g.setColour(rule);
            g.fillRect(panel.getX(), header.getBottom(), panel.getWidth(), 1);
        }
        drawMiniOrbit(g, icon, mini, pitches);
        auto line = text;
        g.setColour(iris);
        g.setFont(kickerFont());
        g.drawText(kicker, line.removeFromTop(14), juce::Justification::centredLeft);
        line.removeFromTop(2);
        const bool small = icon.getWidth() < 50;
        g.setColour(foreground);
        g.setFont(juce::FontOptions(small ? 17.0f : 21.0f, juce::Font::bold));
        g.drawFittedText(name, line.removeFromTop(titleLines * (small ? 21 : 25)), juce::Justification::centredLeft,
                         titleLines, 0.85f);
        g.setColour(juce::Colour(0xffc8ced1));
        g.setFont(monoFont(small ? 12.0f : 14.0f));
        g.drawText(steps, line.withTrimmedTop(2), juce::Justification::centredLeft);
    }

    void paintOverChildren(juce::Graphics& g) override {
        g.setColour(juce::Colour(0xff56646c));
        g.drawRoundedRectangle(panel.toFloat().reduced(0.5f), 14.5f, 1.0f);
    }

   private:
    // Contexts are separate blocks so rules and the Other contexts stripe sit
    // between them, and entities inside a block stay visually distinct from wrapped lines.
    struct Body final : juce::Component {
        static constexpr int stripeHeight = 34, inset = 18;
        struct Item {
            juce::AttributedString text;
            juce::TextLayout layout;
            int y = 0;
        };
        struct Block {
            juce::AttributedString heading;
            juce::TextLayout headingLayout;
            std::vector<Item> items;
            int y = 0;
        };
        std::vector<Block> blocks;
        int others = -1, count = 0, stripeY = -1;

        void layout(int width) {
            int y = 0;
            stripeY = -1;
            const float textWidth = float(width - 2 * inset);
            for (int i = 0; i < int(blocks.size()); ++i) {
                if (i == others) {
                    stripeY = y;
                    y += stripeHeight;
                }
                auto& block = blocks[size_t(i)];
                block.y = y + 13;
                int cursor = block.y;
                if (block.heading.getText().isNotEmpty()) {
                    block.headingLayout.createLayout(block.heading, textWidth);
                    cursor += juce::roundToInt(block.headingLayout.getHeight()) + 6;
                }
                for (size_t j = 0; j < block.items.size(); ++j) {
                    if (j > 0) cursor += 7;
                    auto& item = block.items[j];
                    item.layout.createLayout(item.text, textWidth);
                    item.y = cursor;
                    cursor += juce::roundToInt(item.layout.getHeight());
                }
                y = cursor + 13;
            }
            setSize(width, y + 6);
            repaint();
        }

        void paintStripe(juce::Graphics& g, int y, int width, bool stuck) const {
            auto box = juce::Rectangle<int>(0, y, width, stripeHeight);
            g.setColour(juce::Colour(stuck ? 0xff222e34 : 0xff202a2f));
            g.fillRect(box);
            g.setColour(juce::Colour(0xff3a484f));
            if (!stuck) g.fillRect(box.removeFromTop(1));
            g.fillRect(box.removeFromBottom(1));
            box.reduce(inset, 0);
            g.setColour(iris);
            g.setFont(monoFont(12.0f));
            g.drawText(juce::String(count), box.removeFromRight(40), juce::Justification::centredRight);
            g.setColour(textColour);
            g.setFont(kickerFont(10.5f));
            g.drawText("OTHER CONTEXTS", box, juce::Justification::centredLeft);
        }

        void paint(juce::Graphics& g) override {
            const float textWidth = float(getWidth() - 2 * inset);
            for (int i = 0; i < int(blocks.size()); ++i) {
                const auto& block = blocks[size_t(i)];
                if (i > 0 && i != others) {
                    g.setColour(rule);
                    g.fillRect(inset, block.y - 13, getWidth() - 2 * inset, 1);
                }
                if (block.heading.getText().isNotEmpty())
                    block.headingLayout.draw(g, {float(inset), float(block.y), textWidth, block.headingLayout.getHeight()});
                for (const auto& item : block.items)
                    item.layout.draw(g, {float(inset), float(item.y), textWidth, item.layout.getHeight()});
            }
            if (stripeY >= 0) paintStripe(g, stripeY, getWidth(), false);
        }
    } body;
    struct Pinned final : juce::Component {
        Body* body = nullptr;
        void paint(juce::Graphics& g) override { body->paintStripe(g, 0, getWidth(), true); }
    } pinned;
    struct Contexts final : juce::Viewport {
        std::function<void()> onScroll;
        void visibleAreaChanged(const juce::Rectangle<int>&) override { if (onScroll) onScroll(); }
    } view;

    // Keep the Other contexts heading in view once its row scrolls past.
    void pinStripe() {
        pinned.setVisible(body.stripeY >= 0 && view.getViewPositionY() > body.stripeY);
        pinned.repaint();
    }

    juce::Component::SafePointer<juce::Button> origin;
    EditorButton closeButton{juce::String::fromUTF8("×"), EditorButton::round};
    juce::Rectangle<int> panel, header, icon, text;
    juce::String name, kicker, steps;
    int titleLines = 1;
    std::vector<int> pitches;
    MiniStyle mini = defaultMiniStyle;
};

class ScaleKeyboard final : public juce::Component {
   public:
    explicit ScaleKeyboard(bool isOriginal) : original(isOriginal) {
        setComponentID(original ? "Original" : "Remapped");
    }
    std::function<void(int)> onKey;
    std::function<void(std::optional<int>)> onPreview;

    void stopPreview() {
        if (!previewSource) return;
        previewSource.reset();
        onPreview(std::nullopt);
    }

    void visibilityChanged() override {
        if (!isVisible()) stopPreview();
    }

    void mouseUp(const juce::MouseEvent& event) override {
        // JUCE delivers the release here even if the pointer has left the key.
        if (previewSource == event.source.getIndex()) stopPreview();
    }

    void display(const std::vector<int>& keys, bool enabled, bool colours) {
        size_t white = 0;
        for (size_t i = 0; i < labels.size(); ++i) {
            const int pitch = static_cast<int>(i % 12);
            const bool black = juce::MidiMessage::isMidiNoteBlack(pitch);
            fills[i] = juce::Colour(black ? 0xff333333 : 0xff444444);
            if (original) {
                labels[i] = noteNames[pitch];
                if (std::find(keys.begin(), keys.end(), pitch) != keys.end())
                    fills[i] = pitch == keys.front() ? accent : selectedKey;
            } else if (!black) {
                const auto mapped = keys[white++ % keys.size()];
                labels[i] = noteNames[mapped];
                if (enabled) fills[i] = colours ? pitchColour(mapped)
                                               : (mapped == keys.front() ? accent : selectedKey);
            }
        }
        repaint();
    }

    void paint(juce::Graphics& g) override {
        g.setFont(15.0f);
        for (bool black : {false, true}) {
            for (size_t i = 0; i < labels.size(); ++i) {
                if (juce::MidiMessage::isMidiNoteBlack(static_cast<int>(i)) != black) continue;
                auto key = keyBounds(static_cast<int>(i));
                if (original && black) {
                    // Separate the cap from both white keys, even with identical fills.
                    g.setColour(background);
                    g.fillRect(key);
                    g.setColour(fills[i]);
                    g.fillRect(key.reduced(1.5f, 0.0f).withTrimmedBottom(1.5f));
                } else {
                    g.setColour(fills[i]);
                    g.fillRect(key.reduced(0.6f, 0.0f));
                }
                g.setColour(fills[i].contrasting());
                g.drawText(labels[i], key.removeFromBottom(24.0f), juce::Justification::centred);
            }
        }
    }

    void mouseDown(const juce::MouseEvent& event) override {
        if (previewSource) return;
        for (bool black : {true, false}) {
            for (int i = 0; i < 24; ++i) {
                if (juce::MidiMessage::isMidiNoteBlack(i) == black && keyBounds(i).contains(event.position)) {
                    if (original && onKey) {
                        onKey(i % 12);
                    } else if (!original && !black && onPreview) {
                        previewSource = event.source.getIndex();
                        onPreview(i); // physical key, including its octave
                    }
                    return;
                }
            }
        }
    }

   private:
    juce::Rectangle<float> keyBounds(int i) const {
        // White keys start at integer offsets; black keys straddle the seam.
        static constexpr int offsets[]{0, 1, 1, 2, 2, 3, 4, 4, 5, 5, 6, 6};
        const float w = float(getWidth()) / 14.0f;
        const float x = float(offsets[i % 12] + 7 * (i / 12)) * w;
        const float h = float(getHeight());
        if (juce::MidiMessage::isMidiNoteBlack(i)) return {x - 0.32f * w, 0, 0.64f * w, h * 0.58f};
        return {x, 0, w, h};
    }
    std::optional<int> previewSource;
    const bool original;
    std::array<juce::String, 24> labels;
    std::array<juce::Colour, 24> fills;
};
}  // namespace scale_remapper
