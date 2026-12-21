#pragma once

#include <array>
#include <functional>
#include <memory>
#include <vector>

#include <juce_gui_extra/juce_gui_extra.h>

#include "PluginProcessor.h"

namespace defbui
{
    inline const juce::Colour bg     { 0xff0d1016 };
    inline const juce::Colour panel  { 0xff141922 };
    inline const juce::Colour panelHi{ 0xff1b222d };
    inline const juce::Colour stroke { 0xff28313f };
    inline const juce::Colour text   { 0xffe8eef7 };
    inline const juce::Colour muted  { 0xff7c8798 };
    inline const juce::Colour accent { 0xff36d3bd };
    inline const juce::Colour warn   { 0xffffa04a };

    inline juce::Font font (float height, bool bold = false)
    {
        juce::Font f { juce::FontOptions (height) };
        return bold ? f.boldened() : f;
    }
}

//==============================================================================
class DeFeedbackLookAndFeel : public juce::LookAndFeel_V4
{
public:
    DeFeedbackLookAndFeel();

    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height,
                           float sliderPosProportional, float rotaryStartAngle,
                           float rotaryEndAngle, juce::Slider&) override;

    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour,
                               bool shouldDrawButtonAsHighlighted,
                               bool shouldDrawButtonAsDown) override;

    void drawButtonText (juce::Graphics&, juce::TextButton&,
                         bool shouldDrawButtonAsHighlighted,
                         bool shouldDrawButtonAsDown) override;
};

//==============================================================================
class SpectrumDisplay : public juce::Component,
                        public juce::SettableTooltipClient
{
public:
    explicit SpectrumDisplay (DeFeedbackAudioProcessor&);

    void paint (juce::Graphics&) override;
    void refresh();

    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    static float xForFreq (float freq, juce::Rectangle<float> area);
    static float yForDb (float db, juce::Rectangle<float> area);

private:
    juce::Rectangle<float> plotArea() const;
    float freqForX (float x, juce::Rectangle<float> area) const;
    int findNotchAt (juce::Point<float> position) const;
    void syncNotches();

    DeFeedbackAudioProcessor& processor;

    std::array<float, defb::Engine::kDisplayBins> smoothed {};
    std::array<float, defb::Engine::kDisplayBins> floorCurve {};
    defb::NotchInfo notches[defb::Engine::kMaxNotches] {};
    int numNotches = 0;
    uint32_t selectedId = 0;
    uint32_t dragId = 0;
    float dragStartDepth = 18.0f;
    float dragStartY = 0.0f;
    bool primed = false;
};

class ManagerPanel;

//==============================================================================
class DeFeedbackAudioProcessorEditor : public juce::AudioProcessorEditor,
                                       private juce::Timer
{
public:
    explicit DeFeedbackAudioProcessorEditor (DeFeedbackAudioProcessor&);
    ~DeFeedbackAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    struct Knob
    {
        juce::Slider slider;
        juce::Label label;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    };

    void timerCallback() override;
    void addKnob (const juce::String& paramID, const juce::String& name,
                  std::function<juce::String (double)> format);
    void updateModeButtons();
    void updateStatus();
    void updateLockButton();
    void setManagerVisible (bool visible);

    DeFeedbackAudioProcessor& processor;

    DeFeedbackLookAndFeel lookAndFeel;
    SpectrumDisplay spectrum;

    std::vector<std::unique_ptr<Knob>> knobs;
    juce::TextButton modeButtons[5];
    juce::TextButton guardButton { "MUSIC GUARD" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> guardAttachment;
    juce::TextButton aiButton { "AI" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> aiAttachment;
    juce::TextButton autoQButton { "AUTO Q" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> autoQAttachment;
    juce::TextButton lockButton { "LOCK" };
    juce::TextButton clearButton { "CLEAR" };
    juce::TextButton managerButton { "MANAGER" };
    juce::ComboBox noiseModeBox;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> noiseModeAttachment;
    juce::Label statusLabel;
    std::unique_ptr<ManagerPanel> manager;
    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DeFeedbackAudioProcessorEditor)
};
