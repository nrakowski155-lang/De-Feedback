#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

#include "../ai/AiTypes.h"
#include "../ai/NoiseMaskModel.h"
#include "../ai/SpscQueue.h"
#include "Fft.h"

namespace defb
{

enum class NoiseMode : int
{
    speech = 0, // full reduction, protects consonants
    vocals = 1, // gentler, keeps breath and sustain
    music  = 2  // most conservative: only clearly noise-only bands
};

struct NoiseParameters
{
    float reductionDb = 0.0f; // 0 = bypass, up to 24 dB of maximum attenuation
    NoiseMode mode = NoiseMode::speech;
};

// Hybrid noise suppressor: neural presence mask + classical smoothing and
// minimum-statistics fallback.
//
// The neural network (Source/ai/NoiseMaskModel.cpp) only decides where a
// wanted source is present. This stage turns that into smooth band gains and
// performs the attenuation with a causal STFT overlap-add:
//
//   * 2048-point periodic Hann analysis + synthesis, hop 256 (5.33 ms @ 48 kHz)
//   * gain is smoothed over time per bin (fast down, slow up -> no pumping)
//   * gain floor is the configured reduction; the stage never amplifies
//   * without a fresh neural mask a classical minimum-statistics detector
//     keeps the stage working (DSP fallback)
//   * voice protection: presence above the mode threshold (Speech 0.85,
//     Vocals 0.50, Music 0.25) leaves a band untouched; below it the cut
//     follows a smooth quadratic curve, so wanted signal is never dulled
//   * modes limit the attenuation (Speech 100 %, Vocals 80 %, Music 50 %)
//
// Latency: one STFT frame (kFftSize - 1 = 2047 samples) when enabled, 0 when
// disabled or when reductionDb is 0. The latency is exact and reported by
// getLatencySamples(); it does not change while the stage is enabled.
//
// Real-time rules: no allocation, no locks, no I/O in process(). The AI worker
// posts masks through a lock-free SPSC queue; stale masks are ignored.
class NoiseSuppressor
{
public:
    static constexpr int kOrder = 11;
    static constexpr int kFftSize = 1 << kOrder;  // 2048
    static constexpr int kHop = 256;
    static constexpr int kNumBins = kFftSize / 2 + 1;
    static constexpr int kNumBands = ai::kNumBands; // 64
    static constexpr int kLatencySamples = kFftSize - 1; // 2047 samples = 42.65 ms @ 48 kHz

    NoiseSuppressor();

    void prepare (double sampleRate);
    void reset() noexcept;
    void setParameters (const NoiseParameters& p) noexcept;
    NoiseParameters getParameters() const noexcept { return params_; }

    bool isEnabled() const noexcept { return enabled_; }
    int getLatencySamples() const noexcept { return enabled_ ? kLatencySamples : 0; }
    float getLatencyMs() const noexcept
    {
        return enabled_ ? (float) ((double) kLatencySamples * 1000.0 / sampleRate_) : 0.0f;
    }

    // AI worker thread only.
    void postAiMask (const ai::NoiseMask& mask) noexcept;

    // Audio thread. Applies the stage in place. Does nothing when disabled.
    void process (float* left, float* right, int numSamples) noexcept;

    // Last frame diagnostics (written by the audio thread, read by the UI).
    float getLastReductionDb() const noexcept
    {
        return lastReductionDb_.load (std::memory_order_relaxed);
    }
    bool isUsingAiMask() const noexcept
    {
        return usingAiMask_.load (std::memory_order_relaxed);
    }

    // Exposed for the unit test: process one frame's spectrum with explicit
    // band gains (no AI). Only call while not processing audio.
    static float overlapAddNormalisation (const float* window) noexcept;

    // Centre frequency of a mel band in Hz (same map the stage uses).
    float getBandCentreHz (int band) const noexcept
    {
        return band >= 0 && band < kNumBands ? bandFreq_[(size_t) band] : 0.0f;
    }

private:
    void processFrame() noexcept;
    void absorbMask() noexcept;
    void buildBandMap() noexcept;

    double sampleRate_ = 48000.0;
    NoiseParameters params_ {};
    bool enabled_ = false;

    Fft fft_ { kOrder };
    std::array<float, kFftSize> window_ {};
    float olaNorm_ = 1.0f / 3.0f;

    // input history ring (newest sample at inPos_-1)
    std::array<float, kFftSize> inL_ {};
    std::array<float, kFftSize> inR_ {};
    int inPos_ = 0;
    int hopCount_ = 0;
    int64_t absPos_ = 0;

    // overlap-add accumulation rings, indexed by absolute sample position mod N
    std::array<float, kFftSize> olaL_ {};
    std::array<float, kFftSize> olaR_ {};

    std::array<float, kFftSize> re_ {};
    std::array<float, kFftSize> im_ {};
    std::array<float, kFftSize> re2_ {};
    std::array<float, kFftSize> im2_ {};

    std::array<int, kNumBands> bandLo_ {};
    std::array<int, kNumBands> bandHi_ {};
    std::array<int, kNumBins> binBand_ {};
    std::array<float, kNumBands> bandFreq_ {};

    std::array<float, kNumBands> noiseFloorDb_ {}; // classical detector
    std::array<float, kNumBins> binGainDb_ {};     // smoothed gain per bin
    std::array<float, kNumBins> db_ {};

    ai::SpscQueue<ai::NoiseMask, 4> maskQueue_ {};
    ai::NoiseMask latestMask_ {};
    bool haveMask_ = false;
    bool maskFresh_ = false;
    int64_t maskStampMs_ = 0;

    std::atomic<float> lastReductionDb_ { 0.0f };
    std::atomic<bool> usingAiMask_ { false };
};

} // namespace defb
