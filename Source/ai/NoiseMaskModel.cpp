#include "NoiseMaskModel.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "NoiseWeights.h"

namespace defb::ai
{

namespace
{

// NoiseNet-S v2: four-feature spectral CNN + squeeze-excitation + local per-band
// skip head + causal GRU over 64 frames. The exported weights already include
// the validation temperature scaling, so this code is the exact float32
// counterpart of training/train_noise.py.
inline float sigmoid (float x) noexcept
{
    return 1.0f / (1.0f + std::exp (-x));
}

} // namespace

bool inferNoiseNet (const float* patch, float* bandPresence, float& noiseClipProbability) noexcept
{
    if (patch == nullptr || bandPresence == nullptr)
        return false;

    static_assert (noise::kWeightsVersion == 2,
                   "NoiseNet-S weights do not match this inference implementation");
    static_assert (noise::kFrames == 64 && noise::kBands == 64 && noise::kChannels == 16
                   && noise::kHidden == 32 && noise::kSeHidden == 8 && noise::kInputChannels == 4,
                   "NoiseNet-S v2 contract drifted from training/train_noise.py");

    constexpr int B = noise::kBands;
    constexpr int C = noise::kChannels;
    constexpr int H = noise::kHidden;
    constexpr int S = noise::kSeHidden;
    constexpr int T = noise::kFrames;

    // 256 KB feature buffer kept off the thread stack (still zero allocation
    // after thread start; only the single AI worker thread calls this).
    thread_local std::array<float, (size_t) T * C * B> feature {};
    thread_local std::array<float, (size_t) C * B> h1 {};
    thread_local std::array<float, (size_t) C * B> h2 {};
    thread_local std::array<float, (size_t) C * B> h4 {};

    std::array<float, (size_t) 4 * B> inp {};
    std::array<float, (size_t) B> level {};
    std::array<float, (size_t) B> localMean {};

    for (int t = 0; t < T; ++t)
    {
        const int frame = t * noise::kFrameStride;
        const int older8  = (t >= 8)  ? (t - 8)  * noise::kFrameStride : -1;
        const int older32 = (t >= 32) ? (t - 32) * noise::kFrameStride : -1;

        for (int b = 0; b < B; ++b)
            level[(size_t) b] = patch[(size_t) b * (size_t) kPatchFrames + (size_t) frame];

        // Local mean over b-4..b+4 with zero padding, divisor fixed at 9.
        for (int b = 0; b < B; ++b)
        {
            float sum = 0.0f;

            for (int k = 0; k < 9; ++k)
            {
                const int src = b + k - 4;

                if (src >= 0 && src < B)
                    sum += level[(size_t) src];
            }

            localMean[(size_t) b] = sum / 9.0f;
        }

        for (int b = 0; b < B; ++b)
        {
            const float lv = level[(size_t) b];
            inp[(size_t) 0 * (size_t) B + (size_t) b] = lv;
            inp[(size_t) 1 * (size_t) B + (size_t) b] = older8 >= 0
                ? lv - patch[(size_t) b * (size_t) kPatchFrames + (size_t) older8]
                : 0.0f;
            inp[(size_t) 2 * (size_t) B + (size_t) b] = older32 >= 0
                ? lv - patch[(size_t) b * (size_t) kPatchFrames + (size_t) older32]
                : 0.0f;
            inp[(size_t) 3 * (size_t) B + (size_t) b] = lv - localMean[(size_t) b];
        }

        // conv1: 4 -> C, kernel 3 over bands, ReLU
        for (int c = 0; c < C; ++c)
            for (int b = 0; b < B; ++b)
            {
                float acc = noise::kConv1B[c];

                for (int ch = 0; ch < 4; ++ch)
                    for (int k = 0; k < 3; ++k)
                    {
                        const int src = b + k - 1;

                        if (src >= 0 && src < B)
                            acc += noise::kConv1W[((size_t) c * 4 + (size_t) ch) * 3 + (size_t) k]
                                 * inp[(size_t) ch * (size_t) B + (size_t) src];
                    }

                h1[(size_t) c * (size_t) B + (size_t) b] = std::max (0.0f, acc);
            }

        // conv2: C -> C, kernel 3 over bands, ReLU
        for (int c = 0; c < C; ++c)
            for (int b = 0; b < B; ++b)
            {
                float acc = noise::kConv2B[c];

                for (int i = 0; i < C; ++i)
                    for (int k = 0; k < 3; ++k)
                    {
                        const int src = b + k - 1;

                        if (src >= 0 && src < B)
                            acc += noise::kConv2W[((size_t) c * C + (size_t) i) * 3 + (size_t) k]
                                 * h1[(size_t) i * (size_t) B + (size_t) src];
                    }

                h2[(size_t) c * (size_t) B + (size_t) b] = std::max (0.0f, acc);
            }

        // squeeze-and-excitation over frequency: one gate per channel and frame
        std::array<float, (size_t) C> squeeze {};
        std::array<float, (size_t) S> seHidden {};
        std::array<float, (size_t) C> gate {};

        for (int c = 0; c < C; ++c)
        {
            float mean = 0.0f;

            for (int b = 0; b < B; ++b)
                mean += h2[(size_t) c * (size_t) B + (size_t) b];

            squeeze[(size_t) c] = mean / (float) B;
        }

        for (int s = 0; s < S; ++s)
        {
            float acc = noise::kSe1B[s];

            for (int c = 0; c < C; ++c)
                acc += noise::kSe1W[(size_t) s * C + (size_t) c] * squeeze[(size_t) c];

            seHidden[(size_t) s] = std::max (0.0f, acc);
        }

        for (int c = 0; c < C; ++c)
        {
            float acc = noise::kSe2B[c];

            for (int s = 0; s < S; ++s)
                acc += noise::kSe2W[(size_t) c * S + (size_t) s] * seHidden[(size_t) s];

            gate[(size_t) c] = sigmoid (acc);
        }

        for (int c = 0; c < C; ++c)
        {
            const float g = gate[(size_t) c];

            for (int b = 0; b < B; ++b)
            {
                const float v = h2[(size_t) c * (size_t) B + (size_t) b] * g;
                h4[(size_t) c * (size_t) B + (size_t) b] = v;
                feature[((size_t) t * C + (size_t) c) * (size_t) B + (size_t) b] = v;
            }
        }
    }

    // Causal GRU over the 64 frames (input C*B = 1024, hidden 32).
    std::array<float, (size_t) H> h {};
    std::array<float, (size_t) 3 * H> gateIn {};
    std::array<float, (size_t) 3 * H> gateHid {};

    for (int t = 0; t < T; ++t)
    {
        const float* x = feature.data() + (size_t) t * (size_t) (C * B);

        for (int g = 0; g < 3 * H; ++g)
        {
            float a = noise::kGruBih[(size_t) g];
            float b = noise::kGruBhh[(size_t) g];

            for (int i = 0; i < C * B; ++i)
                a += noise::kGruWih[(size_t) g * (C * B) + (size_t) i] * x[(size_t) i];

            for (int j = 0; j < H; ++j)
                b += noise::kGruWhh[(size_t) g * H + (size_t) j] * h[(size_t) j];

            gateIn[(size_t) g] = a;
            gateHid[(size_t) g] = b;
        }

        for (int j = 0; j < H; ++j)
        {
            const float r = sigmoid (gateIn[(size_t) j] + gateHid[(size_t) j]);
            const float z = sigmoid (gateIn[(size_t) (H + j)] + gateHid[(size_t) (H + j)]);
            const float n = std::tanh (gateIn[(size_t) (2 * H + j)]
                                     + r * gateHid[(size_t) (2 * H + j)]);
            h[(size_t) j] = (1.0f - z) * n + z * h[(size_t) j];
        }
    }

    // Per-band output: global head from the last GRU state + local skip from
    // the last frame's per-band features.
    const float* lastFrame = feature.data() + (size_t) (T - 1) * (size_t) (C * B);

    for (int b = 0; b < B; ++b)
    {
        float acc = noise::kPresenceB[b] + noise::kSkipB[0];

        for (int j = 0; j < H; ++j)
            acc += noise::kPresenceW[(size_t) b * H + (size_t) j] * h[(size_t) j];

        for (int c = 0; c < C; ++c)
            acc += noise::kSkipW[(size_t) c] * lastFrame[(size_t) c * (size_t) B + (size_t) b];

        bandPresence[b] = sigmoid (acc);
    }

    float clipAcc = noise::kClipB[0];

    for (int j = 0; j < H; ++j)
        clipAcc += noise::kClipW[(size_t) j] * h[(size_t) j];

    noiseClipProbability = sigmoid (clipAcc);
    return true;
}

} // namespace defb::ai
