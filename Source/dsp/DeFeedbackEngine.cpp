#include "DeFeedbackEngine.h"

namespace defb
{

namespace
{
    inline float normalisedDb (float db) noexcept
    {
        return std::clamp ((db + 100.0f) / 100.0f, 0.0f, 1.0f);
    }

    inline double mel (double f) noexcept
    {
        return 2595.0 * std::log10 (1.0 + f / 700.0);
    }

    inline double inverseMel (double m) noexcept
    {
        return 700.0 * (std::pow (10.0, m / 2595.0) - 1.0);
    }

    // Notch depth for a track. A confirmed howl is cut only as deep as it
    // stands out of the local floor (+4 dB margin). The onset lane stays well
    // below that: it is a hunch, so it gets a shallow, wide cut that lowers the
    // loop gain without dulling the voice, and the depth follows once the fine
    // FFT and the tracker confirm the resonance.
    inline float trackDepthDb (const Parameters& p, float prominence, bool preliminary) noexcept
    {
        const float limit  = std::max (6.0f, std::abs (p.depthDb));
        const float needed = std::clamp (prominence + 4.0f, 6.0f, limit);

        if (! preliminary)
            return needed;

        return std::min (needed, std::max (Engine::kOnsetDepthMinDb,
                                           Engine::kOnsetDepthFraction * needed));
    }
}

Engine::Engine()
{
    prepare (48000.0, 512);
}

void Engine::prepare (double sampleRate, int maxBlockSize)
{
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    maxBlock_   = std::max (1, maxBlockSize);

    // Keep the AI patch at the trained cadence. A 96 kHz stream produces two
    // analysis frames per 5.33 ms, a 192 kHz stream four; feeding every frame
    // would shorten the 256-frame patch (and the model's 1.37 s context) by the
    // same factor. The detector keeps its native frame rate.
    aiDecimation_ = std::clamp ((int) std::lround (sampleRate_ / 48000.0), 1, 8);

    // Select the AI FFT size for a ~42.7 ms window (2048 at 48 kHz, 4096 at
    // 96 kHz, 8192 at 192 kHz). The detector keeps its faster 2048-point view.
    {
        const double target = 0.0426667 * sampleRate_;
        int order = 11;

        while (order < 13 && (1 << order) < (int) std::lround (target))
            ++order;

        aiFftSize_ = 1 << order;
        fftAi_.reset (order);
    }

    for (int i = 0; i < kAiMaxFft; ++i)
    {
        aiWindow_[(size_t) i] = 0.0f;

        if (i < aiFftSize_)
        {
            const double w = 0.5 - 0.5 * std::cos (2.0 * Fft::kPi * (double) i
                                                   / (double) (aiFftSize_ - 1));
            aiWindow_[(size_t) i] = (float) w;
        }
    }

    // Hann analysis windows
    for (int i = 0; i < kFftSize; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * Fft::kPi * (double) i / (double) (kFftSize - 1));
        window_[(size_t) i] = (float) w;
    }

    for (int i = 0; i < kFineSize; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * Fft::kPi * (double) i / (double) (kFineSize - 1));
        windowFine_[(size_t) i] = (float) w;
    }

    // 64 mel/log bands from 100 Hz to min(16 kHz, 0.45 fs) - the AI model input.
    const double fLow  = std::min ((double) ai::kDefaultLowBandHz, sampleRate_ * 0.4);
    const double fHigh = std::min ((double) ai::kDefaultHighBandHz, sampleRate_ * 0.45);
    const double mLow  = mel (fLow);
    const double mHigh = mel (fHigh);
    const double binHz = sampleRate_ / (double) kFftSize;

    std::array<double, kNumBands + 1> edges {};

    for (int b = 0; b <= kNumBands; ++b)
        edges[(size_t) b] = inverseMel (mLow + (mHigh - mLow) * (double) b / (double) kNumBands);

    const double aiBinHz = sampleRate_ / (double) aiFftSize_;
    const int    aiBins  = aiFftSize_ / 2 + 1;

    for (int b = 0; b < kNumBands; ++b)
    {
        const int lo = std::clamp ((int) std::floor (edges[(size_t) b] / binHz), 1, kNumBins - 2);
        const int hi = std::clamp ((int) std::ceil (edges[(size_t) b + 1] / binHz), lo, kNumBins - 2);

        bandLo_[(size_t) b]   = lo;
        bandHi_[(size_t) b]   = hi;
        bandFreq_[(size_t) b] = (float) (0.5 * (edges[(size_t) b] + edges[(size_t) b + 1]));

        const int aiLo = std::clamp ((int) std::floor (edges[(size_t) b] / aiBinHz), 1, aiBins - 2);
        const int aiHi = std::clamp ((int) std::ceil (edges[(size_t) b + 1] / aiBinHz), aiLo, aiBins - 2);
        aiBandLo_[(size_t) b] = aiLo;
        aiBandHi_[(size_t) b] = aiHi;
    }

    // One lookup per FFT bin instead of a 64-band log-distance search per peak.
    for (int k = 0; k < kNumBins; ++k)
        binBand_[(size_t) k] = getBandForFrequency ((float) ((double) k * binHz));

    // Network B stage: own STFT, fixed latency when enabled.
    noise_.prepare (sampleRate_);
    noise_.setParameters ({ params_.noiseReductionDb, params_.noiseMode });

    reset();
}

void Engine::reset()
{
    hist_.fill (0.0f);
    histR_.fill (0.0f);
    histFine_.fill (0.0f);
    histFineR_.fill (0.0f);
    re_.fill (0.0f);
    im_.fill (0.0f);
    re2_.fill (0.0f);
    im2_.fill (0.0f);
    reFine_.fill (0.0f);
    imFine_.fill (0.0f);
    reFine2_.fill (0.0f);
    imFine2_.fill (0.0f);
    db_.fill (-120.0f);
    floorDb_.fill (-120.0f);
    fineDb_.fill (-120.0f);
    aiDb_.fill (-120.0f);
    aiHist_.fill (0.0f);
    aiHistR_.fill (0.0f);
    aiRe_.fill (0.0f);
    aiIm_.fill (0.0f);
    aiRe2_.fill (0.0f);
    aiIm2_.fill (0.0f);
    aiHistPos_ = 0;
    prefix_.fill (0.0f);

    for (auto& frame : patch_)
        frame.fill (0.0f);

    histPos_     = 0;
    histFinePos_ = 0;
    hopCount_    = 0;
    frameCount_  = 0;
    aiDecimCounter_ = 0;
    aiPublishCounter_ = 0;
    engineTimeSeconds_ = 0.0;
    warmupFrames_ = kFftSize / kHop + 2;
    patchWrite_  = 0;
    clearing_    = false;
    safetyGain_   = 1.0f;
    safetyTarget_ = 1.0f;

    for (auto& t : tracks_)
        t = Track {};

    for (auto& n : notches_)
    {
        n = Notch {};
        n.state[0].reset();
        n.state[1].reset();
    }

    aiQueue_.clear();

    // Pending user commands survive a prepare(): a host may restore the plugin
    // state before the first prepareToPlay(), and that restore must not be lost.
    nextNotchId_  = 1;
    latestMask_   = ai::Mask {};
    haveMask_     = false;
    maskFresh_    = false;
    maskStampMs_  = 0;
    aiConfidence_ = 0.0f;
    aiModel_      = ai::kModelNone;

    noise_.reset();
    clearHistoryNow();
    publishPatch();
    publishSnapshot();
}

void Engine::setParameters (const Parameters& p)
{
    const bool modeChanged      = (p.mode != params_.mode);
    const bool noiseWasActive   = isNoiseStageActive();
    params_                     = p;

    params_.sensitivityDb = std::clamp (params_.sensitivityDb, 3.0f, 30.0f);
    params_.maxNotches    = std::clamp (params_.maxNotches, 1, (int) kMaxNotches);
    params_.depthDb       = std::clamp (params_.depthDb, 0.0f, 36.0f);
    params_.q             = std::clamp (params_.q, 2.0f, 80.0f);
    params_.attackMs      = std::clamp (params_.attackMs, 10.0f, 4000.0f);
    params_.releaseMs     = std::clamp (params_.releaseMs, 100.0f, 60000.0f);
    params_.lowFreq       = std::clamp (params_.lowFreq, 20.0f, 1000.0f);
    params_.highFreq      = std::clamp (params_.highFreq, 1000.0f, (float) (sampleRate_ * 0.48));

    if (params_.lowFreq > params_.highFreq * 0.5f)
        params_.lowFreq = params_.highFreq * 0.5f;

    params_.noiseReductionDb = std::clamp (params_.noiseReductionDb, 0.0f, 24.0f);
    noise_.setParameters ({ params_.noiseReductionDb, params_.noiseMode });

    // Entering or leaving the noise stage (mode switch, reduction to/from 0)
    // starts from a clean overlap buffer. NoiseSuppressor only resets when its
    // own enable flag changes, so a mode change that pauses the stage (for
    // example Hunt -> Analyze -> Hunt) would otherwise replay stale audio from
    // the last 2047 input samples when it resumes.
    if (noiseWasActive != isNoiseStageActive())
        noise_.reset();

    if (modeChanged)
    {
        // Never carry stale filter state into a new mode. Fixed filters are
        // user state, not detector state: they survive a mode change.
        for (auto& n : notches_)
        {
            if (! n.active || n.pinned)
                continue;

            n = Notch {};
            n.state[0].reset();
            n.state[1].reset();
        }
        for (auto& n : notches_)
            if (n.active && n.pinned)
                n.track = -1;

        for (auto& t : tracks_)
            t = Track {};
        clearing_ = false;
    }

    // A reduced notch budget releases the surplus dynamic filters immediately.
    // Pinned filters are user state and stay; they still count against the
    // budget, so no new automatic filter is added above the limit.
    int used = 0;
    for (auto& n : notches_)
    {
        if (! n.active)
            continue;

        ++used;

        if (n.pinned)
            continue;

        if (used > params_.maxNotches)
        {
            if (n.track >= 0)
                tracks_[(size_t) n.track].notch = -1;
            n.targetDb = 0.0f;
            n.track    = -1;
            n.removed  = true;
        }
    }

    if (modeChanged)
        publishSnapshot();
}

void Engine::clearNotches()
{
    Command command;
    command.type = Command::Type::clear;

    if (postCommand (command))
        clearPending_.store (true, std::memory_order_release);
}

void Engine::pushSample (float left, float right) noexcept
{
    hist_[(size_t) histPos_] = left;
    histR_[(size_t) histPos_] = right;
    histPos_ = (histPos_ + 1) & (kFftSize - 1);

    histFine_[(size_t) histFinePos_] = left;
    histFineR_[(size_t) histFinePos_] = right;
    histFinePos_ = (histFinePos_ + 1) & (kFineSize - 1);

    aiHist_[(size_t) aiHistPos_] = left;
    aiHistR_[(size_t) aiHistPos_] = right;
    aiHistPos_ = (aiHistPos_ + 1) & (kAiMaxFft - 1);
}

// Depth of a notch: the prominence the resonance has now, or the prominence it
// is predicted to reach, whichever is larger. The prediction is capped at
// +12 dB so a wild extrapolation can never slam a hole into the voice.
float Engine::depthBasisDb (const Track& track) const noexcept
{
    const float predicted = track.predictedDb - track.floorDb;
    return std::max (track.prominence, std::min (predicted, track.prominence + 12.0f));
}

void Engine::process (float* left, float* right, int numSamples) noexcept
{
    if (left == nullptr || numSamples <= 0)
        return;

    engineTimeSeconds_ += (double) numSamples / sampleRate_;

    // A non-finite sample would poison the filter state and every later block.
    // Repair the block once, quietly, and keep processing: a host can deliver
    // NaN after a plugin it cannot control.
    bool badInput = false;

    for (int i = 0; i < numSamples; ++i)
    {
        if (! std::isfinite (left[i]) || (right != nullptr && ! std::isfinite (right[i])))
        {
            badInput = true;
            break;
        }
    }

    if (badInput)
    {
        for (int i = 0; i < numSamples; ++i)
        {
            if (! std::isfinite (left[i]))
                left[i] = 0.0f;

            if (right != nullptr && ! std::isfinite (right[i]))
                right[i] = 0.0f;
        }
    }

    // Apply queued user edits at the audio-thread boundary. This is the only
    // place where notch state is changed from outside the DSP.
    const bool commandsChanged = applyCommands();

    if (params_.mode == Mode::Off)
    {
        if (commandsChanged)
            publishSnapshot();

        return; // untouched, bit-exact bypass
    }

    // Manual mode: the user's filters stay active, nothing is detected, so
    // nothing can be added or ducked.
    if (params_.mode == Mode::Manual)
    {
        constexpr int kSub = 16;

        for (int start = 0; start < numSamples; start += kSub)
        {
            const int span = std::min (kSub, numSamples - start);

            for (int s = start; s < start + span; ++s)
            {
                float l = left[s];
                float r = right != nullptr ? right[s] : 0.0f;

                for (auto& n : notches_)
                {
                    if (! n.active)
                        continue;

                    if (std::abs (n.targetDb - n.gainDb) > 0.05f)
                        n.gainDb += (n.targetDb - n.gainDb) * 0.3f;
                    else
                        n.gainDb = n.targetDb;

                    l = processBiquad (n.coeffs, n.state[0], l);
                    if (right != nullptr)
                        r = processBiquad (n.coeffs, n.state[1], r);
                }

                left[s] = l;
                if (right != nullptr)
                    right[s] = r;
            }

            for (auto& n : notches_)
            {
                if (! n.active)
                    continue;

                if (! n.hasTarget || n.targetFreq != n.freq || n.targetQ != n.q
                    || std::abs (n.targetGain - n.gainDb) > 0.005f)
                {
                    n.targetCoeffs = makePeaking (sampleRate_, (double) n.freq, (double) n.q, (double) n.gainDb);
                    n.targetFreq = n.freq;
                    n.targetQ    = n.q;
                    n.targetGain = n.gainDb;
                    n.hasTarget  = true;
                }

                if (n.coeffFreq < 0.0f)
                {
                    n.coeffs    = n.targetCoeffs;
                    n.coeffFreq = n.targetFreq;
                    n.coeffQ    = n.targetQ;
                    n.coeffGain = n.targetGain;
                    n.hasTarget = false;
                }
                else
                {
                    constexpr float alpha = 0.3f;
                    n.coeffs.b0 += alpha * (n.targetCoeffs.b0 - n.coeffs.b0);
                    n.coeffs.b1 += alpha * (n.targetCoeffs.b1 - n.coeffs.b1);
                    n.coeffs.b2 += alpha * (n.targetCoeffs.b2 - n.coeffs.b2);
                    n.coeffs.a1 += alpha * (n.targetCoeffs.a1 - n.coeffs.a1);
                    n.coeffs.a2 += alpha * (n.targetCoeffs.a2 - n.coeffs.a2);

                    const float delta = std::max ({ std::abs (n.coeffs.b0 - n.targetCoeffs.b0),
                                                    std::abs (n.coeffs.b1 - n.targetCoeffs.b1),
                                                    std::abs (n.coeffs.b2 - n.targetCoeffs.b2),
                                                    std::abs (n.coeffs.a1 - n.targetCoeffs.a1),
                                                    std::abs (n.coeffs.a2 - n.targetCoeffs.a2) });

                    if (delta < 1.0e-4f)
                    {
                        n.coeffs    = n.targetCoeffs;
                        n.coeffFreq = n.targetFreq;
                        n.coeffQ    = n.targetQ;
                        n.coeffGain = n.targetGain;
                        n.hasTarget = false;
                    }
                }
            }
        }

        if (commandsChanged || ++snapshotCounter_ >= 4)
        {
            snapshotCounter_ = 0;
            publishSnapshot();
        }

        return;
    }

    // ---- 1. analysis of the incoming (pre-notch) signal ----
    int offset    = 0;
    int remaining = numSamples;

    while (remaining > 0)
    {
        const int chunk = std::min (remaining, kHop - hopCount_);

        // Analysed per channel, then the louder channel wins per bin. A mono
        // sum would cancel a howl that reaches the two microphones in opposite
        // phase, which is a real situation with two mics on one source. The
        // notches themselves stay linked stereo.
        if (right != nullptr)
            for (int i = 0; i < chunk; ++i)
                pushSample (left[offset + i], right[offset + i]);
        else
            for (int i = 0; i < chunk; ++i)
                pushSample (left[offset + i], left[offset + i]);

        hopCount_ += chunk;
        offset    += chunk;
        remaining -= chunk;

        if (hopCount_ >= kHop)
        {
            hopCount_ = 0;
            analyzeFrame();
        }
    }

    // ---- 2. + 3. notch gain smoothing, coefficient update and filtering ----
    // The coefficients are refreshed every few tens of samples instead of once
    // per host block. A deep notch therefore comes in within a few ms, but the
    // filter never jumps from unity to (say) -18 dB in one step, which is what
    // makes an instant cut audible as a click or a swallowed syllable on voice.
    constexpr int kSubBlock = 16;

    for (int start = 0; start < numSamples; start += kSubBlock)
    {
        const int   span         = std::min (kSubBlock, numSamples - start);
        const float subSec       = (float) span / (float) sampleRate_;
        const float engageCoeff  = 1.0f - std::exp (-subSec / (0.001f * kEngageMs));
        const float releaseCoeff = 1.0f - std::exp (-subSec / 0.080f);

        // Residual loop-gain trim: whatever a notch could not remove of a howl
        // is loop gain that is still above one. Trimming it broadband, only
        // while that howl is louder than the programme, is the one measure that
        // guarantees a stable loop even when all notches are busy. 2 ms in,
        // 150 ms out, so it is never heard as anything but the howl vanishing.
        const float duckCoeff = safetyTarget_ < safetyGain_
                                  ? 1.0f - std::exp (-subSec / 0.002f)
                                  : 1.0f - std::exp (-subSec / 0.150f);
        safetyGain_ += (safetyTarget_ - safetyGain_) * duckCoeff;

        if (std::abs (safetyTarget_ - safetyGain_) < 1.0e-4f)
            safetyGain_ = safetyTarget_;

        const bool ducking = safetyGain_ < 0.9999f;

        int idx[kMaxNotches];
        int count = 0;

        for (auto& n : notches_)
        {
            if (! n.active)
                continue;

            const float coeff = n.targetDb < n.gainDb ? engageCoeff : releaseCoeff;
            n.gainDb += (n.targetDb - n.gainDb) * coeff;

            if (std::abs (n.targetDb - n.gainDb) < 0.05f)
                n.gainDb = n.targetDb;

            if (n.gainDb > -0.02f && n.targetDb >= 0.0f)
            {
                // fully released -> give the slot back
                n.active  = false;
                n.track   = -1;
                n.pinned  = false;
                n.manual  = false;
                n.removed = false;
                n.state[0].reset();
                n.state[1].reset();
                continue;
            }

            // Redesign only when the design actually changed: a settled notch
            // keeps its coefficients, which removes both the per-sub-block trig
            // and the tiny coefficient steps that made the filter state creep.
            // Coefficient steps are smoothed over several sub-blocks so a
            // retune or a depth change does not excite a metallic ring. The
            // target stays separate until the coefficients have arrived: if the
            // target were committed immediately, the filter would freeze part
            // way between two designs.
            const bool designChanged = ! n.hasTarget
                                    || n.targetFreq != n.freq
                                    || n.targetQ != n.q
                                    || std::abs (n.targetGain - n.gainDb) > 0.005f;

            if (designChanged)
            {
                n.targetCoeffs = makePeaking (sampleRate_, (double) n.freq, (double) n.q, (double) n.gainDb);
                n.targetFreq   = n.freq;
                n.targetQ      = n.q;
                n.targetGain   = n.gainDb;
                n.hasTarget    = true;
            }

            if (n.hasTarget)
            {
                if (n.coeffFreq < 0.0f)  // first initialization: no old state to smooth from
                {
                    n.coeffs = n.targetCoeffs;
                    n.coeffFreq = n.targetFreq;
                    n.coeffQ    = n.targetQ;
                    n.coeffGain = n.targetGain;
                    n.hasTarget = false;
                }
                else
                {
                    constexpr float alpha = 0.3f;
                    auto approach = [alpha] (float& current, float target)
                    {
                        current += alpha * (target - current);
                    };

                    approach (n.coeffs.b0, n.targetCoeffs.b0);
                    approach (n.coeffs.b1, n.targetCoeffs.b1);
                    approach (n.coeffs.b2, n.targetCoeffs.b2);
                    approach (n.coeffs.a1, n.targetCoeffs.a1);
                    approach (n.coeffs.a2, n.targetCoeffs.a2);

                    const float delta = std::max ({ std::abs (n.coeffs.b0 - n.targetCoeffs.b0),
                                                    std::abs (n.coeffs.b1 - n.targetCoeffs.b1),
                                                    std::abs (n.coeffs.b2 - n.targetCoeffs.b2),
                                                    std::abs (n.coeffs.a1 - n.targetCoeffs.a1),
                                                    std::abs (n.coeffs.a2 - n.targetCoeffs.a2) });

                    if (delta < 1.0e-4f)
                    {
                        n.coeffs    = n.targetCoeffs;
                        n.coeffFreq = n.targetFreq;
                        n.coeffQ    = n.targetQ;
                        n.coeffGain = n.targetGain;
                        n.hasTarget = false;
                    }
                }
            }

            idx[count++] = (int) (&n - notches_.data());
        }

        if (count == 0)
        {
            if (ducking)
            {
                if (right != nullptr)
                    for (int s = start; s < start + span; ++s)
                    {
                        left[s]  *= safetyGain_;
                        right[s] *= safetyGain_;
                    }
                else
                    for (int s = start; s < start + span; ++s)
                        left[s] *= safetyGain_;
            }

            continue;
        }

        if (right != nullptr)
        {
            for (int s = start; s < start + span; ++s)
            {
                float l = left[s];
                float r = right[s];

                for (int k = 0; k < count; ++k)
                {
                    auto& n = notches_[(size_t) idx[k]];
                    l = processBiquad (n.coeffs, n.state[0], l);
                    r = processBiquad (n.coeffs, n.state[1], r);
                }

                left[s]  = l * safetyGain_;
                right[s] = r * safetyGain_;
            }
        }
        else
        {
            for (int s = start; s < start + span; ++s)
            {
                float l = left[s];

                for (int k = 0; k < count; ++k)
                {
                    auto& n = notches_[(size_t) idx[k]];
                    l = processBiquad (n.coeffs, n.state[0], l);
                }

                left[s] = l * safetyGain_;
            }
        }
    }

    // ---- 3b. Network B: hybrid noise suppression (optional, off by default) ---
    // Runs after the notch filters. Analyze and Manual never change the audio;
    // Off has already returned above. Effective latency while the stage runs:
    // one STFT frame (2047 samples), reported via getNoiseLatencySamples().
    if (isNoiseStageActive())
        noise_.process (left, right, numSamples);

    if (clearing_)
    {
        bool stillFading = false;

        for (const auto& n : notches_)
            if (n.active && n.gainDb < -0.02f)
                stillFading = true;

        if (! stillFading)
            clearing_ = false;
    }

    // ---- 4. GUI snapshot at ~20 Hz ----
    if (commandsChanged || ++snapshotCounter_ >= 4)
    {
        snapshotCounter_ = 0;
        publishSnapshot();
    }
}

void Engine::absorbAiMasks() noexcept
{
    ai::Mask incoming;

    while (aiQueue_.pop (incoming))
    {
        latestMask_  = incoming;
        haveMask_    = true;
        maskStampMs_ = incoming.timestampMs;
    }

    maskFresh_ = haveMask_
              && (ai::nowMs() - maskStampMs_) <= (int64_t) ai::kMaskStaleMs;

    if (! haveMask_)
    {
        aiConfidence_ = 0.0f;
        aiModel_      = ai::kModelNone;
        return;
    }

    aiModel_ = latestMask_.model;

    if (! maskFresh_)
    {
        aiConfidence_ = 0.0f;
        return;
    }

    float peak = 0.0f;
    for (int b = 0; b < kNumBands; ++b)
        peak = std::max (peak, std::clamp (latestMask_.confidence[b], 0.0f, 1.0f));

    aiConfidence_ = peak;
}

void Engine::fillPatchFrame() noexcept
{
    auto& frame = patch_[(size_t) patchWrite_];

    // 48 kHz and below: the detector FFT already has the training window.
    // Above: run a dedicated 4096/8192-point transform so the model sees the
    // same ~42.7 ms of signal and the same mel resolution it was trained on.
    if (aiFftSize_ > kFftSize)
    {
        for (int i = 0; i < aiFftSize_; ++i)
        {
            const int idx = (aiHistPos_ + kAiMaxFft - aiFftSize_ + i) & (kAiMaxFft - 1);
            aiRe_[(size_t) i]  = aiHist_[(size_t) idx] * aiWindow_[(size_t) i];
            aiIm_[(size_t) i]  = 0.0f;
            aiRe2_[(size_t) i] = aiHistR_[(size_t) idx] * aiWindow_[(size_t) i];
            aiIm2_[(size_t) i] = 0.0f;
        }

        fftAi_.forward (aiRe_.data(), aiIm_.data());
        fftAi_.forward (aiRe2_.data(), aiIm2_.data());

        const float norm = 4.0f / (float) aiFftSize_;
        const int   bins = aiFftSize_ / 2 + 1;

        for (int k = 0; k < bins; ++k)
        {
            const float magL = std::sqrt (aiRe_[(size_t) k] * aiRe_[(size_t) k]
                                          + aiIm_[(size_t) k] * aiIm_[(size_t) k]) * norm;
            const float magR = std::sqrt (aiRe2_[(size_t) k] * aiRe2_[(size_t) k]
                                          + aiIm2_[(size_t) k] * aiIm2_[(size_t) k]) * norm;
            aiDb_[(size_t) k] = std::max (20.0f * std::log10 (magL + 1.0e-9f),
                                          20.0f * std::log10 (magR + 1.0e-9f));
            aiDb_[(size_t) k] = std::max (aiDb_[(size_t) k], -120.0f);
        }

        for (int b = 0; b < kNumBands; ++b)
        {
            float level = -120.0f;

            for (int k = aiBandLo_[(size_t) b]; k <= aiBandHi_[(size_t) b]; ++k)
                level = std::max (level, aiDb_[(size_t) k]);

            frame[(size_t) b] = normalisedDb (level);
        }
    }
    else
    {
        for (int b = 0; b < kNumBands; ++b)
        {
            float level = -120.0f;

            for (int k = bandLo_[(size_t) b]; k <= bandHi_[(size_t) b]; ++k)
                level = std::max (level, db_[(size_t) k]);

            frame[(size_t) b] = normalisedDb (level);
        }
    }

    patchWrite_ = (patchWrite_ + 1) % kPatchFrames;
}

void Engine::publishPatch() noexcept
{
    const uint32_t seq = patchSeq_.load (std::memory_order_relaxed);
    patchSeq_.store (seq + 1, std::memory_order_release); // odd: writing

    auto& dst = patchSnapshot_[patchIndex_.load (std::memory_order_relaxed)];

    for (int t = 0; t < kPatchFrames; ++t)
    {
        const int src = (patchWrite_ + t) % kPatchFrames;

        for (int b = 0; b < kNumBands; ++b)
            dst[(size_t) b * (size_t) kPatchFrames + (size_t) t] = patch_[(size_t) src][(size_t) b];
    }

    patchSeq_.store (seq + 2, std::memory_order_release); // even: readable
    patchIndex_ ^= 1;
    patchRevision_.fetch_add (1, std::memory_order_release);
}

int Engine::copyAiPatch (float* out, int maxFloats) const noexcept
{
    if (out == nullptr || maxFloats <= 0)
        return 0;

    const int n = std::min (maxFloats, kPatchSize);

    for (int attempt = 0; attempt < 4; ++attempt)
    {
        const uint32_t s1 = patchSeq_.load (std::memory_order_acquire);
        if (s1 & 1u)
            continue;

        const auto& src = patchSnapshot_[patchIndex_.load (std::memory_order_relaxed) ^ 1];

        std::memcpy (out, src.data(), sizeof (float) * (size_t) n);

        const uint32_t s2 = patchSeq_.load (std::memory_order_acquire);
        if (s1 == s2)
            return n;
    }

    return 0;
}

void Engine::postAiMask (const ai::Mask& mask) noexcept
{
    aiQueue_.push (mask); // full queue: drop the message, never block
}

int Engine::getBandForFrequency (float freq) const noexcept
{
    if (freq <= bandFreq_[0])
        return 0;

    if (freq >= bandFreq_[(size_t) kNumBands - 1])
        return kNumBands - 1;

    int best = 0;
    float bestDistance = 1.0e9f;

    for (int b = 0; b < kNumBands; ++b)
    {
        const float distance = std::abs (std::log2 (freq / std::max (bandFreq_[(size_t) b], 1.0f)));

        if (distance < bestDistance)
        {
            bestDistance = distance;
            best         = b;
        }
    }

    return best;
}

void Engine::analyzeFrame() noexcept
{
    absorbAiMasks();

    const double binHz  = sampleRate_ / (double) kFftSize;
    const int    minBin = std::max (2, (int) std::ceil ((double) params_.lowFreq / binHz));
    const int    maxBin = std::min (kNumBins - 2, (int) std::floor ((double) params_.highFreq / binHz));

    if (maxBin <= minBin + 8)
        return;

    // Windowed FFT of the newest kFftSize samples of both channels. Taking the
    // louder channel per bin keeps a howl that cancels in a mono sum visible.
    float sumL = 0.0f;
    float sumR = 0.0f;

    for (int i = 0; i < kFftSize; ++i)
    {
        const int idx = (histPos_ + i) & (kFftSize - 1);
        const float l = hist_[(size_t) idx];
        const float r = histR_[(size_t) idx];
        sumL += l * l;
        sumR += r * r;
        re_[(size_t) i]  = l * window_[(size_t) i];
        im_[(size_t) i]  = 0.0f;
        re2_[(size_t) i] = r * window_[(size_t) i];
        im2_[(size_t) i] = 0.0f;
    }

    const float rmsDb = std::max (10.0f * std::log10 (sumL / (float) kFftSize + 1.0e-12f),
                                  10.0f * std::log10 (sumR / (float) kFftSize + 1.0e-12f));

    fft_.forward (re_.data(), im_.data());
    fft_.forward (re2_.data(), im2_.data());

    const float norm = 4.0f / (float) kFftSize; // Hann coherent gain

    for (int k = 0; k < kNumBins; ++k)
    {
        const float reL = re_[(size_t) k];
        const float imL = im_[(size_t) k];
        const float reR = re2_[(size_t) k];
        const float imR = im2_[(size_t) k];
        const float magL = std::sqrt (reL * reL + imL * imL) * norm;
        const float magR = std::sqrt (reR * reR + imR * imR) * norm;
        const float dbL = 20.0f * std::log10 (magL + 1.0e-9f);
        const float dbR = 20.0f * std::log10 (magR + 1.0e-9f);
        db_[(size_t) k] = std::max (std::max (dbL, dbR), -120.0f);
    }

    bool aiFrameWritten = false;

    if (params_.aiAssist && aiDecimCounter_ == 0)
    {
        fillPatchFrame();
        aiFrameWritten = true;
    }

    aiDecimCounter_ = (aiDecimCounter_ + 1) % std::max (1, aiDecimation_);

    const bool confirmFrame = (frameCount_ % kConfirmEvery) == 0;

    if (confirmFrame)
    {
        refineTracks();

        // Publish about every 10.7 ms. At 44.1/48 kHz every new frame is one
        // publish; at 96/192 kHz every second new frame is. Publishing more
        // often only copies the same patch again and wakes the worker early.
        if (params_.aiAssist && aiFrameWritten
            && (aiDecimation_ == 1 || (++aiPublishCounter_ % 2) == 0))
            publishPatch();
    }

    // fractional-octave floor (centre bins excluded so the peak cannot hide itself).
    // Summed in double: at -90 dB over a thousand bins the running sum is a five
    // digit number, and float rounding there jitters the floor by a quarter dB.
    prefix_[0] = 0.0;
    for (int k = 0; k < kNumBins; ++k)
        prefix_[(size_t) k + 1] = prefix_[(size_t) k] + (double) db_[(size_t) k];

    auto sumRange = [&] (int lo, int hi) -> double
    {
        lo = std::clamp (lo, 0, kNumBins - 1);
        hi = std::clamp (hi, lo, kNumBins - 1);
        return prefix_[(size_t) hi + 1] - prefix_[(size_t) lo];
    };

    for (int k = minBin; k <= maxBin; ++k)
    {
        // ~1/3 octave to each side, centre bins excluded so a peak cannot lift its own floor
        const int span = std::max (6, k / 3);
        const int lo   = std::max (0, k - span);
        const int hi   = std::min (kNumBins - 1, k + span);
        const int cl   = k - 3;
        const int ch   = k + 3;

        const int leftCount  = std::max (0, std::min (cl, hi + 1) - lo);
        const int rightCount = std::max (0, hi - std::max (ch, lo - 1));

        const double total = sumRange (lo, cl - 1) + sumRange (ch + 1, hi);
        const int    count = leftCount + rightCount;
        floorDb_[(size_t) k] = count > 0 ? (float) (total / (double) count) : -120.0f;
    }

    // Warm-up: the spectrum and the floor are published (the display fills up),
    // but no track is started from the transient of the stream beginning.
    if (warmupFrames_ > 0)
    {
        --warmupFrames_;

        for (auto& t : tracks_)
            t = Track {};

        return;
    }

    // ---- significant peaks (used for the harmonic check) ----
    struct Peak
    {
        float freq    = 0.0f;
        float levelDb = -120.0f;
    };

    std::array<Peak, 160> peaks {};
    int numPeaks = 0;

    for (int k = minBin; k <= maxBin && numPeaks < (int) peaks.size(); ++k)
    {
        const float level = db_[(size_t) k];

        if (level < -85.0f || level <= db_[(size_t) k - 1] || level < db_[(size_t) k + 1])
            continue;

        if (level - floorDb_[(size_t) k] < 2.5f)
            continue;

        peaks[(size_t) numPeaks++] = { (float) ((double) k * binHz), level };
    }

    // A feedback howl is a single resonance. A played note almost always brings
    // its harmonic series along, so peaks with relatives at f/3..3f are music.
    auto harmonicMatches = [&] (float freq, float level) -> int
    {
        int matches = 0;
        const float invFreq = 1.0f / std::max (freq, 1.0f);

        for (int i = 0; i < numPeaks; ++i)
        {
            const auto& p = peaks[(size_t) i];
            const float ratio = p.freq * invFreq; // multiply, not 96 divisions

            // A played note is harmonically locked to within a few cents; a
            // howl that happens to sit 3 % next to a partial is not a member of
            // that series. Loose tolerances (3-4.5 %) made real howls look
            // musical.
            // Real instruments stretch their partials (a piano string by up to
            // about 1.5 % at the sixth partial), so the upper multiples need a
            // wider window than the sub-octaves. A howl 3 % beside a partial is
            // still not part of the series.
            const bool related = std::abs (ratio - 2.0f) < 0.020f
                              || std::abs (ratio - 3.0f) < 0.035f
                              || std::abs (ratio - 0.5f) < 0.005f
                              || std::abs (ratio - 1.0f / 3.0f) < 0.004f;

            if (related && p.levelDb > level - 18.0f)
                ++matches;
        }

        return matches;
    };

    // one coincidental relation is not enough: real notes bring the series
    auto looksHarmonic = [&] (float freq, float level) -> bool
    {
        return harmonicMatches (freq, level) >= 2;
    };

    // ---- peak picking (with the optional AI band mask as extra evidence) ----
    const bool aiOn = params_.aiAssist && maskFresh_;

    // Adaptive level gate instead of a fixed -60 dB: in a quiet ballad a howl
    // can sit 20 dB below the old fixed gate and still be the loudest thing in
    // the room. It never opens below -82 dB, and in a loud mix it closes, where
    // a peak 48 dB under the programme cannot be a problem yet.
    const float gateDb = std::max (-82.0f, rmsDb - 48.0f);

    int numCandidates = 0;

    for (int k = minBin; k <= maxBin && numCandidates < (int) candidates_.size(); ++k)
    {
        const float level = db_[(size_t) k];

        if (level < gateDb) // never chase the noise floor
            continue;

        if (level <= db_[(size_t) k - 1] || level < db_[(size_t) k + 1])
            continue;

        float prominence = level - floorDb_[(size_t) k];
        float aiConfidence = 0.0f;

        if (aiOn)
        {
            const int band = binBand_[(size_t) k];
            aiConfidence = std::clamp (latestMask_.confidence[band], 0.0f, 1.0f);

            if (aiConfidence > ai::kAiBoostFloor)
                prominence += ai::kAiBoostDb * (aiConfidence - ai::kAiBoostFloor)
                                              / (1.0f - ai::kAiBoostFloor);
        }

        if (prominence < params_.sensitivityDb)
            continue;

        // a howl is narrow: neighbours four bins away must already be far down
        // (clamped: at the edges of the band the neighbour is simply the first
        // or last bin, never an index outside the array)
        const int lo4 = std::max (0, k - 4);
        const int hi4 = std::min (kNumBins - 1, k + 4);

        if (level - db_[(size_t) lo4] < 5.0f || level - db_[(size_t) hi4] < 5.0f)
            continue;

        // A howl is also *isolated*: about a sixth of an octave away the
        // spectrum must be clearly below it. A peak that only exists on the
        // skirt of a nearby partial fails here, which is what a reinforced
        // partial or a chord-change artefact looks like (G13).
        {
            const int iso = std::max (3, (int) std::lround ((double) k * 0.1225)); // 2^(1/6)-1
            const int loIso = std::max (0, k - iso);
            const int hiIso = std::min (kNumBins - 1, k + iso);

            if (level - db_[(size_t) loIso] < 6.0f || level - db_[(size_t) hiIso] < 6.0f)
                continue;
        }

        // A very confident model may override the harmonic veto (the engine
        // documents the mask as additional evidence, not as a veto). Admission
        // stays harmonic for pure DSP so a dense mix cannot flood the tracker.
        if (! (aiOn && aiConfidence >= 0.85f)
            && looksHarmonic ((float) ((double) k * binHz), level))
            continue;

        const float a = db_[(size_t) k - 1];
        const float b = level;
        const float c = db_[(size_t) k + 1];
        const float denom = a - 2.0f * b + c;

        float delta = 0.0f;
        if (std::abs (denom) > 1.0e-5f)
            delta = std::clamp (0.5f * (a - c) / denom, -0.5f, 0.5f);

        Candidate cand;
        cand.freq         = (float) (((double) k + (double) delta) * binHz);
        cand.levelDb      = b - 0.25f * (a - c) * delta;
        cand.prominence   = cand.levelDb - floorDb_[(size_t) k];
        cand.aiConfidence = aiConfidence;

        if (numCandidates > 0
            && std::abs (candidates_[(size_t) numCandidates - 1].freq - cand.freq) < 2.0f * (float) binHz)
        {
            if (cand.levelDb > candidates_[(size_t) numCandidates - 1].levelDb)
                candidates_[(size_t) numCandidates - 1] = cand;
            continue;
        }

        candidates_[(size_t) numCandidates++] = cand;
    }

    // ---- tracking ----
    const int frame = ++frameCount_;
    const float frameRate = (float) (sampleRate_ / (double) kHop);
    const int attackFrames = std::max (2, (int) std::lround (params_.attackMs * 0.001f * frameRate));
    const int releaseFrames = std::max (2, (int) std::lround (params_.releaseMs * 0.001f * frameRate));
    // A resonance that already dominates the mix and is still climbing does not
    // have to sit out the whole attack window: that is the audible case.
    const int fastFrames = std::max (2, attackFrames / 4);

    // Growth over the last kTrendFrames frames, as a least-squares slope. A
    // single frame-to-frame difference is dominated by the programme (a vibrato
    // peak jumps several dB per 5 ms frame); a regression over ~48 ms is not,
    // and 48 ms is still short enough to extrapolate the next 70 ms.
    // Growth is measured twice: absolute (dB/s) and relative to the programme
    // (dB/s of level minus programme RMS). The relative slope is the one that
    // separates a real loop from a note attack: an orchestra, a chord change or
    // a drum hit lifts the peak and the programme together, so the relative
    // slope stays near zero, while a feedback howl climbs out of a steady
    // programme. Using only the absolute slope is what made a chord change at
    // ~950 Hz look like feedback (G13).
    auto measureTrend = [&] (Track& track, float& slopeDbPerSec, float& relSlopeDbPerSec,
                             float& risingShare) noexcept
    {
        const int n = std::min (track.histCount, kTrendFrames);

        slopeDbPerSec    = 0.0f;
        relSlopeDbPerSec = 0.0f;
        risingShare      = 0.5f;

        if (n < 3)
            return;

        const int start = track.histPos + 32 - n; // oldest entry of the window
        float mean = 0.0f;
        float relMean = 0.0f;

        for (int i = 0; i < n; ++i)
        {
            mean    += track.levelHist[(size_t) ((start + i) % 32)];
            relMean += track.relHist[(size_t) ((start + i) % 32)];
        }

        mean    /= (float) n;
        relMean /= (float) n;

        const float centre = 0.5f * (float) (n - 1);
        float num = 0.0f;
        float relNum = 0.0f;
        float den = 0.0f;
        int   up  = 0;

        for (int i = 0; i < n; ++i)
        {
            const float value = track.levelHist[(size_t) ((start + i) % 32)];
            const float rel   = track.relHist[(size_t) ((start + i) % 32)];
            const float x     = (float) i - centre;

            num    += x * (value - mean);
            relNum += x * (rel - relMean);
            den    += x * x;

            if (i > 0 && value > track.levelHist[(size_t) ((start + i - 1) % 32)] + 0.05f)
                ++up;
        }

        if (den > 0.0f)
        {
            slopeDbPerSec    = num / den * frameRate;
            relSlopeDbPerSec = relNum / den * frameRate;
        }

        risingShare = (float) up / (float) (n - 1);
    };

    bool seen[kMaxTracks] = {};

    for (int c = 0; c < numCandidates; ++c)
    {
        const auto& cand = candidates_[(size_t) c];
        int best = -1;
        float bestDist = 0.025f; // ~1/40 octave

        for (int t = 0; t < kMaxTracks; ++t)
        {
            const auto& track = tracks_[(size_t) t];
            if (! track.active)
                continue;

            const float dist = std::abs (std::log2 (cand.freq / std::max (track.freq, 1.0f)));
            if (dist < bestDist)
            {
                bestDist = dist;
                best     = t;
            }
        }

        if (best < 0)
        {
            for (int t = 0; t < kMaxTracks; ++t)
            {
                if (! tracks_[(size_t) t].active)
                {
                    auto& track = tracks_[(size_t) t];
                    track = Track {};
                    track.active       = true;
                    track.freq         = cand.freq;
                    track.levelDb      = cand.levelDb;
                    track.startLevelDb = cand.levelDb;
                    track.prominence   = cand.prominence;
                    track.floorDb      = cand.levelDb - cand.prominence;
                    track.evidence     = 1.0f;
                    track.lastSeen     = frame;
                    track.aiConfidence = cand.aiConfidence;
                    track.histPos      = 0;
                    track.histCount    = 1;
                    for (float& h : track.levelHist)
                        h = cand.levelDb;
                    for (float& h : track.relHist)
                        h = cand.levelDb - rmsDb;
                    for (float& h : track.freqHist)
                        h = cand.freq;
                    track.freqCount = 1;
                    best = t;
                    break;
                }
            }
        }
        else
        {
            auto& track = tracks_[(size_t) best];
            track.freq       = 0.75f * track.freq + 0.25f * cand.freq;
            track.levelDb    = cand.levelDb;
            track.prominence = cand.prominence;
            track.floorDb    = cand.levelDb - cand.prominence;
            track.evidence   = std::min (track.evidence + 1.0f, (float) attackFrames * 2.0f);
            track.lastSeen   = frame;
            track.aiConfidence += 0.35f * (cand.aiConfidence - track.aiConfidence);

            track.levelHist[(size_t) track.histPos] = cand.levelDb;
            track.relHist[(size_t) track.histPos]   = cand.levelDb - rmsDb;
            track.histPos = (track.histPos + 1) % 32;
            track.histCount = std::min (track.histCount + 1, 32);

            // The raw candidate frequency, not the smoothed track: a vibrato
            // must remain visible as modulation even though the tracker damps it.
            track.freqHist[(size_t) track.freqPos] = cand.freq;
            track.freqPos = (track.freqPos + 1) % 32;
            track.freqCount = std::min (track.freqCount + 1, 32);

            if (cand.levelDb > track.startLevelDb + 6.0f)
                track.grown = true;
        }

        if (best >= 0)
            seen[best] = true;
    }

    const int maxNotches = std::clamp (params_.maxNotches, 1, (int) kMaxNotches);

    for (int t = 0; t < kMaxTracks; ++t)
    {
        auto& track = tracks_[(size_t) t];
        if (! track.active)
            continue;

        // a notch released by the gain smoother must not stay linked, or the
        // track would hold a stale slot and never engage again
        if (track.notch >= 0 && ! notches_[(size_t) track.notch].active)
            track.notch = -1;

        if (! seen[t])
        {
            track.evidence = std::max (0.0f, track.evidence - 1.5f);
            track.aiConfidence *= 0.85f;
        }
        // keep a track alive as long as it owns a notch
        if (track.evidence <= 0.0f && track.notch < 0)
        {
            track.active = false;
            continue;
        }

        float slopeDbPerSec = 0.0f;
        float relSlopeDbPerSec = 0.0f;
        float risingShare   = 0.5f;
        measureTrend (track, slopeDbPerSec, relSlopeDbPerSec, risingShare);

        // The slope is a derivative, the noisiest quantity in the detector, so
        // it is smoothed once more over the frame sequence.
        track.riseDbPerSec    = 0.6f * track.riseDbPerSec + 0.4f * slopeDbPerSec;
        track.relRiseDbPerSec = 0.6f * track.relRiseDbPerSec + 0.4f * relSlopeDbPerSec;
        track.riseRatio       = risingShare;
        track.predictedDb     = track.levelDb
                              + std::max (0.0f, track.riseDbPerSec) * (kPredictHorizonMs * 0.001f);

        // Peak-to-peak spread of the recent peak frequencies, relative to the
        // centre. Static howls stay well under 2 %; a peak that hops between
        // partials during a chord change does not.
        {
            auto spreadOver = [&] (int frames) noexcept
            {
                const int fw = std::min (track.freqCount, frames);
                float fMin = 1.0e9f;
                float fMax = 0.0f;

                for (int i = 0; i < fw; ++i)
                {
                    const float f = track.freqHist[(size_t) ((track.freqPos + 32 - 1 - i) % 32)];
                    fMin = std::min (fMin, f);
                    fMax = std::max (fMax, f);
                }

                return fw > 1 && fMax > 0.0f
                         ? (fMax - fMin) / std::max (0.5f * (fMax + fMin), 1.0f)
                         : 0.0f;
            };

            track.freqSpread     = spreadOver (kTrendFrames); // ~48 ms
            track.freqSpreadLong = spreadOver (32);           // ~170 ms
        }

        // growth over the last half of the attack window: a howl keeps
        // climbing, a played note has settled by then
        const int relWindow = std::clamp (attackFrames, 2, 24);

        // Level change of this peak relative to the programme over the evidence
        // window (~128 ms at most). This is loop gain in dB: a musical attack
        // lifts both, feedback does not.
        const float relGrowthLong = track.histCount > relWindow
                                      ? track.relHist[(size_t) ((track.histPos + 32 - 1) % 32)]
                                          - track.relHist[(size_t) ((track.histPos + 32 - 1 - relWindow) % 32)]
                                      : 0.0f;

        // The stationarity limit is bounded by the analysis resolution: at
        // 90 Hz a bin is 23 Hz wide, so parabolic interpolation legitimately
        // jitters by a few percent. Below ~500 Hz the resolution, not the
        // signal, sets the spread.
        const float spreadFloor = 0.75f * (float) binHz / std::max (track.freq, 1.0f);
        const bool steady      = track.freqSpread < std::max (0.02f, spreadFloor);
        const bool steadyLoose = track.freqSpread < std::max (0.035f, 1.5f * spreadFloor);

        // Over ~170 ms a howl still sits still; a glissando or a wide vibrato
        // does not. This gate guards the "dominant steady peak" path, which is
        // the one a solo instrument or a whistle can trigger.
        // The long window needs enough samples to mean anything: with one or two
        // entries every peak is "steady", and a glissando would be cut in its
        // first frames, before it has moved far enough to look like a sweep.
        const bool longSteady  = track.freqCount >= 10
                              && track.freqSpreadLong < std::max (0.03f, 1.5f * spreadFloor);

        // A howl holds its frequency; a glissando, a portamento or a vibrato
        // sweep does not. 3.5 % over ~0.2 s is already a very fast drift for a
        // real loop, and the fine FFT resolves far better than that, so this
        // test does not need the bin-resolution floor.
        const bool stationary  = track.freqCount >= 12
                              && track.freqSpreadLong < 0.035f;
        const bool rising = relGrowthLong > 2.0f;

        const float aboveProgramme = track.levelDb - rmsDb;
        const int   relSpan = std::clamp (kOnsetRise, 1, 31);
        const float relGrowth = track.histCount > relSpan
                                  ? track.relHist[(size_t) ((track.histPos + 32 - 1) % 32)]
                                      - track.relHist[(size_t) ((track.histPos + 32 - 1 - relSpan) % 32)]
                                  : 0.0f;
        const bool  strongPeak     = track.prominence >= params_.sensitivityDb + 15.0f;
        const bool  musical        = looksHarmonic (track.freq, track.levelDb);

        // A model may only overrule the detector when it is very confident and
        // the peak is at least in the neighbourhood of the programme. The
        // built-in baseline scorer reached 0.71 on a musical partial 20 dB
        // below the mix and placed a notch there; that is exactly the kind of
        // unsupervised permanent filter the specification forbids.
        const bool  aiStrong       = aiOn && track.aiConfidence >= 0.85f
                                          && (track.levelDb - rmsDb) >= -15.0f
                                          // The model may speed a decision up, but
                                          // it may not overrule the steady test: a
                                          // glissando sweeps through the band and
                                          // looks like a strong peak frame by frame.
                                          && longSteady
                                          && track.evidence >= 4.5f;

        // A howl either keeps climbing, stands far out of the mix, or the
        // trained model is confident that this band is feedback.
        // A peak that is still far below the programme may be a musical
        // resonance fading in with the arrangement. Cutting it would dull the
        // voice for no audible benefit. The proactive and onset lanes already
        // cover the case where such a peak is about to become audible.
        const bool audibleRisk = aboveProgramme >= -15.0f || aiStrong;

        // A steady, strong peak without growth is only trusted when it is
        // louder than the whole programme. Real feedback that loud is audible
        // and must be cut, rising or not.
        // A steady, strong peak only counts as a howl when it clearly owns the
        // mix. A solo bass note can be the loudest thing in a quiet passage
        // without being feedback; 6 dB above the whole programme is a howl.
        // A peak that sits far below the whole programme is not an imminent
        // howl, even when it slowly gains a couple of dB: that is what a
        // crescendo in the arrangement looks like. New cuts therefore need the
        // peak within 6 dB of the programme (or very confident model evidence).
        // Music Guard off relaxes the musical knowledge, not this sanity rule:
        // an unrelated peak 20 dB under the mix is never a howl.
        const bool loudEnough = track.levelDb >= kMinCutLevelDb;

        const bool trusted = aiStrong
                          || (audibleRisk && loudEnough && aboveProgramme >= -6.0f && steadyLoose
                              && (! params_.musicGuard
                                  || (! musical
                                      && stationary
                              && (rising || (strongPeak && longSteady
                                                     && aboveProgramme >= 0.0f)))));

        // Fast lane: dominant, climbing, clearly not a played note. The
        // narrowness and harmonic checks have already rejected music, so
        // cutting after a quarter of the attack time is safe here and is
        // what makes the suppressor feel immediate on stage. The slope used
        // here is the regression, not one noisy frame difference.
        const bool urgent = ! musical
                         && steady
                         && relGrowthLong > 1.0f
                         && track.prominence >= params_.sensitivityDb + 12.0f
                         && aboveProgramme >= 0.0f
                         && track.riseDbPerSec > 0.55f * frameRate;

        // Proactive lane: the resonance is not audible yet, but the measured
        // growth rate puts it above the programme within kPredictHorizonMs.
        // Waiting for audibility is exactly what makes feedback audible, so a
        // shallow, wide cut goes in now, while nobody can hear the howl. A
        // played note is excluded twice: by its harmonic series and by the fact
        // that it does not keep climbing (riseRatio requires a monotone ramp,
        // not the 2 dB wobble of a vibrato peak).
        const bool predictedHit = ! musical
                               && steady
                               && longSteady
                               && stationary
                               && aboveProgramme >= -6.0f
                               // ~64 ms of history, or a peak that already owns
                               // the mix by 6 dB (a step from silence never does)
                               && (track.histCount >= 12 || aboveProgramme >= 6.0f)
                               && relGrowthLong >= 1.0f
                               && track.relRiseDbPerSec >= 15.0f
                               && track.evidence >= 4.5f  // moderately reduced
                               && track.riseRatio >= 0.72f  // slightly more lenient
                               && track.riseDbPerSec >= kPredictRiseDbPerSec
                               && track.prominence >= params_.sensitivityDb + 5.5f  // moderate threshold
                               && aboveProgramme >= -9.5f  // slightly wider
                               && track.predictedDb >= rmsDb;

        const bool ready = track.evidence >= (float) attackFrames
                        || (urgent && track.evidence >= (float) fastFrames);

        // ---- engage ----
        // Analyze mode shows what would happen without touching the signal.
        if (! clearing_ && params_.mode != Mode::Analyze)
        {
            if (ready && trusted)
            {
                if (track.notch < 0)
                    allocateNotch (t, false);

                track.confirmed = true;
            }
            else if (track.notch < 0 && ! track.onsetTried
                     && (predictedHit
                         || (track.evidence >= (float) kOnsetFrames
                             && steady
                             && stationary
                             && longSteady
                             && ! musical
                             && aboveProgramme >= -6.0f  // close enough to matter
                             && relGrowthLong > 1.0f
                             && relGrowth > 1.9f  // moderately sensitive
                             && track.prominence >= params_.sensitivityDb + 2.5f)))  // moderate threshold
            {
                // Onset lane: act on the trajectory, not on the finished howl.
                // A narrow, non-harmonic peak whose level is climbing relative
                // to the programme (a steady musical peak does not do that) gets
                // a shallow, wide cut after ~32 ms, which lowers the loop gain
                // while the resonance is still building. Depth and Q follow as
                // soon as the evidence is complete.
                allocateNotch (t, true);
            }
        }

        // ---- follow / release ----
        if (track.notch >= 0)
        {
            auto& notch = notches_[(size_t) track.notch];
            notch.levelDb = track.levelDb;

            // A fixed filter is frozen on purpose: no retune, no extra depth,
            // no expiry and no dynamic release. That is what LOCK promises.
            if (notch.pinned)
                continue;

            // A shallow onset cut that never turned into a real howl expires:
            // it was a hunch, not a latched notch. The track itself stays alive
            // so a steady resonance (a quiet one that only the AI mask lifts
            // over the threshold, for instance) can still be confirmed by the
            // regular path.
            const bool preCutExpired = track.preCut && ! track.confirmed
                                    && (frame - track.onsetFrame) > kOnsetHold;

            if (seen[t] && ! preCutExpired)
            {
                const float diff = track.freq - notch.freq;
                if (std::abs (diff) > 2.0f)
                    notch.freq += 0.15f * diff; // slow retune, no zipper

                if (params_.autoQ && track.q > 0.0f)
                {
                    // WIDTH is the upper bound in Auto-Q mode: the engineer
                    // decides how narrow the automatic notch may become.
                    const float autoLimit = std::clamp (params_.q, kMinAutoQ, kMaxAutoQ);
                    notch.q += kAutoQSlew * (std::clamp (track.q, kMinAutoQ, autoLimit) - notch.q);
                }

                // A resonance that keeps climbing is not yet tamed. The extra
                // depth follows the measured growth rate directly: a first-order
                // follower cannot wind up (the old integrator overshot and left a
                // hole in the voice for a second) and it relaxes by itself the
                // moment the loop is broken.
                const float extra = std::clamp (track.riseDbPerSec * 0.02f, 0.0f, 12.0f);
                notch.boostDb += 0.25f * (extra - notch.boostDb);

                const float target = trackDepthDb (params_, depthBasisDb (track), ! track.confirmed);
                const float limit  = std::max (6.0f, std::abs (params_.depthDb));
                notch.targetDb = -std::min (target + notch.boostDb, limit);
            }

            if (preCutExpired)
            {
                if (shouldRecordRelease (notch.targetDb))
                    recordHistory (HistoryEventType::released, notch.freq, -notch.targetDb,
                                   notch.q, notch.id, notch.manual, notch.pinned);

                notch.targetDb = 0.0f;

                if (notch.gainDb > -0.1f)
                {
                    freeNotch (track.notch);
                    track.notch = -1;
                    track.preCut = false;
                }
            }

            if (params_.mode == Mode::Dynamic
                && (frame - track.lastSeen) > releaseFrames)
            {
                if (shouldRecordRelease (notch.targetDb))
                    recordHistory (HistoryEventType::released, notch.freq, -notch.targetDb,
                                   notch.q, notch.id, notch.manual, notch.pinned);

                notch.targetDb = 0.0f;

                if (notch.gainDb > -0.1f)
                {
                    freeNotch (track.notch);
                    track.notch = -1;
                    track.active = false;
                }
            }
        }
    }

    // ---- residual loop-gain trim ------------------------------------------
    // A notch removes one narrow band, so whatever is left of a howl at the
    // tracked frequency is exactly the loop gain that is still above one.
    // Trimming that broadband — a few dB, only while the howl is louder than the
    // whole programme — is the one measure that provably stabilises the loop
    // even when every notch is already busy: "if the gain is sufficiently
    // reduced, an unstable system is guaranteed to be stabilized"
    // (van Waterschoot & Moonen, Fifty Years of Acoustic Feedback Control).
    // It cannot colour the voice: it never engages on a harmonic peak, it only
    // starts once a howl is above the programme, and it is gone 150 ms later.
    float duckDb = 0.0f;

    if (! clearing_ && params_.mode != Mode::Analyze)
    {
        for (const auto& track : tracks_)
        {
            if (! track.active)
                continue;

            float residualDb = track.levelDb;

            if (track.notch >= 0 && notches_[(size_t) track.notch].active)
                residualDb += notches_[(size_t) track.notch].gainDb;

            // Only a confirmed howl may trigger the trim. An unconfirmed peak is
            // still just a suspicion, and a suspicion must never move the level
            // of the programme — that would be audible pumping on a loud note.
            if (track.confirmed && ! looksHarmonic (track.freq, track.levelDb))
                duckDb = std::max (duckDb, residualDb - (rmsDb + kAudibleMarginDb));
        }
    }

    safetyTarget_ = (float) std::pow (10.0, -(double) std::clamp (duckDb, 0.0f, kMaxSafetyDb) / 20.0);

    // reserve slots that the user's max-notch setting removed
    int used = 0;
    for (auto& n : notches_)
    {
        if (! n.active)
            continue;

        if (++used > maxNotches && n.targetDb < 0.0f)
            n.targetDb = 0.0f;
    }
}

void Engine::refineTracks() noexcept
{
    bool any = false;
    bool needFine = false;

    for (auto& t : tracks_)
    {
        if (! t.active)
            continue;

        any = true;
        ++t.fineAge;

        // A confirmed track with a measured Q only needs a refresh now and then;
        // this removes two thirds of the 4096-point transforms in steady state.
        if (! t.confirmed || t.q <= 0.0f || t.fineAge >= 4)
            needFine = true;
    }

    if (! any || ! needFine)
        return;

    for (int i = 0; i < kFineSize; ++i)
    {
        const int idx = (histFinePos_ + i) & (kFineSize - 1);
        reFine_[(size_t) i]  = histFine_[(size_t) idx] * windowFine_[(size_t) i];
        imFine_[(size_t) i]  = 0.0f;
        reFine2_[(size_t) i] = histFineR_[(size_t) idx] * windowFine_[(size_t) i];
        imFine2_[(size_t) i] = 0.0f;
    }

    fftFine_.forward (reFine_.data(), imFine_.data());
    fftFine_.forward (reFine2_.data(), imFine2_.data());

    const float  norm  = 4.0f / (float) kFineSize;
    const double binHz = sampleRate_ / (double) kFineSize;
    const int    minBin = std::max (2, (int) std::ceil ((double) params_.lowFreq / binHz));
    const int    maxBin = std::min (kFineBins - 2, (int) std::floor ((double) params_.highFreq / binHz));

    for (int k = 0; k < kFineBins; ++k)
    {
        const float reL = reFine_[(size_t) k];
        const float imL = imFine_[(size_t) k];
        const float reR = reFine2_[(size_t) k];
        const float imR = imFine2_[(size_t) k];
        const float magL = std::sqrt (reL * reL + imL * imL) * norm;
        const float magR = std::sqrt (reR * reR + imR * imR) * norm;
        fineDb_[(size_t) k] = std::max (std::max (20.0f * std::log10 (magL + 1.0e-9f),
                                                  20.0f * std::log10 (magR + 1.0e-9f)), -120.0f);
    }

    for (auto& track : tracks_)
    {
        if (! track.active)
            continue;

        track.fineAge = 0;

        const int centre = (int) std::lround ((double) track.freq / binHz);
        const int lo = std::max (minBin + 1, centre - 3);
        const int hi = std::min (maxBin - 1, centre + 3);

        if (hi <= lo)
            continue;

        int   peak   = lo;
        float peakDb = fineDb_[(size_t) lo];

        for (int k = lo + 1; k <= hi; ++k)
        {
            if (fineDb_[(size_t) k] > peakDb)
            {
                peakDb = fineDb_[(size_t) k];
                peak   = k;
            }
        }

        if (peakDb < -75.0f)
            continue;

        const float a = fineDb_[(size_t) peak - 1];
        const float b = peakDb;
        const float c = fineDb_[(size_t) peak + 1];
        const float denom = a - 2.0f * b + c;

        float delta = 0.0f;
        if (std::abs (denom) > 1.0e-5f)
            delta = std::clamp (0.5f * (a - c) / denom, -0.5f, 0.5f);

        const float refined = (float) (((double) peak + (double) delta) * binHz);

        // only trust the confirmation when it lands on the tracked resonance
        if (std::abs (refined - track.freq) > 45.0f)
            continue;

        track.freq += 0.5f * (refined - track.freq);

        // -6 dB width of the fine peak -> automatic notch Q.
        // The measured width always contains the analysis window (a Hann
        // mainlobe is about two bins wide), so subtract that first: otherwise
        // every low resonance looks broad and gets a notch that eats the voice.
        const float half = peakDb - 6.0f;
        int l = peak;
        int r = peak;

        while (l > minBin && (peak - l) < 24 && fineDb_[(size_t) l - 1] > half)
            --l;

        while (r < maxBin && (r - peak) < 24 && fineDb_[(size_t) r + 1] > half)
            ++r;

        const float measuredHz = (float) ((double) (r - l) * binHz);
        const float widthHz    = std::max (measuredHz - 2.0f * (float) binHz, 0.5f * measuredHz);
        const float qEst = std::clamp (track.freq / std::max (widthHz, 0.25f), kMinAutoQ, kMaxAutoQ);
        track.q = track.q <= 0.0f ? qEst : 0.85f * track.q + 0.15f * qEst;
    }
}

void Engine::allocateNotch (int trackIndex, bool preliminary) noexcept
{
    auto& track = tracks_[(size_t) trackIndex];
    const int maxNotches = std::clamp (params_.maxNotches, 1, (int) kMaxNotches);

    // never double-cut the same frequency twice; a notch that is already
    // fading out is not a valid target for a new track
    for (const auto& n : notches_)
    {
        if (! n.active || n.removed)
            continue;

        if (std::abs (std::log2 (n.freq / std::max (track.freq, 1.0f))) < 0.03f)
        {
            track.notch = (int) (&n - notches_.data());

            if (preliminary)
            {
                track.preCut    = true;
                track.onsetTried = true;
                track.onsetFrame = frameCount_;
            }

            return;
        }
    }

    int slot     = -1;
    int active   = 0;

    for (int i = 0; i < maxNotches; ++i)
    {
        if (! notches_[(size_t) i].active)
        {
            slot = i;
            break;
        }
        ++active;
    }

    if (slot < 0 && active >= maxNotches)
    {
        // steal the quietest slot, but only if its howl has already gone away
        float quietest = 1.0e9f;

        for (int i = 0; i < maxNotches; ++i)
        {
            auto& n = notches_[(size_t) i];

            if (n.pinned)
                continue; // a fixed filter is never stolen

            if (n.removed)
            {
                slot = i;
                break;
            }

            if (n.track >= 0)
            {
                const auto& other = tracks_[(size_t) n.track];
                if (other.evidence > 1.0f)
                    continue; // still an active howl here
            }

            if (n.levelDb < quietest)
            {
                quietest = n.levelDb;
                slot     = i;
            }
        }

        if (slot < 0)
            return; // all slots are busy with live howls
    }

    if (slot < 0)
        return;

    auto& notch = notches_[(size_t) slot];

    // the previous owner (if this slot was stolen) must forget it
    if (notch.active && notch.track >= 0 && notch.track != trackIndex)
        tracks_[(size_t) notch.track].notch = -1;

    // Reusing a slot is a release only while that notch still has a real cut
    // target. A notch that is already fading out (targetDb == 0) has its
    // release event; logging it again here creates a phantom entry every time
    // the slot is recycled.
    if (notch.active && notch.track != trackIndex
        && shouldRecordRelease (notch.targetDb))
        recordHistory (HistoryEventType::released, notch.freq, -notch.targetDb,
                       notch.q, notch.id, notch.manual, notch.pinned);

    // Adaptive attenuation: cut only as deep as this resonance actually stands
    // out of the local floor, plus a small margin — or as deep as it is about
    // to, when the growth rate predicts it. A fixed maximum cut on a peak that
    // barely crosses the threshold removes voice that never howled.
    const float depth = trackDepthDb (params_, depthBasisDb (track), preliminary);
    const float qBasis = track.q > 0.0f ? track.q : params_.q;

    notch = Notch {};
    notch.id       = nextNotchId_++;
    if (nextNotchId_ == 0)
        nextNotchId_ = 1;
    notch.active   = true;
    notch.freq     = track.freq;
    notch.gainDb   = 0.0f;
    notch.targetDb = -depth;
    notch.levelDb  = track.levelDb;
    // Auto-Q engages wide and narrows over the next few hundred milliseconds.
    // A narrow notch is right for a settled howl, but a howl that is still
    // moving can slip out of it; the wide engagement is the safety margin.
    const float autoLimit   = std::clamp (params_.q, kMinAutoQ, kMaxAutoQ);
    const float engageLimit = std::min (autoLimit, kInitialQMax);
    notch.q        = preliminary
                       ? std::clamp (qBasis * kOnsetQScale, 3.0f, 12.0f)
                       : (params_.autoQ ? std::clamp (qBasis, kMinAutoQ, engageLimit)
                                        : params_.q);
    notch.track    = trackIndex;
    notch.age      = frameCount_;
    notch.state[0].reset();
    notch.state[1].reset();

    track.notch = slot;

    if (preliminary)
    {
        track.preCut    = true;
        track.onsetTried = true;
        track.onsetFrame = frameCount_;
    }

    recordHistory (preliminary ? HistoryEventType::onset : HistoryEventType::detected,
                   notch.freq, depth, notch.q, notch.id, false, false, track.aiConfidence);
}

void Engine::freeNotch (int notchIndex) noexcept
{
    if (notchIndex < 0 || notchIndex >= (int) kMaxNotches)
        return;

    auto& n = notches_[(size_t) notchIndex];
    n.active  = false;
    n.track   = -1;
    n.pinned  = false;
    n.manual  = false;
    n.removed = false;
    n.gainDb  = 0.0f;
    n.targetDb = 0.0f;
    n.state[0].reset();
    n.state[1].reset();
}

bool Engine::postCommand (const Command& command)
{
    // The producer side is serialised: the editor and a host state restore can
    // both post. The consumer (audio thread) never touches this mutex.
    std::lock_guard<std::mutex> lock (commandMutex_);
    return commandQueue_.push (command);
}

void Engine::addManualNotch (float freqHz, float q, float depthDb)
{
    Command command;
    command.type    = Command::Type::add;
    command.freq    = freqHz;
    command.q       = q;
    command.depthDb = depthDb;
    postCommand (command);
}

void Engine::updateNotch (uint32_t id, float freqHz, float q, float depthDb)
{
    Command command;
    command.type    = Command::Type::update;
    command.id      = id;
    command.freq    = freqHz;
    command.q       = q;
    command.depthDb = depthDb;
    postCommand (command);
}

void Engine::removeNotch (uint32_t id)
{
    Command command;
    command.type = Command::Type::remove;
    command.id   = id;
    postCommand (command);
}

void Engine::setNotchPinned (uint32_t id, bool pinned)
{
    Command command;
    command.type   = Command::Type::pin;
    command.id     = id;
    command.pinned = pinned;
    postCommand (command);
}

void Engine::lockAllNotches (bool locked)
{
    Command command;
    command.type   = Command::Type::pinAll;
    command.pinned = locked;
    postCommand (command);
}

void Engine::restoreNotches (const SavedNotch* notches, int count)
{
    Command command;
    command.type  = Command::Type::restore;
    command.count = std::clamp (count, 0, (int) kMaxNotches);

    if (notches != nullptr)
        for (int i = 0; i < command.count; ++i)
            command.saved[i] = notches[i];

    if (postCommand (command))
        clearPending_.store (false, std::memory_order_release);
}

int Engine::getSavedNotches (SavedNotch* out, int maxOut) const noexcept
{
    if (out == nullptr || maxOut <= 0)
        return 0;

    // A queued CLEAR is user intent: report an empty set even before the audio
    // thread has applied the fade, so the host cannot save a cleared set.
    if (clearPending_.load (std::memory_order_acquire))
        return 0;

    for (int attempt = 0; attempt < 4; ++attempt)
    {
        const uint32_t s1 = snapshotSeq_.load (std::memory_order_acquire);
        if (s1 & 1u)
            continue;

        const auto& snap = snapshot_[snapshotIndex_.load (std::memory_order_relaxed) ^ 1];
        int count = 0;

        for (int i = 0; i < snap.numNotches && count < maxOut; ++i)
        {
            if (! snap.notchPinned[i])
                continue;

            out[count].freq    = snap.notchFreq[i];
            out[count].q       = snap.notchQ[i];
            out[count].depthDb = std::clamp (-snap.notchTarget[i], 0.0f, 36.0f);
            out[count].pinned  = true;
            out[count].manual  = snap.notchManual[i];
            ++count;
        }

        const uint32_t s2 = snapshotSeq_.load (std::memory_order_acquire);
        if (s1 == s2)
            return count;
    }

    return 0;
}

void Engine::clearHistory()
{
    Command command;
    command.type = Command::Type::clearHistory;
    postCommand (command);
}

void Engine::recordHistory (HistoryEventType type, float freqHz, float depthDb, float q,
                            uint32_t id, bool manual, bool pinned, float confidence) noexcept
{
    const uint32_t seq = historySeq_.load (std::memory_order_relaxed);
    historySeq_.store (seq + 1, std::memory_order_release); // odd: writing

    auto& event = history_[(size_t) historyWrite_];
    event.timeSeconds = engineTimeSeconds_;
    event.freqHz      = freqHz;
    event.depthDb     = depthDb;
    event.q           = q;
    event.confidence  = confidence;
    event.id          = id;
    event.type        = type;
    event.manual      = manual;
    event.pinned      = pinned;

    historyWrite_ = (historyWrite_ + 1) % kMaxHistory;
    historyCount_ = std::min (historyCount_ + 1, kMaxHistory);

    historySeq_.store (seq + 2, std::memory_order_release); // even: readable
    historyRevision_.fetch_add (1, std::memory_order_release);
}

void Engine::clearHistoryNow() noexcept
{
    const uint32_t seq = historySeq_.load (std::memory_order_relaxed);
    historySeq_.store (seq + 1, std::memory_order_release);

    historyWrite_ = 0;
    historyCount_ = 0;

    historySeq_.store (seq + 2, std::memory_order_release);
    historyRevision_.fetch_add (1, std::memory_order_release);
}

int Engine::getHistory (HistoryEvent* out, int maxOut) const noexcept
{
    if (out == nullptr || maxOut <= 0)
        return 0;

    for (int attempt = 0; attempt < 4; ++attempt)
    {
        const uint32_t s1 = historySeq_.load (std::memory_order_acquire);
        if (s1 & 1u)
            continue;

        const int count = std::min (historyCount_, maxOut);
        const int first = (historyWrite_ - historyCount_ + kMaxHistory) % kMaxHistory;
        const int start = (first + historyCount_ - count) % kMaxHistory; // newest count

        for (int i = 0; i < count; ++i)
            out[i] = history_[(size_t) ((start + i) % kMaxHistory)];

        const uint32_t s2 = historySeq_.load (std::memory_order_acquire);
        if (s1 == s2)
            return count;
    }

    return 0;
}

int Engine::getFilterState (SavedNotch* out, int maxOut) const noexcept
{
    if (out == nullptr || maxOut <= 0)
        return 0;

    for (int attempt = 0; attempt < 4; ++attempt)
    {
        const uint32_t s1 = snapshotSeq_.load (std::memory_order_acquire);
        if (s1 & 1u)
            continue;

        const auto& snap = snapshot_[snapshotIndex_.load (std::memory_order_relaxed) ^ 1];
        int count = 0;

        for (int i = 0; i < snap.numNotches && count < maxOut; ++i)
        {
            out[count].freq    = snap.notchFreq[i];
            out[count].q       = snap.notchQ[i];
            out[count].depthDb = std::clamp (-snap.notchTarget[i], 0.0f, 36.0f);
            out[count].pinned  = snap.notchPinned[i];
            out[count].manual  = snap.notchManual[i];
            ++count;
        }

        const uint32_t s2 = snapshotSeq_.load (std::memory_order_acquire);
        if (s1 == s2)
            return count;
    }

    return 0;
}

bool Engine::applyCommands() noexcept
{
    bool changed = false;
    Command command;

    auto slotForNewNotch = [this]() noexcept -> int
    {
        for (int i = 0; i < (int) kMaxNotches; ++i)
            if (! notches_[(size_t) i].active)
                return i;

        // No free slot: reuse a fading or removed one first, then steal the
        // quietest dynamic filter. A fixed filter is never taken.
        int    quietest = -1;
        float  level    = 1.0e9f;

        for (int i = 0; i < (int) kMaxNotches; ++i)
        {
            auto& n = notches_[(size_t) i];

            if (! n.active || n.pinned)
                continue;

            if (n.removed || n.targetDb >= 0.0f)
                return i;

            if (n.levelDb < level)
            {
                level    = n.levelDb;
                quietest = i;
            }
        }

        return quietest;
    };

    auto detachTrack = [this] (int slot) noexcept
    {
        auto& n = notches_[(size_t) slot];

        if (n.track >= 0)
        {
            auto& track = tracks_[(size_t) n.track];

            if (track.notch == slot)
            {
                track.notch      = -1;
                track.evidence   = 0.0f;
                track.onsetTried = true;
            }
        }
    };

    auto nextId = [this]() noexcept
    {
        const uint32_t id = nextNotchId_++;
        if (nextNotchId_ == 0)
            nextNotchId_ = 1;
        return id;
    };

    while (commandQueue_.pop (command))
    {
        changed = true;

        switch (command.type)
        {
            case Command::Type::clear:
            {
                for (auto& track : tracks_)
                    track = Track {};

                for (auto& n : notches_)
                {
                    if (! n.active)
                        continue;

                    if (shouldRecordRelease (n.targetDb))
                        recordHistory (HistoryEventType::released, n.freq, -n.targetDb,
                                       n.q, n.id, n.manual, n.pinned);

                    n.targetDb = 0.0f;
                    n.pinned   = false;
                    n.manual   = false;
                    n.removed  = false;
                    n.track    = -1;
                    n.boostDb  = 0.0f;
                }

                recordHistory (HistoryEventType::cleared, 0.0f, 0.0f, 0.0f, 0, false, false);
                clearing_ = true;
                clearPending_.store (false, std::memory_order_release);
                break;
            }

            case Command::Type::restore:
            {
                // Host state restore is not a live edit: start from a clean,
                // click-free set of filters and rebuild it from the saved list.
                for (auto& n : notches_)
                {
                    n = Notch {};
                    n.state[0].reset();
                    n.state[1].reset();
                }

                for (auto& track : tracks_)
                    track = Track {};

                clearing_ = false;
                clearPending_.store (false, std::memory_order_release);

                const int count = std::clamp (command.count, 0, (int) kMaxNotches);

                for (int i = 0; i < count; ++i)
                {
                    const auto& source = command.saved[i];
                    auto& n = notches_[(size_t) i];

                    n.active   = true;
                    n.id       = nextId();
                    n.freq     = std::clamp (source.freq, 20.0f, (float) (sampleRate_ * 0.48));
                    n.q        = std::clamp (source.q, 2.0f, 80.0f);
                    n.targetDb = -std::clamp (source.depthDb, 0.0f, 36.0f);
                    n.gainDb   = 0.0f;
                    n.levelDb  = -120.0f;
                    n.pinned   = source.pinned;
                    n.manual   = source.manual;
                    n.track    = -1;
                    n.coeffFreq = -1.0f;
                }

                recordHistory (HistoryEventType::restored, 0.0f, 0.0f, 0.0f, 0, false, false);
                break;
            }

            case Command::Type::add:
            {
                const int slot = slotForNewNotch();

                if (slot < 0)
                    break; // every slot is a fixed filter: user must clear one

                detachTrack (slot);

                auto& n = notches_[(size_t) slot];
                n = Notch {};
                n.active   = true;
                n.id       = nextId();
                n.freq     = std::clamp (command.freq, 20.0f, (float) (sampleRate_ * 0.48));
                n.q        = std::clamp (command.q > 0.0f ? command.q : params_.q, 2.0f, 80.0f);
                n.targetDb = -std::clamp (command.depthDb > 0.0f ? command.depthDb : params_.depthDb,
                                          0.0f, 36.0f);
                n.gainDb   = 0.0f;
                n.levelDb  = -120.0f;
                n.pinned   = true;
                n.manual   = true;
                n.track    = -1;
                n.coeffFreq = -1.0f;
                n.state[0].reset();
                n.state[1].reset();

                recordHistory (HistoryEventType::manualAdded, n.freq, -n.targetDb,
                               n.q, n.id, true, true);
                break;
            }

            case Command::Type::update:
            {
                for (auto& n : notches_)
                {
                    if (! n.active || n.removed || n.id != command.id)
                        continue;

                    n.freq     = std::clamp (command.freq, 20.0f, (float) (sampleRate_ * 0.48));
                    n.q        = std::clamp (command.q, 2.0f, 80.0f);
                    n.targetDb = -std::clamp (command.depthDb, 0.0f, 36.0f);
                    n.pinned   = true;
                    n.manual   = true;
                    n.boostDb  = 0.0f;
                    // Do not reset coeffFreq: the drag path relies on the
                    // coefficient smoothing rather than jumping on every move.
                    break;
                }
                break;
            }

            case Command::Type::remove:
            {
                for (int i = 0; i < (int) kMaxNotches; ++i)
                {
                    auto& n = notches_[(size_t) i];

                    if (! n.active || n.id != command.id)
                        continue;

                    recordHistory (HistoryEventType::removed, n.freq, -n.targetDb,
                                   n.q, n.id, n.manual, n.pinned);
                    detachTrack (i);
                    n.track    = -1;
                    n.removed  = true;
                    n.pinned   = false;
                    n.manual   = false;
                    n.targetDb = 0.0f;
                    n.boostDb  = 0.0f;
                    break;
                }
                break;
            }

            case Command::Type::pin:
            {
                for (auto& n : notches_)
                {
                    if (! n.active || n.removed || n.id != command.id)
                        continue;

                    n.pinned = command.pinned;
                    recordHistory (command.pinned ? HistoryEventType::pinned
                                                  : HistoryEventType::unpinned,
                                   n.freq, -n.targetDb, n.q, n.id, n.manual, n.pinned);
                    break;
                }
                break;
            }

            case Command::Type::pinAll:
            {
                for (auto& n : notches_)
                {
                    if (! n.active || n.removed || n.pinned == command.pinned)
                        continue;

                    n.pinned = command.pinned;
                    recordHistory (command.pinned ? HistoryEventType::pinned
                                                  : HistoryEventType::unpinned,
                                   n.freq, -n.targetDb, n.q, n.id, n.manual, n.pinned);
                }

                break;
            }

            case Command::Type::clearHistory:
            {
                clearHistoryNow();
                break;
            }
        }
    }

    return changed;
}

void Engine::publishSnapshot() noexcept
{
    const uint32_t seq = snapshotSeq_.load (std::memory_order_relaxed);
    snapshotSeq_.store (seq + 1, std::memory_order_release); // odd: writing

    auto& snap = snapshot_[snapshotIndex_.load (std::memory_order_relaxed)];

    for (int k = 0; k < kDisplayBins; ++k)
    {
        snap.spectrum[k] = db_[(size_t) std::min (k, kNumBins - 1)];
        snap.floorDb[k]  = floorDb_[(size_t) std::min (k, kNumBins - 1)];
    }

    int count = 0;
    for (const auto& n : notches_)
    {
        if (n.active && ! n.removed && count < kMaxNotches)
        {
            snap.notchFreq[count]   = n.freq;
            snap.notchGain[count]   = n.gainDb;
            snap.notchQ[count]      = n.q;
            snap.notchTarget[count] = n.targetDb;
            snap.notchId[count]     = n.id;
            snap.notchPinned[count] = n.pinned;
            snap.notchManual[count] = n.manual;
            ++count;
        }
    }

    snap.numNotches   = count;
    snap.hunting      = params_.mode == Mode::Off ? 0 : 1;
    snap.sensitivity  = params_.sensitivityDb;
    snap.maxFreq      = (float) (sampleRate_ * 0.5);
    snap.aiFresh      = (params_.aiAssist && maskFresh_) ? 1 : 0;
    snap.aiModel      = aiModel_;
    snap.aiConfidence = aiConfidence_;

    snapshotSeq_.store (seq + 2, std::memory_order_release); // even: readable
    snapshotIndex_ ^= 1;
}

int Engine::getDisplaySpectrum (float* out, int maxBins, float* floorOut) const noexcept
{
    if (out == nullptr || maxBins <= 0)
        return 0;

    const int n = std::min (maxBins, kDisplayBins);

    for (int attempt = 0; attempt < 4; ++attempt)
    {
        const uint32_t s1 = snapshotSeq_.load (std::memory_order_acquire);
        if (s1 & 1u)
            continue;

        const int idx = snapshotIndex_.load (std::memory_order_relaxed) ^ 1; // last fully written
        const auto& snap = snapshot_[idx];

        for (int k = 0; k < n; ++k)
        {
            out[k] = snap.spectrum[k];
            if (floorOut != nullptr)
                floorOut[k] = snap.floorDb[k];
        }

        const uint32_t s2 = snapshotSeq_.load (std::memory_order_acquire);
        if (s1 == s2)
            return n;
    }

    return 0;
}

int Engine::getNotchInfo (NotchInfo* out, int maxOut) const noexcept
{
    if (out == nullptr || maxOut <= 0)
        return 0;

    int result = 0;

    for (int attempt = 0; attempt < 4; ++attempt)
    {
        const uint32_t s1 = snapshotSeq_.load (std::memory_order_acquire);
        if (s1 & 1u)
            continue;

        const auto& snap = snapshot_[snapshotIndex_.load (std::memory_order_relaxed) ^ 1];
        result = std::min (snap.numNotches, maxOut);

        for (int i = 0; i < result; ++i)
        {
            out[i].freq     = snap.notchFreq[i];
            out[i].gainDb   = snap.notchGain[i];
            out[i].targetDb = snap.notchTarget[i];
            out[i].levelDb  = -120.0f;
            out[i].q       = snap.notchQ[i];
            out[i].id      = snap.notchId[i];
            out[i].pinned  = snap.notchPinned[i];
            out[i].manual  = snap.notchManual[i];
        }

        const uint32_t s2 = snapshotSeq_.load (std::memory_order_acquire);
        if (s1 == s2)
            return result;
    }

    return 0;
}

int Engine::getNumNotches() const noexcept
{
    for (int attempt = 0; attempt < 4; ++attempt)
    {
        const uint32_t s1 = snapshotSeq_.load (std::memory_order_acquire);
        if (s1 & 1u)
            continue;

        const int n = snapshot_[snapshotIndex_.load (std::memory_order_relaxed) ^ 1].numNotches;

        if (snapshotSeq_.load (std::memory_order_acquire) == s1)
            return n;
    }

    return 0;
}

AiState Engine::getAiState() const noexcept
{
    AiState state {};
    state.patchRevision = getAiPatchRevision();

    for (int attempt = 0; attempt < 4; ++attempt)
    {
        const uint32_t s1 = snapshotSeq_.load (std::memory_order_acquire);
        if (s1 & 1u)
            continue;

        const auto& snap = snapshot_[snapshotIndex_.load (std::memory_order_relaxed) ^ 1];

        state.maskFresh  = snap.aiFresh != 0;
        state.confidence = snap.aiConfidence;
        state.model      = snap.aiModel;

        const uint32_t s2 = snapshotSeq_.load (std::memory_order_acquire);
        if (s1 == s2)
            return state;
    }

    return state;
}

} // namespace defb
