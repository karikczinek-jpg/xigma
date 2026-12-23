# VinylDeck

## Build on Windows
1. Install Visual Studio 2022 Community with "Desktop development with C++", plus Git and CMake 3.22+.
2. Unzip to a short path (e.g. C:\dev\VinylDeck) and open "x64 Native Tools Command Prompt for VS 2022".
3. cd C:\dev\VinylDeck
4. cmake -S . -B build -G "Visual Studio 17 2022" -A x64      (downloads JUCE 8.0.4)
5. cmake --build build --config Release --target VinylDeck_VST3 --parallel
6. Copy the whole folder build\VinylDeck_artefacts\Release\VST3\VinylDeck.vst3
   to C:\Program Files\Common Files\VST3 (needs admin).
7. FL Studio: Options > Manage plugins > Find installed plugins, then add VinylDeck as a generator.

## Build on macOS
    cmake -S . -B build -G Xcode -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"
    cmake --build build --config Release --target VinylDeck_VST3
Copy the .vst3 to ~/Library/Audio/Plug-Ins/VST3.

## Controls
- Drag platter: scratch. Wheel over platter: flick / spin-back.
- Space or right-click: fader button. 1-4: set / jump cue. Shift+1-4: clear.
- Learn buttons: click, then move the knob / hit the pad. "Learn Cue 1 note" uses 4 consecutive notes
  (default: MIDI notes 36-39, channel 1).
- "Touch" (optional): a note or CC from a touch-sensitive jog wheel.

## Find Samples and new scratches
- "Find Samples" puts up to 16 chops on the pads. Press again for a different set.
- Click a pad to play it (motor on 33 or 45), or drag it into the playlist. MIDI notes 48-63 play pads 1-16.
- "Drag: NEW scratch" composes a new one-bar scratch from your chops at project tempo, different every time.
- Files are kept in Music/VinylDeck Scratches; don't delete ones your projects use.

## FL Studio notes
- In the plugin wrapper settings, give VinylDeck the same input port number as your controller
  so knobs and pads reach it.
- FL may take Space for its own transport. Check the wrapper's keyboard options, or use right-click / a pad.
- A pot with end stops (Absolute mode) covers about 2 turns of record at 6 degrees per tick.

## Tuning by feel (PluginProcessor.cpp, render())
- w = 2*pi*35      hand stiffness: higher = tighter, more jitter
- motorAccel       start / brake time
- friction         slipmat range

## Test
    cmake -S . -B build -DVINYLDECK_TESTS=ON
    cmake --build build --config Release --target dsp_test

JUCE has its own licence terms; check them before distributing.
