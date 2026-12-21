#pragma once

#include <cstdint>

#include "AiTypes.h"

namespace defb::ai
{

// Network B: compact causal NoiseNet-S v2 (see training/train_noise.py).
//
// Input: the same 64 x 256 patch the feedback model receives (band-major,
// newest frame last, normalised dB 0..1).
// Output: per-band probability [0..1] that a wanted source (speech, singing or
// music) is present in that band, and the probability that the whole patch is
// noise only. Presence and clip outputs are temperature-calibrated on the
// validation split (baked into the embedded weights). The DSP stage
// (NoiseSuppressor) converts presence into smooth band gains; the network never
// reconstructs audio and never runs on the audio thread.
inline constexpr int kNoiseModelNeural = 4;
inline constexpr float kNoiseMaskStaleMs = 500.0f;

struct NoiseMask
{
    float presence[kNumBands] {};
    float noiseClipProbability = 0.5f;
    int64_t timestampMs = 0;
};

// Allocation-free float32 inference from the embedded weights in
// Source/ai/NoiseWeights.h. Safe to call from the AI worker thread only.
// Returns false for null pointers.
bool inferNoiseNet (const float* patch, float* bandPresence, float& noiseClipProbability) noexcept;

} // namespace defb::ai
