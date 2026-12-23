#include "PluginEditor.h"

namespace
{
    const juce::Colour bg (0xff0e0f12), vinyl (0xff17181c), accent (0xffff7a1a), text (0xffd8d8dc);
    const juce::Colour cueColours[] { juce::Colour (0xffff4d5e), juce::Colour (0xff3ddc84),
                                      juce::Colour (0xff4da3ff), juce::Colour (0xffffd23f) };
    constexpr double twoPi = juce::MathConstants<double>::twoPi;
}

VinylDeckEditor::VinylDeckEditor (VinylDeckProcessor& p) : AudioProcessorEditor (p), proc (p)
{
    setLookAndFeel (&look);
    for (auto* param : proc.getParameters())
    {
        auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (param);
        if (ranged == nullptr) continue;
        const auto id = ranged->getParameterID();
        auto c = std::make_unique<Control>();
        c->label.setText (ranged->getName (40), juce::dontSendNotification);
        c->label.setFont (juce::FontOptions (13.0f));

        if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (ranged))
        {
            auto box = std::make_unique<juce::ComboBox>();
            box->addItemList (choice->choices, 1);
            c->combo = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, id, *box);
            c->comp = std::move (box);
        }
        else if (dynamic_cast<juce::AudioParameterBool*> (ranged) != nullptr)
        {
            auto t = std::make_unique<juce::ToggleButton>();
            c->button = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, id, *t);
            c->comp = std::move (t);
        }
        else
        {
            auto s = std::make_unique<juce::Slider> (juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight);
            s->setTextBoxStyle (juce::Slider::TextBoxRight, false, 48, 20);
            s->setScrollWheelEnabled (false);
            c->slider = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, id, *s);
            s->setNumDecimalPlacesToDisplay (2);
            c->comp = std::move (s);
        }
        c->comp->setWantsKeyboardFocus (false); // keep Space and 1-4 for the deck
        addAndMakeVisible (c->label);
        addAndMakeVisible (*c->comp);
        controls.push_back (std::move (c));
    }

    for (int i = 0; i < VinylDeckProcessor::lCount; ++i)
    {
        learn[(size_t) i].setWantsKeyboardFocus (false);
        learn[(size_t) i].onClick = [this, i] { proc.startLearn ((VinylDeckProcessor::Learn) i); };
        addAndMakeVisible (learn[(size_t) i]);
    }

    loadButton.setWantsKeyboardFocus (false);
    loadButton.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Load sample", juce::File(), "*.wav;*.flac;*.mp3;*.aif;*.aiff;*.ogg");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& fc)
                              { if (fc.getResult().existsAsFile()) proc.loadFile (fc.getResult()); });
    };
    addAndMakeVisible (loadButton);

    for (int i = 0; i < autoscratch::kPads; ++i)
    {
        auto& pad = pads[(size_t) i];
        pad.setButtonText (juce::String (i + 1));
        pad.setWantsKeyboardFocus (false);
        pad.render = [this, i] { return renderChop (i); };
        pad.onClick = [this, i] { if (! pads[(size_t) i].started) proc.uiChop (i); };
        addAndMakeVisible (pad);
    }
    findButton.setWantsKeyboardFocus (false);
    findButton.onClick = [this] { findSamples(); };
    addAndMakeVisible (findButton);
    newScratch.setButtonText ("Drag: NEW scratch");
    newScratch.setWantsKeyboardFocus (false);
    newScratch.render = [this] { return renderScratch(); };
    addAndMakeVisible (newScratch);

    setWantsKeyboardFocus (true);
    setSize (900, 760);
    startTimerHz (60);
}

VinylDeckEditor::~VinylDeckEditor()
{
    proc.uiTouch (false);
    proc.uiFaderButton (false);
    setLookAndFeel (nullptr);
}

void VinylDeckEditor::resized()
{
    platter = { 20.0f, 20.0f, 420.0f, 420.0f };
    wave = { 20.0f, 460.0f, 860.0f, 120.0f };
    int y = 16;
    for (auto& c : controls)
    {
        c->label.setBounds (460, y, 170, 24);
        c->comp->setBounds (632, y, 250, 22);
        y += 25;
    }
    for (int i = 0; i < VinylDeckProcessor::lCount; ++i)
        learn[(size_t) i].setBounds (20 + i * 142, 596, 136, 28);
    loadButton.setBounds (740, 596, 140, 28);
    findButton.setBounds (20, 636, 200, 32);
    newScratch.setBounds (232, 636, 200, 32);
    for (int i = 0; i < autoscratch::kPads; ++i)
        pads[(size_t) i].setBounds (20 + (i % 8) * 108, 678 + (i / 8) * 38, 102, 34);
}

void VinylDeckEditor::timerCallback()
{
    static const char* names[] { "Platter", "Touch", "Crossfader", "Fader btn", "Cue 1 note" };
    const int learning = proc.learnTarget.load();
    for (int i = 0; i < VinylDeckProcessor::lCount; ++i)
        learn[(size_t) i].setButtonText (learning == i ? "Move control..." : juce::String ("Learn ") + names[i]);
    for (int i = 0; i < autoscratch::kPads; ++i)
        pads[(size_t) i].setEnabled (i < proc.numChops.load());
    repaint (platter.getSmallestIntegerContainer());
    repaint (wave.getSmallestIntegerContainer());
}

void VinylDeckEditor::paint (juce::Graphics& g)
{
    g.fillAll (bg);
    paintPlatter (g);
    paintWave (g);
}

void VinylDeckEditor::paintPlatter (juce::Graphics& g)
{
    const auto c = platter.getCentre();
    const float r = platter.getWidth() * 0.5f;
    const double pos = proc.uiPosition.load();
    const auto* s = proc.getSample();

    auto ring = [&] (float radius, juce::Colour col, float thickness)
    { g.setColour (col); g.drawEllipse (c.x - radius, c.y - radius, radius * 2, radius * 2, thickness); };

    g.setColour (vinyl);
    g.fillEllipse (platter);
    for (float k = r * 0.42f; k < r * 0.96f; k += 5.0f) ring (k, juce::Colour (0xff24262c), 1.0f);
    ring (r - 2.0f, juce::Colour (0xff3a3d45), 3.0f);

    // 0 rad = 12 o'clock, clockwise
    auto spoke = [&] (double seconds, float from, float to, juce::Colour col, float width)
    {
        const float a = (float) (seconds / VinylDeckProcessor::kSecondsPerRev * twoPi);
        g.setColour (col);
        g.drawLine ({ c.getPointOnCircumference (from, a), c.getPointOnCircumference (to, a) }, width);
    };

    g.setColour (accent.withAlpha (0.85f));
    g.fillEllipse (c.x - r * 0.36f, c.y - r * 0.36f, r * 0.72f, r * 0.72f);
    spoke (pos, 8.0f, r - 6.0f, juce::Colours::white, 6.0f); // the DJ sticker line

    // Cues as dots at their rotational angle (they pass 12 o'clock when due).
    for (int i = 0; i < VinylDeckProcessor::kCues; ++i)
        if (const double cue = proc.cues[(size_t) i].load(); cue >= 0.0)
        {
            const float a = (float) ((pos - cue) / VinylDeckProcessor::kSecondsPerRev * twoPi);
            const auto pt = c.getPointOnCircumference (r * (0.55f + 0.1f * (float) i), a);
            g.setColour (cueColours[i]);
            g.fillEllipse (pt.x - 7, pt.y - 7, 14, 14);
        }

    g.setColour (bg);
    g.fillEllipse (c.x - 5, c.y - 5, 10, 10);
    g.setColour (bg);
    g.setFont (juce::FontOptions (13.0f));
    g.drawText (s != nullptr ? s->name : "DROP A SAMPLE", juce::Rectangle<float> (r * 0.6f, 18).withCentre (c.translated (0, 30)),
                juce::Justification::centred, true);
    g.setColour (text);
    g.drawText (juce::String (proc.uiVelocity.load(), 2) + "x   fader " + (proc.uiGain.load() > 0.5f ? "OPEN" : "CUT"),
                platter.withTrimmedTop (platter.getHeight() - 14.0f).translated (0, 16), juce::Justification::centred);
}

void VinylDeckEditor::paintWave (juce::Graphics& g)
{
    g.setColour (vinyl);
    g.fillRoundedRectangle (wave, 6.0f);
    const auto* s = proc.getSample();
    const double pos = proc.uiPosition.load(), span = 3.0;

    if (s != nullptr)
    {
        g.setColour (accent);
        const int width = (int) wave.getWidth();
        const double perPixel = span / width * s->rate / Sample::kPeakSize;
        const double first = (pos - span * 0.5) * s->rate / Sample::kPeakSize;
        for (int x = 0; x < width; ++x)
        {
            const int a = (int) std::floor (first + x * perPixel);
            const int b = juce::jmax (a + 1, (int) std::floor (first + (x + 1) * perPixel));
            juce::Range<float> range;
            for (int k = juce::jmax (0, a); k < juce::jmin (b, (int) s->peaks.size()); ++k)
                range = range.getUnionWith (s->peaks[(size_t) k]);
            g.drawVerticalLine ((int) wave.getX() + x,
                                wave.getCentreY() - juce::jmin (1.0f, range.getEnd()) * 56.0f,
                                wave.getCentreY() - juce::jmax (-1.0f, range.getStart()) * 56.0f + 1.0f);
        }
        for (int i = 0; i < VinylDeckProcessor::kCues; ++i)
        {
            const double cue = proc.cues[(size_t) i].load();
            if (cue < 0.0 || std::abs (cue - pos) > span * 0.5) continue;
            const float x = wave.getCentreX() + (float) ((cue - pos) / span) * wave.getWidth();
            g.setColour (cueColours[i]);
            g.fillRect (x - 1.0f, wave.getY(), 2.0f, wave.getHeight());
            g.drawText (juce::String (i + 1), (int) x + 3, (int) wave.getY(), 14, 16, juce::Justification::left);
        }
        for (int i = 0; i < proc.numChops.load(); ++i)
        {
            const double t = proc.chopStart[(size_t) i].load();
            if (std::abs (t - pos) > span * 0.5) continue;
            const float x = wave.getCentreX() + (float) ((t - pos) / span) * wave.getWidth();
            g.setColour (text);
            g.drawVerticalLine ((int) x, wave.getY(), wave.getBottom());
            g.drawText (juce::String (i + 1), (int) x + 3, (int) wave.getBottom() - 16, 20, 16, juce::Justification::left);
        }
    }
    g.setColour (juce::Colours::white);
    g.fillRect (wave.getCentreX() - 1.0f, wave.getY(), 2.0f, wave.getHeight());
}

std::vector<autoscratch::Chop> VinylDeckEditor::chops() const
{
    std::vector<autoscratch::Chop> result;
    for (int i = 0; i < proc.numChops.load(); ++i)
        result.push_back ({ proc.chopStart[(size_t) i].load(), proc.chopEnd[(size_t) i].load() });
    return result;
}

void VinylDeckEditor::findSamples()
{
    const auto* s = proc.getSample();
    if (s == nullptr) return;
    if (foundIn != s->path) { foundIn = s->path; finds = 0; }
    const auto found = autoscratch::findChops (*s, finds++); // press again for another set
    proc.numChops = 0;
    for (size_t i = 0; i < found.size(); ++i)
    {
        proc.chopStart[i] = found[i].start;
        proc.chopEnd[i] = found[i].end;
    }
    proc.numChops = (int) found.size();
}

juce::File VinylDeckEditor::save (const juce::AudioBuffer<float>& audio, const juce::String& label, double rate)
{
    // Kept on disk permanently: the DAW project points at this file.
    const auto dir = juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("VinylDeck Scratches");
    if (! dir.createDirectory()) return {};
    const auto file = dir.getNonexistentChildFile (juce::File::createLegalFileName (label), ".wav");
    return autoscratch::writeWav (file, audio, rate) ? file : juce::File();
}

juce::File VinylDeckEditor::renderScratch()
{
    const auto* s = proc.getSample();
    if (s == nullptr) return {};
    if (proc.numChops.load() == 0) findSamples();
    const double bpm = proc.hostBpm.load();
    const auto audio = autoscratch::compose (*s, chops(), bpm, juce::Random::getSystemRandom().nextInt64());
    return save (audio, s->name + " scratch " + juce::String (juce::roundToInt (bpm)) + "bpm", s->rate);
}

juce::File VinylDeckEditor::renderChop (int pad)
{
    const auto* s = proc.getSample();
    const auto list = chops();
    if (s == nullptr || pad >= (int) list.size()) return {};
    return save (autoscratch::slice (*s, list[(size_t) pad]), s->name + " chop " + juce::String (pad + 1), s->rate);
}

//==============================================================================
double VinylDeckEditor::angleAt (juce::Point<float> p) const
{
    const auto d = p - platter.getCentre();
    return std::atan2 ((double) d.x, (double) -d.y);
}

void VinylDeckEditor::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    if (e.mods.isRightButtonDown())
    {
        rightDown = true;
        proc.uiFaderButton (true);
    }
    else if (e.position.getDistanceFrom (platter.getCentre()) <= platter.getWidth() * 0.5f)
    {
        dragging = true;
        lastAngle = angleAt (e.position);
        proc.uiTouch (true);
        e.source.enableUnboundedMouseMovement (true); // pointer lock
    }
}

void VinylDeckEditor::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging) return;
    const double angle = angleAt (e.position);
    const double delta = std::remainder (angle - lastAngle, twoPi);
    lastAngle = angle;
    if (e.position.getDistanceFrom (platter.getCentre()) > 16.0f) // unstable at the spindle
        proc.uiDrag (delta / twoPi * VinylDeckProcessor::kSecondsPerRev);
}

void VinylDeckEditor::mouseUp (const juce::MouseEvent& e)
{
    // With two buttons, release only what is no longer physically down.
    if (rightDown && (e.mods.isRightButtonDown() || ! dragging)) { rightDown = false; proc.uiFaderButton (false); }
    if (dragging && ! e.mods.isRightButtonDown())
    {
        dragging = false;
        proc.uiTouch (false);
        e.source.enableUnboundedMouseMovement (false);
    }
}

void VinylDeckEditor::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (e.position.getDistanceFrom (platter.getCentre()) > platter.getWidth() * 0.5f || w.isInertial)
        return; // the deck supplies its own inertia
    proc.uiWheel (w.isReversed ? -w.deltaY : w.deltaY);
}

bool VinylDeckEditor::keyPressed (const juce::KeyPress& key)
{
    const int code = key.getKeyCode();
    if (code == juce::KeyPress::spaceKey) return true; // handled in keyStateChanged
    if (code >= '1' && code <= '4')
    {
        proc.uiCue (code - '1', key.getModifiers().isShiftDown());
        return true;
    }
    return false;
}

bool VinylDeckEditor::keyStateChanged (bool)
{
    const bool down = juce::KeyPress::isKeyCurrentlyDown (juce::KeyPress::spaceKey);
    if (down == spaceDown) return false;
    spaceDown = down;
    proc.uiFaderButton (down);
    return true;
}

bool VinylDeckEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    return files.size() > 0 && juce::File (files[0]).hasFileExtension ("wav;flac;mp3;aif;aiff;ogg");
}

void VinylDeckEditor::filesDropped (const juce::StringArray& files, int, int)
{
    if (isInterestedInFileDrag (files)) proc.loadFile (juce::File (files[0]));
}
