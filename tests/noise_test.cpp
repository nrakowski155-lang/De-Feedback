// Verification of Network B (NoiseNet-S) and the hybrid noise suppressor.
// Build: see CMake target defb_noise_tests, or compile tests/noise_test.cpp
// together with Source/dsp/DeFeedbackEngine.cpp, Source/dsp/NoiseSuppressor.cpp,
// Source/ai/MaskModel.cpp, Source/ai/NeuralMaskModel.cpp and
// Source/ai/NoiseMaskModel.cpp (C++20, -I Source -I Source/ai -I tests).

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>
#include <string>
#include <vector>

#include "AllocationWatch.h"
#include "DeFeedbackEngine.h"
#include "NoiseMaskModel.h"
#include "NoiseReference.h"
#include "NoiseSuppressor.h"

namespace noiseref = defb::tests::noiseref;
using namespace defb;

static constexpr double kPi = 3.14159265358979323846;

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

struct PortableGaussian
{
    std::mt19937& rng;
    double spare = 0.0;
    bool hasSpare = false;
    explicit PortableGaussian (std::mt19937& r) : rng (r) {}

    float next()
    {
        if (hasSpare)
        {
            hasSpare = false;
            return (float) spare;
        }
        const double u1 = ((double) (rng() >> 8) + 0.5) / 16777216.0;
        const double u2 = ((double) (rng() >> 8) + 0.5) / 16777216.0;
        const double mag = std::sqrt (-2.0 * std::log (u1));
        const double angle = 2.0 * kPi * u2;
        spare = mag * std::sin (angle);
        hasSpare = true;
        return (float) (mag * std::cos (angle));
    }
};

static double rmsOf (const std::vector<float>& x, size_t from = 0, size_t to = 0)
{
    if (to == 0 || to > x.size())
        to = x.size();
    double sum = 0.0;
    for (size_t i = from; i < to; ++i)
        sum += (double) x[i] * x[i];
    return std::sqrt (sum / std::max<size_t> (1, to - from));
}

static double toneAmplitude (const std::vector<float>& x, double freq, double sr,
                             size_t from, size_t to)
{
    if (to > x.size())
        to = x.size();
    const double w = 2.0 * kPi * freq / sr;
    const double coeff = 2.0 * std::cos (w);
    double s1 = 0.0, s2 = 0.0;
    for (size_t i = from; i < to; ++i)
    {
        const double s0 = (double) x[i] + coeff * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    const double re = s1 - s2 * std::cos (w);
    const double im = s2 * std::sin (w);
    return std::sqrt (re * re + im * im) * 2.0 / (double) std::max<size_t> (1, to - from);
}

// ---------------------------------------------------------------------------
static void testNoiseNetReference()
{
    std::printf ("\nNoiseNet-S (eingebettetes Netz B)\n");

    std::vector<float> patch ((size_t) ai::kPatchSize, 0.0f);
    std::vector<float> presence ((size_t) ai::kNumBands, 0.0f);
    float maxDiff = 0.0f;
    float maxClipDiff = 0.0f;

    for (int p = 0; p < noiseref::kCount; ++p)
    {
        for (int t = 0; t < noiseref::kFrames; ++t)
            for (int b = 0; b < noiseref::kBands; ++b)
                patch[(size_t) b * Engine::kPatchFrames + (size_t) (t * noiseref::kStride)]
                    = noiseref::kInput[p][t][b];

        float clip = 0.0f;
        check (ai::inferNoiseNet (patch.data(), presence.data(), clip),
               "C++-Inferenz auf Referenzpatch");

        for (int b = 0; b < noiseref::kBands; ++b)
            maxDiff = std::max (maxDiff, std::abs (presence[(size_t) b] - noiseref::kPresence[p][b]));

        maxClipDiff = std::max (maxClipDiff, std::abs (clip - noiseref::kNoiseClip[p]));
    }

    char buf[160];
    std::snprintf (buf, sizeof buf, "max presence diff=%.2e, max clip diff=%.2e",
                   (double) maxDiff, (double) maxClipDiff);
    check (maxDiff < 5.0e-4f, "C++-Inferenz entspricht PyTorch (Praesenz)", buf);
    check (maxClipDiff < 5.0e-4f, "C++-Inferenz entspricht PyTorch (Noise-Clip)", buf);

    // Inference budget (CPU time over 7 x 20 calls, one worker thread)
    constexpr int batches = 7, perBatch = 20;
    double samples[batches] {};
    float clip = 0.0f;

    for (int b = 0; b < batches; ++b)
    {
        const std::clock_t start = std::clock();
        for (int i = 0; i < perBatch; ++i)
            ai::inferNoiseNet (patch.data(), presence.data(), clip);
        samples[b] = (double) (std::clock() - start) / (double) CLOCKS_PER_SEC * 1000.0 / perBatch;
    }
    std::sort (samples, samples + batches);
    const float p95 = (float) samples[(batches * 95) / 100];
    std::snprintf (buf, sizeof buf, "p95=%.2f ms/Patch (CPU-Zeit)", (double) p95);
    check (p95 < 10.0f, "Inferenzbudget NoiseNet-S < 10 ms", buf);

    check (! ai::inferNoiseNet (nullptr, presence.data(), clip), "nullptr liefert false");
}

// ---------------------------------------------------------------------------
static void testIdentityReconstruction()
{
    std::printf ("\nNoiseSuppressor: Rekonstruktion, Daempfung, Latenz\n");
    const double sr = 48000.0;
    const int total = 48000;

    // Presence = 1 everywhere -> 0 dB target gain -> exact delayed copy.
    {
        NoiseSuppressor ns;
        ns.prepare (sr);
        ns.setParameters ({ 12.0f, NoiseMode::speech });

        ai::NoiseMask mask {};
        for (float& v : mask.presence)
            v = 1.0f;
        mask.timestampMs = ai::nowMs();

        std::vector<float> in ((size_t) total), out ((size_t) total);
        for (int i = 0; i < total; ++i)
        {
            in[(size_t) i] = 0.25f * (float) std::sin (2.0 * kPi * 997.0 * (double) i / sr)
                           + 0.08f * (float) std::sin (2.0 * kPi * 4300.0 * (double) i / sr);
            out[(size_t) i] = in[(size_t) i];
        }

        // Post the mask right before the block loop and refresh it every block
        // like the AI worker would.
        for (int start = 0; start < total; start += 256)
        {
            mask.timestampMs = ai::nowMs();
            ns.postAiMask (mask);
            ns.process (out.data() + start, nullptr, std::min (256, total - start));
        }

        const int lat = NoiseSuppressor::kLatencySamples;
        double maxErr = 0.0;
        for (int i = lat + 4096; i < total; ++i)
            maxErr = std::max (maxErr, std::abs ((double) out[(size_t) i] - (double) in[(size_t) (i - lat)]));

        char buf[160];
        std::snprintf (buf, sizeof buf, "Latenz=%d Samples, max Fehler=%.2e",
                       lat, maxErr);
        check (maxErr < 2.0e-3, "Einheitsgain rekonstruiert das Signal verzoegert exakt", buf);
        check (ns.getLatencySamples() == NoiseSuppressor::kLatencySamples, "Latenz = ein STFT-Frame (2047 Samples)");
        check (std::abs (ns.getLatencyMs() - 42.65f) < 0.1f, "Latenz bei 48 kHz ~42,65 ms");

        ns.setParameters ({ 0.0f, NoiseMode::speech });
        check (ns.getLatencySamples() == 0, "Bypass hat 0 Samples Latenz");
    }

    // Presence = 0 everywhere -> 12 dB attenuation after smoothing settles.
    {
        NoiseSuppressor ns;
        ns.prepare (sr);
        ns.setParameters ({ 12.0f, NoiseMode::speech });

        ai::NoiseMask mask {};
        for (float& v : mask.presence)
            v = 0.0f;
        mask.timestampMs = ai::nowMs();

        std::vector<float> tone ((size_t) total);
        for (int i = 0; i < total; ++i)
            tone[(size_t) i] = 0.2f * (float) std::sin (2.0 * kPi * 1000.0 * (double) i / sr);
        std::vector<float> out = tone;

        for (int start = 0; start < total; start += 256)
        {
            mask.timestampMs = ai::nowMs();
            ns.postAiMask (mask);
            ns.process (out.data() + start, nullptr, std::min (256, total - start));
        }

        const double before = toneAmplitude (tone, 1000.0, sr, 4096, 16000);
        const double after  = toneAmplitude (out, 1000.0, sr, 36000, total);
        const double reductionDb = 20.0 * std::log10 (std::max (after, 1e-9) / std::max (before, 1e-9));

        char buf[160];
        std::snprintf (buf, sizeof buf, "%.2f dB bei 12 dB Sollwert", reductionDb);
        check (std::abs (reductionDb + 12.0) < 1.5, "Praesenz 0 senkt um die eingestellte Tiefe", buf);
    }

    // Mode protection: music mode leaves a band with any presence untouched.
    {
        NoiseSuppressor ns;
        ns.prepare (sr);
        ns.setParameters ({ 12.0f, NoiseMode::music });

        ai::NoiseMask mask {};
        for (float& v : mask.presence)
            v = 0.30f; // any wanted-source evidence
        std::vector<float> in ((size_t) total), out ((size_t) total);
        for (int i = 0; i < total; ++i)
        {
            in[(size_t) i] = 0.2f * (float) std::sin (2.0 * kPi * 1000.0 * (double) i / sr);
            out[(size_t) i] = in[(size_t) i];
        }
        for (int start = 0; start < total; start += 256)
        {
            mask.timestampMs = ai::nowMs();
            ns.postAiMask (mask);
            ns.process (out.data() + start, nullptr, std::min (256, total - start));
        }
        const double before = toneAmplitude (in, 1000.0, sr, 4096, 16000);
        const double after  = toneAmplitude (out, 1000.0, sr, 36000, total);
        const double db = 20.0 * std::log10 (std::max (after, 1e-9) / std::max (before, 1e-9));
        char buf[160];
        std::snprintf (buf, sizeof buf, "%.2f dB", db);
        check (db > -0.5, "Musik-Modus schuetzt Baender mit Quellsignal", buf);
    }

    // Classical fallback: no AI mask, stationary noise gets attenuated.
    {
        NoiseSuppressor ns;
        ns.prepare (sr);
        ns.setParameters ({ 12.0f, NoiseMode::speech });

        std::mt19937 rng (1234);
        PortableGaussian g (rng);
        const int len = (int) (sr * 8.0);
        std::vector<float> in ((size_t) len), out ((size_t) len);
        for (int i = 0; i < len; ++i)
            in[(size_t) i] = out[(size_t) i] = 0.05f * g.next();

        for (int start = 0; start < len; start += 512)
            ns.process (out.data() + start, nullptr, std::min (512, len - start));

        const double before = rmsOf (in, (size_t) (sr * 0.5), (size_t) (sr * 1.5));
        const double after  = rmsOf (out, (size_t) (sr * 6.0), (size_t) (sr * 8.0));
        const double db = 20.0 * std::log10 (std::max (after, 1e-9) / std::max (before, 1e-9));
        char buf[160];
        std::snprintf (buf, sizeof buf, "%.1f dB nach 6 s Rauschen (ohne KI-Maske)", db);
        check (db < -3.0, "Klassischer Fallback unterdrueckt stationaeres Rauschen", buf);
        check (! ns.isUsingAiMask(), "Fallback nutzt keine KI-Maske");
    }
}

// ---------------------------------------------------------------------------
static void testEngineIntegration()
{
    std::printf ("\nEngine-Integration: Netz B und Latenz\n");
    const double sr = 48000.0;
    const int total = (int) (sr * 3.0);

    Engine engine;
    Parameters p;
    p.mode = Mode::Hunt;
    p.musicGuard = true;
    p.noiseReductionDb = 0.0f;
    engine.setParameters (p);
    engine.prepare (sr, 512);

    check (engine.getNoiseLatencySamples() == 0, "Netz B aus: 0 Samples Latenz");

    p.noiseReductionDb = 12.0f;
    p.noiseMode = NoiseMode::speech;
    engine.setParameters (p);
    check (engine.getNoiseLatencySamples() == 2047, "Netz B an: 2047 Samples Latenz");

    // Tone + noise, AI presence zero in the tone band -> tone is reduced.
    std::vector<float> l ((size_t) total), r ((size_t) total);
    for (int i = 0; i < total; ++i)
        l[(size_t) i] = r[(size_t) i] = 0.2f * (float) std::sin (2.0 * kPi * 1000.0 * (double) i / sr);

    ai::NoiseMask mask {};
    for (float& v : mask.presence)
        v = 0.0f;

    for (int start = 0; start < total; start += 512)
    {
        mask.timestampMs = ai::nowMs();
        engine.postAiNoiseMask (mask);
        engine.process (l.data() + start, r.data() + start, std::min (512, total - start));
    }

    const double before = 0.2;
    const double after = toneAmplitude (l, 1000.0, sr, (size_t) (total - sr / 2), (size_t) total);
    const double db = 20.0 * std::log10 (std::max (after, 1e-9) / before);
    char buf[160];
    std::snprintf (buf, sizeof buf, "%.1f dB, KI-Maske aktiv=%d", db, engine.isNoiseUsingAiMask() ? 1 : 0);
    check (db < -8.0, "Engine wendet Netz-B-Daempfung an", buf);
    check (engine.isNoiseUsingAiMask(), "Engine nutzt die frische KI-Maske");

    // No allocation while the noise stage is active.
    {
        std::vector<float> a (512, 0.02f), b (512, 0.02f);
        int allocations = 0;
        {
            defb_test::Watch watch;
            for (int i = 0; i < 10; ++i)
            {
                mask.timestampMs = ai::nowMs();
                engine.postAiNoiseMask (mask);
                engine.process (a.data(), b.data(), 512);
            }
            allocations = watch.count();
        }
        std::snprintf (buf, sizeof buf, "Allokationen=%d", allocations);
        check (allocations == 0, "Engine mit aktivem NoiseSuppressor allokiert nicht", buf);
    }

    // Analyze mode must not touch the audio even with noise reduction enabled.
    {
        Engine an;
        Parameters q;
        q.mode = Mode::Analyze;
        q.noiseReductionDb = 12.0f;
        an.setParameters (q);
        an.prepare (sr, 512);

        std::vector<float> in (4096), out (4096);
        for (size_t i = 0; i < in.size(); ++i)
            in[i] = out[i] = (float) std::sin (2.0 * kPi * 700.0 * (double) i / sr);
        for (size_t i = 0; i < out.size(); i += 512)
            an.process (out.data() + i, nullptr, std::min<size_t> (512, out.size() - i));

        bool identical = true;
        for (size_t i = 0; i < out.size(); ++i)
            identical = identical && out[i] == in[i];
        check (identical, "Analyze-Modus bleibt bei aktivem Netz B bit-exakt");
    }
}

// ---------------------------------------------------------------------------
// Band mid frequencies of the suppressor (same mel map as NoiseSuppressor).
static std::vector<float> bandPresence (double sr, double loHz, double hiHz, float value)
{
    const double fLow  = std::min (100.0, sr * 0.4);
    const double fHigh = std::min (16000.0, sr * 0.45);
    const auto mel = [] (double f) { return 2595.0 * std::log10 (1.0 + f / 700.0); };
    const auto hzMel = [] (double m) { return 700.0 * (std::pow (10.0, m / 2595.0) - 1.0); };
    const double mLow  = mel (fLow);
    const double mHigh = mel (fHigh);

    std::vector<float> presence ((size_t) NoiseSuppressor::kNumBands, 0.0f);

    for (int b = 0; b < NoiseSuppressor::kNumBands; ++b)
    {
        const double mid = 0.5 * (hzMel (mLow + (mHigh - mLow) * (double) b / (double) NoiseSuppressor::kNumBands)
                                + hzMel (mLow + (mHigh - mLow) * (double) (b + 1) / (double) NoiseSuppressor::kNumBands));
        if (mid >= loHz && mid <= hiHz)
            presence[(size_t) b] = value;
    }

    return presence;
}

static void runSuppressor (NoiseSuppressor& ns, const std::vector<float>& in,
                           std::vector<float>& out, const std::vector<float>& presence)
{
    ai::NoiseMask mask {};
    for (int b = 0; b < ai::kNumBands; ++b)
        mask.presence[(size_t) b] = presence[(size_t) b];

    out = in;

    for (int start = 0; start < (int) in.size(); start += 256)
    {
        mask.timestampMs = ai::nowMs();
        ns.postAiMask (mask);
        ns.process (out.data() + start, nullptr, std::min (256, (int) in.size() - start));
    }
}

static double toneDbChange (double sr, NoiseMode mode, float reductionDb, float presenceValue)
{
    const int total = (int) (sr * 3.0);
    NoiseSuppressor ns;
    ns.prepare (sr);
    ns.setParameters ({ reductionDb, mode });

    const auto presence = bandPresence (sr, 0.0, sr, presenceValue);
    std::vector<float> in ((size_t) total), out;
    for (int i = 0; i < total; ++i)
        in[(size_t) i] = 0.2f * (float) std::sin (2.0 * kPi * 1000.0 * (double) i / sr);

    runSuppressor (ns, in, out, presence);

    const double before = toneAmplitude (in, 1000.0, sr, 4096, 16000);
    const double after  = toneAmplitude (out, 1000.0, sr, (size_t) (total - sr / 2), (size_t) total);
    return 20.0 * std::log10 (std::max (after, 1e-9) / std::max (before, 1e-9));
}

static void testVoiceProtectionAndLatency()
{
    std::printf ("\nStimmschutz, Latenz-API, Reaktivierung\n");
    const double sr = 48000.0;
    const int total = (int) (sr * 3.0);
    char buf[200];

    // Voice protection: speech mode, 12 dB, presence 0.9 in the voice band
    // (300..3300 Hz) and 0 elsewhere. The voice tone must stay untouched while
    // the tone in a noise-only band is attenuated.
    {
        NoiseSuppressor ns;
        ns.prepare (sr);
        ns.setParameters ({ 12.0f, NoiseMode::speech });

        const auto presence = bandPresence (sr, 300.0, 3300.0, 0.9f);
        std::vector<float> in ((size_t) total), out;
        for (int i = 0; i < total; ++i)
        {
            const double t = (double) i / sr;
            in[(size_t) i] = 0.2f * (float) std::sin (2.0 * kPi * 1000.0 * t)
                           + 0.2f * (float) std::sin (2.0 * kPi * 7500.0 * t);
        }

        runSuppressor (ns, in, out, presence);

        const double voiceBefore = toneAmplitude (in, 1000.0, sr, 4096, 16000);
        const double voiceAfter  = toneAmplitude (out, 1000.0, sr, (size_t) (total - sr / 2), (size_t) total);
        const double voiceDb = 20.0 * std::log10 (std::max (voiceAfter, 1e-9) / std::max (voiceBefore, 1e-9));
        std::snprintf (buf, sizeof buf, "%.2f dB bei 1 kHz (Presence 0,9)", voiceDb);
        check (std::abs (voiceDb) < 0.3, "Stimmband (Presence 0,9) bleibt unangetastet", buf);

        const double noiseBefore = toneAmplitude (in, 7500.0, sr, 4096, 16000);
        const double noiseAfter  = toneAmplitude (out, 7500.0, sr, (size_t) (total - sr / 2), (size_t) total);
        const double noiseDb = 20.0 * std::log10 (std::max (noiseAfter, 1e-9) / std::max (noiseBefore, 1e-9));
        std::snprintf (buf, sizeof buf, "%.2f dB bei 7,5 kHz (Presence 0)", noiseDb);
        check (noiseDb < -9.0, "Rauschband ohne Presence wird weiter gedaempft", buf);
    }

    // Smooth voice-protection curve (Speech threshold 0.85, quadratic weight):
    // presence 0.5 -> 12 * (1 - 0.5/0.85)^2 = 2.03 dB.
    {
        const double db = toneDbChange (sr, NoiseMode::speech, 12.0f, 0.5f);
        std::snprintf (buf, sizeof buf, "%.2f dB (Soll ~-2,0 dB)", db);
        check (std::abs (db + 2.0) < 0.6, "Speech: Presence 0,5 wird nur leicht gedaempft", buf);
    }

    // Vocals threshold 0.50: presence 0.5 is fully protected.
    {
        const double db = toneDbChange (sr, NoiseMode::vocals, 12.0f, 0.5f);
        std::snprintf (buf, sizeof buf, "%.2f dB", db);
        check (std::abs (db) < 0.3, "Vocals: Presence 0,5 bleibt vollstaendig geschuetzt", buf);
    }

    // Vocals: presence 0.1 -> 12 * 0.8 * (1 - 0.1/0.5)^2 = 6.14 dB.
    {
        const double db = toneDbChange (sr, NoiseMode::vocals, 12.0f, 0.1f);
        std::snprintf (buf, sizeof buf, "%.2f dB (Soll ~-6,1 dB)", db);
        check (std::abs (db + 6.1) < 0.8, "Vocals: Presence 0,1 folgt der Schutz-Kurve", buf);
    }

    // Effective latency API of the engine: only Hunt/Dynamic with reduction
    // enabled run the noise stage and add latency.
    {
        Engine engine;
        engine.prepare (sr, 256);

        Parameters q;
        q.mode = Mode::Hunt;
        q.noiseReductionDb = 12.0f;
        engine.setParameters (q);
        check (engine.isNoiseStageActive() && engine.getNoiseLatencySamples() == 2047
               && std::abs (engine.getNoiseLatencyMs() - 42.65f) < 0.1f,
               "Hunt mit 12 dB: Stufe aktiv, 2047 Samples (42,65 ms)");

        q.mode = Mode::Dynamic;
        engine.setParameters (q);
        check (engine.isNoiseStageActive() && engine.getNoiseLatencySamples() == 2047,
               "Dynamic mit 12 dB: Stufe aktiv, 2047 Samples");

        q.mode = Mode::Analyze;
        engine.setParameters (q);
        const bool analyzeZero = ! engine.isNoiseStageActive() && engine.getNoiseLatencySamples() == 0;
        q.mode = Mode::Manual;
        engine.setParameters (q);
        const bool manualZero = ! engine.isNoiseStageActive() && engine.getNoiseLatencySamples() == 0;
        check (analyzeZero && manualZero, "Analyze und Manual: Stufe inaktiv, 0 Samples Latenz");

        q.mode = Mode::Hunt;
        q.noiseReductionDb = 0.0f;
        engine.setParameters (q);
        check (! engine.isNoiseStageActive() && engine.getNoiseLatencySamples() == 0,
               "Hunt mit 0 dB: Stufe inaktiv, 0 Samples Latenz");
    }

    // Hunt -> Analyze -> Hunt must not replay audio buffered before the pause.
    {
        Engine engine;
        engine.prepare (sr, 256);

        Parameters q;
        q.mode = Mode::Hunt;
        q.noiseReductionDb = 12.0f;
        engine.setParameters (q);

        std::vector<float> l (256), r (256);
        std::vector<float> silence (256, 0.0f), out;

        for (int block = 0; block < 188; ++block) // ~1 s of 1 kHz at 0.25
        {
            for (int i = 0; i < 256; ++i)
            {
                const int n = block * 256 + i;
                l[(size_t) i] = r[(size_t) i] = 0.25f * (float) std::sin (2.0 * kPi * 1000.0 * (double) n / sr);
            }
            engine.process (l.data(), r.data(), 256);
        }

        q.mode = Mode::Analyze;
        engine.setParameters (q);
        engine.process (silence.data(), silence.data(), 256);
        engine.process (silence.data(), silence.data(), 256);

        q.mode = Mode::Hunt;
        engine.setParameters (q);

        float maxAbs = 0.0f;
        std::vector<float> zero (256, 0.0f);
        for (int block = 0; block < 16; ++block)
        {
            std::vector<float> a = zero, b = zero;
            engine.process (a.data(), b.data(), 256);
            for (int i = 0; i < 256; ++i)
                maxAbs = std::max (maxAbs, std::max (std::abs (a[(size_t) i]), std::abs (b[(size_t) i])));
        }

        std::snprintf (buf, sizeof buf, "max Pegel nach Reaktivierung=%.2e", (double) maxAbs);
        check (maxAbs < 1.0e-6f, "Reaktivierung nach Analyze liefert kein altes Audio", buf);
    }
}

int main()
{
    std::printf ("De-Feedback NoiseNet-S / NoiseSuppressor Tests\n==============================================\n");
    check (defb_test::watchWorks(), "AllocationWatch erkennt eine Allokation (Positivkontrolle)");

    testNoiseNetReference();
    testIdentityReconstruction();
    testEngineIntegration();
    testVoiceProtectionAndLatency();

    std::printf ("\n-----------------------------\n");
    std::printf ("%d Checks, %d Fehler\n", gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}
