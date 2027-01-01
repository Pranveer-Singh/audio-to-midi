#pragma once
// Monophonic audio-to-note tracker. No JUCE dependency, so it can be unit tested on its own.
//
// Steps:
//   1. Mix to mono and decimate to roughly 11 kHz (a low-pass FIR keeps it clean).
//   2. Run the YIN pitch detector on overlapping frames.
//   3. Turn the frame-by-frame pitch into notes: median filter, then join runs of the
//      same MIDI note and drop anything shorter than the minimum length.

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <vector>

namespace a2m
{

struct Note
{
    double startSec  = 0.0;
    double lengthSec = 0.0;
    int    midiNote  = 60;
    int    velocity  = 100;
};

struct Settings
{
    int    lowestNote   = 36;     // C2
    int    highestNote  = 84;     // C6
    float  gateDb       = -45.0f; // frames quieter than this are treated as silence
    float  minNoteMs    = 60.0f;  // shorter notes are dropped
    float  yinThreshold = 0.15f;  // lower = stricter about what counts as pitched
    float  reattackDb   = 6.0f;   // a rise this big after a dip starts a new note (0 = off)
};

constexpr double pi = 3.14159265358979323846;

inline double midiToHz (double note)   { return 440.0 * std::pow (2.0, (note - 69.0) / 12.0); }
inline double hzToMidi (double hz)     { return 69.0 + 12.0 * std::log2 (hz / 440.0); }

class PitchTracker
{
public:
    // progress is called with 0..1. Return false from shouldContinue to cancel.
    using Progress = std::function<void (float)>;
    using KeepGoing = std::function<bool()>;

    // channels: one pointer per channel, each holding numSamples samples.
    std::vector<Note> analyse (const float* const* channels, int numChannels, int64_t numSamples,
                               double sampleRate, const Settings& s,
                               Progress progress = {}, KeepGoing keepGoing = {})
    {
        std::vector<Note> notes;
        if (numChannels <= 0 || numSamples <= 0 || sampleRate <= 0.0)
            return notes;

        // ---- 1. mono + decimate --------------------------------------------------------
        const int factor = std::max (1, (int) std::lround (sampleRate / 11025.0));
        const double sr = sampleRate / factor;
        std::vector<float> mono = downmixAndDecimate (channels, numChannels, numSamples, factor);

        // ---- 2. YIN on frames ----------------------------------------------------------
        const double fLow  = midiToHz (s.lowestNote - 0.5);
        const double fHigh = midiToHz (s.highestNote + 0.5);
        const int tauMin = std::max (2, (int) std::floor (sr / fHigh));
        const int tauMax = std::max (tauMin + 2, (int) std::ceil (sr / fLow));
        const int window = std::max (256, 2 * tauMax);
        const int hop = std::max (1, (int) std::lround (sr * 0.010));   // 10 ms
        hopSec = hop / sr;

        const int64_t frameSpan = window + tauMax;
        const int64_t numFrames = mono.size() > (size_t) frameSpan
                                    ? (int64_t) ((mono.size() - frameSpan) / hop) + 1 : 0;

        std::vector<float> framePitch ((size_t) numFrames, -1.0f);   // MIDI note (fractional) or -1
        std::vector<float> frameDb ((size_t) numFrames, -120.0f);
        std::vector<float> diff ((size_t) tauMax + 1);
        const float gateLin = std::pow (10.0f, s.gateDb / 20.0f);

        for (int64_t f = 0; f < numFrames; ++f)
        {
            if ((f & 255) == 0)
            {
                if (keepGoing && ! keepGoing()) return {};
                if (progress) progress ((float) f / (float) std::max<int64_t> (1, numFrames));
            }

            const float* x = mono.data() + f * hop;
            double energy = 0.0;
            for (int j = 0; j < window; ++j) energy += (double) x[j] * x[j];
            const float rms = (float) std::sqrt (energy / window);
            frameDb[(size_t) f] = 20.0f * std::log10 (std::max (rms, 1.0e-6f));
            if (rms < gateLin)
                continue;

            const float hz = yin (x, window, tauMin, tauMax, sr, s.yinThreshold, diff);
            if (hz > 0.0f)
                framePitch[(size_t) f] = (float) hzToMidi (hz);
        }

        // ---- 3. frames -> notes --------------------------------------------------------
        std::vector<int> rounded ((size_t) numFrames, -1);
        for (size_t i = 0; i < rounded.size(); ++i)
            if (framePitch[i] > 0.0f)
            {
                const int n = (int) std::lround (framePitch[i]);
                if (n >= s.lowestNote && n <= s.highestNote)
                    rounded[i] = n;
            }

        std::vector<int> smooth = medianFilter (rounded, 5);
        const int minFrames = std::max (1, (int) std::lround (s.minNoteMs / 1000.0 / hopSec));

        // Runs of the same note, split again where the level dips and comes back up, so a
        // note played several times in a row becomes several notes instead of one long one.
        struct Segment { size_t start, len; int note; bool reattack; };
        std::vector<Segment> segments;

        size_t i = 0;
        while (i < smooth.size())
        {
            if (smooth[i] < 0) { ++i; continue; }
            size_t j = i;
            while (j < smooth.size() && smooth[j] == smooth[i]) ++j;

            size_t segStart = i;
            bool reattack = false;
            if (s.reattackDb > 0.0f)
            {
                // peak: loudest frame of the current note so far. low: quietest frame since then.
                float peak = frameDb[i], low = frameDb[i];
                size_t lowIdx = i;
                for (size_t k = i + 1; k < j; ++k)
                {
                    const float db = frameDb[k];
                    if (peak - low >= s.reattackDb && db - low >= s.reattackDb
                        && (int) (lowIdx - segStart) >= minFrames)
                    {
                        segments.push_back ({ segStart, lowIdx - segStart, smooth[i], reattack });
                        segStart = lowIdx;
                        reattack = true;
                        peak = low = db;
                        lowIdx = k;
                    }
                    else if (db > peak) { peak = low = db; lowIdx = k; }
                    else if (db < low)  { low = db; lowIdx = k; }
                }
            }
            segments.push_back ({ segStart, j - segStart, smooth[i], reattack });
            i = j;
        }

        for (const auto& seg : segments)
        {
            if ((int) seg.len < minFrames)
                continue;

            double dbSum = 0.0;
            for (size_t k = seg.start; k < seg.start + seg.len; ++k) dbSum += frameDb[k];

            Note n;
            // The frame's analysis window is centred window/2 samples in.
            n.startSec  = seg.start * hopSec + 0.5 * window / sr;
            n.lengthSec = seg.len * hopSec;
            n.midiNote  = seg.note;
            n.velocity  = dbToVelocity ((float) (dbSum / (double) seg.len), s.gateDb);

            // Join with the previous note if it is the same pitch and only a tiny gap apart,
            // unless this one is a deliberate re-attack.
            if (! seg.reattack && ! notes.empty() && notes.back().midiNote == n.midiNote
                && n.startSec - (notes.back().startSec + notes.back().lengthSec) < 2.0 * hopSec)
                notes.back().lengthSec = n.startSec + n.lengthSec - notes.back().startSec;
            else
                notes.push_back (n);
        }

        if (progress) progress (1.0f);
        return notes;
    }

    double lastHopSeconds() const { return hopSec; }

    // Public so the tests can check it directly.
    static float yin (const float* x, int window, int tauMin, int tauMax, double sr,
                      float threshold, std::vector<float>& d)
    {
        // Difference function
        d[0] = 0.0f;
        for (int tau = 1; tau <= tauMax; ++tau)
        {
            double sum = 0.0;
            for (int j = 0; j < window; ++j)
            {
                const double delta = (double) x[j] - x[j + tau];
                sum += delta * delta;
            }
            d[(size_t) tau] = (float) sum;
        }

        // Cumulative mean normalised difference
        double running = 0.0;
        for (int tau = 1; tau <= tauMax; ++tau)
        {
            running += d[(size_t) tau];
            d[(size_t) tau] = running > 0.0 ? (float) (d[(size_t) tau] * tau / running) : 1.0f;
        }

        // First dip below the threshold, then walk to its local minimum
        int best = -1;
        for (int tau = tauMin; tau <= tauMax; ++tau)
        {
            if (d[(size_t) tau] < threshold)
            {
                while (tau + 1 <= tauMax && d[(size_t) tau + 1] < d[(size_t) tau]) ++tau;
                best = tau;
                break;
            }
        }
        if (best < 0)
            return -1.0f;

        // Parabolic interpolation around the minimum for sub-sample accuracy
        double refined = best;
        if (best > 1 && best < tauMax)
        {
            const double a = d[(size_t) best - 1], b = d[(size_t) best], c = d[(size_t) best + 1];
            const double denom = a - 2.0 * b + c;
            if (std::abs (denom) > 1.0e-12)
                refined = best + 0.5 * (a - c) / denom;
        }
        return (float) (sr / refined);
    }

private:
    double hopSec = 0.01;

    static std::vector<float> downmixAndDecimate (const float* const* ch, int numCh, int64_t n, int factor)
    {
        std::vector<float> mono ((size_t) n);
        for (int64_t i = 0; i < n; ++i)
        {
            float s = 0.0f;
            for (int c = 0; c < numCh; ++c) s += ch[c][i];
            mono[(size_t) i] = s / (float) numCh;
        }
        if (factor == 1)
            return mono;

        // Windowed-sinc low-pass at 0.45 of the new Nyquist, then keep every factor-th sample.
        const int taps = 16 * factor + 1;
        const int half = taps / 2;
        const double cutoff = 0.45 / factor;   // as a fraction of the original sample rate
        std::vector<float> h ((size_t) taps);
        double sum = 0.0;
        for (int k = 0; k < taps; ++k)
        {
            const int m = k - half;
            const double sinc = m == 0 ? 2.0 * cutoff : std::sin (2.0 * pi * cutoff * m) / (pi * m);
            const double w = 0.54 - 0.46 * std::cos (2.0 * pi * k / (taps - 1));
            h[(size_t) k] = (float) (sinc * w);
            sum += h[(size_t) k];
        }
        for (auto& v : h) v = (float) (v / sum);

        std::vector<float> out;
        out.reserve ((size_t) (n / factor + 1));
        for (int64_t i = 0; i < n; i += factor)
        {
            double acc = 0.0;
            for (int k = 0; k < taps; ++k)
            {
                const int64_t idx = i + k - half;
                if (idx >= 0 && idx < n) acc += (double) h[(size_t) k] * mono[(size_t) idx];
            }
            out.push_back ((float) acc);
        }
        return out;
    }

    static std::vector<int> medianFilter (const std::vector<int>& in, int width)
    {
        std::vector<int> out (in.size(), -1);
        const int half = width / 2;
        std::vector<int> buf;
        for (size_t i = 0; i < in.size(); ++i)
        {
            buf.clear();
            for (int k = -half; k <= half; ++k)
            {
                const int64_t idx = (int64_t) i + k;
                if (idx >= 0 && idx < (int64_t) in.size()) buf.push_back (in[(size_t) idx]);
            }
            std::nth_element (buf.begin(), buf.begin() + (long) buf.size() / 2, buf.end());
            out[i] = buf[buf.size() / 2];
        }
        return out;
    }

    static int dbToVelocity (float db, float gateDb)
    {
        // Map the range gate..0 dBFS onto velocity 30..127
        const float t = std::clamp ((db - gateDb) / -gateDb, 0.0f, 1.0f);
        return (int) std::lround (30.0f + t * 97.0f);
    }
};

} // namespace a2m
