# Audio To MIDI

[![Build plugin](https://github.com/Pranveer-Singh/audio-to-midi/actions/workflows/build.yml/badge.svg)](https://github.com/Pranveer-Singh/audio-to-midi/actions/workflows/build.yml)

A VST3 plugin for Windows that turns a recording into MIDI. Load an MP3, WAV, FLAC, AIFF or Ogg file, and it finds the melody and draws it as a piano roll. Drag the MIDI straight into FL Studio's playlist or channel rack, or save it as a .mid file.

It is written in C++ with the JUCE framework.

## How to use it

1. Put Audio To MIDI on any mixer track in FL Studio. It passes audio through untouched.
2. Drop an audio file onto the plugin window, or press **Load audio**.
3. When the notes appear, drag from the strip under the piano roll into FL Studio, or press **Save MIDI**.
4. If the result looks wrong, change the controls and press **Analyse again**.

The MIDI file uses the project tempo, so the notes line up with the playlist grid. Without a host tempo it uses 120 BPM. There is also a standalone app in the build, which works the same way outside FL Studio.

## Controls

| Control | What it does |
| --- | --- |
| Lowest note, Highest note | The range of notes to look for. A narrow range gives cleaner results. |
| Gate | Anything quieter than this is treated as silence. |
| Shortest note | Notes shorter than this are dropped, which removes blips. |
| Strictness | How clearly pitched a sound must be before it counts as a note. |

## How it works

The audio is mixed to mono and resampled to about 11 kHz. Every 10 ms the YIN pitch detector looks for the repeating period of the waveform, which gives a pitch and a confidence. Quiet or unclear frames are skipped. The pitches are rounded to the nearest note, smoothed with a median filter, then joined into notes. When the level dips and comes back up on the same pitch, that starts a new note, so a note played several times in a row stays separate. Loudness becomes note velocity.

The tracker is in Source/PitchTracker.h and does not depend on JUCE, so it has its own tests in tests/test_pitch_tracker.cpp. GitHub Actions runs the tests on Linux and then builds the Windows plugin.

## Install

Open the latest successful run under the Actions tab and download AudioToMidi-VST3-Windows. Unzip it and copy the Audio To MIDI.vst3 folder into C:\Program Files\Common Files\VST3. In FL Studio, open Options, then Manage plugins, then Find installed plugins.

## Known limits

It follows one note at a time, so it works best on a solo melody, a vocal, a bass line or a lead sound. On a full mix it follows whatever is loudest and the result is messy. It does not detect pitch bends or chords yet, and files longer than 20 minutes are refused.

## Building

You need CMake 3.22 or newer and Visual Studio 2022. JUCE is downloaded during configuration.

```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

To run only the tests, which need no JUCE:

```
cmake -B build-tests -DA2M_TESTS_ONLY=ON
cmake --build build-tests
ctest --test-dir build-tests
```
