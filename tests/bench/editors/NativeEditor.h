class Panel final : public Component {
public:
    explicit Panel(Processor& model) {
        next.onClick = [&model] { model.advance(); };
        next.setBounds(16, 58, 112, 36);
        addAndMakeVisible(next);
    }

    void showRoot(int value) {
        root = value;
        repaint();
    }

    void paint(Graphics& g) override {
        g.fillAll(Colour(0xff222632));
        g.setColour(Colours::white);
        g.setFont(16.0f);
        g.drawText("Root: " + String(root), 144, 58, 140, 36, Justification::centredLeft);
        for (bool drawBlack : {false, true}) {
            int x = 16;
            for (int i = 0; i < 24; ++i) {
                const bool black = MidiMessage::isMidiNoteBlack(i);
                if (black == drawBlack) {
                    const bool lit = i == root || i == root + 4 || i == root + 7;
                    g.setColour(Colour(lit ? 0xff40cda2 : black ? 0xff10121a : 0xfffafafa));
                    g.fillRect(black ? x - 10 : x, 106, black ? 18 : 30, black ? 54 : 94);
                }
                if (!black) x += 32;
            }
        }
    }

private:
    TextButton next{"Root >"};
    int root = 0;
};
