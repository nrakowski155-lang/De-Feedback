#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

#include "../ai/AiTypes.h"
#include "../ai/SpscQueue.h"
#include "Biquad.h"
#include "Fft.h"
#include "NoiseSuppressor.h"

namespace defb
{

enum class Mode
{
    Off     = 0, // untouched, bit-exact bypass
    Hunt    = 1, // detect, latch notches in place (live / stage)
    Dynamic = 2, // detect, release notches again when the howl is gone (studio)
    Analyze = 3, // detect and show, never touch the audio
    Manual  = 4  // user filters only, no automatic detection
};

struct Parameters
{
    float sensitivityDb = 9.0f;   // how far a peak must stick out of the local spectrum
    int   maxNotches    = 8;      // 1 .. 24
    float depthDb       = 18.0f;  // notch depth (adaptive: 80 .. 100 % of this)
    float q             = 16.0f;  // manual notch width, or upper bound when autoQ
    float attackMs      = 60.0f;  // how long a peak must persist before it is cut
                                  // (a dominant, climbing howl is cut sooner: see
                                  //  the fast lane in analyzeFrame)
    float releaseMs     = 2500.0f;// dynamic mode only
    float lowFreq       = 40.0f;
    float highFreq      = 16000.0f;
    bool  musicGuard    = true;   // require a rising envelope before cutting
    bool  aiAssist      = true;   // use the ResonanceAI band mask as extra evidence
    bool  autoQ         = true;   // derive the notch Q from the measured peak width
    Mode  mode          = Mode::Hunt;
    // Network B / hybrid noise suppression. 0 dB = bypass (no added latency).
    // The stage runs only in Hunt and Dynamic; when it runs it adds
    // kLatencySamples (2047 samples = 42.65 ms at 48 kHz) of latency. Use
    // Engine::isNoiseStageActive() / getNoiseLatencySamples() for the effective
    // value; Analyze, Manual and Off never touch the audio and add no latency.
    float     noiseReductionDb = 0.0f;
    NoiseMode noiseMode        = NoiseMode::speech;
};

struct NotchInfo
{
    float freq     = 0.0f;
    float gainDb   = 0.0f;
    float targetDb = 0.0f;   // design depth while the gain is still ramping
    float levelDb  = -120.0f;
    float q       = 16.0f;
    uint32_t id   = 0;       // stable while the notch lives
    bool  pinned  = false;   // fixed filter: no retune, no release, no stealing
    bool  manual  = false;   // placed or edited by the user
};

// Serialised form of a fixed filter in the host state. Only pinned notches
// are saved; a dynamic notch is transient by definition.
struct SavedNotch
{
    float freq    = 0.0f;
    float q       = 16.0f;
    float depthDb = 18.0f;   // positive amount of cut
    bool  pinned  = true;
    bool  manual  = false;
};

// One line in the feedback history. Times are engine time, not wall clock, so
// an offline render and a live session produce the same log.
enum class HistoryEventType : uint8_t
{
    detected = 0,   // automatic notch engaged after full evidence
    onset,          // shallow, wide early cut while a howl is building
    released,       // automatic notch removed again
    manualAdded,    // user placed a filter
    removed,        // user removed a filter
    pinned,         // user locked a filter
    unpinned,       // user released a lock
    cleared,        // CLEAR released the whole set
    restored        // host state, preset or import replaced the set
};

struct HistoryEvent
{
    double           timeSeconds = 0.0;
    float            freqHz      = 0.0f;
    float            depthDb     = 0.0f;
    float            q           = 16.0f;
    float            confidence  = 0.0f; // AI confidence at detection, if any
    uint32_t         id          = 0;
    HistoryEventType type        = HistoryEventType::detected;
    bool             manual      = false;
    bool             pinned      = false;
};

// A release event is only meaningful while the notch still has a cut target.
// A fading notch has already logged its release; reusing its slot must not
// append a phantom entry with 0 dB.
inline bool shouldRecordRelease (float targetDb) noexcept
{
    return targetDb < -0.1f;
}

inline const char* historyEventName (HistoryEventType type) noexcept
{
    switch (type)
    {
        case HistoryEventType::detected:    return "detected";
        case HistoryEventType::onset:       return "onset";
        case HistoryEventType::released:    return "released";
        case HistoryEventType::manualAdded: return "manual-added";
        case HistoryEventType::removed:     return "removed";
        case HistoryEventType::pinned:      return "pinned";
        case HistoryEventType::unpinned:    return "unpinned";
        case HistoryEventType::cleared:     return "cleared";
        case HistoryEventType::restored:    return "restored";
    }

    return "unknown";
}

struct AiState
{
    bool     maskFresh     = false;
    float    confidence    = 0.0f;
    int      model         = ai::kModelNone;
    uint32_t patchRevision = 0;
};

// Adaptive feedback suppressor with an AI-assisted decision stage.
//
// DSP path (always active, 0 samples of added latency):
//   1. short-time spectrum (2048 pt, hop 256 => 5.33 ms at 48 kHz)
//   2. local spectral floor (fractional-octave average)
//   3. narrow peak picking with parabolic frequency interpolation
//   4. 4096 pt confirmation FFT: exact frequency and measured peak width
//      (the width drives the automatic notch Q, the 12 notches are dynamic)
//   5. multi-frame tracker: persistence + a least-squares growth slope over
//      ~48 ms => feedback, not a held note
//   6. proactive lane: a peak whose measured growth puts it above the programme
//      within ~70 ms is cut before it is audible at all
//   7. onset lane: a narrow, non-harmonic peak that climbs relative to the
//      programme is cut shallowly and widely after ~32 ms, then released again
//      after ~120 ms if it never confirms (music gets no lasting notch)
//   8. one peaking notch per detected frequency, linked stereo; depth follows
//      the prominence and the measured growth rate
//   9. residual loop-gain trim: whatever the notches leave of a howl that is
//      still above the programme is trimmed broadband by at most 6 dB, which
//      is what keeps a loop stable even when every notch is busy
//
// AI path (optional, asynchronous):
//   * the engine publishes a 64 x 256 log-band patch (seqlock, no allocation)
//   * the AI worker copies the patch, runs the model and posts a band mask back
//     through a lock-free SPSC queue
//   * the mask can only add evidence (+0 .. +8 dB prominence) and can overrule
//     the music guard when very confident; missing or stale masks fall back to
//     pure DSP. A model can never veto a detection.
class Engine
{
public:
    static constexpr int kOrder       = 11;
    static constexpr int kFftSize     = 1 << kOrder;   // 2048
    static constexpr int kHop         = 256;           // 5.33 ms at 48 kHz
    static constexpr int kNumBins     = kFftSize / 2 + 1;
    static constexpr int kFineOrder   = 12;
    static constexpr int kFineSize    = 1 << kFineOrder; // 4096
    static constexpr int kFineBins    = kFineSize / 2 + 1;
    static constexpr int kNumBands    = ai::kNumBands;
    static constexpr int kPatchFrames = ai::kPatchFrames;
    static constexpr int kPatchSize   = ai::kPatchSize;
    static constexpr int kMaxTracks   = 32;
    static constexpr int kMaxNotches  = 24;
    static constexpr int kMaxHistory  = 256;
    static constexpr int kAiMaxFft    = 8192;
    static constexpr int kDisplayBins = 1024;
    static constexpr int kConfirmEvery = 2;            // ~11 ms at 48 kHz: exact
                                                       // frequency and Q early
    static constexpr int kOnsetFrames  = 4;            // ~21 ms: first, shallow cut
                                                       // while the howl is still
                                                       // building (see analyzeFrame)
    static constexpr int kOnsetRise    = 8;            // frames for the relative
                                                       // growth of the onset lane
    static constexpr int kOnsetHold   = 18;            // ~96 ms: a hunch that is
                                                       // not confirmed is released
    static constexpr float kOnsetDepthMinDb = 5.0f;
    static constexpr float kOnsetDepthFraction = 0.5f;
    static constexpr float kOnsetQScale = 0.6f;        // wide + shallow: covers the
                                                       // coarse onset frequency
    static constexpr float kEngageMs   = 3.0f;         // gain ramp of the notch
    static constexpr float kMinAutoQ   = 8.0f;         // broad enough to avoid ringing
    static constexpr float kMaxAutoQ   = 80.0f;        // reached only when WIDTH asks for it
    static constexpr float kInitialQMax = 24.0f;       // start at the proven anti-ringing
                                                       // width, then narrow slowly toward
                                                       // WIDTH; a very narrow notch on a
                                                       // still-moving howl misses it
    static constexpr float kAutoQSlew   = 0.04f;       // per analysis frame (~5 ms)
    static constexpr int kTrendFrames  = 9;            // ~48 ms growth regression: a
                                                       // single frame difference is
                                                       // too noisy to extrapolate
    static constexpr float kPredictHorizonMs   = 90.0f; // how far the build-up is
                                                       // predicted ahead
    static constexpr float kPredictRiseDbPerSec = 75.0f;  // more sensitive prediction
    // Below this level a new automatic filter has no audible benefit. A decaying
    // piano tail can sit at -78 dBFS and look like a single narrow line.
    static constexpr float kMinCutLevelDb      = -72.0f;
    static constexpr float kAudibleMarginDb    = 1.0f; // above the programme RMS a
                                                       // howl counts as audible
    static constexpr float kMaxSafetyDb        = 6.0f; // residual loop-gain trim

    Engine();
    ~Engine() = default;

    void prepare (double sampleRate, int maxBlockSize);
    void reset();

    void setParameters (const Parameters& p);
    Parameters getParameters() const noexcept { return params_; }

    // Interleaved processing is not used: pass channel pointers.
    // right may be nullptr for mono.
    void process (float* left, float* right, int numSamples) noexcept;

    // Releases every notch (short fade, no click) and forgets the learned set.
    void clearNotches();

    // ---- notch management (message thread, lock-free towards the audio thread)
    // Commands are queued and applied at the start of the next process() call.
    // They never touch engine state directly, so the audio thread takes no locks.
    void addManualNotch (float freqHz, float q, float depthDb);
    void updateNotch (uint32_t id, float freqHz, float q, float depthDb);
    void removeNotch (uint32_t id);
    void setNotchPinned (uint32_t id, bool pinned);
    void lockAllNotches (bool locked);
    void restoreNotches (const SavedNotch* notches, int count);
    int  getSavedNotches (SavedNotch* out, int maxOut) const noexcept;
    int  getFilterState (SavedNotch* out, int maxOut) const noexcept;

    // ---- feedback history (audio thread writes, UI reads) ------------------
    // Events survive mode changes but not prepare()/reset(). getHistory returns
    // the newest events, oldest first, so a text view can append at the bottom.
    int      getHistory (HistoryEvent* out, int maxOut) const noexcept;
    uint32_t getHistoryRevision() const noexcept
    {
        return historyRevision_.load (std::memory_order_acquire);
    }
    void clearHistory();

    int  getNotchInfo (NotchInfo* out, int maxOut) const noexcept;
    int  getNumNotches() const noexcept;
    bool isAnalyzing() const noexcept
    {
        return params_.mode != Mode::Off && params_.mode != Mode::Manual;
    }

    // Spectrum snapshot for the editor (dB, 0 .. kDisplayBins-1).
    int   getDisplaySpectrum (float* out, int maxBins, float* floorOut = nullptr) const noexcept;
    float getDisplaySampleRate() const noexcept { return (float) sampleRate_; }

    // The patch ring always covers about 1.37 s, independent of the host rate:
    // the AI frames are decimated at 96/192 kHz instead of shortening the
    // trained 64-frame window. Exposed for the regression test.
    float getAiPatchWindowSeconds() const noexcept
    {
        return (float) ((double) (kPatchFrames * aiDecimation_ * kHop) / sampleRate_);
    }

    int getAiFrameDecimation() const noexcept { return aiDecimation_; }
    int getAiFftSize() const noexcept { return aiFftSize_; }

    // ---- Network B (noise suppression) -------------------------------------
    // The AI worker posts the presence mask here; masks older than 500 ms are
    // ignored and the classical detector takes over. Audio-thread safe.
    void postAiNoiseMask (const ai::NoiseMask& mask) noexcept { noise_.postAiMask (mask); }
    // True when the noise stage actually processes audio: reduction > 0.05 dB
    // in Hunt or Dynamic. Analyze, Manual and Off keep the audio untouched and
    // therefore report zero latency even while a reduction value is stored.
    // Single source of truth for the engine, the processor and the AI worker.
    static bool isNoiseStageActive (const Parameters& p) noexcept
    {
        return p.noiseReductionDb > 0.05f
            && (p.mode == Mode::Hunt || p.mode == Mode::Dynamic);
    }
    bool isNoiseStageActive() const noexcept { return isNoiseStageActive (params_); }
    int  getNoiseLatencySamples() const noexcept
    {
        return isNoiseStageActive() ? noise_.getLatencySamples() : 0;
    }
    float getNoiseLatencyMs() const noexcept
    {
        return isNoiseStageActive() ? noise_.getLatencyMs() : 0.0f;
    }
    float getNoiseReductionDb() const noexcept { return noise_.getLastReductionDb(); }
    bool  isNoiseUsingAiMask() const noexcept { return noise_.isUsingAiMask(); }
    static float displayBinToFreq (int bin, double sampleRate) noexcept
    {
        return (float) ((double) bin * sampleRate / (double) kFftSize);
    }

    // ---- ResonanceAI worker interface -------------------------------------
    // postAiMask: AI worker thread only. copyAiPatch: AI worker thread only.
    void     postAiMask (const ai::Mask& mask) noexcept;
    int      copyAiPatch (float* out, int maxFloats) const noexcept;
    uint32_t getAiPatchRevision() const noexcept
    {
        return patchRevision_.load (std::memory_order_acquire);
    }
    AiState  getAiState() const noexcept;
    int      getBandForFrequency (float freq) const noexcept;

private:
    friend struct EngineTestAccess;

    struct Track
    {
        bool  active       = false;
        float freq         = 0.0f;
        float levelDb      = -120.0f;
        float prominence   = 0.0f;
        float startLevelDb = -120.0f;
        float evidence     = 0.0f;
        float riseDbPerSec = 0.0f; // least-squares growth of the level
        float relRiseDbPerSec = 0.0f; // same slope, relative to the programme
        float riseRatio    = 0.0f; // share of rising steps in that window
        float predictedDb  = -120.0f; // level extrapolated kPredictHorizonMs ahead
        float floorDb      = -120.0f; // local floor under this peak
        // A feedback howl is a stationary resonance: its frequency stays put.
        // A note attack (or a chord change) makes the interpolated peak wander
        // between partials, so the spread of the recent peak frequencies is a
        // cheap and reliable music guard.
        float freqSpread   = 0.0f; // (max-min)/mean over ~48 ms
        float freqSpreadLong = 0.0f; // same over ~170 ms (drift detector)
        float freqHist[32] {};
        int   freqPos      = 0;
        int   freqCount    = 0;
        int   fineAge      = 99;   // frames since the last fine-FFT update
        float q            = 0.0f; // measured peak Q (0 = not measured yet)
        float aiConfidence = 0.0f;
        bool  grown        = false;
        bool  confirmed    = false; // full evidence, depth may go to the maximum
        bool  preCut       = false; // cut started on the onset lane
        bool  onsetTried   = false; // one shallow cut per track is enough
        int   onsetFrame   = 0;
        int   lastSeen     = 0;
        int   notch        = -1;
        float levelHist[32] {};
        float relHist[32] {}; // level relative to the programme, same ring
        int   histPos      = 0;
        int   histCount    = 0;
    };

    struct Notch
    {
        bool  active     = false;
        float freq       = 0.0f;
        float gainDb     = 0.0f;
        float targetDb   = 0.0f;
        float levelDb    = -120.0f;
        float q          = 16.0f;
        float boostDb    = 0.0f; // extra depth while the howl keeps climbing
        int   track      = -1;
        int64_t age      = 0;
        uint32_t id      = 0;    // stable identifier for the GUI
        bool  pinned     = false;// fixed filter: frozen design, never stolen
        bool  manual     = false;// user placed or edited it
        bool  removed    = false;// fading out after a manual removal
        // last design the coefficients were built from (skips needless trig and
        // keeps a settled notch from being re-designed 30 times per second)
        float coeffFreq  = -1.0f;
        float coeffQ     = -1.0f;
        float coeffGain  = 1.0f;
        // Design being approached while the coefficients are smoothed. Keeping
        // the target separate from the applied coefficients matters: committing
        // the target too early leaves the filter permanently between two
        // designs (audible as a detuned or shallow notch).
        float targetFreq = -1.0f;
        float targetQ    = -1.0f;
        float targetGain = 1.0f;
        bool  hasTarget  = false;
        BiquadCoeffs targetCoeffs;
        BiquadCoeffs coeffs;
        BiquadState  state[2];
    };

    struct Candidate
    {
        float freq         = 0.0f;
        float levelDb      = -120.0f;
        float prominence   = 0.0f;
        float aiConfidence = 0.0f;
    };

    struct Command
    {
        enum class Type : uint8_t
        {
            clear,
            add,
            update,
            remove,
            pin,
            pinAll,
            restore,
            clearHistory
        };

        Type     type    = Type::clear;
        uint32_t id      = 0;
        float    freq    = 0.0f;
        float    q       = 16.0f;
        float    depthDb = 18.0f;
        bool     pinned  = false;
        int      count   = 0;
        SavedNotch saved[kMaxNotches] {};
    };

    void  analyzeFrame() noexcept;
    void  pushSample (float left, float right) noexcept;
    bool  postCommand (const Command& command);
    bool  applyCommands() noexcept; // audio thread only; true if state changed
    float depthBasisDb (const Track& track) const noexcept;
    void refineTracks() noexcept;
        void  fillPatchFrame() noexcept;
    void  publishPatch() noexcept;
    void  absorbAiMasks() noexcept;
    void  recordHistory (HistoryEventType type, float freqHz, float depthDb, float q,
                         uint32_t id, bool manual, bool pinned, float confidence = 0.0f) noexcept;
    void  clearHistoryNow() noexcept;
    void allocateNotch (int trackIndex, bool preliminary) noexcept;
    void freeNotch (int notchIndex) noexcept;
    void publishSnapshot() noexcept;

    double sampleRate_ = 48000.0;
    int    maxBlock_   = 512;
    Parameters params_;

    NoiseSuppressor noise_;

    Fft fft_ { kOrder };
    Fft fftFine_ { kFineOrder };

    std::array<float, kFftSize> window_ {};
    std::array<float, kFftSize> hist_ {};      // left
    std::array<float, kFftSize> histR_ {};     // right (same as left in mono)
    std::array<float, kFftSize> re_ {};
    std::array<float, kFftSize> im_ {};
    std::array<float, kFftSize> re2_ {};
    std::array<float, kFftSize> im2_ {};
    std::array<float, kNumBins> db_ {};        // worst channel per bin
    std::array<float, kNumBins> floorDb_ {};
    std::array<double, kNumBins + 2> prefix_ {};
    std::array<int, kNumBins> binBand_ {};   // precomputed peak bin -> AI band

    std::array<float, kFineSize> windowFine_ {};
    std::array<float, kFineSize> histFine_ {};
    std::array<float, kFineSize> histFineR_ {};
    std::array<float, kFineSize> reFine_ {};
    std::array<float, kFineSize> imFine_ {};
    std::array<float, kFineSize> reFine2_ {};
    std::array<float, kFineSize> imFine2_ {};
    std::array<float, kFineBins> fineDb_ {};

    // The AI input needs the same time and frequency resolution at every host
    // rate. At 96 kHz the normal 2048-point window is only 21 ms; the AI patch
    // therefore uses 4096 points (8192 at 192 kHz) with its own history.
    std::array<float, kAiMaxFft> aiWindow_ {};
    std::array<float, kAiMaxFft> aiHist_ {};
    std::array<float, kAiMaxFft> aiHistR_ {};
    std::array<float, kAiMaxFft> aiRe_ {};
    std::array<float, kAiMaxFft> aiIm_ {};
    std::array<float, kAiMaxFft> aiRe2_ {};
    std::array<float, kAiMaxFft> aiIm2_ {};
    std::array<float, kAiMaxFft / 2 + 1> aiDb_ {};
    std::array<int, kNumBands> aiBandLo_ {};
    std::array<int, kNumBands> aiBandHi_ {};
    Fft fftAi_ { 13 };
    int aiFftSize_ = kFftSize;
    int aiHistPos_ = 0;

    std::array<int, kNumBands> bandLo_ {};
    std::array<int, kNumBands> bandHi_ {};
    std::array<float, kNumBands> bandFreq_ {};

    std::array<std::array<float, kNumBands>, kPatchFrames> patch_ {};
    std::array<float, kPatchSize> patchSnapshot_[2] {};

    std::array<Candidate, 64> candidates_ {};

    int histPos_      = 0;
    int histFinePos_  = 0;
    int hopCount_     = 0;
    int frameCount_   = 0;
    int aiDecimation_ = 1;   // 1 at <= 48 kHz, 2 at 96, 4 at 192
    int aiDecimCounter_ = 0;
    int aiPublishCounter_ = 0;
    double engineTimeSeconds_ = 0.0;
    // The first analysis windows contain the transient of the stream starting,
    // which looks like growth relative to the programme (the window's RMS is
    // inflated by the step). Tracking starts after the window has filled.
    int warmupFrames_ = kFftSize / kHop + 2;
    int patchWrite_   = 0;
    bool clearing_    = false;
    float safetyGain_   = 1.0f; // applied residual loop-gain trim
    float safetyTarget_ = 1.0f; // its target from the last analysis frame

    std::array<Track, kMaxTracks> tracks_ {};
    std::array<Notch, kMaxNotches> notches_ {};

    // UI -> audio command queue. Only the producer side needs a lock, because
    // both the editor and the host state restore can post; the audio thread
    // only pops and never waits.
    ai::SpscQueue<Command, 64> commandQueue_ {};
    std::mutex commandMutex_;
    std::atomic<bool> clearPending_ { false };
    uint32_t nextNotchId_ = 1;

    // ---- AI worker communication ----
    ai::SpscQueue<ai::Mask, 8> aiQueue_ {};
    ai::Mask latestMask_ {};
    bool     haveMask_    = false;
    bool     maskFresh_   = false;
    int64_t  maskStampMs_ = 0;
    float    aiConfidence_ = 0.0f;
    int      aiModel_      = ai::kModelNone;

    std::atomic<uint32_t> patchSeq_ { 0 };
    std::atomic<int>      patchIndex_ { 0 };
    std::atomic<uint32_t> patchRevision_ { 0 };

    // ---- feedback history (seqlock: audio thread writes, UI copies) -------
    std::array<HistoryEvent, kMaxHistory> history_ {};
    int historyWrite_ = 0;
    int historyCount_ = 0;
    std::atomic<uint32_t> historySeq_ { 0 };
    std::atomic<uint32_t> historyRevision_ { 0 };

    // ---- snapshot for the GUI (seqlock: audio thread writes, UI reads) ----
    struct Snapshot
    {
        float spectrum[kDisplayBins] {};
        float floorDb[kDisplayBins] {};
        float notchFreq[kMaxNotches] {};
        float notchGain[kMaxNotches] {};
        float notchQ[kMaxNotches] {};
        float notchTarget[kMaxNotches] {};
        uint32_t notchId[kMaxNotches] {};
        bool  notchPinned[kMaxNotches] {};
        bool  notchManual[kMaxNotches] {};
        int   numNotches = 0;
        int   hunting    = 0;
        float sensitivity = 9.0f;
        float maxFreq    = 20000.0f;
        int   aiFresh    = 0;
        int   aiModel    = 0;
        float aiConfidence = 0.0f;
    };

    Snapshot snapshot_[2] {};
    std::atomic<uint32_t> snapshotSeq_ { 0 };
    std::atomic<int> snapshotIndex_ { 0 };
    int snapshotCounter_ = 0;
};

} // namespace defb
