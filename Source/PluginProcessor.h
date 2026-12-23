#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include <array>
#include <atomic>

/** Decoded audio plus band-limited octave copies. Immutable once published. */
struct Sample
{
    static constexpr int kLevels = 5;      // 1x .. 16x playback without heavy aliasing
    static constexpr int kPeakSize = 128;

    std::array<juce::AudioBuffer<float>, kLevels> level; // always stereo
    std::vector<juce::Range<float>> peaks;
    double rate = 44100.0;
    juce::String path, name;

    int length() const     { return level[0].getNumSamples(); }
    double seconds() const { return length() / rate; }
};

class VinylDeckProcessor final : public juce::AudioProcessor, private juce::Timer
{
public:
    static constexpr int kCues = 4;
    static constexpr double kSecondsPerRev = 1.8;        // one turn at 33 1/3
    enum Learn { lPlatter, lTouch, lXfader, lFaderBtn, lCue, lCount };

    VinylDeckProcessor();
    ~VinylDeckProcessor() override;

    void prepareToPlay (double, int) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override              { return true; }
    const juce::String getName() const override  { return "VinylDeck"; }
    bool acceptsMidi() const override            { return true; }
    bool producesMidi() const override           { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override                { return 1; }
    int getCurrentProgram() override             { return 0; }
    void setCurrentProgram (int) override        {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // ---- message-thread API -------------------------------------------------
    void loadFile (const juce::File&, bool keepCues = false);
    const Sample* getSample() const { return current.load(); } // message thread only

    // ---- lock-free UI -> audio ----------------------------------------------
    void uiTouch (bool down)          { uiHeld = down; }
    void uiDrag (double seconds)      { dragMicros += (juce::int64) (seconds * 1.0e6); }
    void uiWheel (float delta)        { wheelMicros += (int) (delta * 1.0e6f); }
    void uiFaderButton (bool down);
    void uiCue (int i, bool clear)    { (clear ? cueClearBits : cueBits) |= (1 << i); }
    void startLearn (Learn l)         { learnTarget = (int) l; }
    void uiChop (int i)               { chopRequest = i; }

    static constexpr int kPads = 16;
    std::array<std::atomic<double>, kPads> chopStart, chopEnd;
    std::atomic<int> numChops { 0 };

    // ---- audio -> UI ---------------------------------------------------------
    std::atomic<double> uiPosition { 0.0 };
    std::atomic<float>  uiVelocity { 0.0f }, uiGain { 1.0f };
    std::atomic<double> hostBpm { 90.0 };
    std::array<std::atomic<double>, kCues> cues;
    std::atomic<int>    learnTarget { -1 };

    juce::AudioProcessorValueTreeState apvts;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    void timerCallback() override;   // frees retired samples, never on audio thread
    void publish (std::unique_ptr<Sample>, bool keepCues);
    void handleMidi (const juce::MidiMessage&);
    void handleUiEvents();
    void render (juce::AudioBuffer<float>&, int start, int num, const Sample*);
    void jumpTo (double seconds);
    void setButton (bool down);

    // Sample ownership: libraryLock is never taken by the audio thread.
    juce::CriticalSection libraryLock;
    std::vector<std::unique_ptr<Sample>> library;
    juce::String samplePath;
    std::atomic<const Sample*> current { nullptr }, inUse { nullptr }; // hazard pointer
    juce::ThreadPool loader { 1 };
    std::atomic<int> loadGeneration { 0 };

    // UI mailboxes
    std::atomic<bool> uiHeld { false }, uiButton { false };
    std::atomic<int>  uiPresses { 0 }, wheelMicros { 0 }, cueBits { 0 }, cueClearBits { 0 };
    std::atomic<juce::int64> dragMicros { 0 };
    std::array<std::atomic<int>, lCount> mapping; // -1 = unmapped, else (note<<12 | ch<<8 | number)

    // MIDI crossfader: heard at once on the audio thread, mirrored to the parameter later.
    std::atomic<float> xfadeToHost { -1.0f }, xfadeForwarded { -1.0f };
    float xfadeOverride = -1.0f, xfadeSeen = 1.0f;
    const Sample* lastSample = nullptr;               // identity check only
    std::atomic<int> chopRequest { -1 };
    double playingEnd = -1.0;                         // pad playback stops here

    // Cached parameter pointers
    std::atomic<float> *pMotor, *pSlip, *pLag, *pHamster, *pXfade, *pMomentary, *pGate,
        *pWarmth, *pCrackle, *pLoop, *pMidiMode, *pDegTick, *pSmooth, *pDeadzone,
        *pScroll, *pInertia, *pGain;

    // ---- audio-thread state --------------------------------------------------
    double sr = 44100.0;
    double pos = 0, vel = 0, platterVel = 0;          // seconds, x normal speed
    double handTarget = 0, smoothTarget = 0;
    bool   wasHeld = false, midiTouch = false;
    double dragPending = 0, midiPending = 0, midiRate = 0, wheelPending = 0;
    int    midiHold = 0, sinceTick = 0, sinceDrag = 0, coast = 0;
    double dragRate = 0;
    int    lastCC = -1, lastDir = 0;
    double xfOldPos = 0; int xfLeft = 0, xfLength = 1; // click-free jumps
    bool   midiButton = false, latched = false;
    int    seenPresses = 0; bool seenUiButton = false;
    double faderPhase = 1.0, gatePhase = 0.0;
    std::array<float, 2> lpState {};
    std::vector<float> crackleLoop;                    // one revolution of groove noise

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VinylDeckProcessor)
};
