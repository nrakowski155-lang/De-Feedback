// Offline verification of the De-Feedback / ResonanceAI DSP core.
// Build:  see CMake target defb_dsp_tests, or compile tests/dsp_test.cpp together
//         with Source/dsp/DeFeedbackEngine.cpp and Source/ai/MaskModel.cpp (C++20).
// Run:    /tmp/defb_tests

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "DeFeedbackEngine.h"
#include "MaskModel.h"

using namespace defb;

static constexpr double kPi = 3.14159265358979323846;

// Gaussian noise from raw mt19937 bits. std::normal_distribution is allowed to
// use any algorithm, so the same seed produces different audio on libc++ and
// libstdc++ and the test thresholds would depend on the runner's standard
// library. Box-Muller on raw draws keeps the signal identical everywhere.
struct PortableGaussian
{
    std::mt19937& rng;
    double spare = 0.0;
    bool   hasSpare = false;

    explicit PortableGaussian (std::mt19937& r) : rng (r) {}

    float next()
    {
        if (hasSpare)
        {
            hasSpare = false;
            return (float) spare;
        }

        const double u1 = ((double) (rng() >> 8) + 0.5) / 16777216.0; // (0, 1)
        const double u2 = ((double) (rng() >> 8) + 0.5) / 16777216.0;
        const double mag = std::sqrt (-2.0 * std::log (u1));
        const double angle = 2.0 * kPi * u2;

        spare    = mag * std::sin (angle);
        hasSpare = true;
        return (float) (mag * std::cos (angle));
    }
};

static int gChecks = 0;
static int gFailures = 0;

static void check (bool ok, const std::string& what, const std::string& detail = {})
{
    ++gChecks;
    if (! ok)
        ++gFailures;
    std::printf ("  [%s] %s%s%s\n", ok ? "PASS" : "FAIL", what.c_str(),
                 detail.empty() ? "" : "  -> ", detail.c_str());
}

// Amplitude of a single frequency (Goertzel) over the whole buffer.
static double toneAmplitude (const std::vector<float>& x, double freq, double sr)
{
    const int n = (int) x.size();
    const double w = 2.0 * kPi * freq / sr;
    const double coeff = 2.0 * std::cos (w);
    double s1 = 0.0, s2 = 0.0;

    for (int i = 0; i < n; ++i)
    {
        const double s0 = (double) x[(size_t) i] + coeff * s1 - s2;
        s2 = s1;
        s1 = s0;
    }

    const double re = s1 - s2 * std::cos (w);
    const double im = s2 * std::sin (w);
    return std::sqrt (re * re + im * im) * 2.0 / (double) n;
}

static double rms (const std::vector<float>& x)
{
    double sum = 0.0;
    for (float v : x)
        sum += (double) v * v;
    return std::sqrt (sum / std::max<size_t> (1, x.size()));
}

static void processStereo (Engine& engine, std::vector<float>& l, std::vector<float>& r, int block = 128)
{
    for (size_t i = 0; i < l.size(); i += (size_t) block)
    {
        const int n = (int) std::min<size_t> ((size_t) block, l.size() - i);
        engine.process (l.data() + i, r.data() + i, n);
    }
}

struct Howl
{
    double freq;
    double startTime;
    double rampTime;
    double startAmp;
    double endAmp;
};

// Deterministic "programme material": three harmonic-rich voices with a slow
// chord change plus drums, i.e. something a feedback detector has to leave alone.
static std::vector<float> musicBed (int n, double sr, std::mt19937& rng, bool drums)
{
    std::vector<float> out ((size_t) n, 0.0f);
    PortableGaussian noise (rng);

    const double chords[3][3] = { { 110.0, 164.8, 220.0 },
                                  {  98.0, 146.8, 196.0 },
                                  { 123.5, 185.0, 246.9 } };

    for (int i = 0; i < n; ++i)
    {
        const double t = (double) i / sr;
        const int bar = (int) (t / 2.0) % 3;
        const double barPhase = std::fmod (t, 2.0);
        const double env = std::min (1.0, std::min (barPhase / 0.12, (2.0 - barPhase) / 0.12));

        double s = 0.0;

        for (int v = 0; v < 3; ++v)
        {
            const double f0 = chords[bar][v];
            const double vib = 1.0 + 0.0015 * std::sin (2.0 * kPi * 4.7 * t + v);

            for (int h = 1; h <= 6; ++h)
                s += (0.030 / (double) h) * env * std::sin (2.0 * kPi * f0 * (double) h * vib * t + 0.7 * h);
        }

        s += 0.004 * (double) noise.next();
        out[(size_t) i] = (float) s;
    }

    if (drums)
    {
        const double bpm = 120.0;
        const int hitEvery = (int) (sr * 60.0 / bpm * 0.5);

        for (int start = 0; start < n; start += hitEvery)
        {
            for (int i = 0; i < (int) (sr * 0.06) && start + i < n; ++i)
            {
                const double env = std::exp (-(double) i / (sr * 0.012));
                out[(size_t) (start + i)] += (float) (0.16 * env * (double) noise.next());
            }
        }
    }

    return out;
}

static std::vector<float> addHowls (int n, double sr, const std::vector<Howl>& howls)
{
    std::vector<float> out ((size_t) n, 0.0f);

    for (const auto& h : howls)
    {
        const int start = (int) (h.startTime * sr);
        const int ramp  = std::max (1, (int) (h.rampTime * sr));

        for (int i = start; i < n; ++i)
        {
            const double k = std::min (1.0, (double) (i - start) / (double) ramp);
            const double amp = h.startAmp * std::pow (h.endAmp / h.startAmp, k); // exponential build-up
            const double t = (double) i / sr;
            out[(size_t) i] += (float) (amp * std::sin (2.0 * kPi * h.freq * t));
        }
    }

    return out;
}

static void mixInto (std::vector<float>& dst, const std::vector<float>& src)
{
    for (size_t i = 0; i < dst.size() && i < src.size(); ++i)
        dst[i] += src[i];
}

// ---------------------------------------------------------------- tests ----

static void testBypassIsExact()
{
    std::printf ("\nBypass ist bit-exakt\n");

    Engine engine;
    Parameters p;
    p.mode = Mode::Off;
    engine.setParameters (p);
    engine.prepare (48000.0, 256);

    std::mt19937 rng (7);
    PortableGaussian dist (rng);
    std::vector<float> l (4096), r (4096);
    for (size_t i = 0; i < l.size(); ++i) { l[i] = 0.2f * dist.next(); r[i] = 0.2f * dist.next(); }

    auto original = l;
    processStereo (engine, l, r, 256);

    check (l == original, "Eingang bleibt bei Modus OFF unveraendert");
}

static void testSingleHowl()
{
    std::printf ("\nEinzelne Koppelfrequenz (1 kHz, exponentiell aufbauend)\n");

    const double sr = 48000.0;
    const int n = (int) (sr * 5.0);

    std::mt19937 rng (11);
    auto bed = musicBed (n, sr, rng, false);
    const auto bedOnly = bed; // reference for "how much programme survives"
    auto howl = addHowls (n, sr, { { 1000.0, 0.5, 2.0, 0.0008, 0.30 } });
    mixInto (bed, howl);
    bed.resize ((size_t) n);

    auto l = bed, r = bed;

    Engine engine;
    Parameters p;
    p.mode        = Mode::Hunt;
    p.sensitivityDb = 9.0f;
    p.depthDb     = 18.0f;
    p.q           = 16.0f;
    p.attackMs    = 250.0f;
    p.musicGuard  = true;
    engine.setParameters (p);
    engine.prepare (sr, 128);

    processStereo (engine, l, r);

    NotchInfo info[16] {};
    const int count = engine.getNotchInfo (info, 16);

    check (count >= 1, "mindestens ein Notch aktiv", "count=" + std::to_string (count));

    bool found = false;
    for (int i = 0; i < count; ++i)
    {
        if (std::abs (info[i].freq - 1000.0) < 25.0)
            found = true;
    }
    check (found, "Notch sitzt bei 1 kHz");

    // attenuation of the howl in the last second
    const int tail = (int) (sr * 1.0);
    std::vector<float> inTail (bed.end() - tail, bed.end());
    std::vector<float> outTail (l.end() - tail, l.end());

    const double ampIn  = toneAmplitude (inTail, 1000.0, sr);
    const double ampOut = toneAmplitude (outTail, 1000.0, sr);
    const double reductionDb = 20.0 * std::log10 (std::max (ampIn, 1e-9) / std::max (ampOut, 1e-9));

    char buf[160];
    std::snprintf (buf, sizeof buf, "in=%.4f out=%.5f  (%.1f dB)", ampIn, ampOut, reductionDb);
    check (reductionDb > 12.0, "Koppelton wird um > 12 dB abgesenkt", buf);

    // the musical bed itself must survive (compare against the bed without the howl)
    std::vector<float> bedTail (bedOnly.end() - tail, bedOnly.end());
    const double bedRef = rms (bedTail);
    const double bedOut = rms (outTail);
    std::snprintf (buf, sizeof buf, "bed=%.4f out=%.4f", bedRef, bedOut);
    check (bedOut > bedRef * 0.80, "restliches Programm bleibt erhalten (< 2 dB Verlust)", buf);

    check (std::isfinite (rms (l)), "Ausgang ist endlich");
}

static void testResponseTime()
{
    std::printf ("\nAnsprechzeit: wie schnell wird ein aufbauender Howl abgesenkt\n");

    const double sr = 48000.0;
    const int n = (int) (sr * 3.0);

    std::mt19937 rng (91);
    auto bed = musicBed (n, sr, rng, false);
    const int onset = (int) (sr * 1.0);
    auto howl = addHowls (n, sr, { { 1500.0, 1.0, 0.05, 0.01, 0.30 } });
    mixInto (bed, howl);

    const auto input = bed;
    auto l = bed, r = bed;

    Engine engine;
    Parameters p; // defaults: Attack 60 ms, Auto Q, Music Guard an
    engine.setParameters (p);
    engine.prepare (sr, 128);

    processStereo (engine, l, r);

    // 10 ms windows: first window after the onset where the howl is 6 dB down
    const int win = (int) (sr * 0.010);
    int firstCut = -1;
    double ampIn = 0.0, ampOut = 0.0;

    for (int start = onset; start + win <= n; start += win)
    {
        std::vector<float> wi (input.begin() + start, input.begin() + start + win);
        std::vector<float> wo (l.begin() + start, l.begin() + start + win);
        const double a = toneAmplitude (wi, 1500.0, sr);
        const double b = toneAmplitude (wo, 1500.0, sr);

        if (b <= a * 0.5)
        {
            firstCut = start;
            ampIn = a;
            ampOut = b;
            break;
        }
    }

    const double latencyMs = firstCut < 0 ? -1.0
                                          : 1000.0 * (double) (firstCut - onset) / sr;

    char buf[160];
    std::snprintf (buf, sizeof buf, "latency=%.0f ms (in=%.3f out=%.3f)", latencyMs, ampIn, ampOut);
    check (firstCut >= 0, "Howl wird innerhalb von 3 s abgesenkt", buf);
    check (latencyMs >= 0.0 && latencyMs < 150.0, "Reaktion schneller als 150 ms", buf);
}

// Closed loop: source + gain * (room resonance) of the processed output. This
// is what happens on stage when the fader is pushed past the feedback point,
// and it is the only honest way to test "does it howl or not".
struct FeedbackRig
{
    double sr;
    std::vector<float> delayLine;
    int    writePos = 0;
    int    delay    = 0;
    BiquadCoeffs room {};
    BiquadState  roomState[2];

    FeedbackRig (double sampleRate, double f0, double q, double boostDb, double delaySec)
        : sr (sampleRate)
    {
        delay = std::max (1, (int) (delaySec * sampleRate));
        delayLine.assign ((size_t) delay, 0.0f);
        room = makePeaking (sampleRate, f0, q, boostDb);
        roomState[0].reset();
        roomState[1].reset();
    }

    // returns the signal that goes back to the microphone
    void process (std::vector<float>& block, float gain) noexcept
    {
        for (size_t i = 0; i < block.size(); ++i)
        {
            const float delayed = delayLine[(size_t) writePos];
            delayLine[(size_t) writePos] = block[i];
            writePos = (writePos + 1) % delay;

            block[i] = std::clamp (gain * processBiquad (room, roomState[0], delayed), -1.0f, 1.0f);
        }
    }
};

static void testClosedLoopStability()
{
    std::printf ("\nGeschlossener Kreis: hohe Lautstaerke darf nicht aufschaukeln\n");

    const double sr = 48000.0;
    const int n = (int) (sr * 6.0);
    const double f0 = 1200.0;
    const int block = 64;

    std::mt19937 rng (53);
    auto source = musicBed (n, sr, rng, false);

    // the singer holds a note right on the room resonance for a moment: this is
    // the energy that starts the loop
    for (int i = 0; i < (int) (sr * 0.6); ++i)
        source[(size_t) i] += (float) (0.03 * std::sin (2.0 * kPi * f0 * (double) i / sr));

    // loop gain above the howl threshold: 0.60 * (+12 dB) = 2.4 at f0, i.e. +7.6 dB
    auto run = [&] (bool withEngine)
    {
        FeedbackRig rig (sr, f0, 6.0, 12.0, 4.0 / f0); // loop phase aligned at f0

        Engine engine;
        Parameters p;
        p.mode      = Mode::Hunt;
        p.attackMs  = 60.0f;
        p.depthDb   = 18.0f;
        p.musicGuard = true;
        engine.setParameters (p);
        engine.prepare (sr, block);

        std::vector<float> out ((size_t) n, 0.0f);
        std::vector<float> loop ((size_t) block, 0.0f); // what returns to the mic

        for (int start = 0; start < n; start += block)
        {
            const int span = std::min (block, n - start);
            std::vector<float> in ((size_t) span);

            for (int i = 0; i < span; ++i)
                in[(size_t) i] = source[(size_t) (start + i)] * 0.6f
                               + loop[(size_t) i];

            if (withEngine)
                engine.process (in.data(), nullptr, span);

            for (int i = 0; i < span; ++i)
                out[(size_t) (start + i)] = in[(size_t) i];

            // the processed block travels through the room and comes back
            std::vector<float> fb ((size_t) span);

            for (int i = 0; i < span; ++i)
                fb[(size_t) i] = in[(size_t) i];

            rig.process (fb, 0.60f);
            loop.assign ((size_t) block, 0.0f);

            for (int i = 0; i < span; ++i)
                loop[(size_t) i] = fb[(size_t) i];
        }

        return out;
    };

    const auto open  = run (false);
    const auto closed = run (true);

    const int tail = (int) (sr * 1.0);
    std::vector<float> openTail (open.end() - tail, open.end());
    std::vector<float> closedTail (closed.end() - tail, closed.end());

    // the comb mode does not have to sit exactly on f0: find the howl where it is
    double howlFreq = f0;
    double howlOpen = 0.0;

    for (double f = f0 * 0.94; f <= f0 * 1.06; f += 2.0)
    {
        const double amp = toneAmplitude (openTail, f, sr);

        if (amp > howlOpen)
        {
            howlOpen = amp;
            howlFreq = f;
        }
    }

    const double howlClosed = toneAmplitude (closedTail, howlFreq, sr);

    double peakOpen = 0.0, peakClosed = 0.0;
    for (float v : open)
        peakOpen = std::max (peakOpen, (double) std::abs (v));
    for (float v : closed)
        peakClosed = std::max (peakClosed, (double) std::abs (v));

    char buf[220];
    std::snprintf (buf, sizeof buf, "f=%.0f Hz  howl ohne Plugin=%.3f  mit Plugin=%.3f  peak=%.2f/%.2f",
                   howlFreq, howlOpen, howlClosed, peakOpen, peakClosed);

    // the reference run proves the loop really feeds back above the threshold
    check (howlOpen > 0.10, "ohne Plugin pfeift der Kreis", buf);
    check (howlClosed < 0.10, "mit Plugin bleibt der Kreis stabil", buf);
    check (peakClosed < 1.0, "kein Uebersteuern im geschlossenen Kreis", buf);
}

// Closed-loop run: source + loop gain * (room resonance of the processed
// output). The return value is what the microphone would pick up.
static std::vector<float> runFeedbackLoop (double sr, int n, int block,
                                           double f0, double q, double boostDb,
                                           double gain, bool withEngine,
                                           unsigned seed = 97)
{
    std::mt19937 rng (seed);
    auto source = musicBed (n, sr, rng, false);

    // a short burst right on the resonance is the energy that starts the loop
    for (int i = 0; i < (int) (sr * 0.5); ++i)
        source[(size_t) i] += (float) (0.04 * std::sin (2.0 * kPi * f0 * (double) i / sr));

    FeedbackRig rig (sr, f0, q, boostDb, 3.0 / f0);

    Engine engine;
    Parameters p;
    p.mode = Mode::Hunt;
    engine.setParameters (p);
    engine.prepare (sr, block);

    std::vector<float> out ((size_t) n, 0.0f);
    std::vector<float> loop ((size_t) block, 0.0f);

    for (int start = 0; start < n; start += block)
    {
        const int span = std::min (block, n - start);
        std::vector<float> in ((size_t) span);

        for (int i = 0; i < span; ++i)
            in[(size_t) i] = source[(size_t) (start + i)] * 0.6f + loop[(size_t) i];

        if (withEngine)
            engine.process (in.data(), nullptr, span);

        for (int i = 0; i < span; ++i)
            out[(size_t) (start + i)] = in[(size_t) i];

        std::vector<float> fb ((size_t) span);

        for (int i = 0; i < span; ++i)
            fb[(size_t) i] = in[(size_t) i];

        rig.process (fb, (float) gain);

        loop.assign ((size_t) block, 0.0f);

        for (int i = 0; i < span; ++i)
            loop[(size_t) i] = fb[(size_t) i];
    }

    return out;
}

static double peakOf (const std::vector<float>& x)
{
    double peak = 0.0;
    for (float v : x)
        peak = std::max (peak, (double) std::abs (v));
    return peak;
}

// The worst case the plugin is sold on: the fader far past the feedback point.
static void testMaximumGainStaysSilent()
{
    std::printf ("\nMaximale Lautstaerke: Loop-Gain ca. +15 dB ueber der Schwelle\n");

    const double sr = 48000.0;
    const int n = (int) (sr * 6.0);
    const double f0 = 900.0;
    const double gain = 0.7;
    const double boostDb = 18.0; // 0.7 * 10^(18/20) = 5.56, i.e. +14.9 dB

    const auto open   = runFeedbackLoop (sr, n, 64, f0, 8.0, boostDb, gain, false);
    const auto closed = runFeedbackLoop (sr, n, 64, f0, 8.0, boostDb, gain, true);

    const int tail = (int) (sr * 1.5);
    std::vector<float> openTail (open.end() - tail, open.end());
    std::vector<float> closedTail (closed.end() - tail, closed.end());

    // the comb mode does not have to sit exactly on f0: find it where it is
    double howlFreq = f0;
    double howlOpen = 0.0;

    for (double f = f0 * 0.9; f <= f0 * 1.1; f += 2.0)
    {
        const double amp = toneAmplitude (openTail, f, sr);

        if (amp > howlOpen)
        {
            howlOpen = amp;
            howlFreq = f;
        }
    }

    const double howlClosed = toneAmplitude (closedTail, howlFreq, sr);

    char buf[240];
    std::snprintf (buf, sizeof buf, "f=%.0f Hz  offen=%.3f  zu=%.4f  peak=%.2f/%.2f",
                   howlFreq, howlOpen, howlClosed, peakOf (open), peakOf (closed));

    check (howlOpen > 0.10, "ohne Plugin schaukelt der Kreis auf", buf);
    check (howlClosed < howlOpen * 0.1, "mit Plugin mehr als 20 dB darunter", buf);
    check (peakOf (closed) <= peakOf (open) + 0.02, "Plugin macht die Spitze nicht schlechter", buf);
}

static void testBandEdges()
{
    std::printf ("\nBandgrenzen: 90 Hz und 15 kHz (Nachbarfenster am Array-Rand)\n");

    const double sr = 48000.0;
    const int n = (int) (sr * 5.0);

    for (double f : { 90.0, 15000.0 })
    {
        std::mt19937 rng (13);
        auto bed = musicBed (n, sr, rng, false);
        auto howl = addHowls (n, sr, { { f, 0.4, 1.6, 0.002, 0.30 } });
        mixInto (bed, howl);

        auto l = bed, r = bed;

        Engine engine;
        Parameters p;
        p.mode          = Mode::Hunt;
        p.sensitivityDb = 6.0f;
        p.attackMs      = 200.0f;
        engine.setParameters (p);
        engine.prepare (sr, 128);

        processStereo (engine, l, r);

        NotchInfo info[Engine::kMaxNotches] {};
        const int count = engine.getNotchInfo (info, Engine::kMaxNotches);

        bool found = false;
        for (int i = 0; i < count; ++i)
            if (std::abs (info[i].freq - (float) f) < f * 0.03)
                found = true;

        const double reduction = 20.0 * std::log10 (
            std::max (toneAmplitude (bed, f, sr), 1e-9)
            / std::max (toneAmplitude (l, f, sr), 1e-9));

        char buf[160];
        std::snprintf (buf, sizeof buf, "notches=%d  %.1f dB", count, reduction);
        check (found && reduction > 6.0, "Howl bei " + std::to_string ((int) f) + " Hz wird unterdrueckt", buf);
        check (std::isfinite (rms (l)), "Ausgang endlich", buf);
    }
}

// Not a pass/fail of the algorithm but of the budget: the analysis must stay in
// a small fraction of one core, otherwise the plugin is unusable in a session.
static void testRealtimeHeadroom()
{
    std::printf ("\nRechenbudget: 8 s Stereo mit vier aktiven Notches\n");

    const double sr = 48000.0;
    const int n = (int) (sr * 8.0);

    std::mt19937 rng (83);
    auto bed = musicBed (n, sr, rng, true);
    auto howls = addHowls (n, sr, { { 420.0, 0.3, 4.0, 0.001, 0.12 },
                                    { 1180.0, 0.4, 4.0, 0.001, 0.12 },
                                    { 2600.0, 0.5, 4.0, 0.001, 0.11 },
                                    { 5100.0, 0.6, 4.0, 0.001, 0.10 } });
    mixInto (bed, howls);

    auto l = bed, r = bed;

    Engine engine;
    Parameters p;
    p.mode = Mode::Hunt;
    engine.setParameters (p);
    engine.prepare (sr, 128);

    const auto t0 = std::chrono::steady_clock::now();
    processStereo (engine, l, r, 128);
    const auto t1 = std::chrono::steady_clock::now();

    const double seconds = std::chrono::duration<double> (t1 - t0).count();
    const double factor  = (double) n / sr / std::max (seconds, 1.0e-6);

    char buf[160];
    std::snprintf (buf, sizeof buf, "%.2f s fuer 8 s Audio = %.1fx Echtzeit, notches=%d",
                   seconds, factor, engine.getNumNotches());
    check (factor > 5.0, "mindestens 5x Echtzeit auf einem Kern", buf);
}

static void testMultipleHowls()
{
    std::printf ("\nDrei gleichzeitige Koppelfrequenzen\n");

    const double sr = 44100.0;
    const int n = (int) (sr * 6.0);

    std::mt19937 rng (23);
    auto bed = musicBed (n, sr, rng, true);
    auto howls = addHowls (n, sr, { { 350.0, 0.4, 2.2, 0.0005, 0.22 },
                                    { 1450.0, 0.9, 1.8, 0.0005, 0.20 },
                                    { 3200.0, 1.4, 1.6, 0.0005, 0.18 } });
    mixInto (bed, howls);

    auto l = bed, r = bed;

    Engine engine;
    Parameters p;
    p.mode         = Mode::Hunt;
    p.sensitivityDb = 8.0f;
    p.depthDb      = 15.0f;
    p.q            = 14.0f;
    p.attackMs     = 300.0f;
    p.musicGuard   = true;
    p.maxNotches   = 8;
    engine.setParameters (p);
    engine.prepare (sr, 512);

    processStereo (engine, l, r, 512);

    NotchInfo info[16] {};
    const int count = engine.getNotchInfo (info, 16);

    for (double f : { 350.0, 1450.0, 3200.0 })
    {
        bool found = false;
        for (int i = 0; i < count; ++i)
            if (std::abs (info[i].freq - f) < f * 0.03)
                found = true;

        char buf[96];
        std::snprintf (buf, sizeof buf, "count=%d", count);
        check (found, "Notch bei " + std::to_string ((int) f) + " Hz", buf);
    }
}

static void testMusicOnlyNoFalsePositives()
{
    std::printf ("\nNur Programmmaterial (kein Feedback) -> keine Notches\n");

    const double sr = 48000.0;
    const int n = (int) (sr * 12.0);

    std::mt19937 rng (31);
    auto bed = musicBed (n, sr, rng, true);

    auto l = bed, r = bed;

    Engine engine;
    Parameters p;
    p.mode          = Mode::Hunt;
    p.sensitivityDb = 9.0f;
    p.attackMs      = 300.0f;
    p.musicGuard    = true;
    engine.setParameters (p);
    engine.prepare (sr, 128);

    processStereo (engine, l, r);

    const int count = engine.getNumNotches();
    char buf[96];
    std::snprintf (buf, sizeof buf, "count=%d", count);
    check (count == 0, "keine Fehlausloesung durch Musik", buf);
}

// The quiet case: nothing but a low noise floor. The adaptive level gate opens
// far lower than the old fixed -60 dB, so this is where a false trigger from
// noise would show up first.
static void testNoiseFloorIsUntouched()
{
    std::printf ("\nNur Rauschen bei -44 dBFS: keine Fehlausloesung\n");

    const double sr = 48000.0;
    const int n = (int) (sr * 8.0);

    std::mt19937 rng (29);
    PortableGaussian noise (rng);
    std::vector<float> bed ((size_t) n);

    for (int i = 0; i < n; ++i)
        bed[(size_t) i] = 0.006f * noise.next();

    auto l = bed, r = bed;

    Engine engine;
    Parameters p;
    p.mode = Mode::Hunt;
    engine.setParameters (p);
    engine.prepare (sr, 128);

    processStereo (engine, l, r);

    char buf[96];
    std::snprintf (buf, sizeof buf, "notches=%d", engine.getNumNotches());
    check (engine.getNumNotches() == 0, "kein Notch auf reinem Rauschen", buf);
    check (l == bed, "Rauschen bleibt bit-exakt", buf);
}

// No attack, no howl, nothing to learn: the engine must not touch a single
// sample. This is the "zero influence on the voice" guarantee, measurable.
static void testStaticProgrammeIsUntouched()
{
    std::printf ("\nStatisches Programm ohne Kopplung: bit-exakt\n");

    const double sr = 48000.0;
    const int n = (int) (sr * 6.0);

    std::mt19937 rng (19);
    PortableGaussian noise (rng);
    std::vector<float> bed ((size_t) n);

    for (int i = 0; i < n; ++i)
    {
        const double t = (double) i / sr;
        double s = 0.0;

        for (int v = 0; v < 3; ++v)
        {
            const double f0 = 110.0 * std::pow (2.0, 0.25 * (double) v);

            for (int h = 1; h <= 5; ++h)
                s += (0.035 / (double) h) * std::sin (2.0 * kPi * f0 * (double) h * t + 0.4 * (double) h);
        }

        bed[(size_t) i] = (float) (s + 0.005 * (double) noise.next());
    }

    auto l = bed, r = bed;

    Engine engine;
    Parameters p;
    p.mode = Mode::Hunt;
    engine.setParameters (p);
    engine.prepare (sr, 128);

    processStereo (engine, l, r);

    char buf[96];
    std::snprintf (buf, sizeof buf, "notches=%d", engine.getNumNotches());
    check (engine.getNumNotches() == 0, "kein Notch auf statischem Programm", buf);
    check (l == bed, "Programm bleibt bit-exakt, wenn nichts erkannt wird");
}

static void testDynamicRelease()
{
    std::printf ("\nDynamic-Modus: Notch loest sich, wenn die Kopplung weg ist\n");

    const double sr = 48000.0;
    const int n = (int) (sr * 8.0);

    std::mt19937 rng (37);
    auto bed = musicBed (n, sr, rng, false);

    // howl only during the first three seconds
    const int howlN = (int) (sr * 3.0);
    std::vector<float> part ((size_t) howlN, 0.0f);
    auto howl = addHowls (howlN, sr, { { 800.0, 0.2, 1.2, 0.001, 0.25 } });
    mixInto (part, howl);
    for (int i = 0; i < howlN; ++i)
        bed[(size_t) i] += part[(size_t) i];

    auto l = bed, r = bed;

    Engine engine;
    Parameters p;
    p.mode         = Mode::Dynamic;
    p.sensitivityDb = 9.0f;
    p.attackMs     = 200.0f;
    p.releaseMs    = 800.0f;
    p.depthDb      = 18.0f;
    p.musicGuard   = true;
    engine.setParameters (p);
    engine.prepare (sr, 128);

    processStereo (engine, l, r);

    NotchInfo info[Engine::kMaxNotches] {};
    const int count = engine.getNotchInfo (info, Engine::kMaxNotches);

    char buf[128];
    std::snprintf (buf, sizeof buf, "count=%d, first=%.1f Hz", count,
                   count > 0 ? (double) info[0].freq : 0.0);
    check (count == 0, "Notch ist nach der Kopplung wieder freigegeben", buf);
}

static void testExtremeSettingsStayStable()
{
    std::printf ("\nExtremeinstellungen bleiben stabil (24 Notches, Q 80)\n");

    const double sr = 96000.0;
    const int n = (int) (sr * 4.0);

    std::mt19937 rng (41);
    PortableGaussian dist (rng);
    std::vector<float> l ((size_t) n), r ((size_t) n);
    for (int i = 0; i < n; ++i)
    {
        l[(size_t) i] = 0.6f * dist.next() + 0.4f * std::sin (2.0f * 3.14159265f * 2200.0f * (float) i / (float) sr);
        r[(size_t) i] = 0.6f * dist.next() - 0.2f * std::sin (2.0f * 3.14159265f * 55.0f * (float) i / (float) sr);
    }

    Engine engine;
    Parameters p;
    p.mode         = Mode::Hunt;
    p.sensitivityDb = 3.0f;
    p.maxNotches   = 24;
    p.depthDb      = 36.0f;
    p.q            = 80.0f;
    p.attackMs     = 10.0f;
    p.musicGuard   = false;
    engine.setParameters (p);
    engine.prepare (sr, 1024);

    processStereo (engine, l, r, 1024);

    float peak = 0.0f;
    bool finite = true;
    for (float v : l) { finite = finite && std::isfinite (v); peak = std::max (peak, std::abs (v)); }

    char buf[96];
    std::snprintf (buf, sizeof buf, "peak=%.3f notches=%d", peak, engine.getNumNotches());
    check (finite, "keine NaN/Inf-Werte", buf);
    check (peak < 4.0f, "kein Aufschaukeln", buf);

    engine.clearNotches();

    // separate input, so the filter tail is not fed back in as "new" audio
    std::vector<float> silence ((size_t) 4800, 0.0f);
    std::vector<float> out ((size_t) 4800, 0.0f);
    for (int i = 0; i < 40; ++i)
    {
        std::copy (silence.begin(), silence.end(), out.begin());
        engine.process (out.data(), nullptr, (int) out.size());
    }

    std::snprintf (buf, sizeof buf, "count=%d", engine.getNumNotches());
    check (engine.getNumNotches() == 0, "Reset entfernt alle Notches", buf);
}

static void testFineConfirmation()
{
    std::printf ("\n4096-Punkt-Bestaetigung: exakte Frequenz und Auto-Q\n");

    const double sr = 48000.0;
    const int n = (int) (sr * 5.0);
    const double howlFreq = 1237.4; // deliberately off the 2048 bin grid

    std::mt19937 rng (53);
    auto bed = musicBed (n, sr, rng, false);
    auto howl = addHowls (n, sr, { { howlFreq, 0.4, 2.4, 0.0008, 0.28 } });
    mixInto (bed, howl);

    auto l = bed, r = bed;

    Engine engine;
    Parameters p;
    p.mode          = Mode::Hunt;
    p.sensitivityDb = 9.0f;
    p.autoQ         = true;
    p.q             = 80.0f; // WIDTH is the Auto-Q upper bound
    p.attackMs      = 250.0f;
    p.musicGuard    = true;
    engine.setParameters (p);
    engine.prepare (sr, 128);

    processStereo (engine, l, r);

    NotchInfo info[Engine::kMaxNotches] {};
    const int count = engine.getNotchInfo (info, Engine::kMaxNotches);

    float bestError = 1.0e9f;
    float bestQ = 0.0f;

    for (int i = 0; i < count; ++i)
    {
        const float error = std::abs (info[i].freq - (float) howlFreq);
        if (error < bestError) { bestError = error; bestQ = info[i].q; }
    }

    char buf[128];
    std::snprintf (buf, sizeof buf, "count=%d, error=%.2f Hz, Q=%.1f", count, (double) bestError, (double) bestQ);
    check (count >= 1, "Notch fuer die bestaetigte Frequenz", buf);
    check (bestError < 4.0f, "Frequenz auf < 4 Hz genau", buf);
    check (bestQ >= Engine::kMinAutoQ && bestQ <= Engine::kMaxAutoQ,
           "automatischer Q im gueltigen Bereich", buf);
}

static void testAiMaskAssist()
{
    std::printf ("\nResonanceAI-Maske: zusaetzliche Evidenz, kein Veto\n");

    const double sr = 48000.0;
    const int n = (int) (sr * 6.0);
    const double toneFreq = 1500.0;

    // steady, quiet resonance inside a loud noise floor: no growth, not
    // dominant. With sensitivity 20 dB the DSP alone has no candidate at all.
    std::mt19937 rng (71);
    PortableGaussian dist (rng);
    std::vector<float> bed ((size_t) n);

    for (int i = 0; i < n; ++i)
        bed[(size_t) i] = 0.10f * dist.next()
                        + (float) (0.02 * std::sin (2.0 * kPi * toneFreq * (double) i / sr));

    Parameters p;
    p.mode          = Mode::Hunt;
    // deliberately above the tone's own prominence: without the mask there is
    // no candidate at all, with the mask the model lifts it over the threshold
    p.sensitivityDb = 20.0f;
    p.attackMs      = 250.0f;
    p.musicGuard    = true;

    auto run = [&] (bool withAi)
    {
        auto l = bed, r = bed;

        Engine engine;
        p.aiAssist = withAi;
        engine.setParameters (p);
        engine.prepare (sr, 128);

        const int band = engine.getBandForFrequency ((float) toneFreq);

        for (size_t offset = 0; offset < l.size(); offset += 512)
        {
            if (withAi)
            {
                ai::Mask mask {};
                mask.model = ai::kModelBuiltin;
                mask.timestampMs = ai::nowMs();
                mask.confidence[band] = 1.0f;
                engine.postAiMask (mask);
            }

            const int block = (int) std::min<size_t> (512, l.size() - offset);
            engine.process (l.data() + offset, r.data() + offset, block);
        }

        NotchInfo info[Engine::kMaxNotches] {};
        const int count = engine.getNotchInfo (info, Engine::kMaxNotches);
        bool found = false;

        for (int i = 0; i < count; ++i)
            if (std::abs (info[i].freq - (float) toneFreq) < 30.0f)
                found = true;

        return std::make_pair (count, found);
    };

    const auto dspOnly = run (false);
    const auto withAi  = run (true);

    char buf[128];
    std::snprintf (buf, sizeof buf, "DSP=%d AI=%d", dspOnly.first, withAi.first);
    check (dspOnly.first == 0, "ohne Maske bleibt der gehaltene Ton unangetastet", buf);
    check (withAi.second, "mit KI-Maske wird dieselbe Frequenz gesetzt", buf);
}

static void testAiMaskContract()
{
    std::printf ("\nAI-Patch- und Masken-Vertrag\n");

    const double sr = 48000.0;
    const int n = (int) (sr * 2.0);

    std::mt19937 rng (61);
    auto bed = musicBed (n, sr, rng, false);

    auto l = bed, r = bed;

    Engine engine;
    Parameters p;
    p.mode = Mode::Hunt;
    engine.setParameters (p);
    engine.prepare (sr, 256);

    const uint32_t before = engine.getAiPatchRevision();
    processStereo (engine, l, r, 256);
    const uint32_t after = engine.getAiPatchRevision();

    std::vector<float> patch ((size_t) Engine::kPatchSize, -1.0f);
    const int copied = engine.copyAiPatch (patch.data(), (int) patch.size());

    bool inRange = true;
    float peak = 0.0f;

    for (float v : patch)
    {
        inRange = inRange && v >= 0.0f && v <= 1.0f;
        peak = std::max (peak, v);
    }

    char buf[128];
    std::snprintf (buf, sizeof buf, "rev %u->%u, copied=%d, peak=%.2f",
                   before, after, copied, (double) peak);
    check (after > before, "Patch-Revision steigt bei Audio", buf);
    check (copied == Engine::kPatchSize, "64 x 256 Patch wird geliefert", buf);
    check (inRange, "Patch-Werte liegen in 0 .. 1", buf);
    check (peak > 0.05f, "Patch enthaelt Signal", buf);

    const auto state = engine.getAiState();
    std::snprintf (buf, sizeof buf, "model=%d fresh=%d", state.model, state.maskFresh ? 1 : 0);
    check (state.patchRevision == after, "Status meldet die aktuelle Revision", buf);

    // a mask posted by the worker must become visible in the published state
    ai::Mask mask {};
    mask.model = ai::kModelBuiltin;
    mask.timestampMs = ai::nowMs();
    mask.confidence[10] = 0.9f;
    engine.postAiMask (mask);

    std::vector<float> tailL ((size_t) 2048, 0.0f), tailR ((size_t) 2048, 0.0f);
    engine.process (tailL.data(), tailR.data(), 2048);

    const auto live = engine.getAiState();
    std::snprintf (buf, sizeof buf, "model=%d fresh=%d conf=%.2f",
                   live.model, live.maskFresh ? 1 : 0, (double) live.confidence);
    check (live.maskFresh, "frische Maske wird uebernommen", buf);
    check (live.model == ai::kModelBuiltin, "Modell-Kennung wird gemeldet", buf);
    check (live.confidence > 0.85f, "Masken-Konfidenz wird gemeldet", buf);
}

static void testBuiltinMaskModel()
{
    std::printf ("\nBuilt-in-Modell (Fallback ohne Core ML)\n");

    auto model = ai::createBuiltinMaskModel();
    check (model != nullptr && model->ready(), "Built-in-Modell ist verfuegbar");

    if (model == nullptr)
        return;

    std::vector<float> patch ((size_t) Engine::kPatchSize, 0.0f);
    std::vector<float> mask ((size_t) Engine::kNumBands, 0.0f);
    float clip = 0.0f;

    check (model->infer (patch.data(), mask.data(), clip), "Inferenz auf Stille");
    check (clip < 0.2f, "Stille ergibt keine Feedback-Konfidenz");

    const int band = 24;

    for (int t = 0; t < Engine::kPatchFrames; ++t)
    {
        for (int b = 0; b < Engine::kNumBands; ++b)
        {
            const int distance = std::abs (b - band);
            patch[(size_t) b * Engine::kPatchFrames + t] = distance == 0 ? 0.8f
                                                         : distance <= 4 ? 0.40f : 0.30f;
        }
    }

    check (model->infer (patch.data(), mask.data(), clip), "Inferenz auf schmalbandigem Peak");

    char buf[96];
    std::snprintf (buf, sizeof buf, "conf=%.2f", (double) mask[(size_t) band]);
    check (mask[(size_t) band] > 0.55f, "schmaler Peak erhaelt hohe Konfidenz", buf);
}

static void testBuiltinModelOnMusic()
{
    std::printf ("\nBuilt-in-Maske im Musikbett (keine Fehlausloesung)\n");

    const double sr = 48000.0;
    const int n = (int) (sr * 12.0);

    std::mt19937 rng (67);
    auto bed = musicBed (n, sr, rng, true);

    auto l = bed, r = bed;

    Engine engine;
    Parameters p;
    p.mode          = Mode::Hunt;
    p.sensitivityDb = 9.0f;
    p.attackMs      = 300.0f;
    p.musicGuard    = true;
    p.aiAssist      = true;
    engine.setParameters (p);
    engine.prepare (sr, 128);

    auto model = ai::createBuiltinMaskModel();

    std::vector<float> patch ((size_t) Engine::kPatchSize, 0.0f);
    std::vector<float> mask ((size_t) Engine::kNumBands, 0.0f);

    uint32_t lastRevision = 0;
    int inferences = 0;

    // mimics the plugin's AI worker: read the patch, score it, post the mask
    for (size_t offset = 0; offset < l.size(); offset += 128)
    {
        const int block = (int) std::min<size_t> (128, l.size() - offset);
        engine.process (l.data() + offset, r.data() + offset, block);

        const uint32_t revision = engine.getAiPatchRevision();

        if (revision != lastRevision && model != nullptr
            && engine.copyAiPatch (patch.data(), (int) patch.size()) == (int) patch.size())
        {
            lastRevision = revision;

            float clip = 0.0f;
            if (model->infer (patch.data(), mask.data(), clip))
            {
                ai::Mask message {};

                for (int b = 0; b < Engine::kNumBands; ++b)
                    message.confidence[b] = mask[(size_t) b];

                message.clipProbability = clip;
                message.model           = ai::kModelBuiltin;
                message.timestampMs     = ai::nowMs();

                engine.postAiMask (message);
                ++inferences;
            }
        }
    }

    char buf[128];
    std::snprintf (buf, sizeof buf, "inferences=%d, notches=%d", inferences, engine.getNumNotches());
    check (inferences > 100, "Worker-Pfad wurde durchlaufen", buf);
    check (engine.getNumNotches() == 0, "Built-in-Maske loest keine Notches auf Musik aus", buf);
}

static void testNotchBudget()
{
    std::printf ("\n24-Notch-Budget\n");

    Engine engine;
    Parameters p;
    p.maxNotches = 99; // clamped
    engine.setParameters (p);

    char buf[96];
    std::snprintf (buf, sizeof buf, "kMaxNotches=%d, param=%d",
                   Engine::kMaxNotches, engine.getParameters().maxNotches);
    check (Engine::kMaxNotches == 24, "Engine-Limit ist 24", buf);
    check (engine.getParameters().maxNotches == 24, "Parameter wird auf 24 begrenzt", buf);
}

// The engine is driven from two threads in the plugin. All user edits go
// through a queue and are applied at the next process() boundary, so these
// tests exercise exactly the same path as the editor.
static void processSilence (Engine& engine, int samples, int block = 128)
{
    std::vector<float> l ((size_t) block, 0.0f), r ((size_t) block, 0.0f);

    for (int done = 0; done < samples; done += block)
    {
        const int n = std::min (block, samples - done);
        std::fill (l.begin(), l.end(), 0.0f);
        std::fill (r.begin(), r.end(), 0.0f);
        engine.process (l.data(), r.data(), n);
    }
}

static void testNotchManagement()
{
    std::printf ("\nManuelle Notch-Verwaltung und fester Zustand\n");

    Engine engine;
    Parameters p;
    p.mode       = Mode::Hunt;
    p.maxNotches = 1; // the manual filter owns the only slot: no automatic extra
    engine.setParameters (p);
    engine.prepare (48000.0, 128);

    engine.addManualNotch (1000.0f, 40.0f, 18.0f);
    processSilence (engine, 512);

    NotchInfo info[Engine::kMaxNotches] {};
    int count = engine.getNotchInfo (info, Engine::kMaxNotches);

    char buf[160];
    std::snprintf (buf, sizeof buf, "count=%d, freq=%.2f, q=%.1f, pinned=%d, manual=%d, id=%u",
                   count, (double) info[0].freq, (double) info[0].q,
                   info[0].pinned ? 1 : 0, info[0].manual ? 1 : 0, info[0].id);
    check (count == 1, "manueller Notch wird gesetzt", buf);
    check (std::abs (info[0].freq - 1000.0f) < 0.5f, "Frequenz stimmt", buf);
    check (std::abs (info[0].q - 40.0f) < 0.01f, "Q stimmt", buf);
    check (info[0].pinned && info[0].manual, "manueller Notch ist fest und markiert", buf);
    check (info[0].id != 0, "Notch hat eine stabile ID", buf);

    SavedNotch saved[4] {};
    int savedCount = engine.getSavedNotches (saved, 4);
    std::snprintf (buf, sizeof buf, "saved=%d, depth=%.1f", savedCount, (double) saved[0].depthDb);
    check (savedCount == 1, "fester Notch wird zum Speichern angeboten", buf);
    check (std::abs (saved[0].depthDb - 18.0f) < 0.6f, "gespeicherte Tiefe stimmt", buf);

    engine.updateNotch (info[0].id, 1250.0f, 60.0f, 24.0f);
    processSilence (engine, 512);
    count = engine.getNotchInfo (info, Engine::kMaxNotches);

    std::snprintf (buf, sizeof buf, "freq=%.2f, q=%.1f", (double) info[0].freq, (double) info[0].q);
    check (count == 1 && std::abs (info[0].freq - 1250.0f) < 0.5f, "Filter laesst sich verschieben", buf);
    check (std::abs (info[0].q - 60.0f) < 0.01f, "Q laesst sich aendern", buf);

    savedCount = engine.getSavedNotches (saved, 4);
    check (savedCount == 1 && std::abs (saved[0].depthDb - 24.0f) < 0.6f,
           "neue Tiefe wird gespeichert", buf);

    // The coefficient smoothing must arrive at the new design, not freeze a
    // fraction of the way there. A 1250 Hz tone through the updated filter is
    // attenuated by the requested 24 dB; a notch stuck near 1075 Hz would let
    // most of it through.
    std::vector<float> tone ((size_t) 4800);
    for (size_t i = 0; i < tone.size(); ++i)
        tone[i] = 0.1f * (float) std::sin (2.0 * kPi * 1250.0 * (double) i / 48000.0);

    auto filteredL = tone, filteredR = tone;
    engine.process (filteredL.data(), filteredR.data(), (int) tone.size());

    const std::vector<float> tail (filteredL.end() - 2400, filteredL.end());
    const double toneLevel = toneAmplitude (tail, 1250.0, 48000.0);
    std::snprintf (buf, sizeof buf, "amp=%.4f (%.1f dB)", toneLevel,
                   20.0 * std::log10 (std::max (toneLevel, 1.0e-9) / 0.1));
    check (toneLevel < 0.02, "Koeffizienten erreichen die neue Frequenz", buf);

    engine.removeNotch (info[0].id);
    processSilence (engine, 48000);

    std::snprintf (buf, sizeof buf, "count=%d, saved=%d",
                   engine.getNumNotches(), engine.getSavedNotches (saved, 4));
    check (engine.getNumNotches() == 0, "Filter laesst sich einzeln loeschen", buf);
    check (engine.getSavedNotches (saved, 4) == 0, "geloeschter Filter ist nicht mehr im Zustand", buf);

    const SavedNotch restored[2] = { { 500.0f, 25.0f, 12.0f, true, false },
                                     { 3000.0f, 70.0f, 20.0f, true, true } };
    engine.restoreNotches (restored, 2);
    processSilence (engine, 512);
    count = engine.getNotchInfo (info, Engine::kMaxNotches);

    bool has500 = false, has3000 = false, allPinned = count == 2;
    for (int i = 0; i < count; ++i)
    {
        has500  = has500  || std::abs (info[i].freq - 500.0f)  < 0.5f;
        has3000 = has3000 || std::abs (info[i].freq - 3000.0f) < 0.5f;
        allPinned = allPinned && info[i].pinned;
    }

    std::snprintf (buf, sizeof buf, "count=%d, 500=%d, 3000=%d, pinned=%d",
                   count, has500 ? 1 : 0, has3000 ? 1 : 0, allPinned ? 1 : 0);
    check (has500 && has3000, "gespeicherte Filter werden wiederhergestellt", buf);
    check (allPinned, "wiederhergestellte Filter sind fest", buf);
}

static void testLockKeepsFixedFilters()
{
    std::printf ("\nLOCK: feste Filter werden nicht verdraengt\n");

    const double sr = 48000.0;
    const int n = (int) (sr * 3.0);

    Engine engine;
    Parameters p;
    p.mode          = Mode::Hunt;
    p.maxNotches    = 2;
    p.sensitivityDb = 9.0f;
    p.attackMs      = 60.0f;
    p.musicGuard    = true;
    engine.setParameters (p);
    engine.prepare (sr, 128);

    engine.addManualNotch (500.0f, 30.0f, 12.0f);
    engine.addManualNotch (1500.0f, 30.0f, 12.0f);
    processSilence (engine, 512);

    auto howl = addHowls (n, sr, { { 900.0, 0.2, 1.2, 0.001, 0.25 } });
    auto l = howl, r = howl;
    processStereo (engine, l, r, 128);

    NotchInfo info[Engine::kMaxNotches] {};
    const int count = engine.getNotchInfo (info, Engine::kMaxNotches);

    bool has500 = false, has1500 = false, allPinned = count == 2;
    for (int i = 0; i < count; ++i)
    {
        has500  = has500  || std::abs (info[i].freq - 500.0f)  < 0.5f;
        has1500 = has1500 || std::abs (info[i].freq - 1500.0f) < 0.5f;
        allPinned = allPinned && info[i].pinned;
    }

    char buf[128];
    std::snprintf (buf, sizeof buf, "count=%d, 500=%d, 1500=%d",
                   count, has500 ? 1 : 0, has1500 ? 1 : 0);
    check (has500 && has1500, "feste Filter bleiben bei neuem Howl stehen", buf);
    check (allPinned, "feste Filter bleiben gesperrt", buf);

    engine.lockAllNotches (false);
    processSilence (engine, 512);
    const int afterUnlock = engine.getNumNotches();
    std::snprintf (buf, sizeof buf, "count=%d", afterUnlock);
    check (afterUnlock == 2, "Entsperren entfernt keine Filter", buf);
}

static void testFftRoundTrip()
{
    std::printf ("\nAnalyse-Fenster / FFT-Grundfunktion\n");

    defb::Fft fft (11);
    std::vector<float> re (2048, 0.0f), im (2048, 0.0f);

    for (int i = 0; i < 2048; ++i)
        re[(size_t) i] = std::sin (2.0 * kPi * 64.0 * (double) i / 2048.0);

    fft.forward (re.data(), im.data());

    // single positive bin, amplitude 1 => |X| = N/2
    const float mag = std::sqrt (re[64] * re[64] + im[64] * im[64]);
    char buf[96];
    std::snprintf (buf, sizeof buf, "mag=%.1f", mag);
    check (std::abs (mag - 1024.0f) < 1.0f, "FFT-Peak bei Bin 64 mit korrekter Amplitude", buf);
}

int main()
{
    std::printf ("De-Feedback DSP-Tests\n=====================\n");

    testFftRoundTrip();
    testBypassIsExact();
    testSingleHowl();
    testResponseTime();
    testClosedLoopStability();
    testMaximumGainStaysSilent();
    testBandEdges();
    testRealtimeHeadroom();
    testMultipleHowls();
    testMusicOnlyNoFalsePositives();
    testStaticProgrammeIsUntouched();
    testNoiseFloorIsUntouched();
    testDynamicRelease();
    testExtremeSettingsStayStable();
    testFineConfirmation();
    testAiMaskContract();
    testBuiltinMaskModel();
    testAiMaskAssist();
    testBuiltinModelOnMusic();
    testNotchBudget();
    testNotchManagement();
    testLockKeepsFixedFilters();

    std::printf ("\n-----------------------------\n");
    std::printf ("%d Checks, %d Fehler\n", gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}
