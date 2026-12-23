    {
        const auto src = juce::File::createTempFile (".wav");
        juce::AudioBuffer<float> v (2, 48000 * 4);
        v.clear();
        juce::Random rng (5);
        for (int hit = 0; hit < 8; ++hit)
            for (int i = 0; i < 16000; ++i)
            {
                const double t = i / 48000.0, hz = 110.0 * (1.0 + 0.25 * hit);
                double x = 0.0;
                for (int h = 1; h <= 8; ++h) x += std::sin (6.283185307 * hz * h * t) / h;
                if (hit % 2 == 1) x = 1.5 * (rng.nextDouble() - 0.5) + 0.4 * x;
                const float val = (float) (0.3 * x * juce::jmin (1.0, t * 500.0) * std::exp (-7.0 * t));
                for (int ch = 0; ch < 2; ++ch) v.setSample (ch, hit * 24000 + i, val);
            }
        autoscratch::writeWav (src, v, 48000);
        p.loadFile (src);
        for (int i = 0; i < 500 && (p.getSample() == nullptr || p.getSample()->path != src.getFullPathName()); ++i) juce::Thread::sleep (10);
        const auto found = autoscratch::findChops (*p.getSample(), 0);
        printf ("chops %d:", (int) found.size());
        for (auto& c : found) printf (" %.2f", c.start);
        puts ("");
        const auto dir = juce::File::getCurrentWorkingDirectory().getChildFile ("new");
        dir.deleteRecursively(); dir.createDirectory();
        for (int k = 1; k <= 3; ++k)
        {
            const auto a = autoscratch::compose (*p.getSample(), found, 90.0, 100 + k);
            autoscratch::writeWav (dir.getChildFile ("New scratch " + juce::String (k) + " 90bpm.wav"), a, 48000);
            printf ("scratch %d peak %.2f rms %.3f\n", k, a.getMagnitude (0, a.getNumSamples()), a.getRMSLevel (0, 0, a.getNumSamples()));
        }
        for (int i = 0; i < (int) found.size(); ++i) { p.chopStart[(size_t) i] = found[(size_t) i].start; p.chopEnd[(size_t) i] = found[(size_t) i].end; }
        p.numChops = (int) found.size();
        run (0.5); maxStep = 0; p.uiChop (2); run (1.0); report ("pad 3 stops at end");
        src.deleteFile();
    }
