#pragma once

#include <algorithm>
#include <vector>
#include <juce_gui_basics/juce_gui_basics.h>

namespace scale_remapper {
inline const juce::Colour background{0xff263035}, textColour{0xffb5b8b6}, muted{0xff888888},
    accent{0xff86c400}, selectedKey{0xff9196ff}, outline{0xff646695};
inline constexpr const char* noteNames[]{"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

inline const juce::Colour card{0xff1e292e}, surface{0xff344046}, foreground{0xffeef2ef};

inline juce::Colour pitchColour(int pitch) {
    static constexpr juce::uint32 palette[]{0xffcf3550, 0xfff55333, 0xfffd7033, 0xffffa53e,
        0xffffc255, 0xffffff00, 0xffd1d545, 0xff6da951, 0xff2191ce, 0xff4d6db5, 0xff564a9d, 0xff8c55a2};
    return juce::Colour(palette[pitch]);
}

enum class MiniStyle { fan = 3, star = 4, prism = 6, pulse = 8, petals = 9, spectrum = 10 };
inline constexpr MiniStyle defaultMiniStyle = MiniStyle::fan;

// Use the same 42-point pitch clock for list rows, style choices and previews.
// The first pitch is the tonic, even when the scale crosses C. A tint only
// recolours Fan (Atlas tiles); every other caller keeps the default inks.
inline void drawMiniOrbit(juce::Graphics& g, juce::Rectangle<int> bounds, MiniStyle style,
                          const std::vector<int>& keys, juce::Colour tint = {}) {
    if (keys.empty() || bounds.isEmpty()) return;
    const juce::Graphics::ScopedSaveState save(g);
    const float scale = juce::jmin(bounds.getWidth(), bounds.getHeight()) / 42.0f;
    const auto origin = bounds.toFloat().getCentre();
    g.addTransform(juce::AffineTransform::scale(scale).translated(origin.x, origin.y));
    using Point = juce::Point<float>;
    const auto pos = [](int pitch, float radius) {
        return Point().getPointOnCircumference(radius, juce::MathConstants<float>::pi * pitch / 6.0f);
    };
    const auto point = [&](size_t i) { return pos(keys[i % keys.size()], 16); };
    const juce::Colour ink(0xff1a2228);
    const auto dot = [&](size_t i, float radius, juce::Colour colour) {
        const auto circle = juce::Rectangle<float>(2 * radius, 2 * radius).withCentre(point(i));
        g.setColour(colour);
        g.fillEllipse(circle);
        g.setColour(ink);
        g.drawEllipse(circle, 0.8f);
    };
    const auto nodes = [&](juce::Colour colour, float radius) {
        for (size_t i = 1; i < keys.size(); ++i) dot(i, radius, colour);
        dot(0, 3, accent);
    };
    const auto rim = [&](juce::Colour colour, float width) {
        g.setColour(colour);
        for (size_t i = 0; i < keys.size(); ++i) g.drawLine({point(i), point(i + 1)}, width);
    };
    switch (style) {
        case MiniStyle::fan: {
            const auto stroke = tint.isTransparent() ? juce::Colour(0xffa6d649) : tint;
            juce::Path ring, dashes, face;
            ring.addEllipse(-16, -16, 32, 32);
            const float pattern[]{1.0f, 3.19f};
            juce::PathStrokeType(1.0f).createDashedStroke(dashes, ring, pattern, 2);
            g.setColour(juce::Colour(0xff7e939b).withAlpha(0.4f));
            g.fillPath(dashes);
            face.startNewSubPath(point(0));
            for (size_t i = 1; i < keys.size(); ++i) face.lineTo(point(i));
            face.closeSubPath();
            g.setColour(stroke.withAlpha(0.055f));
            g.fillPath(face);
            if (!tint.isTransparent()) {
                rim(tint, 1.3f);
                g.setColour(tint);
                for (size_t i = 2; i + 1 < keys.size(); ++i) g.drawLine({point(0), point(i)}, 1.25f);
                for (size_t i = 1; i < keys.size(); ++i) dot(i, 2.2f, juce::Colour(0xffe4efc9));
                dot(0, 3.3f, tint);
                break;
            }
            rim(juce::Colour(0xff849094), 1.3f);
            g.setColour(stroke);
            for (size_t i = 2; i + 1 < keys.size(); ++i) g.drawLine({point(0), point(i)}, 1.25f);
            nodes(juce::Colour(0xffe4efc9), 2.1f);
            break;
        }
        case MiniStyle::star:
            g.setColour(juce::Colour(0xffaab0ff));
            for (size_t i = 0; i < keys.size(); ++i) g.drawLine({point(i), point(i + 2)}, 1.8f);
            nodes(juce::Colour(0xffe3ede8), 2.25f);
            break;
        case MiniStyle::prism: {
            // A diameter has no face to fill. Keep both notes visible.
            if (keys.size() < 3) {
                rim(selectedKey, 1.8f);
                nodes(selectedKey, 2.25f);
                break;
            }
            static constexpr juce::uint32 faces[]{0xff6670c1, 0xffc0c5ff, 0xff9196ff};
            for (size_t i = 0; i < keys.size(); ++i) {
                juce::Path face;
                face.startNewSubPath(0, 0);
                face.lineTo(point(i));
                face.lineTo(point(i + 1));
                face.closeSubPath();
                g.setColour(juce::Colour(faces[i % 3]));
                g.fillPath(face);
                g.setColour(ink);
                g.strokePath(face, juce::PathStrokeType(0.85f, juce::PathStrokeType::curved));
            }
            dot(0, 3, accent);
            break;
        }
        case MiniStyle::pulse:
            for (int k = 0; k < 12; ++k) {
                const bool on = std::find(keys.begin(), keys.end(), k) != keys.end();
                g.setColour(k == keys.front() ? accent : juce::Colour(on ? 0xffaaafff : 0xff53646c));
                juce::Path tick;
                tick.startNewSubPath(pos(k, on ? 8 : 15));
                tick.lineTo(pos(k, 17));
                g.strokePath(tick, juce::PathStrokeType(on ? 3.8f : 1.8f, juce::PathStrokeType::curved,
                                                       juce::PathStrokeType::rounded));
            }
            break;
        case MiniStyle::petals: {
            juce::Path petals;
            petals.startNewSubPath(point(0));
            for (size_t i = 1; i <= keys.size(); ++i) petals.quadraticTo(Point(), point(i));
            g.setColour(selectedKey);
            g.strokePath(petals, juce::PathStrokeType(1.8f, juce::PathStrokeType::curved));
            nodes(selectedKey.interpolatedWith(foreground, 0.35f), 1.9f);
            break;
        }
        case MiniStyle::spectrum:
            rim(juce::Colour(0xff929da0), 1.5f);
            for (size_t i = 0; i < keys.size(); ++i) dot(i, 3, pitchColour(keys[i]));
            g.setColour(accent);
            g.drawEllipse(juce::Rectangle<float>(7.8f, 7.8f).withCentre(point(0)), 1.5f);
            break;
    }
}

// A read-only pitch clock. Keys are pitch classes in scale order, tonic first.
class OrbitView final : public juce::Component {
   public:
    OrbitView() {
        setComponentID("Orbit");
        setInterceptsMouseClicks(false, false);
    }

    void display(const std::vector<int>& pitches) {
        keys = pitches;
        repaint();
    }

    void paint(juce::Graphics& g) override {
        if (keys.empty()) return;
        const auto centre = getLocalBounds().toFloat().getCentre();
        const float unit = juce::jmin(centre.x, centre.y) / 125.0f;
        const auto point = [&](int pitch, float radius) {
            return centre.getPointOnCircumference(radius * unit, juce::MathConstants<float>::pi * pitch / 6.0f);
        };
        const auto disc = [](juce::Point<float> p, float radius) {
            return juce::Rectangle<float>(radius * 2, radius * 2).withCentre(p);
        };
        const auto rim = disc(centre, 90 * unit);
        g.setColour(juce::Colour(0xff1f292e));
        g.fillEllipse(rim);
        g.setColour(juce::Colour(0xff506067));
        g.drawEllipse(rim, 1.0f);
        g.setColour(juce::Colour(0xff445158));
        for (int i = 0; i < 60; ++i)
            g.fillEllipse(disc(centre.getPointOnCircumference(67 * unit, juce::MathConstants<float>::twoPi * i / 60), unit));

        if (keys.size() >= 3) {
            juce::Path shape;
            shape.startNewSubPath(point(keys.front(), 90));
            for (size_t i = 1; i < keys.size(); ++i) shape.lineTo(point(keys[i], 90));
            shape.closeSubPath();
            g.setColour(selectedKey.withAlpha(0.13f));
            g.fillPath(shape);
            g.setColour(selectedKey);
            g.strokePath(shape, juce::PathStrokeType(1.5f * unit));
        }
        g.setColour(juce::Colour(0xffa2a8ff).withAlpha(keys.size() > 8 ? 0.32f : 0.74f));
        for (size_t i = 0; i < keys.size(); ++i)
            for (size_t j = i + 1; j < keys.size(); ++j)
                g.drawLine({point(keys[i], 90), point(keys[j], 90)}, unit);

        for (int pitch = 0; pitch < 12; ++pitch) {
            const bool on = std::find(keys.begin(), keys.end(), pitch) != keys.end();
            const auto colour = pitch == keys.front() ? accent : selectedKey;
            const auto dot = disc(point(pitch, 90), (on ? 5.6f : 2.6f) * unit);
            g.setColour(on ? colour : juce::Colour(0xff67787d));
            g.fillEllipse(dot);
            g.setColour(background);
            g.drawEllipse(dot, 1.0f);
            g.setColour(on ? colour : textColour);
            const float font = juce::jlimit(11.0f, 22.0f, (on ? 17 : 14) * unit);
            g.setFont(juce::FontOptions(font, on ? juce::Font::bold : juce::Font::plain));
            const auto label = juce::Rectangle<float>(font * 2, font * 1.3f).withCentre(point(pitch, 111));
            g.drawText(noteNames[pitch], label, juce::Justification::centred, false);
        }
    }

   private:
    std::vector<int> keys;
};
}  // namespace scale_remapper
