#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Resample.h"

namespace
{
    /** Offline: windowed-sinc half-band filter and decimate by two. */
    juce::AudioBuffer<float> halve (const juce::AudioBuffer<float>& in)
    {
        constexpr int half = 31;
        float h[half + 1];
        double sum = 0;
        for (int k = 0; k <= half; ++k)
        {
            const double x = pi * 0.45 * k;
            const double sinc = k == 0 ? 1.0 : std::sin (x) / x;
            const double w = 0.42 + 0.5 * std::cos (pi * k / (half + 1))
                           + 0.08 * std::cos (2 * pi * k / (half + 1));
            h[k] = (float) (0.45 * sinc * w);
            sum += (k == 0 ? 1.0 : 2.0) * h[k];
        }
        for (auto& v : h) v = (float) (v / sum);

        const int n = in.getNumSamples(), m = (n + 1) / 2;
        juce::AudioBuffer<float> out (2, m);
        for (int ch = 0; ch < 2; ++ch)
        {
            const float* s = in.getReadPointer (ch);
            float* d = out.getWritePointer (ch);
            for (int i = 0; i < m; ++i)
            {
                const int c = i * 2;
                float acc = h[0] * s[c];
                for (int k = 1; k <= half; ++k)
                    acc += h[k] * ((c - k >= 0 ? s[c - k] : 0.0f) + (c + k < n ? s[c + k] : 0.0f));
                d[i] = acc;
            }
        }
        return out;
    }

    std::unique_ptr<Sample> decode (const juce::File& file)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (file));
        if (r == nullptr || r->sampleRate <= 0 || r->lengthInSamples < 4
            || (double) r->lengthInSamples > r->sampleRate * 900.0) // 15 min cap
            return {};

        auto s = std::make_unique<Sample>();
        s->rate = r->sampleRate;
        s->path = file.getFullPathName();
        s->name = file.getFileNameWithoutExtension();
        const int n = (int) r->lengthInSamples;
        s->level[0].setSize (2, n);
        if (! r->read (&s->level[0], 0, n, 0, true, true))
            return {};
        for (int l = 1; l < Sample::kLevels; ++l)
            s->level[(size_t) l] = halve (s->level[(size_t) l - 1]);
        for (int i = 0; i < n; i += Sample::kPeakSize)
            s->peaks.push_back (s->level[0].findMinMax (0, i, juce::jmin (Sample::kPeakSize, n - i)));
        return s;
    }
}

VinylDeckProcessor::VinylDeckProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "state", createLayout())
{
    auto p = [this] (const char* id) { return apvts.getRawParameterValue (id); };
    pMotor = p ("motor");   pSlip = p ("slip");       pLag = p ("lag");
    pHamster = p ("hamster"); pXfade = p ("xfader");  pMomentary = p ("momentary");
    pGate = p ("gate");     pWarmth = p ("warmth");   pCrackle = p ("crackle");
    pLoop = p ("loop");     pMidiMode = p ("midimode"); pDegTick = p ("degtick");
    pSmooth = p ("smooth"); pDeadzone = p ("deadzone"); pScroll = p ("scroll");
    pInertia = p ("inertia"); pGain = p ("gain");
    for (auto& c : cues) c = -1.0;
    for (int i = 0; i < kPads; ++i) chopStart[(size_t) i] = chopEnd[(size_t) i] = 0.0;
    for (auto& m : mapping) m = -1;
    mapping[lCue] = (1 << 12) | 36; // notes 36..39, channel 1
    startTimerHz (30);
}

VinylDeckProcessor::~VinylDeckProcessor()
{
    stopTimer();
    loader.removeAllJobs (true, 10000);
}

juce::AudioProcessorValueTreeState::ParameterLayout VinylDeckProcessor::createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout l;
    auto f = [&l] (const char* id, const char* name, float lo, float hi, float def)
    { l.add (std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name, NormalisableRange<float> (lo, hi), def)); };
    auto b = [&l] (const char* id, const char* name, bool def)
    { l.add (std::make_unique<AudioParameterBool> (ParameterID { id, 1 }, name, def)); };
    auto c = [&l] (const char* id, const char* name, StringArray items, int def)
    { l.add (std::make_unique<AudioParameterChoice> (ParameterID { id, 1 }, name, items, def)); };

    c ("motor", "Motor", { "33 1/3", "45", "Stop" }, 0);
    f ("slip", "Slipmat (butter - rubber)", 0.0f, 1.0f, 0.5f);
    f ("lag", "Cut-in (ms)", 0.1f, 5.0f, 1.0f);
    b ("hamster", "Hamster (reverse fader)", false);
    f ("xfader", "Crossfader", 0.0f, 1.0f, 1.0f);
    b ("momentary", "Hold to cut", true);
    b ("gate", "Auto-mute gate", false);
    f ("warmth", "Warmth", 0.0f, 1.0f, 0.25f);
    f ("crackle", "Crackle", 0.0f, 1.0f, 0.0f);
    b ("loop", "Loop", true);
    c ("midimode", "Knob type", { "Absolute", "Rel 2's comp", "Rel offset 64", "Rel sign bit" }, 0);
    f ("degtick", "Degrees per tick", 0.5f, 20.0f, 6.0f);
    f ("smooth", "Knob smoothing (ms)", 0.0f, 80.0f, 20.0f);
    b ("deadzone", "Knob jitter filter", true);
    f ("scroll", "Scroll sensitivity", 0.25f, 4.0f, 1.0f);
    f ("inertia", "Scroll inertia", 0.0f, 3.0f, 1.0f);
    f ("gain", "Output (dB)", -24.0f, 6.0f, 0.0f);
    return l;
}

void VinylDeckProcessor::prepareToPlay (double sampleRate, int)
{
    sr = sampleRate;
    xfLength = juce::jmax (1, (int) (0.003 * sr));
    xfLeft = 0;
    lpState = {};

    // Groove noise is indexed by record position, so it scratches with the record.
    crackleLoop.assign ((size_t) (kSecondsPerRev * sr), 0.0f);
    juce::Random rng (1200);
    for (auto& v : crackleLoop) v = (rng.nextFloat() - 0.5f) * 0.004f;
    for (int i = 0; i < 24; ++i)
    {
        const int at = rng.nextInt ((int) crackleLoop.size() - 64);
        const float amp = (rng.nextFloat() - 0.5f) * 0.25f;
        for (int k = 0; k < 64; ++k) crackleLoop[(size_t) (at + k)] += amp * std::exp (-k / 9.0f);
    }
}

bool VinylDeckProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

//==============================================================================
void VinylDeckProcessor::loadFile (const juce::File& file, bool keepCues)
{
    const int generation = ++loadGeneration;
    { const juce::ScopedLock sl (libraryLock); samplePath = file.getFullPathName(); }
    loader.addJob ([this, file, keepCues, generation]
    {
        auto s = decode (file);
        if (s != nullptr && generation == loadGeneration.load()) // newest request wins
            publish (std::move (s), keepCues);
    });
}

void VinylDeckProcessor::publish (std::unique_ptr<Sample> s, bool keepCues)
{
    const juce::ScopedLock sl (libraryLock);
    if (! keepCues)
    {
        for (auto& c : cues) c = -1.0;
        numChops = 0;
    }
    library.push_back (std::move (s));
    current.store (library.back().get());
}

void VinylDeckProcessor::timerCallback()
{
    if (const float x = xfadeToHost.exchange (-1.0f); x >= 0.0f)
    {
        xfadeForwarded = x;
        if (auto* p = apvts.getParameter ("xfader")) p->setValueNotifyingHost (x);
    }
    // Runs on the message thread, so the editor cannot be mid-paint on a freed sample.
    const juce::ScopedLock sl (libraryLock);
    const auto* keepA = current.load();
    const auto* keepB = inUse.load();
    library.erase (std::remove_if (library.begin(), library.end(),
                                   [&] (const auto& s) { return s.get() != keepA && s.get() != keepB; }),
                   library.end());
}

//==============================================================================
void VinylDeckProcessor::uiFaderButton (bool down)
{
    if (down) ++uiPresses;
    uiButton = down;
}

void VinylDeckProcessor::setButton (bool down)
{
    if (pMomentary->load() > 0.5f)   latched = down;
    else if (down)                   latched = ! latched;
}

void VinylDeckProcessor::jumpTo (double seconds)
{
    xfOldPos = pos;
    xfLeft = xfLength;
    handTarget += seconds - pos;
    smoothTarget += seconds - pos;
    pos = seconds;
}

void VinylDeckProcessor::handleUiEvents()
{
    const int presses = uiPresses.load();
    const bool down = uiButton.load();
    // A press and release inside one block still registers as one block of "down".
    if (presses != seenPresses)         { setButton (true);  seenPresses = presses; seenUiButton = true; }
    else if (down != seenUiButton)      { setButton (down);  seenUiButton = down; }

    const int set = cueBits.exchange (0), clear = cueClearBits.exchange (0);
    for (int i = 0; i < kCues; ++i)
    {
        if (clear & (1 << i))     cues[(size_t) i] = -1.0;
        else if (set & (1 << i))
        {
            const double c = cues[(size_t) i].load();
            if (c < 0.0) cues[(size_t) i] = juce::jmax (0.0, pos);
            else         jumpTo (c);
        }
    }

    if (const int i = chopRequest.exchange (-1); i >= 0 && i < numChops.load())
    {
        jumpTo (chopStart[(size_t) i].load());
        playingEnd = chopEnd[(size_t) i].load();
        vel = platterVel; wheelPending = 0; coast = 0;
    }

    if (const auto moved = dragMicros.exchange (0); moved != 0)
    {
        // Glide over the measured mouse-event interval so 60 Hz events don't ripple the pitch.
        dragPending += (double) moved * 1.0e-6;
        dragRate = dragPending / juce::jlimit (0.004 * sr, 0.020 * sr, (double) sinceDrag);
        sinceDrag = 0;
    }

    if (const int w = wheelMicros.exchange (0))
    {
        // One Windows wheel notch is roughly 0.5 units, about +/-4x speed at sensitivity 1.
        const double kick = w * 1.0e-6 * 8.0 * pScroll->load();
        const double effective = vel + wheelPending;
        // Reversing direction replaces momentum (baby scratch); same direction stacks (spin-back).
        wheelPending = (kick * effective < 0 ? -effective : wheelPending) + kick;
        coast = (int) (0.25 * pInertia->load() * sr);
    }
}

void VinylDeckProcessor::handleMidi (const juce::MidiMessage& m)
{
    const bool isNote = m.isNoteOnOrOff();
    if (! isNote && ! m.isController()) return;

    const int number = isNote ? m.getNoteNumber() : m.getControllerNumber();
    const int value  = isNote ? (m.isNoteOn() ? m.getVelocity() : 0) : m.getControllerValue();
    const int key = ((isNote ? 1 : 0) << 12) | ((m.getChannel() - 1) << 8) | number;

    const int learning = learnTarget.load();
    if (learning >= 0 && value > 0)
    {
        const bool valid = (learning == lPlatter || learning == lXfader) ? ! isNote
                         : (learning == lCue ? isNote : true);
        if (valid)
        {
            mapping[(size_t) learning] = key;
            learnTarget = -1;
            lastCC = -1;
            return;
        }
    }

    const int cueBase = mapping[lCue].load();
    if (isNote && cueBase >= 0 && (key & ~0xff) == (cueBase & ~0xff))
    {
        const int i = number - (cueBase & 0xff);
        if (i >= 0 && i < kCues)
        {
            if (value > 0) { cueBits |= (1 << i); handleUiEvents(); }
            return;
        }
    }

    if (key == mapping[lTouch].load())    { midiTouch = value > (isNote ? 0 : 63); return; }
    if (key == mapping[lFaderBtn].load()) { const bool d = value > (isNote ? 0 : 63);
                                            if (d != midiButton) { setButton (d); midiButton = d; } return; }
    if (key == mapping[lXfader].load())
    {
        xfadeOverride = value / 127.0f;
        xfadeToHost = xfadeOverride;
        return;
    }
    if (key != mapping[lPlatter].load())
    {
        if (isNote && value > 0 && number >= 48 && number < 48 + kPads) // chop pads
        {
            chopRequest = number - 48;
            handleUiEvents();
        }
        return;
    }

    int ticks = 0;
    switch ((int) pMidiMode->load())
    {
        case 0:  ticks = lastCC < 0 ? 0 : value - lastCC; lastCC = value; break;
        case 1:  ticks = value < 64 ? value : value - 128; break;
        case 2:  ticks = value - 64; break;
        default: ticks = value < 64 ? value : -(value - 64); break;
    }
    if (ticks == 0) return;

    // Jitter filter: swallow one isolated reverse tick (noisy absolute pots).
    const int dir = ticks > 0 ? 1 : -1;
    const bool jitter = pDeadzone->load() > 0.5f && (int) pMidiMode->load() == 0
                        && std::abs (ticks) == 1 && lastDir != 0 && dir != lastDir
                        && sinceTick < (int) (0.08 * sr);
    lastDir = dir;
    if (jitter) return;

    // Spread each step across the measured tick interval: no stairs, bounded lag.
    midiPending += ticks * (double) pDegTick->load() / 360.0 * kSecondsPerRev;
    const double glide = juce::jlimit (0.004 * sr, 0.045 * sr, (double) sinceTick);
    midiRate = midiPending / glide;
    sinceTick = 0;
    midiHold = (int) (0.12 * sr); // the hand stays on the record this long
}

//==============================================================================
void VinylDeckProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    buffer.clear();

    if (auto* head = getPlayHead())
        if (const auto info = head->getPosition())
            if (const auto bpm = info->getBpm())
                hostBpm = *bpm;

    const Sample* s = current.load();
    for (;;) // hazard pointer: announce, then confirm it is still current
    {
        inUse.store (s);
        const Sample* again = current.load();
        if (again == s) break;
        s = again;
    }

    if (s != lastSample) // new record: needle back to the start
    {
        pos = handTarget = smoothTarget = 0.0;
        xfLeft = 0;
        lastSample = s;
        playingEnd = -1.0;
    }
    handleUiEvents();

    int done = 0;
    for (const auto metadata : midi) // sample-accurate MIDI
    {
        const int at = juce::jlimit (done, buffer.getNumSamples(), metadata.samplePosition);
        render (buffer, done, at - done, s);
        done = at;
        if (metadata.numBytes <= 3) handleMidi (metadata.getMessage()); // skips SysEx (would allocate)
    }
    render (buffer, done, buffer.getNumSamples() - done, s);

    uiPosition = pos;
    uiVelocity = (float) vel;
}

void VinylDeckProcessor::render (juce::AudioBuffer<float>& buffer, int start, int num, const Sample* s)
{
    if (num <= 0) return;

    const double dt = 1.0 / sr;
    const int motor = (int) pMotor->load();
    const double motorTarget = motor == 0 ? 1.0 : (motor == 1 ? 1.35 : 0.0);
    const double motorAccel = motor == 2 ? 2.0 : 1.43;          // 0.7 s start, 0.5 s brake
    const double slip = pSlip->load();
    const double friction = 2.0 * std::pow (15.0, slip);        // butter 2 .. rubber 30
    const double knobSmooth = 1.0 - std::exp (-dt / juce::jmax (0.0005, pSmooth->load() * 0.001));
    const double wheelSmooth = 1.0 - std::exp (-dt / 0.006);
    const double w = 2.0 * pi * 35.0;                           // hand spring, ~9 ms tracking lag
    const bool loop = pLoop->load() > 0.5f;
    const double length = s != nullptr ? s->seconds() : 0.0;

    const float slider = pXfade->load();
    if (std::abs (slider - xfadeSeen) > 1.0e-5f) // moved by UI or automation, not by our mirror
    {
        xfadeSeen = slider;
        if (std::abs (slider - xfadeForwarded.load()) > 1.0e-4f) xfadeOverride = -1.0f;
    }
    const float raw = xfadeOverride >= 0.0f ? xfadeOverride : slider;
    const float x = pHamster->load() > 0.5f ? 1.0f - raw : raw;
    const double sliderGain = juce::jlimit (0.0, 1.0, x / 0.04); // sharp scratch curve
    const double faderTarget = latched ? 0.0 : sliderGain;
    const double faderInc = dt / (pLag->load() * 0.001);
    const bool gate = pGate->load() > 0.5f;

    const float warmth = pWarmth->load(), crackle = pCrackle->load();
    const float drive = 1.0f + 2.0f * warmth, makeup = 1.0f / std::tanh (drive);
    const float outGain = juce::Decibels::decibelsToGain (pGain->load());

    float* out[2] = { buffer.getWritePointer (0, start), buffer.getWritePointer (1, start) };
    float fg = 0.0f;

    for (int i = 0; i < num; ++i)
    {
        // ---- hand input ----------------------------------------------------
        const bool held = uiHeld.load (std::memory_order_relaxed) || midiTouch || midiHold > 0;
        if (held && ! wasHeld) handTarget = smoothTarget = pos;
        wasHeld = held;
        if (held || coast > 0) playingEnd = -1.0; // scratching frees the record from the chop
        if (midiHold > 0) --midiHold;
        if (sinceTick < (int) sr) ++sinceTick;

        if (sinceDrag < (int) sr) ++sinceDrag;
        double drag = 0.0;
        if (std::abs (dragPending) > 0.0)
        {
            drag = std::abs (dragRate) >= std::abs (dragPending) ? dragPending : dragRate;
            dragPending -= drag;
        }
        double knob = 0.0;
        if (std::abs (midiPending) > 0.0)
        {
            knob = std::abs (midiRate) >= std::abs (midiPending) ? midiPending : midiRate;
            midiPending -= knob;
        }

        // ---- platter (motor) ------------------------------------------------
        platterVel += juce::jlimit (-motorAccel * dt, motorAccel * dt, motorTarget - platterVel);

        // ---- record (on the slipmat) ----------------------------------------
        const double kick = wheelPending * wheelSmooth;
        wheelPending -= kick;
        vel += kick;

        if (held)
        {
            handTarget += drag + knob;
            smoothTarget += (handTarget - smoothTarget) * (midiHold > 0 ? knobSmooth : 1.0);
            vel += (w * w * (smoothTarget - pos) - 2.0 * w * vel) * dt;
            // A grippy mat drags the platter a little; the motor fights back.
            platterVel -= juce::jlimit (-2.0, 2.0, platterVel - vel) * slip * slip * 0.35 * dt;
        }
        else
        {
            const double diff = platterVel - vel;
            const double grip = coast > 0 ? 0.08 : 1.0;
            const double step = (friction + 3.0 * std::abs (diff)) * grip * dt;
            if (std::abs (diff) <= step) vel = platterVel;
            else                         vel += diff > 0 ? step : -step;
        }
        if (coast > 0) --coast;
        vel = juce::jlimit (-16.0, 16.0, vel);
        pos += vel * dt;

        // ---- fader and gate (raised-cosine ramps) ----------------------------
        faderPhase += juce::jlimit (-faderInc, faderInc, faderTarget - faderPhase);
        const double stopAt = juce::jmin (playingEnd, length - 0.004);
        const bool chopDone = playingEnd >= 0.0 && pos >= stopAt;
        const double open = (chopDone || (gate && std::abs (vel) < 0.02)) ? 0.0 : 1.0;
        if (chopDone && gatePhase <= 0.0) { pos = stopAt; vel = 0; } // park at the chop end
        gatePhase += juce::jlimit (-dt / 0.003, dt / 0.003, open - gatePhase);
        fg = (float) ((0.5 - 0.5 * std::cos (pi * faderPhase)) * (0.5 - 0.5 * std::cos (pi * gatePhase)));

        if (s == nullptr) continue;

        if (loop)
        {
            if (pos >= length || pos < 0.0)
            {
                const double wrap = std::floor (pos / length) * length;
                pos -= wrap; handTarget -= wrap; smoothTarget -= wrap;
            }
        }
        else if (pos < -0.5 || pos > length + 0.5)
        {
            const double c = juce::jlimit (-0.5, length + 0.5, pos);
            handTarget += c - pos; smoothTarget += c - pos; pos = c;
        }

        // ---- audio -----------------------------------------------------------
        const float speed = (float) std::abs (vel);
        // A stopped needle makes no signal; this also prevents a held DC offset.
        const float moving = juce::jmin (1.0f, speed / 0.06f);
        const float cutoff = 700.0f + 18300.0f * juce::jmin (1.0f, speed / 0.6f);
        const float lp = 1.0f - std::exp (-2.0f * (float) pi * juce::jmin (cutoff, (float) sr * 0.45f) / (float) sr);
        const double step = vel * s->rate / sr;

        float noise = 0.0f;
        if (crackle > 0.0f && ! crackleLoop.empty())
        {
            double ph = std::fmod (pos, kSecondsPerRev);
            if (ph < 0) ph += kSecondsPerRev;
            noise = crackleLoop[juce::jmin ((size_t) (ph * sr), crackleLoop.size() - 1)] * crackle;
        }

        const float fadeOld = xfLeft > 0 ? (float) xfLeft / (float) xfLength : 0.0f;
        for (int ch = 0; ch < 2; ++ch)
        {
            float v = readSample (*s, ch, pos, step, loop);
            if (fadeOld > 0.0f)
                v += fadeOld * (readSample (*s, ch, xfOldPos, step, loop) - v);

            if (warmth > 0.0f)
            {
                v += warmth * (std::tanh (v * drive) * makeup - v);
                lpState[(size_t) ch] += lp * (v - lpState[(size_t) ch]);
                v = lpState[(size_t) ch];
            }
            out[ch][i] = (v + noise) * moving * fg * outGain;
        }
        if (xfLeft > 0) { --xfLeft; xfOldPos += vel * dt; }
    }
    uiGain = fg;
}

//==============================================================================
void VinylDeckProcessor::getStateInformation (juce::MemoryBlock& data)
{
    auto state = apvts.copyState();
    { const juce::ScopedLock sl (libraryLock); state.setProperty ("file", samplePath, nullptr); }
    for (int i = 0; i < numChops.load(); ++i)
    {
        state.setProperty ("chopA" + juce::String (i), chopStart[(size_t) i].load(), nullptr);
        state.setProperty ("chopB" + juce::String (i), chopEnd[(size_t) i].load(), nullptr);
    }
    state.setProperty ("chops", numChops.load(), nullptr);
    for (int i = 0; i < kCues; ++i) state.setProperty ("cue" + juce::String (i), cues[(size_t) i].load(), nullptr);
    for (int i = 0; i < lCount; ++i) state.setProperty ("map" + juce::String (i), mapping[(size_t) i].load(), nullptr);
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, data);
}

void VinylDeckProcessor::setStateInformation (const void* data, int size)
{
    auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType())) return;
    auto state = juce::ValueTree::fromXml (*xml);
    apvts.replaceState (state);
    for (int i = 0; i < kCues; ++i) cues[(size_t) i] = (double) state.getProperty ("cue" + juce::String (i), -1.0);
    for (int i = 0; i < lCount; ++i)
        mapping[(size_t) i] = (int) state.getProperty ("map" + juce::String (i), mapping[(size_t) i].load());
    const int count = juce::jlimit (0, kPads, (int) state.getProperty ("chops", 0));
    for (int i = 0; i < count; ++i)
    {
        chopStart[(size_t) i] = (double) state.getProperty ("chopA" + juce::String (i), 0.0);
        chopEnd[(size_t) i]   = (double) state.getProperty ("chopB" + juce::String (i), 0.0);
    }
    numChops = count;
    const juce::File file (state.getProperty ("file").toString());
    if (file.existsAsFile()) loadFile (file, true);
}

juce::AudioProcessorEditor* VinylDeckProcessor::createEditor() { return new VinylDeckEditor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()       { return new VinylDeckProcessor(); }
