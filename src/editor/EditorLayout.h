#pragma once

namespace scale_remapper {
// All coordinates are in editor points, not host window or device pixels.
struct EditorLayout {
    using Rect = juce::Rectangle<int>;
    Rect header, tabs, summary, orbit, details, switchList, listHeader, list;
    static constexpr int fullHeight = 620;
    bool compact = false, wide = false;
    enum class Keyboards { both, single, hidden };
    Rect root, tones, scale, mode, originalRail, original, remappedRail, remapped;
    Rect presetArrows, keyboardTabs, colors;
    float titleSize = 0;
    int titleHeight = 0;

    EditorLayout(Rect area, bool explore, bool expanded, bool mappedFirst = false,
                 Keyboards keyboards = Keyboards::both) {
        const int height = area.getHeight();
        const int width = area.getWidth();
        compact = height < fullHeight;
        if (compact) {
            area = area.reduced(12, 0);
            if (height < 180) {
                header = area;
                return;
            }
            header = area.removeFromTop(juce::jlimit(64, 96, height / 4));
            originalRail = area.removeFromTop(36);
            keyboardTabs = originalRail.withWidth(206);
            area.removeFromTop(6);
            area.removeFromBottom(12);
            auto& first = mappedFirst ? remapped : original;
            auto& second = mappedFirst ? original : remapped;
            if (height < 320 || keyboards == Keyboards::single) {
                first = area;
            } else {
                first = area.removeFromTop((area.getHeight() - 30) / 2);
                remappedRail = area.removeFromTop(30);
                second = area;
            }
            return;
        }
        const int keyHeight = juce::jlimit(72, 116, (height - 320) / 4);
        const int rail = height < 700 ? 36 : 44;
        area = area.reduced(juce::jlimit(18, 40, area.getWidth() / 27), 0);
        header = area.removeFromTop(56);
        tabs = header.withSizeKeepingCentre(160, 36).translated(area.getWidth() < 470 ? 16 : 32, 0);
        area.removeFromBottom(16);
        if (keyboards == Keyboards::both) {
            remapped = area.removeFromBottom(keyHeight);
            remappedRail = area.removeFromBottom(rail);
            colors = remappedRail.withWidth(96).withRightX(remappedRail.getRight());
            original = area.removeFromBottom(keyHeight);
        } else if (keyboards == Keyboards::single) {
            (mappedFirst ? remapped : original) = area.removeFromBottom(keyHeight);
        }
        // The upper rail also hosts Shift, even with both keyboards hidden.
        originalRail = area.removeFromBottom(rail);
        if (keyboards == Keyboards::single) {
            keyboardTabs = originalRail.withWidth(190);
            if (mappedFirst) colors = originalRail.withX(keyboardTabs.getRight() + 6).withWidth(96);
        }

        area.removeFromBottom(8);
        if (!explore) {
            placeControls(area.removeFromBottom(56));
            area = area.reduced(0, 10);
            titleSize = juce::jlimit(26.0f, 44.0f, width / 19.0f);
            titleHeight = juce::roundToInt(titleSize * 2.2f);
            const int infoHeight = 36 + titleHeight + 64; // status and arrows, title, intervals
            // With extra height a stacked summary leaves more room for the clock.
            if (keyboards != Keyboards::both && area.getHeight() > area.getWidth() / 2 + infoHeight + 12) {
                summary = area.removeFromTop(infoHeight);
                area.removeFromTop(12);
                const int diameter = juce::jmin(area.getWidth(), area.getHeight());
                orbit = area.withSizeKeepingCentre(diameter, diameter);
            } else {
                const int diameter = juce::jmin(area.getWidth() / 2, area.getHeight());
                orbit = area.removeFromRight(area.getWidth() / 2).withSizeKeepingCentre(diameter, diameter);
                summary = area.withSizeKeepingCentre(area.getWidth(), infoHeight).withTrimmedRight(10);
            }
            presetArrows = summary.withSize(72, 34).withRightX(summary.getRight());
            return;
        }

        area.removeFromTop(10);
        wide = height >= 680 && area.getWidth() >= 780;
        if (wide) {
            auto side = area.removeFromLeft(juce::jmin(400, area.getWidth() * 2 / 5));
            area.removeFromLeft(22);
            auto actions = side.removeFromBottom(44).withSizeKeepingCentre(228, 32);
            details = actions.removeFromLeft(110);
            switchList = actions.withTrimmedLeft(8);
            if (expanded) {
                auto grid = side.removeFromBottom(118);
                auto top = grid.removeFromTop(56);
                root = top.removeFromLeft((top.getWidth() - 10) / 2);
                tones = top.withTrimmedLeft(10);
                scale = grid.withTrimmedTop(6).withWidth(root.getWidth());
                mode = scale.translated(root.getWidth() + 10, 0);
            }
            summary = side.removeFromBottom(58);
            const int diameter = juce::jmin(side.getWidth(), side.getHeight());
            orbit = side.withSizeKeepingCentre(diameter, diameter);
        } else {
            auto top = area.removeFromTop(70);
            auto actions = top.removeFromRight(110);
            details = actions.removeFromTop(32);
            switchList = actions.withTrimmedTop(6);
            summary = top.withTrimmedRight(12);
            if (expanded) {
                area.removeFromTop(6);
                placeControls(area.removeFromTop(56));
            }
        }
        listHeader = area.removeFromTop(36);
        list = area;
    }

   private:
    void placeControls(Rect controls) {
        const int unit = (controls.getWidth() - 30) / 9;
        root = controls.removeFromLeft(2 * unit);
        controls.removeFromLeft(10);
        tones = controls.removeFromLeft(2 * unit);
        controls.removeFromLeft(10);
        scale = controls.removeFromLeft(controls.getWidth() / 2);
        controls.removeFromLeft(10);
        mode = controls;
    }
};
}  // namespace scale_remapper
