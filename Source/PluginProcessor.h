#pragma once

#include <atomic>
#include <memory>

#include <juce_audio_processors/juce_audio_processors.h>

#include "ai/MaskModel.h"
#include "dsp/DeFeedbackEngine.h"

class AiWorkerThread;

class DeFeedbackAudioProcessor : public juce::AudioProcessor,
                                  private juce::Timer
{
public:
    DeFeedbackAudioProcessor();
    ~DeFeedbackAudioProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 18; }
    int getCurrentProgram() override { return currentProgram; }
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState& getApvts() noexcept { return apvts; }
    defb::Engine& getEngine() noexcept { return engine; }

    struct AiRuntimeInfo
    {
        juce::String modelName    { "Builtin" };
        juce::String computeUnits { "CPU" };
        bool  modelLoaded = false;
        int   modelKind   = defb::ai::kModelNone;
        bool  maskFresh   = false;
        float confidence  = 0.0f;
        float inferenceMs = 0.0f;
    };

    AiRuntimeInfo getAiRuntimeInfo() const;

    // Removes every learned notch (fade out, no click).
    void clearNotches();

    // Freezes or releases the current filter set (LOCK button).
    void setNotchesLocked (bool locked) { engine.lockAllNotches (locked); }

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

private:
    friend class AiWorkerThread;

    // Message thread: applies a changed host latency (never called from the
    // audio thread; processBlock only publishes the value lock-free).
    void timerCallback() override;

    // Reads the current parameter values into the engine's plain struct.
    // Called on the audio thread: no allocation, no locks.
    defb::Parameters collectParameters() const;

    // True when the AI worker should run NoiseNet-S: the noise stage is
    // active (reduction > 0.05 dB in Hunt or Dynamic).
    bool isNoiseReductionRequested() const noexcept;

    defb::Engine engine;

    juce::AudioProcessorValueTreeState apvts;

    std::unique_ptr<defb::ai::MaskModel> maskModel;
    std::unique_ptr<AiWorkerThread> aiWorker;

    juce::String aiModelName    { "Builtin" };
    juce::String aiComputeName  { "CPU" };
    int currentProgram = 0;
    int reportedLatency = 0;            // message thread only: last latency handed to the host
    std::atomic<int> pendingLatency { 0 }; // written by the audio thread, read by the timer

    std::atomic<float> aiInferenceMs { 0.0f };
    std::atomic<bool>  aiModelReady  { false };
    std::atomic<int>   aiModelKind   { defb::ai::kModelNone };

    std::atomic<float>* modeParam        = nullptr;
    std::atomic<float>* sensitivityParam = nullptr;
    std::atomic<float>* maxNotchesParam  = nullptr;
    std::atomic<float>* depthParam       = nullptr;
    std::atomic<float>* qParam           = nullptr;
    std::atomic<float>* attackParam      = nullptr;
    std::atomic<float>* releaseParam     = nullptr;
    std::atomic<float>* lowParam         = nullptr;
    std::atomic<float>* highParam        = nullptr;
    std::atomic<float>* guardParam       = nullptr;
    std::atomic<float>* aiAssistParam    = nullptr;
    std::atomic<float>* autoQParam       = nullptr;
    std::atomic<float>* noiseReductionParam = nullptr;
    std::atomic<float>* noiseModeParam   = nullptr;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DeFeedbackAudioProcessor)
};
