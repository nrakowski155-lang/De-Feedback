#include "NoiseMaskModel.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "NoiseWeights.h"

namespace defb::ai
{

namespace
{

// Same architecture family as ResonanceNet-S (Source/ai/NeuralMaskModel.cpp),
// with the weights of Network B. Written separately so the two models have
// independent contracts and can be replaced or retrained independently.
inline float sigmoid (float x) noexcept
{
    return 1.0f / (1.0f + std::exp (-x));
}

} // namespace

bool inferNoiseNet (const float* patch, float* bandPresence, float& noiseClipProbability) noexcept
{
    if (patch == nullptr || bandPresence == nullptr)
        return false;

    static_assert (noise::kFrames == 64 && noise::kBands == 64 && noise::kChannels == 16,
                   "NoiseNet-S contract drifted from training/train_noise.py");

    std::array<float, noise::kBands> bandIn {};
    std::array<float, noise::kBands> bandDelta {};
    std::array<float, noise::kChannels * noise::kBands> h1 {};
    std::array<float, noise::kChannels * noise::kBands> h2 {};
    std::array<float, noise::kFrames * noise::kChannels * noise::kBands> feature {};

    for (int t = 0; t < noise::kFrames; ++t)
    {
        const int frame = t * noise::kFrameStride;
        const int older = (t >= 32) ? (t - 32) * noise::kFrameStride : -1;

        for (int b = 0; b < noise::kBands; ++b)
        {
            bandIn[(size_t) b] = patch[(size_t) b * (size_t) kPatchFrames + (size_t) frame];
            bandDelta[(size_t) b] = older >= 0
                ? bandIn[(size_t) b] - patch[(size_t) b * (size_t) kPatchFrames + (size_t) older]
                : 0.0f;
        }

        for (int c = 0; c < noise::kChannels; ++c)
            for (int b = 0; b < noise::kBands; ++b)
            {
                float acc = noise::kConv1B[c];

                for (int k = 0; k < 3; ++k)
                {
                    const int src = b + k - 1;

                    if (src >= 0 && src < noise::kBands)
                    {
                        acc += noise::kConv1W[((size_t) c * 2) * 3 + (size_t) k] * bandIn[(size_t) src];
                        acc += noise::kConv1W[((size_t) c * 2 + 1) * 3 + (size_t) k] * bandDelta[(size_t) src];
                    }
                }

                h1[(size_t) c * noise::kBands + (size_t) b] = std::max (0.0f, acc);
            }

        for (int c = 0; c < noise::kChannels; ++c)
            for (int b = 0; b < noise::kBands; ++b)
            {
                float acc = noise::kConv2B[c];

                for (int i = 0; i < noise::kChannels; ++i)
                    for (int k = 0; k < 3; ++k)
                    {
                        const int src = b + k - 1;

                        if (src >= 0 && src < noise::kBands)
                            acc += noise::kConv2W[((size_t) c * noise::kChannels + (size_t) i) * 3 + (size_t) k]
                                 * h1[(size_t) i * noise::kBands + (size_t) src];
                    }

                h2[(size_t) c * noise::kBands + (size_t) b] = std::max (0.0f, acc);
            }

        for (int c = 0; c < noise::kChannels; ++c)
            for (int b = 0; b < noise::kBands; ++b)
                feature[((size_t) t * noise::kChannels + (size_t) c) * noise::kBands + (size_t) b]
                    = h2[(size_t) c * noise::kBands + (size_t) b];
    }

    std::array<float, noise::kHidden> h {};
    std::array<float, 3 * noise::kHidden> gateIn {};
    std::array<float, 3 * noise::kHidden> gateHid {};

    for (int t = 0; t < noise::kFrames; ++t)
    {
        const float* x = feature.data() + (size_t) t * (size_t) (noise::kChannels * noise::kBands);

        for (int g = 0; g < 3 * noise::kHidden; ++g)
        {
            float a = noise::kGruBih[(size_t) g];
            float b = noise::kGruBhh[(size_t) g];

            for (int i = 0; i < noise::kChannels * noise::kBands; ++i)
                a += noise::kGruWih[(size_t) g * (noise::kChannels * noise::kBands) + (size_t) i] * x[(size_t) i];

            for (int j = 0; j < noise::kHidden; ++j)
                b += noise::kGruWhh[(size_t) g * noise::kHidden + (size_t) j] * h[(size_t) j];

            gateIn[(size_t) g] = a;
            gateHid[(size_t) g] = b;
        }

        for (int j = 0; j < noise::kHidden; ++j)
        {
            const float r = sigmoid (gateIn[(size_t) j] + gateHid[(size_t) j]);
            const float z = sigmoid (gateIn[(size_t) (noise::kHidden + j)]
                                   + gateHid[(size_t) (noise::kHidden + j)]);
            const float n = std::tanh (gateIn[(size_t) (2 * noise::kHidden + j)]
                                     + r * gateHid[(size_t) (2 * noise::kHidden + j)]);
            h[(size_t) j] = (1.0f - z) * n + z * h[(size_t) j];
        }
    }

    for (int b = 0; b < noise::kBands; ++b)
    {
        float acc = noise::kPresenceB[b];

        for (int j = 0; j < noise::kHidden; ++j)
            acc += noise::kPresenceW[(size_t) b * noise::kHidden + (size_t) j] * h[(size_t) j];

        bandPresence[b] = sigmoid (acc);
    }

    float clipAcc = noise::kClipB[0];

    for (int j = 0; j < noise::kHidden; ++j)
        clipAcc += noise::kClipW[j] * h[(size_t) j];

    noiseClipProbability = sigmoid (clipAcc);
    return true;
}

} // namespace defb::ai
