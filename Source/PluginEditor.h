#pragma once
#include "AutoScratch.h"

/** Drag this into the playlist: renders a WAV, then starts an OS file drag. */
struct ScratchButton final : juce::TextButton
{
    std::function<juce::File()> render;
    bool started = false;

    void mouseDown (const juce::MouseEvent& e) override { started = false; TextButton::mouseDown (e); }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (started || e.getDistanceFromDragStart() < 6 || ! render) return;
        started = true;
        if (const auto file = render(); file.existsAsFile())
            juce::DragAndDropContainer::performExternalDragDropOfFiles ({ file.getFullPathName() }, false, this);
    }
};

class VinylDeckEditor final : public juce::AudioProcessorEditor,
                              public juce::FileDragAndDropTarget,
                              private juce::Timer
{
public:
    explicit VinylDeckEditor (VinylDeckProcessor&);
    ~VinylDeckEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed (const juce::KeyPress&) override;
    bool keyStateChanged (bool) override;
    void focusLost (FocusChangeType) override { spaceDown = false; proc.uiFaderButton (false); }
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;

private:
    void timerCallback() override;
    juce::File renderScratch();
    juce::File renderChop (int pad);
    juce::File save (const juce::AudioBuffer<float>&, const juce::String& label, double rate);
    std::vector<autoscratch::Chop> chops() const;
    void findSamples();
    void paintPlatter (juce::Graphics&);
    void paintWave (juce::Graphics&);
    double angleAt (juce::Point<float>) const;

    struct Control
    {
        juce::Label label;
        std::unique_ptr<juce::Component> comp;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> slider;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> button;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> combo;
    };

    VinylDeckProcessor& proc;
    juce::LookAndFeel_V4 look { juce::LookAndFeel_V4::getMidnightColourScheme() };
    std::vector<std::unique_ptr<Control>> controls;
    std::array<juce::TextButton, VinylDeckProcessor::lCount> learn;
    juce::TextButton loadButton { "Load sample..." };
    std::unique_ptr<juce::FileChooser> chooser;
    std::array<ScratchButton, autoscratch::kPads> pads;
    ScratchButton newScratch;
    juce::TextButton findButton { "Find Samples" };
    juce::int64 finds = 0;
    juce::String foundIn;
    juce::Rectangle<float> platter, wave;
    double lastAngle = 0;
    bool dragging = false, spaceDown = false, rightDown = false;
};
