// Builds without JUCE: g++ -std=c++17 -O2 -I Source tests/test_pitch_tracker.cpp
#include "PitchTracker.h"
#include <cstdio>
#include <cstdlib>
#include <random>

static int failures = 0;
#define CHECK(cond, ...) do { if (! (cond)) { std::printf ("FAIL: " __VA_ARGS__); std::printf ("\n"); ++failures; } } while (0)

// Renders a melody as a sawtooth-ish tone with a few harmonics, so it is harder than a pure sine.
static std::vector<float> render (const std::vector<int>& melody, double noteSec, double gapSec, double sr)
{
    std::vector<float> out;
    for (int note : melody)
    {
        const double hz = a2m::midiToHz (note);
        const int n = (int) (noteSec * sr);
        for (int i = 0; i < n; ++i)
        {
            const double t = i / sr;
            double s = 0.0;
            for (int h = 1; h <= 5; ++h) s += std::sin (2.0 * a2m::pi * hz * h * t) / h;
            const double env = std::min (1.0, std::min (i, n - i) / (0.005 * sr));
            out.push_back ((float) (0.3 * s * env));
        }
        out.insert (out.end(), (size_t) (gapSec * sr), 0.0f);
    }
    return out;
}

static void testMelody (double sr)
{
    const std::vector<int> melody { 48, 52, 55, 60, 64, 67, 72, 69, 65, 62 };
    auto audio = render (melody, 0.30, 0.05, sr);
    const float* ch[] = { audio.data() };

    a2m::PitchTracker tracker;
    auto notes = tracker.analyse (ch, 1, (int64_t) audio.size(), sr, a2m::Settings{});

    CHECK (notes.size() == melody.size(), "%g Hz: expected %zu notes, got %zu", sr, melody.size(), notes.size());
    for (size_t i = 0; i < std::min (notes.size(), melody.size()); ++i)
    {
        CHECK (notes[i].midiNote == melody[i], "%g Hz: note %zu is %d, expected %d", sr, i, notes[i].midiNote, melody[i]);
        const double expectedStart = i * 0.35;
        CHECK (std::abs (notes[i].startSec - expectedStart) < 0.04,
               "%g Hz: note %zu starts at %.3f s, expected %.3f s", sr, i, notes[i].startSec, expectedStart);
        CHECK (std::abs (notes[i].lengthSec - 0.30) < 0.06,
               "%g Hz: note %zu lasts %.3f s, expected 0.30 s", sr, i, notes[i].lengthSec);
    }
}

static void testSilenceAndNoise()
{
    const double sr = 44100.0;
    std::vector<float> silence ((size_t) sr, 0.0f);
    const float* ch[] = { silence.data() };
    a2m::PitchTracker tracker;
    CHECK (tracker.analyse (ch, 1, (int64_t) silence.size(), sr, a2m::Settings{}).empty(), "silence produced notes");

    std::mt19937 rng (1);
    std::normal_distribution<float> dist (0.0f, 0.2f);
    std::vector<float> noise ((size_t) sr);
    for (auto& v : noise) v = dist (rng);
    const float* nch[] = { noise.data() };
    auto notes = tracker.analyse (nch, 1, (int64_t) noise.size(), sr, a2m::Settings{});
    CHECK (notes.size() <= 1, "white noise produced %zu notes", notes.size());
}

static void testStereoAndRange()
{
    const double sr = 44100.0;
    auto left = render ({ 57 }, 0.5, 0.0, sr);
    std::vector<float> right = left;
    const float* ch[] = { left.data(), right.data() };

    a2m::Settings s;
    a2m::PitchTracker tracker;
    auto notes = tracker.analyse (ch, 2, (int64_t) left.size(), sr, s);
    CHECK (notes.size() == 1 && notes[0].midiNote == 57, "stereo A3 not found");

    s.lowestNote = 60;   // A3 is now below the allowed range
    notes = tracker.analyse (ch, 2, (int64_t) left.size(), sr, s);
    for (auto& n : notes)
        CHECK (n.midiNote >= 60, "note %d is below the lowest allowed note", n.midiNote);
}

int main()
{
    testMelody (44100.0);
    testMelody (48000.0);
    testMelody (96000.0);
    testSilenceAndNoise();
    testStereoAndRange();
    if (failures == 0) std::printf ("All pitch tracker tests passed\n");
    return failures == 0 ? 0 : 1;
}
