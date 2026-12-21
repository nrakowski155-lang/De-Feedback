#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "StateCodec.h"
#include "ai/NoiseMaskModel.h"

#include <cmath>
#include <cstdlib>
#include <memory>
#include <vector>

//==============================================================================
// Runs the band-mask model outside the audio callback. The audio thread only
// publishes the 64 x 256 patch and pops finished masks from a lock-free queue;
// it never waits for this thread.
class AiWorkerThread final : public juce::Thread
{
public:
    explicit AiWorkerThread (DeFeedbackAudioProcessor& p)
        : juce::Thread ("ResonanceAI worker"), processor (p)
    {
        patch.assign ((size_t) defb::ai::kPatchSize, 0.0f);
        mask.assign ((size_t) defb::ai::kNumBands, 0.0f);
        noisePresence.assign ((size_t) defb::ai::kNumBands, 0.0f);
    }

    void run() override
    {
        uint32_t lastRevision = 0;

        while (! threadShouldExit())
        {
            auto& engine = processor.engine;
            const uint32_t revision = engine.getAiPatchRevision();

            if (revision != lastRevision
                && processor.maskModel != nullptr
                && processor.maskModel->ready())
            {
                lastRevision = revision;

                if (engine.copyAiPatch (patch.data(), (int) patch.size()) == (int) patch.size())
                {
                    float clip = 0.5f;
                    const double start = juce::Time::getMillisecondCounterHiRes();
                    const bool ok = processor.maskModel->infer (patch.data(), mask.data(), clip);
                    const float ms = (float) (juce::Time::getMillisecondCounterHiRes() - start);

                    processor.aiInferenceMs.store (ms);

                    if (ok)
                    {
                        defb::ai::Mask message {};

                        for (int b = 0; b < defb::ai::kNumBands; ++b)
                            message.confidence[b] = mask[(size_t) b];

                        message.clipProbability = clip;
                        message.model           = processor.maskModel->kind();
                        message.timestampMs     = defb::ai::nowMs();

                        engine.postAiMask (message);
                    }

                    // Network B runs on the same patch while the noise stage is
                    // active (Hunt/Dynamic with reduction enabled). Its own
                    // failure cannot affect the feedback mask.
                    if (processor.isNoiseReductionRequested())
                    {
                        float noiseClip = 0.5f;

                        if (defb::ai::inferNoiseNet (patch.data(), noisePresence.data(), noiseClip))
                        {
                            defb::ai::NoiseMask nm {};

                            for (int b = 0; b < defb::ai::kNumBands; ++b)
                                nm.presence[b] = noisePresence[(size_t) b];

                            nm.noiseClipProbability = noiseClip;
                            nm.timestampMs          = defb::ai::nowMs();
                            engine.postAiNoiseMask (nm);
                        }
                    }
                }
            }

            wait (15);
        }
    }

private:
    DeFeedbackAudioProcessor& processor;
    std::vector<float> patch;
    std::vector<float> mask;
    std::vector<float> noisePresence;
};

//==============================================================================
namespace
{
    juce::NormalisableRange<float> skewedRange (float lo, float hi, float centre)
    {
        juce::NormalisableRange<float> range (lo, hi);
        range.setSkewForCentre (centre);
        return range;
    }

    // JUCE 8 AudioParameterBool keeps any raw value a host sends. A VST3 host
    // may send 0.81 for an on/off control; the state then holds 1 while the
    // parameter reports 0.81, which fails pluginval's discrete-state test.
    // A two-step choice snaps at the parameter boundary without that defect.
    std::unique_ptr<juce::RangedAudioParameter> makeBoolChoice (const char* id, const char* name,
                                                                bool defaultValue)
    {
        return std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { id, 1 }, name, juce::StringArray { "Off", "On" },
            defaultValue ? 1 : 0);
    }

    juce::String computeUnitsName (defb::ai::ComputeUnits units)
    {
        switch (units)
        {
            case defb::ai::ComputeUnits::cpuOnly:            return "CPU only";
            case defb::ai::ComputeUnits::all:                return "All units";
            case defb::ai::ComputeUnits::cpuAndNeuralEngine:
            default:                                         return "CPU + Neural Engine";
        }
    }

    defb::ai::ComputeUnits computeUnitsFromEnvironment()
    {
        if (const char* value = std::getenv ("RESONANCE_AI_COMPUTE_UNITS"))
        {
            const int choice = juce::String (value).getIntValue();

            if (choice == 1) return defb::ai::ComputeUnits::cpuOnly;
            if (choice == 3) return defb::ai::ComputeUnits::all;
        }

        return defb::ai::ComputeUnits::cpuAndNeuralEngine;
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout DeFeedbackAudioProcessor::createLayout()
{
    using namespace juce;

    std::vector<std::unique_ptr<RangedAudioParameter>> params;

    params.push_back (std::make_unique<AudioParameterChoice> (
        ParameterID { "mode", 1 }, "Mode",
        StringArray { "Off", "Hunt", "Dynamic", "Analyze", "Manual" }, 1));

    params.push_back (std::make_unique<AudioParameterFloat> (
        ParameterID { "sensitivity", 1 }, "Sensitivity",
        NormalisableRange<float> (3.0f, 24.0f, 0.1f), 9.0f,
        AudioParameterFloatAttributes().withLabel ("dB")));

    params.push_back (std::make_unique<AudioParameterInt> (
        ParameterID { "maxNotches", 1 }, "Max Notches", 1, defb::Engine::kMaxNotches, 8));

    params.push_back (std::make_unique<AudioParameterFloat> (
        ParameterID { "depth", 1 }, "Notch Depth",
        NormalisableRange<float> (3.0f, 36.0f, 1.0f), 18.0f,
        AudioParameterFloatAttributes().withLabel ("dB")));

    params.push_back (std::make_unique<AudioParameterFloat> (
        ParameterID { "width", 1 }, "Notch Width",
        skewedRange (2.0f, 80.0f, 20.0f), 16.0f,
        AudioParameterFloatAttributes().withLabel ("Q")));

    params.push_back (std::make_unique<AudioParameterFloat> (
        ParameterID { "attack", 1 }, "Attack",
        skewedRange (10.0f, 2000.0f, 120.0f), 60.0f,
        AudioParameterFloatAttributes().withLabel ("ms")));

    params.push_back (std::make_unique<AudioParameterFloat> (
        ParameterID { "release", 1 }, "Release",
        skewedRange (100.0f, 20000.0f, 2000.0f), 2500.0f,
        AudioParameterFloatAttributes().withLabel ("ms")));

    params.push_back (std::make_unique<AudioParameterFloat> (
        ParameterID { "lowFreq", 1 }, "Low Limit",
        skewedRange (30.0f, 800.0f, 120.0f), 40.0f,
        AudioParameterFloatAttributes().withLabel ("Hz")));

    params.push_back (std::make_unique<AudioParameterFloat> (
        ParameterID { "highFreq", 1 }, "High Limit",
        skewedRange (2000.0f, 20000.0f, 8000.0f), 16000.0f,
        AudioParameterFloatAttributes().withLabel ("Hz")));

    params.push_back (makeBoolChoice ("musicGuard", "Music Guard", true));
    params.push_back (makeBoolChoice ("aiAssist", "AI Assist", true));
    params.push_back (makeBoolChoice ("autoQ", "Auto Q", true));

    // Network B (hybrid noise suppression). 0 dB = bypass, 0 samples latency.
    // 1 dB step: the editor and the status line show integer dB values, so the
    // displayed value always equals the value the DSP uses.
    params.push_back (std::make_unique<AudioParameterFloat> (
        ParameterID { "noiseReduction", 1 }, "Noise Reduction",
        NormalisableRange<float> (0.0f, 24.0f, 1.0f), 0.0f,
        AudioParameterFloatAttributes().withLabel ("dB")));

    params.push_back (std::make_unique<AudioParameterChoice> (
        ParameterID { "noiseMode", 1 }, "Noise Mode",
        StringArray { "Speech", "Vocals", "Music" }, 0));

    return { params.begin(), params.end() };
}

//==============================================================================
namespace
{
    struct FactoryPreset
    {
        const char* name;
        int   mode;
        float sensitivity;
        int   maxNotches;
        float depth;
        float width;
        float attack;
        float release;
        float low;
        float high;
        bool  guard;
        bool  ai;
        bool  autoQ;
        float noise;              // Network B reduction in dB, 0 = bypass
        defb::NoiseMode noiseMode; // protection threshold and reduction cap
    };

    // 18 starting points for the workflows this plugin is built for.
    // WIDTH is the Auto-Q upper bound, so a higher value means narrower notches.
    constexpr int kNumFactoryPresets = 18;
    static_assert (kNumFactoryPresets == 18, "getNumPrograms() must match");

    const FactoryPreset factoryPresets[kNumFactoryPresets] =
    {
        // Network B defaults: studio, speech, worship and solo-vocal presets
        // enable noise reduction; live instrument and monitor presets keep it
        // off so their latency stays at 0 samples. Defaults (program 0) match
        // the parameter defaults: 0 dB, Speech.
        { "Live Vocal",       1,  9.0f,  8, 18.0f, 16.0f,  60.0f, 2500.0f, 40.0f, 16000.0f, true, true, true,  0.0f, defb::NoiseMode::speech },
        { "Monitor Safe",     1,  7.0f, 16, 24.0f, 16.0f,  40.0f, 2500.0f, 40.0f, 16000.0f, true, true, true,  0.0f, defb::NoiseMode::speech },
        { "Studio Dynamic",   2, 10.0f, 16, 18.0f, 24.0f, 100.0f, 4000.0f, 40.0f, 16000.0f, true, true, true, 12.0f, defb::NoiseMode::vocals },
        { "Speech",           1,  8.0f, 16, 20.0f, 20.0f,  30.0f, 1500.0f, 80.0f, 12000.0f, true, true, true, 12.0f, defb::NoiseMode::speech },
        { "Full Band",        1, 11.0f, 24, 15.0f, 12.0f, 100.0f, 3000.0f, 50.0f, 18000.0f, true, true, true,  6.0f, defb::NoiseMode::music },
        { "Choir & Ensemble", 1,  8.0f, 20, 20.0f, 20.0f,  80.0f, 3000.0f, 60.0f, 16000.0f, true, true, true,  6.0f, defb::NoiseMode::music },
        { "Acoustic Guitar",  1,  8.0f, 12, 16.0f, 24.0f,  50.0f, 2500.0f, 70.0f, 16000.0f, true, true, true,  0.0f, defb::NoiseMode::speech },
        { "Drum Kit",         1, 10.0f, 16, 20.0f, 14.0f,  40.0f, 2000.0f, 40.0f, 18000.0f, true, true, true,  0.0f, defb::NoiseMode::speech },
        { "Piano & Keys",     1,  9.0f, 14, 18.0f, 22.0f,  60.0f, 3000.0f, 40.0f, 17000.0f, true, true, true,  0.0f, defb::NoiseMode::speech },
        { "Brass & Winds",    1, 11.0f, 16, 22.0f, 16.0f,  50.0f, 2500.0f, 80.0f, 16000.0f, true, true, true,  0.0f, defb::NoiseMode::speech },
        { "Strings",          1,  9.0f, 16, 18.0f, 20.0f,  70.0f, 3000.0f, 50.0f, 16000.0f, true, true, true,  0.0f, defb::NoiseMode::speech },
        { "Worship",          1,  7.0f, 24, 24.0f, 16.0f,  50.0f, 4000.0f, 40.0f, 16000.0f, true, true, true,  6.0f, defb::NoiseMode::music },
        { "Theatre Stage",    1,  8.0f, 20, 20.0f, 18.0f,  60.0f, 3000.0f, 50.0f, 16000.0f, true, true, true,  0.0f, defb::NoiseMode::speech },
        { "Conference",       1,  8.0f, 16, 18.0f, 20.0f,  40.0f, 2000.0f, 90.0f, 14000.0f, true, true, true, 12.0f, defb::NoiseMode::speech },
        { "Podcast Studio",   2, 10.0f, 12, 16.0f, 24.0f, 100.0f, 4000.0f, 80.0f, 14000.0f, true, true, true, 18.0f, defb::NoiseMode::speech },
        { "Singer-Songwriter",1,  9.0f, 16, 18.0f, 20.0f,  70.0f, 3000.0f, 60.0f, 16000.0f, true, true, true,  9.0f, defb::NoiseMode::vocals },
        { "Monitor Max",      1,  5.0f, 24, 30.0f, 12.0f,  30.0f, 2500.0f, 40.0f, 18000.0f, true, true, true,  0.0f, defb::NoiseMode::speech },
        { "Ring-Out Safe",    1,  6.0f, 24, 26.0f, 18.0f,  20.0f, 8000.0f, 40.0f, 18000.0f, true, true, true,  0.0f, defb::NoiseMode::speech }
    };
}

//==============================================================================
DeFeedbackAudioProcessor::DeFeedbackAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createLayout())
{
    modeParam        = apvts.getRawParameterValue ("mode");
    sensitivityParam = apvts.getRawParameterValue ("sensitivity");
    maxNotchesParam  = apvts.getRawParameterValue ("maxNotches");
    depthParam       = apvts.getRawParameterValue ("depth");
    qParam           = apvts.getRawParameterValue ("width");
    attackParam      = apvts.getRawParameterValue ("attack");
    releaseParam     = apvts.getRawParameterValue ("release");
    lowParam         = apvts.getRawParameterValue ("lowFreq");
    highParam        = apvts.getRawParameterValue ("highFreq");
    guardParam       = apvts.getRawParameterValue ("musicGuard");
    aiAssistParam    = apvts.getRawParameterValue ("aiAssist");
    autoQParam       = apvts.getRawParameterValue ("autoQ");
    noiseReductionParam = apvts.getRawParameterValue ("noiseReduction");
    noiseModeParam   = apvts.getRawParameterValue ("noiseMode");

    // ---- ResonanceAI model selection -------------------------------------
    const auto units = computeUnitsFromEnvironment();

    if (auto core = defb::ai::createCoreMlMaskModel (units))
    {
        juce::StringArray candidates;

        const auto envPath = juce::SystemStats::getEnvironmentVariable ("RESONANCE_AI_MODEL", {});

        if (envPath.isNotEmpty())
            candidates.add (envPath);

        candidates.add (juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                            .getChildFile ("ResonanceAI")
                            .getChildFile ("ResonanceFeedback.mlmodelc")
                            .getFullPathName());

        candidates.add (juce::String()); // empty path: look inside the plugin bundle

        for (const auto& path : candidates)
        {
            if (core->load (path.toStdString()))
            {
                maskModel = std::move (core);
                break;
            }
        }
    }

    // The embedded, trained ResonanceNet-S runs everywhere. Core ML is only a
    // faster host for a (larger) installed model, never a requirement.
    if (maskModel == nullptr)
        maskModel = defb::ai::createNeuralMaskModel();

    if (maskModel == nullptr)
        maskModel = defb::ai::createBuiltinMaskModel();

    aiModelName  = maskModel->name();
    aiModelKind.store (maskModel->kind());
    aiModelReady.store (maskModel->ready());
    aiComputeName = maskModel->kind() == defb::ai::kModelCoreMl
                      ? computeUnitsName (units)
                      : maskModel->kind() == defb::ai::kModelNeural
                          ? juce::String ("CPU embedded")
                          : juce::String ("DSP fallback");

    aiWorker = std::make_unique<AiWorkerThread> (*this);
    aiWorker->startThread (juce::Thread::Priority::low);

    // Polls the latency published by the audio thread (see timerCallback).
    startTimer (25);
}

DeFeedbackAudioProcessor::~DeFeedbackAudioProcessor()
{
    stopTimer();

    if (aiWorker != nullptr)
    {
        aiWorker->signalThreadShouldExit();
        aiWorker->stopThread (2000);
        aiWorker.reset();
    }
}

defb::Parameters DeFeedbackAudioProcessor::collectParameters() const
{
    defb::Parameters p;
    p.mode          = static_cast<defb::Mode> ((int) std::lround (modeParam->load()));
    p.sensitivityDb = sensitivityParam->load();
    p.maxNotches    = (int) std::lround (maxNotchesParam->load());
    p.depthDb       = depthParam->load();
    p.q             = qParam->load();
    p.attackMs      = attackParam->load();
    p.releaseMs     = releaseParam->load();
    p.lowFreq       = lowParam->load();
    p.highFreq      = highParam->load();
    p.musicGuard    = guardParam->load() > 0.5f;
    p.aiAssist      = aiAssistParam->load() > 0.5f;
    p.autoQ         = autoQParam->load() > 0.5f;
    p.noiseReductionDb = noiseReductionParam->load();
    p.noiseMode        = static_cast<defb::NoiseMode> ((int) std::lround (noiseModeParam->load()));
    return p;
}

bool DeFeedbackAudioProcessor::isNoiseReductionRequested() const noexcept
{
    return defb::Engine::isNoiseStageActive (collectParameters());
}

void DeFeedbackAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    engine.prepare (sampleRate, samplesPerBlock);
    engine.setParameters (collectParameters());
    aiInferenceMs.store (0.0f);

    // Report the effective added latency of Network B to the host: 0 samples
    // when the stage does not process audio (bypass, Analyze, Manual or 0 dB),
    // one STFT frame (2047 samples) when it runs in Hunt or Dynamic.
    const int latency = engine.getNoiseLatencySamples();
    pendingLatency.store (latency, std::memory_order_relaxed);

    if (latency != reportedLatency)
    {
        reportedLatency = latency;
        setLatencySamples (latency);
    }
}

void DeFeedbackAudioProcessor::timerCallback()
{
    // Message thread. setLatencySamples() notifies the host (listener lock,
    // AU/VST3 restart callback), so it must never run on the audio thread.
    const int latency = pendingLatency.load (std::memory_order_relaxed);

    if (latency != reportedLatency)
    {
        reportedLatency = latency;
        setLatencySamples (latency);
    }
}

bool DeFeedbackAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& mainIn  = layouts.getMainInputChannelSet();
    const auto& mainOut = layouts.getMainOutputChannelSet();

    if (mainIn != mainOut)
        return false;

    return mainOut == juce::AudioChannelSet::mono()
        || mainOut == juce::AudioChannelSet::stereo();
}

void DeFeedbackAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int numIn  = getTotalNumInputChannels();
    const int numOut = getTotalNumOutputChannels();
    const int numSamples = buffer.getNumSamples();

    for (int ch = numIn; ch < numOut; ++ch)
        buffer.clear (ch, 0, numSamples);

    if (numIn == 0 || numSamples == 0)
        return;

    engine.setParameters (collectParameters());

    // Publish the effective latency lock-free; the message-thread timer calls
    // setLatencySamples() when the value changes (no locks or allocation here).
    pendingLatency.store (engine.getNoiseLatencySamples(), std::memory_order_relaxed);

    if (numIn >= 2)
        engine.process (buffer.getWritePointer (0), buffer.getWritePointer (1), numSamples);
    else
        engine.process (buffer.getWritePointer (0), nullptr, numSamples);
}

DeFeedbackAudioProcessor::AiRuntimeInfo DeFeedbackAudioProcessor::getAiRuntimeInfo() const
{
    AiRuntimeInfo info;

    info.modelName    = aiModelName;
    info.computeUnits = aiComputeName;
    info.modelLoaded  = aiModelReady.load();
    info.modelKind    = aiModelKind.load();
    info.inferenceMs  = aiInferenceMs.load();

    const auto state = engine.getAiState();
    info.maskFresh  = state.maskFresh;
    info.confidence = state.confidence;

    return info;
}

void DeFeedbackAudioProcessor::clearNotches()
{
    engine.clearNotches();
}

const juce::String DeFeedbackAudioProcessor::getProgramName (int index)
{
    if (index < 0 || index >= kNumFactoryPresets)
        return {};

    return factoryPresets[index].name;
}

void DeFeedbackAudioProcessor::setCurrentProgram (int index)
{
    if (index < 0 || index >= kNumFactoryPresets)
        return;

    currentProgram = index;
    const auto& preset = factoryPresets[index];

    auto setValue = [this] (const char* id, float value)
    {
        if (auto* param = apvts.getParameter (id))
            param->setValueNotifyingHost (param->convertTo0to1 (value));
    };

    auto setBool = [this] (const char* id, bool value)
    {
        if (auto* param = apvts.getParameter (id))
            param->setValueNotifyingHost (value ? 1.0f : 0.0f);
    };

    setValue ("mode",        (float) preset.mode);
    setValue ("sensitivity", preset.sensitivity);
    setValue ("maxNotches",  (float) preset.maxNotches);
    setValue ("depth",       preset.depth);
    setValue ("width",       preset.width);
    setValue ("attack",      preset.attack);
    setValue ("release",     preset.release);
    setValue ("lowFreq",     preset.low);
    setValue ("highFreq",    preset.high);
    setBool  ("musicGuard",  preset.guard);
    setBool  ("aiAssist",    preset.ai);
    setBool  ("autoQ",       preset.autoQ);
    setValue ("noiseReduction", preset.noise);
    setValue ("noiseMode",      (float) static_cast<int> (preset.noiseMode));
}

juce::AudioProcessorEditor* DeFeedbackAudioProcessor::createEditor()
{
    return new DeFeedbackAudioProcessorEditor (*this);
}

void DeFeedbackAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    // Keep the learned fixed filters in the host state. They are the result of
    // a ring-out and must survive a project reload; dynamic notches are
    // transient and are deliberately not saved.
    defb::SavedNotch saved[defb::Engine::kMaxNotches] {};
    const int count = engine.getSavedNotches (saved, defb::Engine::kMaxNotches);

    const auto state = defb::makeHostState (apvts.copyState(), currentProgram, saved, count);

    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void DeFeedbackAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
    {
        defb::HostState state;

        if (! defb::readHostState (juce::ValueTree::fromXml (*xml), apvts.state.getType(),
                                   kNumFactoryPresets, state))
            return;

        currentProgram = state.program;
        apvts.replaceState (state.parameterState);
        engine.restoreNotches (state.notches, state.numNotches);
    }
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new DeFeedbackAudioProcessor();
}
