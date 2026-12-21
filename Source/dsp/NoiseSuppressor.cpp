#include "NoiseSuppressor.h"

namespace defb
{

namespace
{
    inline double melHz (double f) noexcept
    {
        return 2595.0 * std::log10 (1.0 + f / 700.0);
    }

    inline double hzMel (double m) noexcept
    {
        return 700.0 * (std::pow (10.0, m / 2595.0) - 1.0);
    }

    // Mode-dependent maximum share of the configured reduction. Music and
    // vocals get a conservative cap so a mix is never dulled by the stage.
    inline float modeScale (NoiseMode mode) noexcept
    {
        switch (mode)
        {
            case NoiseMode::speech: return 1.0f;
            case NoiseMode::vocals: return 0.80f;
            case NoiseMode::music:  return 0.50f;
        }
        return 1.0f;
    }

    // Presence at which a band counts as fully wanted and is left untouched
    // (weight 0). Speech protects the voice most, music only bands without any
    // clear wanted-source evidence.
    inline float protectionThreshold (NoiseMode mode) noexcept
    {
        switch (mode)
        {
            case NoiseMode::speech: return 0.85f;
            case NoiseMode::vocals: return 0.50f;
            case NoiseMode::music:  return 0.25f;
        }
        return 0.85f;
    }

    // Voice-preserving gain weight in [0, 1]: 0 = band is fully protected,
    // 1 = band is noise only. The quadratic curve keeps a strong presence
    // (voice harmonics, consonants) practically untouched, while a weak
    // presence already reduces the cut noticeably. This is what keeps the
    // voice natural instead of thin or metallic: no band that carries wanted
    // signal is cut as hard as a noise-only band, and the transition between
    // both is smooth (no audible gain steps between adjacent bands/frames).
    inline float presenceOpenness (float presence, NoiseMode mode) noexcept
    {
        const float threshold = protectionThreshold (mode);
        const float guarded  = std::clamp (presence / threshold, 0.0f, 1.0f);
        const float open     = 1.0f - guarded;
        return open * open;
    }
}

NoiseSuppressor::NoiseSuppressor()
{
    prepare (48000.0);
}

float NoiseSuppressor::overlapAddNormalisation (const float* window) noexcept
{
    // Sum of squared synthesis windows that overlap one sample (hop = N/8).
    double sum = 0.0;
    for (int k = 0; k < kFftSize / kHop; ++k)
    {
        const float w = window[(size_t) ((k * kHop) % kFftSize)];
        sum += (double) w * (double) w;
    }
    return (float) (sum > 1.0e-6 ? 1.0 / sum : 1.0);
}

void NoiseSuppressor::prepare (double sampleRate)
{
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;

    for (int i = 0; i < kFftSize; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * Fft::kPi * (double) i / (double) kFftSize);
        window_[(size_t) i] = (float) w;
    }

    olaNorm_ = overlapAddNormalisation (window_.data());
    buildBandMap();
    reset();
}

void NoiseSuppressor::buildBandMap() noexcept
{
    const double fLow  = std::min (100.0, sampleRate_ * 0.4);
    const double fHigh = std::min (16000.0, sampleRate_ * 0.45);
    const double binHz = sampleRate_ / (double) kFftSize;
    const double mLow  = melHz (fLow);
    const double mHigh = melHz (fHigh);

    for (int b = 0; b < kNumBands; ++b)
    {
        const double f0 = fLow * 0.5;
        const double f1 = hzMel (mLow + (mHigh - mLow) * (double) b / (double) kNumBands);
        const double f2 = hzMel (mLow + (mHigh - mLow) * (double) (b + 1) / (double) kNumBands);
        (void) f0;

        const int lo = std::clamp ((int) std::floor (f1 / binHz), 1, kNumBins - 2);
        const int hi = std::clamp ((int) std::ceil (f2 / binHz), lo, kNumBins - 2);
        bandLo_[(size_t) b] = lo;
        bandHi_[(size_t) b] = hi;
        bandFreq_[(size_t) b] = (float) (0.5 * (f1 + f2));
    }

    for (int k = 0; k < kNumBins; ++k)
    {
        const float f = (float) ((double) k * binHz);
        int best = 0;
        float bestDist = 1.0e9f;

        for (int b = 0; b < kNumBands; ++b)
        {
            const float d = std::abs (std::log2 (f / std::max (bandFreq_[(size_t) b], 1.0f)));
            if (d < bestDist)
            {
                bestDist = d;
                best = b;
            }
        }
        binBand_[(size_t) k] = best;
    }
}

void NoiseSuppressor::reset() noexcept
{
    inL_.fill (0.0f);
    inR_.fill (0.0f);
    olaL_.fill (0.0f);
    olaR_.fill (0.0f);
    re_.fill (0.0f);
    im_.fill (0.0f);
    re2_.fill (0.0f);
    im2_.fill (0.0f);
    db_.fill (-120.0f);
    binGainDb_.fill (0.0f);
    noiseFloorDb_.fill (-70.0f);
    inPos_ = 0;
    hopCount_ = 0;
    absPos_ = 0;
    haveMask_ = false;
    maskFresh_ = false;
    maskStampMs_ = 0;
    maskQueue_.clear();
    lastReductionDb_.store (0.0f, std::memory_order_relaxed);
    usingAiMask_.store (false, std::memory_order_relaxed);
}

void NoiseSuppressor::setParameters (const NoiseParameters& p) noexcept
{
    const bool wasEnabled = enabled_;
    params_ = p;
    params_.reductionDb = std::clamp (params_.reductionDb, 0.0f, 24.0f);
    enabled_ = params_.reductionDb > 0.05f;

    if (enabled_ != wasEnabled)
    {
        // Switching on starts from a clean overlap buffer, so no old audio
        // leaks into the output. Switching off is immediate; the host must
        // re-query latency (getLatencySamples()) when the parameter changes.
        reset();
    }
}

void NoiseSuppressor::postAiMask (const ai::NoiseMask& mask) noexcept
{
    maskQueue_.push (mask); // full: drop newest, never block the worker
}

void NoiseSuppressor::absorbMask() noexcept
{
    ai::NoiseMask incoming {};

    while (maskQueue_.pop (incoming))
    {
        latestMask_ = incoming;
        haveMask_ = true;
        maskStampMs_ = incoming.timestampMs;
    }

    maskFresh_ = haveMask_ && (ai::nowMs() - maskStampMs_) <= (int64_t) ai::kNoiseMaskStaleMs;
}

void NoiseSuppressor::process (float* left, float* right, int numSamples) noexcept
{
    if (! enabled_ || left == nullptr || numSamples <= 0)
        return;

    for (int s = 0; s < numSamples; ++s)
    {
        inL_[(size_t) inPos_] = left[s];
        inR_[(size_t) inPos_] = right != nullptr ? right[s] : left[s];
        inPos_ = (inPos_ + 1) & (kFftSize - 1);
        ++absPos_;
        ++hopCount_;

        if (hopCount_ >= kHop)
        {
            hopCount_ = 0;
            processFrame();
        }

        // The sample that entered kFftSize samples ago is final now.
        const int outIdx = (int) ((absPos_ - kFftSize) & (kFftSize - 1));
        const float yl = olaL_[(size_t) outIdx];
        const float yr = olaR_[(size_t) outIdx];
        olaL_[(size_t) outIdx] = 0.0f;
        olaR_[(size_t) outIdx] = 0.0f;

        left[s] = yl;
        if (right != nullptr)
            right[s] = yr;
    }
}

void NoiseSuppressor::processFrame() noexcept
{
    // Newest kFftSize samples of both channels, windowed.
    for (int i = 0; i < kFftSize; ++i)
    {
        const int idx = (inPos_ + i) & (kFftSize - 1);
        const float w = window_[(size_t) i];
        re_[(size_t) i] = inL_[(size_t) idx] * w;
        im_[(size_t) i] = 0.0f;
        re2_[(size_t) i] = inR_[(size_t) idx] * w;
        im2_[(size_t) i] = 0.0f;
    }

    fft_.forward (re_.data(), im_.data());
    fft_.forward (re2_.data(), im2_.data());

    const float norm = 2.0f / (float) kFftSize;

    for (int k = 0; k < kNumBins; ++k)
    {
        const float magL = std::sqrt (re_[(size_t) k] * re_[(size_t) k] + im_[(size_t) k] * im_[(size_t) k]);
        const float magR = std::sqrt (re2_[(size_t) k] * re2_[(size_t) k] + im2_[(size_t) k] * im2_[(size_t) k]);
        db_[(size_t) k] = std::max (-120.0f, 20.0f * std::log10 ((std::max (magL, magR) + 1.0e-12f) * norm));
    }

    absorbMask();
    usingAiMask_.store (maskFresh_, std::memory_order_relaxed);

    const float scale = modeScale (params_.mode);
    float maxReduction = 0.0f;

    // Frame-wide level gate: below ~80 dBFS program level there is nothing
    // audible to clean. The gate must use the loudest bin of the frame, not the
    // level of each band: with a per-band gate, the bands around a narrowband
    // noise line get (almost) zero gain, and the 3-band smoothing below then
    // dilutes the cut of the line's own band (a lone 12 kHz line came out at
    // -6 dB instead of -12 dB).
    float frameMaxDb = -120.0f;
    for (int k = 0; k < kNumBins; ++k)
        frameMaxDb = std::max (frameMaxDb, db_[(size_t) k]);

    const float noiseGate = std::clamp ((frameMaxDb + 80.0f) / 20.0f, 0.0f, 1.0f);

    std::array<float, kNumBands> bandGainDb {};

    for (int b = 0; b < kNumBands; ++b)
    {
        float level = -120.0f;
        for (int k = bandLo_[(size_t) b]; k <= bandHi_[(size_t) b]; ++k)
            level = std::max (level, db_[(size_t) k]);

        // Classical detector: minimum-statistics style floor tracking. Fast
        // down (noise stops -> floor follows), slow up (~5 s).
        float& floorDb = noiseFloorDb_[(size_t) b];

        if (level < floorDb)
            floorDb += 0.30f * (level - floorDb);
        else
            floorDb += 0.0009f * (level - floorDb);

        floorDb = std::clamp (floorDb, -110.0f, -6.0f);

        const float classical = std::clamp ((level - floorDb - 6.0f) / 12.0f, 0.0f, 1.0f);
        const float presence = maskFresh_ ? std::clamp (latestMask_.presence[(size_t) b], 0.0f, 1.0f)
                                          : classical;

        const float reduction = params_.reductionDb * scale;

        // Voice protection: presence above the mode threshold leaves the band
        // completely untouched (see presenceOpenness). Music mode therefore
        // protects every band with any clear wanted-source evidence.
        const float openness = presenceOpenness (presence, params_.mode);

        bandGainDb[(size_t) b] = -reduction * openness * noiseGate;
    }

    // Smooth the band gains over frequency so adjacent bands do not jump.
    {
        std::array<float, kNumBands> smoothed = bandGainDb;
        for (int b = 1; b + 1 < kNumBands; ++b)
            smoothed[(size_t) b] = 0.25f * bandGainDb[(size_t) (b - 1)]
                                 + 0.50f * bandGainDb[(size_t) b]
                                 + 0.25f * bandGainDb[(size_t) (b + 1)];
        bandGainDb = smoothed;
    }

    // Per-bin gain: band gain + temporal smoothing. Attenuation follows within
    // ~15 ms; recovery takes ~120 ms, which prevents audible pumping.
    for (int k = 0; k < kNumBins; ++k)
    {
        const int b = binBand_[(size_t) k];
        const float target = bandGainDb[(size_t) b];
        float& current = binGainDb_[(size_t) k];

        const float coeff = target < current ? 0.30f : 0.055f;
        current += coeff * (target - current);

        if (std::abs (target - current) < 0.02f)
            current = target;

        const float lin = std::pow (10.0f, current * 0.05f);
        re_[(size_t) k] *= lin;
        im_[(size_t) k] *= lin;
        re2_[(size_t) k] *= lin;
        im2_[(size_t) k] *= lin;

        // Hermitian mirror bin: the speech band stays symmetric in the full
        // FFT, otherwise the inverse transform would not be real.
        if (k > 0 && k < kNumBins - 1)
        {
            const int mirror = kFftSize - k;
            re_[(size_t) mirror] *= lin;
            im_[(size_t) mirror] *= lin;
            re2_[(size_t) mirror] *= lin;
            im2_[(size_t) mirror] *= lin;
        }

        maxReduction = std::max (maxReduction, -current);
    }

    lastReductionDb_.store (maxReduction, std::memory_order_relaxed);

    // Inverse FFT via the forward transform: IFFT(X) = conj(FFT(conj(X))) / N
    for (int i = 0; i < kFftSize; ++i)
    {
        im_[(size_t) i] = -im_[(size_t) i];
        im2_[(size_t) i] = -im2_[(size_t) i];
    }

    fft_.forward (re_.data(), im_.data());
    fft_.forward (re2_.data(), im2_.data());

    const float inv = 1.0f / (float) kFftSize;
    const int base = (int) ((absPos_ - kFftSize) & (kFftSize - 1));

    for (int i = 0; i < kFftSize; ++i)
    {
        const float w = window_[(size_t) i] * olaNorm_;
        const float l = re_[(size_t) i] * inv * w;   // imag part is negated back implicitly
        const float r = re2_[(size_t) i] * inv * w;
        const int idx = (base + i) & (kFftSize - 1);
        olaL_[(size_t) idx] += l;
        olaR_[(size_t) idx] += r;
    }

}

} // namespace defb
