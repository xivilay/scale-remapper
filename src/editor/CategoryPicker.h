#pragma once

#include "ScaleViews.h"

namespace scale_remapper {
// The Atlas and the navigation rail share the same buttons. Only the active
// domain expands; the priority of a name is independent of menu order.
class CategoryPicker final : public juce::Component {
   public:
    enum class Action { select, suggest, atlas };

    CategoryPicker() {
        setComponentID("CategoryPicker");
        setup(menu, categories, "Categories");
        setup(matches, suggestions, "Suggestions");
        bind(back, "Atlas", [this] { onChoose(tag, Action::atlas); });
        bind(browse, "BrowseAll", [this] { onChoose({}, Action::select); });
        browse.textAlign = juce::Justification::centredRight;
        setInterceptsMouseClicks(false, true); // The result list occupies the lower right.
    }

    std::function<void(juce::String, Action)> onChoose;
    bool inAtlas() const { return atlas; }
    juce::Rectangle<int> listBounds() const { return results.translated(getX(), getY()); }

    void setCategories(const std::vector<Classification>& systems) {
        active = nullptr;
        items.clear();
        hints.clear();
        add({}, "All scales", {}, {}, {}, {});
        struct Domain { const char* key; const char* caption = ""; const char* section = ""; };
        static constexpr Domain order[]{
            {"blues", "Blues", "STYLES & MODES"}, {"jazz", "Jazz"}, {"bebop"}, {"western", "Western tonal & modal"},
            {"medieval"}, {"ancient-greek"},
            {"japanese", "", "TRADITIONS"}, {"chinese"}, {"korean"}, {"carnatic", "Carnatic"},
            {"hindustani", "Hindustani"}, {"arabic"}, {"turkish"}, {"persian"}, {"klezmer"}, {"iberian"},
            {"greek-byzantine"}, {"central-europe"}, {"western-folk"}, {"mainland-sea", "Mainland Southeast Asian"},
            {"maritime-sea", "Maritime Southeast Asian"}, {"east-african"}, {"north-american"}, {"south-american"},
            {"messiaen", "Messiaen", "COMPOSERS & THEORY"}, {"composers", "Composer scales"}, {"theory"},
            {"synthetic", "Synthetic & descriptive"}};
        juce::StringArray added;
        auto domain = [&](const juce::String& key, juce::String caption, juce::String section) {
            if (added.contains(key)) return;
            Item* group = nullptr;
            for (const auto& system : systems) {
                if (system.groupId != key) continue;
                if (!group) {
                    if (caption.isEmpty()) caption = system.domain;
                    group = add(key, caption, system.domain, {}, {}, section);
                    added.add(key);
                }
                ++group->branches;
                add(system.id, system.label, system.domain, key, caption, {});
            }
        };
        for (const auto& d : order) domain(juce::String("group:") + d.key, d.caption, d.section);
        for (const auto& system : systems) {
            if (system.groupId.isEmpty()) add(system.id, system.label, {}, {}, {}, {});
            else domain(system.groupId, {}, {});
        }
        atlasY = 0;
    }

    void display(const PresetQuery& query, EditorScales::Counts counts, int libraryTotal, bool showAtlas) {
        if (atlas && !showAtlas) atlasY = menu.getViewPositionY();
        const bool returning = !atlas && showAtlas;
        reveal = !showAtlas && (atlas || tag != query.tag || !isVisible());
        const bool fromAtlas = atlas && !showAtlas;
        atlas = showAtlas;
        tag = query.tag;
        totalScales = libraryTotal;
        const auto key = PresetQuery::searchKey(query.text);
        hasHints = false;
        for (auto* hint : hints) {
            const bool match = !key.isEmpty() && hint->searchKey.contains(key);
            hint->setVisible(match);
            hasHints |= match;
        }
        for (auto* item : items) {
            item->tile = atlas && item->parent.isNotEmpty() ? false : (atlas && item->id.isNotEmpty());
            const auto facet = counts[item->id];
            if (item->tile && facet.sample != item->sample) {
                item->sample = facet.sample;
                const auto choice = ScaleChoice::fromId(facet.sample);
                item->pitches = choice ? choice->keys(0) : std::vector<int>{};
            }
            item->count = facet.count;
            item->setToggleState(item->id == tag, juce::dontSendNotification);
            if (item->id == tag) {
                active = item;
                groupId = item->parent.isEmpty() ? tag : item->parent;
            }
        }
        for (auto* item : items) {
            item->expanded = item->id == groupId && groupId.isNotEmpty();
            item->setVisible(atlas ? item->id.isNotEmpty() && item->parent.isEmpty()
                                   : item->parent.isEmpty() || item->parent == groupId);
            item->setEnabled(!atlas || item->count != 0);
        }
        const int matching = counts[{}].count;
        browse.setButtonText("All " + juce::String(matching) + juce::String::fromUTF8(matching == 1 ? " scale ›" : " scales ›"));
        if (fromAtlas) menu.setViewPosition(0, 0);
        browse.setVisible(atlas);
        back.setVisible(!atlas);
        matches.setVisible(!atlas && hasHints);
        resized();
        if (returning) menu.setViewPosition(0, atlasY);
        matches.setViewPosition(0, 0);
        repaint();
    }

    void resized() override {
        if (getWidth() < 200 || !active) return;
        auto area = getLocalBounds().reduced(1);
        side = {};
        suggestBox = {};
        categories.atlas = atlas;
        if (atlas) {
            auto top = area.removeFromTop(stripeHeight);
            stripeBox = top;
            browse.setBounds(top.removeFromRight(juce::jmin(180, top.getWidth() / 2)).reduced(2, 3));
            title = top.withTrimmedLeft(12);
            area.removeFromTop(1);
            menu.setBounds(area);
        } else {
            // Single split frame: straight 1 px internal dividers inside the outer rounded card.
            const int width = juce::jlimit(154, 224, area.getWidth() / 3);
            side = area.removeFromLeft(width);
            auto rail = side;
            back.setBounds(rail.removeFromTop(stripeHeight).reduced(2, 3));
            rail.removeFromTop(1);
            menu.setBounds(rail.reduced(5, 4));
            area.removeFromLeft(1);
            // Always reserve at least one full result row (46 px) plus bottom margin.
            static constexpr int minResultsHeight = 50;
            const int hintsSpace = area.getHeight() - stripeHeight - 2 - minResultsHeight;
            const bool showHints = hasHints && hintsSpace >= 52;
            matches.setVisible(showHints);
            if (showHints) {
                const int w = area.getWidth() - matches.getScrollBarThickness() - 8;
                int y = 0;
                for (auto* hint : hints) {
                    if (!hint->isVisible()) continue;
                    const int height = hint->measure(w);
                    hint->setBounds(0, y, w, height);
                    y += height;
                }
                suggestions.setSize(w, y);
                const int listH = juce::jmin(y, 72, juce::jmax(28, hintsSpace - 24));
                suggestBox = area.removeFromTop(20 + listH + 4);
                matches.setBounds(suggestBox.withTrimmedTop(20).withTrimmedBottom(4).reduced(4, 0));
                area.removeFromTop(1);
            }
            auto top = area.removeFromTop(stripeHeight);
            stripeBox = top;
            title = top.reduced(12, 0);
            area.removeFromTop(1);
        }
        layoutMenu();
        results = area.withTrimmedBottom(3).withTrimmedRight(1);
    }

    void paint(juce::Graphics& g) override {
        if (!active) return;
        juce::Path clip;
        clip.addRoundedRectangle(getLocalBounds().toFloat(), 10.0f);
        {
            const juce::Graphics::ScopedSaveState save(g);
            g.reduceClipRegion(clip);
            g.setColour(background);
            g.fillRect(getLocalBounds());
            if (!side.isEmpty()) {
                g.setColour(sidebar);
                g.fillRect(side);
                g.setColour(stripe);
                g.fillRect(side.withHeight(stripeHeight));
                g.setColour(rule);
                g.fillRect(side.getX(), side.getY() + stripeHeight, side.getWidth(), 1);
                g.fillRect(side.getRight(), side.getY(), 1, side.getHeight());
            }
            if (!suggestBox.isEmpty()) {
                g.setColour(juce::Colour(0xff1f292e));
                g.fillRect(suggestBox);
                g.setColour(textColour);
                g.setFont(kickerFont(10.0f));
                g.drawText("CATEGORIES", suggestBox.withHeight(20).withTrimmedLeft(12).withTrimmedTop(3),
                           juce::Justification::centredLeft);
                g.setColour(rule);
                g.fillRect(suggestBox.getX(), suggestBox.getBottom(), suggestBox.getWidth(), 1);
            }
            g.setColour(stripe);
            g.fillRect(stripeBox);
            g.setColour(rule);
            g.fillRect(stripeBox.getX(), stripeBox.getBottom(), stripeBox.getWidth(), 1);
        }
        auto line = title;
        if (atlas && items.getFirst()->count == 0) {
            g.setColour(textColour);
            g.setFont(14.0f);
            g.drawFittedText("No matches. Choose All tones.", line, juce::Justification::centredLeft, 1);
            return;
        }
        if (!atlas) {
            juce::AttributedString counter;
            if (active->count == totalScales && tag.isEmpty()) {
                counter.append(juce::String(totalScales) + (totalScales == 1 ? " scale" : " scales"),
                               juce::FontOptions(12.5f), textColour);
            } else {
                counter.append(juce::String(active->count), monoFont(12.5f).withStyle("Bold"), iris);
                counter.append(" / " + juce::String(totalScales), juce::FontOptions(12.5f), textColour);
            }
            counter.setJustification(juce::Justification::centredRight);
            juce::TextLayout counterLayout;
            counterLayout.createLayout(counter, 110.0f);
            const int countWidth = juce::jmin(104, juce::roundToInt(counterLayout.getWidth()) + 8);
            counterLayout.draw(g, line.removeFromRight(countWidth).toFloat());
            line.removeFromRight(6);
            g.setColour(iris);
            g.setFont(juce::FontOptions(13.5f, juce::Font::bold));
            g.drawFittedText(active->getButtonText(), line, juce::Justification::centredLeft, 2, 0.85f);
            return;
        }
        g.setColour(foreground);
        g.setFont(juce::FontOptions(14.5f, juce::Font::bold));
        g.drawFittedText("Atlas", line, juce::Justification::centredLeft, 1);
    }

    void paintOverChildren(juce::Graphics& g) override {
        if (!active) return;
        g.setColour(rule);
        g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(0.5f), 9.5f, 1.0f);
    }

   private:
    struct Item final : juce::Button {
        Item(juce::String key, juce::String name, juce::String owner, juce::String ownerLabel = {})
            : Button(name), id(std::move(key)), parent(std::move(owner)), parentLabel(std::move(ownerLabel)) {}
        juce::String id, parent, parentLabel, section, searchKey;
        ScaleId sample = 0;
        std::vector<int> pitches;
        int count = 0, branches = 0, shade = 0;
        bool tile = false, expanded = false, keyFocus = false;
        juce::TextLayout caption;

        bool hint() const { return searchKey.isNotEmpty(); }
        bool picked() const { return getToggleState() && !tile; }

        int measure(int width) {
            const bool sub = parent.isNotEmpty();
            const bool zero = !tile && !hint() && count == 0 && !picked();
            juce::AttributedString text;
            if (hint() && parentLabel.isNotEmpty())
                text.append(parentLabel + juce::String::fromUTF8(" · "), juce::FontOptions(12.5f), textColour);
            const auto colour = hint() ? iris : picked() ? lavenderText : zero ? textColour.withAlpha(0.55f)
                : sub ? juce::Colour(0xffc2cfd3) : foreground;
            text.append(getButtonText(), juce::FontOptions(tile ? 14.5f : hint() ? 13.0f : sub ? 12.8f : 13.5f,
                                                           sub || hint() ? juce::Font::plain : juce::Font::bold), colour);
            text.setLineSpacing(tile ? 1.0f : 0.0f);
            caption.createLayout(text, float(width - (tile ? 72 : hint() ? 42 : sub ? 56 : 48)));
            return juce::jmax(tile ? 68 : hint() ? 28 : 32, juce::roundToInt(caption.getHeight()) + (tile ? 38 : hint() ? 10 : 14));
        }

        void paintButton(juce::Graphics& g, bool over, bool down) override {
            auto r = getLocalBounds().toFloat();
            const bool focus = keyFocus && hasKeyboardFocus(false);
            if (!isEnabled()) g.beginTransparencyLayer(0.44f);
            if (tile) {
                // Atlas card: raised surface, hairline border, tinted miniature.
                const auto box = r.reduced(0.5f);
                const bool hot = (over || down) && isEnabled();
                g.setColour(hot ? juce::Colour(0xff384752) : expanded ? juce::Colour(0xff383f51)
                            : juce::Colour(isEnabled() ? 0xff303c42 : 0xff2c383d));
                g.fillRoundedRectangle(box, 10);
                g.setColour(focus || expanded ? selectedKey : hot ? juce::Colour(0xffacbaff)
                            : juce::Colours::white.withAlpha(isEnabled() ? 0.06f : 0.0f));
                g.drawRoundedRectangle(box, 10, focus ? 1.5f : 1.0f);
                auto body = getLocalBounds().reduced(11, 10);
                static const juce::Colour tints[]{juce::Colour(0xffabd86b), juce::Colour(0xffadb3ff), juce::Colour(0xff77cebd)};
                auto icon = body.removeFromLeft(38).withSizeKeepingCentre(38, 38);
                if (!pitches.empty()) drawMiniOrbit(g, icon, MiniStyle::fan, pitches, tints[shade % 3]);
                body.removeFromLeft(10);
                auto summary = juce::String(count) + (count == 1 ? " scale" : " scales");
                if (branches > 1) summary << juce::String::fromUTF8(" · ") << branches << " groups";
                const float height = caption.getHeight() + 20;
                auto text = body.toFloat().withSizeKeepingCentre(float(body.getWidth()), height);
                caption.draw(g, text.removeFromTop(caption.getHeight()));
                g.setColour(textColour);
                g.setFont(12.5f);
                g.drawFittedText(summary, text.withTrimmedTop(4).toNearestInt(), juce::Justification::centredLeft, 1);
                if (!isEnabled()) g.endTransparencyLayer();
                return;
            }
            const bool sub = parent.isNotEmpty();
            auto box = getLocalBounds();
            if (sub) {
                // Indent under the parent caption; the selection pill meets the rail flush.
                box.removeFromLeft(8);
                g.setColour(picked() ? juce::Colour(0xffb1b5ff) : juce::Colour(0xff56646b));
                g.fillRect(box.removeFromLeft(2));
            }
            if (picked() || over || down) {
                g.setColour(picked() ? lavender : juce::Colour(over && !down ? 0xff2b373d : 0xff324047));
                if (sub) {
                    juce::Path pill;
                    pill.addRoundedRectangle(float(box.getX()), float(box.getY()), float(box.getWidth()), float(box.getHeight()),
                                             6.0f, 6.0f, false, true, false, true);
                    g.fillPath(pill);
                } else {
                    g.fillRoundedRectangle(box.toFloat(), 6);
                }
            }
            if (focus) {
                g.setColour(iris);
                g.drawRoundedRectangle(box.toFloat().reduced(1), 5, 1.5f);
            }
            box.reduce(8, 0);
            if (hint()) {
                auto arrow = box.removeFromRight(18).toFloat().withSizeKeepingCentre(7.5f, 7.5f);
                g.setColour(iris.withAlpha(over ? 1.0f : 0.85f));
                juce::Path glyph;
                glyph.startNewSubPath(arrow.getX(), arrow.getBottom());
                glyph.lineTo(arrow.getRight(), arrow.getY());
                glyph.startNewSubPath(arrow.getX() + 1.5f, arrow.getY());
                glyph.lineTo(arrow.getRight(), arrow.getY());
                glyph.lineTo(arrow.getRight(), arrow.getBottom() - 1.5f);
                g.strokePath(glyph, juce::PathStrokeType(1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            } else {
                const bool zero = count == 0 && !picked();
                g.setFont(monoFont(11.5f));
                g.setColour(picked() ? lavenderText : zero ? textColour.withAlpha(0.32f) : textColour);
                g.drawText(juce::String(count), box.removeFromRight(sub ? 26 : 28), juce::Justification::centredRight);
            }
            box.removeFromRight(4);
            g.reduceClipRegion(box);
            caption.draw(g, box.toFloat().withSizeKeepingCentre(float(box.getWidth()), caption.getHeight()));
            if (!isEnabled()) g.endTransparencyLayer();
        }

        void focusGained(FocusChangeType cause) override {
            Button::focusGained(cause);
            keyFocus = cause == focusChangedByTabKey;
            repaint();
            if (!keyFocus) return;
            if (auto* view = findParentComponentOfClass<juce::Viewport>()) {
                if (!view->getViewArea().contains(getBounds())) view->setViewPosition(0, getY());
            }
        }

        void focusLost(FocusChangeType cause) override {
            Button::focusLost(cause);
            keyFocus = false;
            repaint();
        }
    };

    Item* add(juce::String key, juce::String caption, juce::String full, juce::String parent,
              juce::String parentLabel, juce::String section) {
        auto* item = items.add(new Item(key, caption, parent));
        item->section = section;
        item->setComponentID("Category:" + key);
        item->setTooltip(full.isEmpty() ? caption : full);
        item->onClick = [this, key] { onChoose(key, Action::select); };
        categories.addAndMakeVisible(item);
        if (key.isNotEmpty()) {
            auto* hint = hints.add(new Item(key, caption, {}, parentLabel));
            hint->searchKey = PresetQuery::searchKey(caption + "\n" + full);
            hint->setComponentID("Suggest:" + key);
            hint->setTitle("Category: " + caption);
            hint->onClick = [this, key] { onChoose(key, Action::suggest); };
            suggestions.addChildComponent(hint);
        }
        return item;
    }

    void layoutMenu() {
        const int pad = atlas ? 10 : 0;
        const int width = atlas ? menu.getWidth() - 2 * pad : menu.getWidth() - menu.getScrollBarThickness() - 2;
        const int columns = atlas ? juce::jmax(2, width / 206) : 1;
        const int gap = atlas ? 7 : 0;
        const int w = (width - gap * (columns - 1)) / columns;
        int y = atlas ? 0 : 2, shade = 0;
        std::vector<Item*> row;
        auto flush = [&] {
            if (row.empty()) return;
            int h = 0, x = pad;
            for (auto* item : row) h = juce::jmax(h, item->measure(w));
            for (auto* item : row) {
                item->setBounds(x, y, w, h);
                x += w + gap;
            }
            y += h + gap;
            row.clear();
        };
        categories.headings.clear();
        for (auto* item : items) {
            if (!item->isVisible()) continue;
            if (item->section.isNotEmpty()) {
                flush();
                y += categories.headings.empty() ? (atlas ? 8 : 6) : (atlas ? 13 : 8);
                categories.headings.emplace_back(y, item->section);
                y += 24;
                shade = 0;
            }
            item->shade = shade++;
            row.push_back(item);
            if (int(row.size()) == columns) flush();
        }
        flush();
        y += atlas ? 8 : 6;
        categories.setSize(atlas ? menu.getWidth() : width, y);
        categories.repaint();
        if (reveal) {
            if (active->id.isEmpty()) {
                menu.setViewPosition(0, 0);
            } else {
                Item* owner = active;
                if (active->parent.isNotEmpty()) {
                    for (auto* item : items)
                        if (item->id == active->parent) { owner = item; break; }
                }
                const int topY = juce::jmax(0, owner->getY() - (owner->section.isNotEmpty() ? 24 : 4));
                int bottomY = active->getBottom();
                for (auto* item : items)
                    if (item->isVisible() && item->parent == groupId) bottomY = juce::jmax(bottomY, item->getBottom());
                const int viewH = menu.getViewHeight();
                if (bottomY - topY <= viewH) {
                    if (menu.getViewPositionY() > owner->getY() - 2 || menu.getViewArea().getBottom() < bottomY || active == owner)
                        menu.setViewPosition(0, topY);
                } else if (active->getBottom() - topY <= viewH) {
                    menu.setViewPosition(0, topY);
                } else if (active->getBottom() - owner->getY() <= viewH) {
                    menu.setViewPosition(0, owner->getY());
                } else if (menu.getViewPositionY() > owner->getY() || !menu.getViewArea().contains(active->getBounds())) {
                    menu.setViewPosition(0, juce::jmax(owner->getY(), active->getBottom() - viewH + 4));
                }
            }
            reveal = false;
        }
    }

    void setup(juce::Viewport& view, juce::Component& content, const char* id) {
        view.setComponentID(id);
        view.setScrollBarsShown(true, false);
        thinScrollBar(view);
        view.setViewedComponent(&content, false);
        addAndMakeVisible(view);
    }
    void bind(EditorButton& button, const char* id, std::function<void()> action) {
        button.setComponentID(id);
        button.onClick = std::move(action);
        addAndMakeVisible(button);
    }

    struct Categories final : juce::Component {
        bool atlas = true;
        std::vector<std::pair<int, juce::String>> headings;
        void paint(juce::Graphics& g) override {
            g.setColour(textColour);
            g.setFont(kickerFont(10.0f).withKerningFactor(0.13f));
            const int x = atlas ? 12 : 8;
            for (const auto& h : headings)
                g.drawFittedText(h.second, x, h.first, getWidth() - 2 * x, 24, juce::Justification::centredLeft, 1);
        }
    } categories;
    juce::Component suggestions;
    juce::Viewport menu, matches;
    juce::OwnedArray<Item> items, hints;
    Item* active = nullptr;
    juce::String tag, groupId;
    bool atlas = true, hasHints = false, reveal = false;
    int atlasY = 0, totalScales = 0;
    static constexpr int stripeHeight = 34;
    juce::Rectangle<int> title, results, side, stripeBox, suggestBox;
    EditorButton back{juce::String::fromUTF8("‹ Atlas"), EditorButton::text},
                 browse{"", EditorButton::text};
};
}  // namespace scale_remapper
