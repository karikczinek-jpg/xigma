// Headless smoke test: loads a sine, then drives motor, fader, wheel and drag.
#include "../Source/AutoScratch.h"
#include <cstdio>

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    const auto file = juce::File::createTempFile (".wav");
    {
        juce::AudioBuffer<float> sine (2, 48000 * 4);
        for (int i = 0; i < sine.getNumSamples(); ++i)
            for (int ch = 0; ch < 2; ++ch)
                sine.setSample (ch, i, 0.5f * std::sin (i * 2.0f * 3.14159265f * 220.0f / 48000.0f));
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (new juce::FileOutputStream (file), 48000, 2, 24, {}, 0));
        w->writeFromAudioSampleBuffer (sine, 0, sine.getNumSamples());
    }
    VinylDeckProcessor p;
    p.prepareToPlay (48000, 128);
    p.loadFile (file);
    for (int i = 0; i < 500 && p.getSample() == nullptr; ++i) juce::Thread::sleep (10);
    if (p.getSample() == nullptr) { puts ("load failed"); return 1; }

    juce::AudioBuffer<float> b (2, 128);
    juce::MidiBuffer midi;
    float last = 0, maxStep = 0;
    bool finite = true;
    auto run = [&] (double seconds)
    {
        for (int n = (int) (seconds * 48000 / 128); n > 0; --n)
        {
            p.processBlock (b, midi);
            midi.clear();
            for (int i = 0; i < 128; ++i)
            {
                const float v = b.getSample (0, i);
                finite = finite && std::isfinite (v);
                maxStep = std::max (maxStep, std::abs (v - last));
                last = v;
            }
        }
    };
    auto report = [&] (const char* what)
    {
        printf ("%-22s vel %6.2f  pos %6.3f  maxStep %.4f\n", what, p.uiVelocity.load(), p.uiPosition.load(), maxStep);
        maxStep = 0;
    };
    run (1.0);  report ("spin up");
    for (int i = 0; i < 10; ++i) { p.uiFaderButton (true); run (0.03); p.uiFaderButton (false); run (0.03); }
    report ("transforms");
    p.uiWheel (-0.5f); run (0.05); report ("wheel back");
    run (1.5);  report ("recovered");
    p.uiTouch (true); run (0.2); report ("hand hold");
    for (int i = 0; i < 30; ++i) { p.uiDrag (0.01); run (1.0 / 60); }
    report ("drag 0.6x");
    p.uiTouch (false); run (0.5); report ("release");
    p.uiCue (0, false); run (0.5); p.uiCue (0, false); run (0.2); report ("cue jump");
    file.deleteFile();
    #include "dsp_demo.inc"
    printf ("finite: %s\n", finite ? "yes" : "NO");
    return finite ? 0 : 1;
}
