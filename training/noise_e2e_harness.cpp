// Offline end-to-end harness: real audio -> Engine (feedback DSP + NoiseNet-S
// + NoiseSuppressor) -> file. Mirrors the plugin's AI worker loop but runs the
// inference synchronously after each new patch, so offline quality metrics can
// be computed on the exact C++ audio path without JUCE.
//
// Build:
//   g++ -O2 -std=c++20 -I Source -I Source/dsp -I Source/ai \
//       training/noise_e2e_harness.cpp Source/dsp/DeFeedbackEngine.cpp \
//       Source/dsp/NoiseSuppressor.cpp Source/ai/MaskModel.cpp \
//       Source/ai/NeuralMaskModel.cpp Source/ai/NoiseMaskModel.cpp \
//       -o /tmp/defb_noise_e2e
//
// Usage: defb_noise_e2e <in_mix.f32> <out.f32> <reduction_db> <mode 0|1|2>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "ai/NoiseMaskModel.h"
#include "dsp/DeFeedbackEngine.h"

static std::vector<float> readRaw (const char* path)
{
    FILE* f = std::fopen (path, "rb");
    if (f == nullptr)
        return {};

    std::fseek (f, 0, SEEK_END);
    const long bytes = std::ftell (f);
    std::fseek (f, 0, SEEK_SET);
    std::vector<float> data ((size_t) (bytes / (long) sizeof (float)));
    const size_t got = std::fread (data.data(), sizeof (float), data.size(), f);
    std::fclose (f);
    data.resize (got);
    return data;
}

int main (int argc, char** argv)
{
    if (argc < 5)
    {
        std::fprintf (stderr, "usage: %s <in.f32> <out.f32> <reduction_db> <mode>\n", argv[0]);
        return 2;
    }

    const auto input = readRaw (argv[1]);
    if (input.empty())
    {
        std::fprintf (stderr, "cannot read %s\n", argv[1]);
        return 3;
    }

    const float reductionDb = (float) std::atof (argv[3]);
    const int mode = std::atoi (argv[4]);
    constexpr int blockSize = 256;

    defb::Engine engine;
    defb::Parameters p;
    p.mode = defb::Mode::Hunt;
    p.sensitivityDb = 24.0f;     // least sensitive feedback detector: test the noise path
    p.maxNotches = 8;
    p.musicGuard = true;
    p.aiAssist = true;
    p.noiseReductionDb = reductionDb;
    p.noiseMode = static_cast<defb::NoiseMode> (mode);
    engine.setParameters (p);
    engine.prepare (48000.0, blockSize);

    std::vector<float> patch ((size_t) defb::ai::kPatchSize, 0.0f);
    std::vector<float> presence ((size_t) defb::ai::kNumBands, 0.0f);
    std::vector<float> left ((size_t) input.size(), 0.0f);
    std::vector<float> right ((size_t) input.size(), 0.0f);

    uint32_t lastRevision = 0;
    long updates = 0;

    for (size_t start = 0; start < input.size(); start += blockSize)
    {
        const int n = (int) std::min<size_t> (blockSize, input.size() - start);
        std::copy (input.begin() + (long) start, input.begin() + (long) (start + (size_t) n),
                   left.begin() + (long) start);
        std::copy (input.begin() + (long) start, input.begin() + (long) (start + (size_t) n),
                   right.begin() + (long) start);

        engine.process (left.data() + start, right.data() + start, n);

        const uint32_t revision = engine.getAiPatchRevision();
        if (revision != lastRevision)
        {
            lastRevision = revision;
            if (engine.copyAiPatch (patch.data(), (int) patch.size()) == (int) patch.size())
            {
                float clip = 0.5f;
                if (defb::ai::inferNoiseNet (patch.data(), presence.data(), clip))
                {
                    defb::ai::NoiseMask nm {};
                    for (int b = 0; b < defb::ai::kNumBands; ++b)
                        nm.presence[(size_t) b] = presence[(size_t) b];
                    nm.noiseClipProbability = clip;
                    nm.timestampMs = defb::ai::nowMs();
                    engine.postAiNoiseMask (nm);
                    ++updates;
                }
            }
        }
    }

    FILE* f = std::fopen (argv[2], "wb");
    if (f == nullptr)
    {
        std::fprintf (stderr, "cannot write %s\n", argv[2]);
        return 4;
    }
    std::fwrite (left.data(), sizeof (float), left.size(), f);
    std::fclose (f);

    defb::NotchInfo notches[defb::Engine::kMaxNotches] {};
    const int notchCount = engine.getNotchInfo (notches, defb::Engine::kMaxNotches);
    std::printf ("samples=%zu patch_updates=%ld latency=%d notches=%d ai_mask=%d\n",
                 left.size(), updates, engine.getNoiseLatencySamples(), notchCount,
                 engine.isNoiseUsingAiMask() ? 1 : 0);
    return 0;
}
