#pragma once
#include "PluginProcessor.h"

namespace stui
{
// StageDeck-style dark blue palette
const juce::Colour bgTop    { 0xff0f1a2c };
const juce::Colour bgBottom { 0xff09111d };
const juce::Colour panel    { 0xff122036 };
const juce::Colour panelEdge{ 0xff22385a };
const juce::Colour grid     { 0xff1b2d48 };
const juce::Colour text     { 0xffcfdced };
const juce::Colour textDim  { 0xff6f86a6 };
const juce::Colour accent   { 0xff3fa7ff };
const juce::Colour cNote    { 0xffff8a3d };   // note ring
const juce::Colour cPeak    { 0xffb48cff };   // whistle / resonance
const juce::Colour cHarsh   { 0xffffc94d };   // harshness
const juce::Colour cFizz    { 0xff38e0c0 };   // fizz
const juce::Colour cMud     { 0xffc8935f };   // mud
const juce::Colour cFollow  { 0xffff7ab8 };   // Follow

juce::Colour bandColour (int kind);
juce::String bandName (const st::BandSpec&);
juce::String bandDetail (const st::BandSpec&);
void showRemoveMenu (SynthTameProcessor&, int lane, int slot, const st::BandSpec&, juce::Component* target);

class LookAndFeel : public juce::LookAndFeel_V4
{
public:
    LookAndFeel();
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos,
                           float start, float end, juce::Slider&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool over, bool down) override;
    juce::Label* createSliderTextBox (juce::Slider&) override;
    float scale = 1.0f;
};
}

//==============================================================================
class SpectrumDisplay : public juce::Component
{
public:
    explicit SpectrumDisplay (SynthTameProcessor& p);
    void update (const UiSnapshot& s, float amount, int viewLane, float followLo, float followHi);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    float scale = 1.0f;

private:
    juce::Rectangle<float> plotArea() const;
    float xForHz (double hz) const;
    float yForDb (double db) const;
    double bandsDb (double hz, bool atMax) const;
    double followDb (double hz) const;

    SynthTameProcessor& proc;
    UiSnapshot snap;
    float amount = 1.0f, loHz = 1500.0f, hiHz = 16000.0f;
    int lane = 0;
    juce::dsp::FFT fft { 11 };
    std::vector<float> fftData, window, smoothDb;
};

//==============================================================================
class BandList : public juce::Component
{
public:
    explicit BandList (SynthTameProcessor& p) : proc (p) {}
    void update (const UiSnapshot& s, float amount);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hoverRow = -1; hoverPart = 0; repaint(); }
    int viewLane() const { return snap.midSide ? lane : 0; }
    float scale = 1.0f;

private:
    float rowHeight() const;
    juce::Rectangle<float> listArea() const;
    juce::Rectangle<float> rowBounds (int r) const;
    juce::Rectangle<float> switchArea (juce::Rectangle<float> row) const;
    juce::Rectangle<float> listenArea (juce::Rectangle<float> row) const;
    juce::Rectangle<float> tabArea (int t) const;
    int partAt (juce::Point<float> p, int& row) const;

    SynthTameProcessor& proc;
    UiSnapshot snap;
    std::vector<int> rows;
    float amount = 1.0f;
    int lane = 0;
    int hoverRow = -1, hoverPart = 0;
};

//==============================================================================
// Follow range: one track, two round handles (low and high edge), log frequency scale.
class RangeSlider : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    explicit RangeSlider (SynthTameProcessor& p);
    ~RangeSlider() override { stopTimer(); }
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hover = -1; repaint(); }
    float scale = 1.0f;

private:
    void timerCallback() override { repaint(); }
    juce::Rectangle<float> track() const;
    float xFor (float hz) const;
    float hzFor (float x) const;
    int handleAt (juce::Point<float> p) const;

    SynthTameProcessor& proc;
    juce::RangedAudioParameter* lo;
    juce::RangedAudioParameter* hi;
    int drag = -1, hover = -1;
};

//==============================================================================
class SynthTameEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit SynthTameEditor (SynthTameProcessor&);
    ~SynthTameEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void saveProfile();
    void loadProfile();

    struct Knob
    {
        juce::Slider slider;
        juce::Label label;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> att;
    };

    SynthTameProcessor& proc;
    stui::LookAndFeel lnf;
    SpectrumDisplay spectrum;
    BandList bandList;
    RangeSlider range;
    Knob amount, depth, sens, output;
    juce::TextButton learnBtn { "LEARN" }, addBtn { "ADD SECTION" }, wholeBtn { "WHOLE SONG" }, clearBtn { "CLEAR" };
    juce::TextButton saveBtn { "SAVE PROFILE" }, loadBtn { "LOAD PROFILE" }, deltaBtn { "DELTA" };
    juce::TextButton followBtn { "FOLLOW" }, followListenBtn { "LISTEN" }, autoGainBtn { "AUTO GAIN" };
    juce::TextButton stereoBtn { "STEREO" }, msBtn { "MID / SIDE" };
    std::array<juce::TextButton, 3> speedBtns;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> deltaAtt, followAtt, followListenAtt, autoGainAtt;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::TooltipWindow tooltips { this, 600 };

    juce::Rectangle<int> learnStrip, controlPanel, followBox, modeBox;
    juce::String status;
    float scale = 1.0f;
    float pulse = 0.0f;
    bool sizeRestored = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SynthTameEditor)
};
