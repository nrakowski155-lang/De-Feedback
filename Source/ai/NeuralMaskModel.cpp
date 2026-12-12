#include "MaskModel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "NeuralWeights.h"

namespace defb::ai
{

namespace
{

// ---------------------------------------------------------------------------
// ResonanceNet-S: causal CNN over the 64 bands, GRU over 64 frames, two heads.
// The weights are the float32 output of training/train_neural.py, embedded at
// compile time. Inference is allocation-free after construction and safe to
// call from the single AI worker thread.
// ---------------------------------------------------------------------------
class NeuralMaskModel final : public MaskModel
{
public:
    NeuralMaskModel()
    {
        static_assert (neural::kParamCount > 90000, "unexpected weight file");
        feature_.resize ((size_t) neural::kFrames * (size_t) (neural::kChannels * neural::kBands));
    }

    const char* name() const noexcept override { return "ResonanceNet-S"; }
    int  kind() const noexcept override { return kModelNeural; }
    bool ready() const noexcept override { return true; }
    bool load (const std::string&) noexcept override { return true; }

    bool infer (const float* patch, float* bandMask, float& clipProbability) noexcept override
    {
        if (patch == nullptr || bandMask == nullptr)
            return false;

        encode (patch);
        runGru();

        for (int b = 0; b < neural::kBands; ++b)
        {
            float acc = neural::kMaskB[b];

            for (int j = 0; j < neural::kHidden; ++j)
                acc += neural::kMaskW[(size_t) b * neural::kHidden + (size_t) j] * h_[j];

            bandMask[b] = sigmoid (acc);
        }

        float clipAcc = neural::kClipB[0];

        for (int j = 0; j < neural::kHidden; ++j)
            clipAcc += neural::kClipW[j] * h_[j];

        clipProbability = sigmoid (clipAcc);
        return true;
    }

private:
    static float sigmoid (float x) noexcept
    {
        return 1.0f / (1.0f + std::exp (-x));
    }

    void encode (const float* patch) noexcept
    {
        std::array<float, neural::kBands> bandIn {};
        std::array<float, neural::kBands> bandDelta {};
        std::array<float, neural::kChannels * neural::kBands> h1 {};
        std::array<float, neural::kChannels * neural::kBands> h2 {};

        for (int t = 0; t < neural::kFrames; ++t)
        {
            const int frame = t * neural::kFrameStride;

            const int older = (t >= 32) ? (t - 32) * neural::kFrameStride : -1;

            for (int b = 0; b < neural::kBands; ++b)
            {
                bandIn[(size_t) b] = patch[(size_t) b * kPatchFrames + (size_t) frame];
                bandDelta[(size_t) b] = older >= 0
                    ? bandIn[(size_t) b] - patch[(size_t) b * kPatchFrames + (size_t) older]
                    : 0.0f;
            }

            // conv1: 2 -> 16 channels (level, growth), kernel 3 over bands
            for (int c = 0; c < neural::kChannels; ++c)
                for (int b = 0; b < neural::kBands; ++b)
                {
                    float acc = neural::kConv1B[c];

                    for (int k = 0; k < 3; ++k)
                    {
                        const int src = b + k - 1; // zero padding, like PyTorch

                        if (src >= 0 && src < neural::kBands)
                        {
                            acc += neural::kConv1W[((size_t) c * 2) * 3 + (size_t) k]
                                 * bandIn[(size_t) src];
                            acc += neural::kConv1W[((size_t) c * 2 + 1) * 3 + (size_t) k]
                                 * bandDelta[(size_t) src];
                        }
                    }

                    h1[(size_t) c * neural::kBands + (size_t) b] = std::max (0.0f, acc);
                }

            // conv2: 16 -> 16 channels, kernel 3 over bands
            for (int c = 0; c < neural::kChannels; ++c)
                for (int b = 0; b < neural::kBands; ++b)
                {
                    float acc = neural::kConv2B[c];

                    for (int i = 0; i < neural::kChannels; ++i)
                        for (int k = 0; k < 3; ++k)
                        {
                            const int src = b + k - 1;

                            if (src >= 0 && src < neural::kBands)
                                acc += neural::kConv2W[((size_t) c * neural::kChannels + (size_t) i) * 3
                                                       + (size_t) k]
                                     * h1[(size_t) i * neural::kBands + (size_t) src];
                        }

                    h2[(size_t) c * neural::kBands + (size_t) b] = std::max (0.0f, acc);
                }

            // frame-major, then channel-major, matching the PyTorch reshape
            for (int c = 0; c < neural::kChannels; ++c)
                for (int b = 0; b < neural::kBands; ++b)
                    feature_[((size_t) t * neural::kChannels + (size_t) c) * neural::kBands + (size_t) b]
                        = h2[(size_t) c * neural::kBands + (size_t) b];
        }
    }

    void runGru() noexcept
    {
        std::array<float, neural::kHidden> h {};
        std::array<float, 3 * neural::kHidden> gateIn {};
        std::array<float, 3 * neural::kHidden> gateHid {};

        for (int t = 0; t < neural::kFrames; ++t)
        {
            const float* x = feature_.data() + (size_t) t * (size_t) (neural::kChannels * neural::kBands);

            for (int g = 0; g < 3 * neural::kHidden; ++g)
            {
                float a = neural::kGruBih[(size_t) g];
                float b = neural::kGruBhh[(size_t) g];

                for (int i = 0; i < neural::kChannels * neural::kBands; ++i)
                    a += neural::kGruWih[(size_t) g * (neural::kChannels * neural::kBands) + (size_t) i]
                       * x[(size_t) i];

                for (int j = 0; j < neural::kHidden; ++j)
                    b += neural::kGruWhh[(size_t) g * neural::kHidden + (size_t) j] * h[(size_t) j];

                gateIn[(size_t) g] = a;
                gateHid[(size_t) g] = b;
            }

            for (int j = 0; j < neural::kHidden; ++j)
            {
                const float r = sigmoid (gateIn[(size_t) j] + gateHid[(size_t) j]);
                const float z = sigmoid (gateIn[(size_t) (neural::kHidden + j)]
                                       + gateHid[(size_t) (neural::kHidden + j)]);
                const float n = std::tanh (gateIn[(size_t) (2 * neural::kHidden + j)]
                                         + r * gateHid[(size_t) (2 * neural::kHidden + j)]);
                h[(size_t) j] = (1.0f - z) * n + z * h[(size_t) j];
            }

        }

        h_ = h;
    }

    std::vector<float> feature_;
    std::array<float, neural::kHidden> h_ {};
};

} // namespace

std::unique_ptr<MaskModel> createNeuralMaskModel()
{
    return std::make_unique<NeuralMaskModel>();
}

} // namespace defb::ai
