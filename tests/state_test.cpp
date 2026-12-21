// Host state roundtrip tests.
//
// Two levels, one file:
//  - the codec level needs juce_core only and runs on every platform with a
//    C++20 compiler (see the command in docs/TESTING.md)
//  - the processor level is compiled with DEFB_STATE_TEST_PROCESSOR and drives
//    the real AudioProcessorValueTreeState, the factory presets and the
//    engine's saved fixed filters through getStateInformation/setStateInformation

#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

#include <juce_core/juce_core.h>

#include "StateCodec.h"

#ifdef DEFB_STATE_TEST_PROCESSOR
#include "AllocationWatch.h"
#include "PluginProcessor.h"
#endif

static int gChecks = 0;
static int gFailures = 0;

static void check (bool ok, const char* what, const juce::String& detail = {})
{
    ++gChecks;

    if (! ok)
        ++gFailures;

    std::printf ("[%s] %s", ok ? " OK " : "FAIL", what);

    if (detail.isNotEmpty())
        std::printf ("  (%s)", detail.toRawUTF8());

    std::printf ("\n");
}

//==============================================================================
namespace
{
    struct ParameterFixture
    {
        const char* id;
        double      value;
    };

    const ParameterFixture kParameters[] =
    {
        { "mode",       3.0 },
        { "sensitivity", 11.5 },
        { "maxNotches", 12.0 },
        { "depth",      24.0 },
        { "width",      30.0 },
        { "attack",     150.0 },
        { "release",    5000.0 },
        { "lowFreq",    80.0 },
        { "highFreq",   12000.0 },
        { "musicGuard", 0.0 },
        { "aiAssist",   1.0 },
        { "autoQ",      0.0 }
    };

    constexpr int kNumParameters = (int) (sizeof (kParameters) / sizeof (kParameters[0]));

    // Same shape as AudioProcessorValueTreeState::copyState(): one PARAMETER
    // child per parameter with an "id" and a "value" property.
    juce::ValueTree makeParameterState()
    {
        juce::ValueTree state ("PARAMETERS");

        for (const auto& p : kParameters)
        {
            juce::ValueTree child ("PARAMETER");
            child.setProperty ("id", juce::String (p.id), nullptr);
            child.setProperty ("value", p.value, nullptr);
            state.appendChild (child, nullptr);
        }

        return state;
    }

    juce::var parameterValue (const juce::ValueTree& state, const juce::String& id)
    {
        for (int i = 0; i < state.getNumChildren(); ++i)
        {
            const auto child = state.getChild (i);

            if (child.hasType ("PARAMETER") && child.getProperty ("id").toString() == id)
                return child.getProperty ("value");
        }

        return {};
    }

    // ValueTree -> XML text -> ValueTree, the same route the host state takes
    // through copyXmlToBinary/getXmlFromBinary. The binary step itself is a
    // thin wrapper around XmlElement::writeTo and is covered by the processor
    // test below.
    juce::ValueTree xmlRoundTrip (const juce::ValueTree& state)
    {
        auto xml = state.createXml();

        if (xml == nullptr)
            return {};

        const auto text = xml->toString();
        auto parsed = juce::XmlDocument::parse (text);

        if (parsed == nullptr)
            return {};

        return juce::ValueTree::fromXml (*parsed);
    }

    defb::SavedNotch makeNotch (float freq, float q, float depth, bool manual)
    {
        defb::SavedNotch n;
        n.freq    = freq;
        n.q       = q;
        n.depthDb = depth;
        n.manual  = manual;
        return n;
    }
}

//==============================================================================
static void testParameterRoundTrip()
{
    std::printf ("\nParameter\n");

    const auto input = makeParameterState();
    defb::SavedNotch notches[] =
    {
        makeNotch (120.0f, 20.0f, 18.0f, true),
        makeNotch (4200.0f, 12.0f, 9.0f, false),
        makeNotch (7300.0f, 30.0f, 24.0f, true)
    };

    const auto state = defb::makeHostState (input, 7, notches, 3);
    const auto xml   = state.createXml();

    check (xml != nullptr, "Zustand laesst sich als XML schreiben");

    if (xml == nullptr)
        return;

    check (xml->getIntAttribute ("stateVersion", 0) == 2, "stateVersion ist 2");
    check (xml->getIntAttribute ("program", -1) == 7, "Programmindex steht im XML");

    const auto restored = xmlRoundTrip (state);
    defb::HostState read;
    const bool ok = defb::readHostState (restored, "PARAMETERS", 18, read);

    check (ok, "Zustand laesst sich wieder lesen");
    check (read.parameterState.getNumChildren() == kNumParameters,
           "alle Parameter kommen zurueck",
           juce::String (read.parameterState.getNumChildren()) + " von " + juce::String (kNumParameters));

    bool valuesMatch = true;
    juce::String firstMismatch;

    for (const auto& p : kParameters)
    {
        const auto value = (double) parameterValue (read.parameterState, p.id);

        if (std::abs (value - p.value) > 1.0e-6)
        {
            valuesMatch = false;
            firstMismatch = juce::String (p.id) + ": " + juce::String (value);
            break;
        }
    }

    check (valuesMatch, "Parameterwerte bleiben genau", firstMismatch);
    check (read.program == 7, "Programmindex ueberlebt den Roundtrip");
}

static void testNotchRoundTrip()
{
    std::printf ("\nGespeicherte Notches\n");

    defb::SavedNotch notches[] =
    {
        makeNotch (120.0f, 20.0f, 18.0f, true),
        makeNotch (4200.0f, 12.5f, 9.0f, false),
        makeNotch (7350.5f, 33.0f, 24.0f, true)
    };

    const auto state = defb::makeHostState (makeParameterState(), 0, notches, 3);
    const auto restored = xmlRoundTrip (state);

    defb::HostState read;
    const bool ok = defb::readHostState (restored, "PARAMETERS", 18, read);

    check (ok, "Zustand mit Notches ist lesbar");
    check (read.numNotches == 3, "alle festen Filter kommen zurueck",
           juce::String (read.numNotches));
    check (read.parameterState.getChildWithName ("NOTCHES").isValid() == false,
           "die Notchliste landet nicht in den Parametern");

    bool match = read.numNotches == 3;

    for (int i = 0; i < read.numNotches && i < 3; ++i)
    {
        match = match
             && std::abs (read.notches[i].freq - notches[i].freq) < 1.0e-3f
             && std::abs (read.notches[i].q - notches[i].q) < 1.0e-3f
             && std::abs (read.notches[i].depthDb - notches[i].depthDb) < 1.0e-3f
             && read.notches[i].manual == notches[i].manual
             && read.notches[i].pinned;
    }

    check (match, "Frequenz, Guete, Tiefe und Manual-Flag bleiben erhalten");
}

static void testStateEdges()
{
    std::printf ("\nRandfaelle\n");

    // A foreign root must not touch the caller's state.
    {
        defb::HostState read;
        read.program = 42;
        const auto foreign = juce::ValueTree ("SOMETHING_ELSE");
        const bool ok = defb::readHostState (foreign, "PARAMETERS", 18, read);

        check (! ok, "fremder Wurzelknoten wird abgelehnt");
        check (read.program == 42, "abgelehnter Zustand bleibt unveraendert");
    }

    // An index outside the preset list falls back to the first preset.
    {
        const auto setProgram = [] (int program)
        {
            const auto state = defb::makeHostState (makeParameterState(), program, nullptr, 0);
            defb::HostState read;
            defb::readHostState (xmlRoundTrip (state), "PARAMETERS", 18, read);
            return read.program;
        };

        check (setProgram (-1) == 0, "negativer Programmindex wird 0");
        check (setProgram (18) == 0, "Index hinter dem letzten Preset wird 0");
        check (setProgram (17) == 17, "letzter gueltiger Index bleibt erhalten");
    }

    // Older host state without a NOTCHES element stays readable.
    {
        const auto restored = xmlRoundTrip (makeParameterState());
        defb::HostState read;
        const bool ok = defb::readHostState (restored, "PARAMETERS", 18, read);

        check (ok, "alter Zustand ohne Notchliste ist lesbar");
        check (read.numNotches == 0, "alter Zustand liefert keine Filter");
        check (read.parameterState.getNumChildren() == kNumParameters,
               "alter Zustand behaelt alle Parameter");
    }

    // Unknown children in the notch list are skipped.
    {
        juce::ValueTree state = makeParameterState();
        juce::ValueTree list ("NOTCHES");
        list.appendChild (juce::ValueTree ("OTHER"), nullptr);
        state.appendChild (list, nullptr);

        defb::HostState read;
        defb::readHostState (xmlRoundTrip (state), "PARAMETERS", 18, read);

        check (read.numNotches == 0, "fremde Kinder in der Notchliste werden ignoriert");
    }

    // A notch without attributes gets the documented defaults.
    {
        juce::ValueTree state = makeParameterState();
        juce::ValueTree list ("NOTCHES");
        list.appendChild (juce::ValueTree ("NOTCH"), nullptr);
        state.appendChild (list, nullptr);

        defb::HostState read;
        defb::readHostState (xmlRoundTrip (state), "PARAMETERS", 18, read);

        check (read.numNotches == 1, "Notch ohne Attribute wird gelesen");
        check (read.numNotches == 1
               && std::abs (read.notches[0].freq - 1000.0f) < 1.0e-3f
               && std::abs (read.notches[0].q - 16.0f) < 1.0e-3f
               && std::abs (read.notches[0].depthDb - 18.0f) < 1.0e-3f
               && ! read.notches[0].manual,
               "fehlende Attribute nutzen die Defaults 1 kHz / Q 16 / 18 dB");
    }

    // More notches than the engine can hold are capped, not dropped silently
    // with a crash.
    {
        juce::ValueTree state = makeParameterState();
        juce::ValueTree list ("NOTCHES");

        for (int i = 0; i < 30; ++i)
        {
            juce::ValueTree notch ("NOTCH");
            notch.setProperty ("freq", 200.0 + 100.0 * i, nullptr);
            notch.setProperty ("q", 16.0, nullptr);
            notch.setProperty ("depth", 18.0, nullptr);
            list.appendChild (notch, nullptr);
        }

        state.appendChild (list, nullptr);

        defb::HostState read;
        defb::readHostState (xmlRoundTrip (state), "PARAMETERS", 18, read);

        check (read.numNotches == defb::Engine::kMaxNotches,
               "mehr als 24 Notches werden gekappt",
               juce::String (read.numNotches));
    }

    // A parameter tree that already carries a NOTCHES child must not end up
    // with two of them after another save.
    {
        juce::ValueTree input = makeParameterState();
        juce::ValueTree old ("NOTCHES");
        old.appendChild (juce::ValueTree ("NOTCH"), nullptr);
        old.appendChild (juce::ValueTree ("NOTCH"), nullptr);
        input.appendChild (old, nullptr);
        input.appendChild (juce::ValueTree ("STATE"), nullptr);

        defb::SavedNotch notch = makeNotch (500.0f, 20.0f, 12.0f, true);
        const auto state = defb::makeHostState (input, 3, &notch, 1);
        const auto list  = state.getChildWithName ("NOTCHES");

        int lists = 0;

        for (int i = 0; i < state.getNumChildren(); ++i)
            if (state.getChild (i).hasType ("NOTCHES"))
                ++lists;

        check (lists == 1, "vorhandene Notchliste wird ersetzt, nicht verdoppelt");
        check (list.isValid() && list.getNumChildren() == 1,
               "die neue Liste enthaelt nur den gespeicherten Filter");
        check (state.getNumChildren() == kNumParameters + 2,
               "andere Kinder der Parameter bleiben erhalten",
               juce::String (state.getNumChildren()));
        check (! input.getChildWithName ("NOTCHES").isValid() || input.getChildWithName ("NOTCHES").getNumChildren() == 2,
               "der Eingabebaum bleibt unveraendert");
    }

    // An empty filter set is written as an empty list, so a reload clears the
    // old filters instead of keeping them.
    {
        const auto state = defb::makeHostState (makeParameterState(), 0, nullptr, 0);
        const auto list = state.getChildWithName ("NOTCHES");

        check (list.isValid() && list.getNumChildren() == 0,
               "leerer Filtersatz schreibt eine leere Notchliste");
    }
}

//==============================================================================
#ifdef DEFB_STATE_TEST_PROCESSOR
namespace
{
    void setParameter (DeFeedbackAudioProcessor& processor, const char* id, float value)
    {
        if (auto* param = processor.getApvts().getParameter (id))
            param->setValueNotifyingHost (param->convertTo0to1 (value));
    }

    float parameterValue (DeFeedbackAudioProcessor& processor, const char* id)
    {
        if (auto* value = processor.getApvts().getRawParameterValue (id))
            return value->load();

        return -1.0f;
    }

    // The engine applies queued edits at the start of a block, so the test has
    // to run audio to see add/clear/restore.
    void pump (DeFeedbackAudioProcessor& processor, int blocks)
    {
        juce::AudioBuffer<float> buffer (2, 256);
        juce::MidiBuffer midi;

        for (int i = 0; i < blocks; ++i)
        {
            buffer.clear();
            processor.processBlock (buffer, midi);
        }

        // processBlock() publishes a changed host latency lock-free; the
        // processor's 25 ms message-thread timer applies it via
        // setLatencySamples(). Dispatch that timer synchronously here and poll
        // until the published value has landed: JUCE's timer thread starts
        // asynchronously and its first wake-up can exceed 35 ms on a loaded
        // CI runner (macOS run 47 failed exactly there). Bounded to ~1 s.
        for (int attempt = 0; attempt < 100; ++attempt)
        {
            juce::Timer::callPendingTimersSynchronously();

            if (processor.getLatencySamples() == processor.getEngine().getNoiseLatencySamples())
                break;

            juce::Thread::sleep (10);
        }
    }

    // pluginval strictness level 9 disables allocations around processBlock().
    // The buffers are created before the watch, so only the call itself counts.
    int pumpAndCountAllocations (DeFeedbackAudioProcessor& processor, int blocks)
    {
        juce::AudioBuffer<float> buffer (2, 256);
        juce::MidiBuffer midi;
        defb_test::Watch watch;

        for (int i = 0; i < blocks; ++i)
        {
            buffer.clear();
            processor.processBlock (buffer, midi);
        }

        return watch.count();
    }
}

static void testProcessorRoundTrip()
{
    std::printf ("\nAudioProcessor: Parameter, Preset, Notches\n");

    DeFeedbackAudioProcessor processor;
    processor.prepareToPlay (48000.0, 256);

    processor.setCurrentProgram (4);
    setParameter (processor, "sensitivity", 13.5f);
    setParameter (processor, "depth", 27.0f);
    setParameter (processor, "width", 30.0f);
    setParameter (processor, "musicGuard", 0.0f);

    processor.getEngine().addManualNotch (120.0f, 20.0f, 18.0f);
    processor.getEngine().addManualNotch (4200.0f, 12.0f, 9.0f);
    pump (processor, 3);

    check (processor.getLatencySamples() == defb::NoiseSuppressor::kLatencySamples
           && processor.getEngine().getNoiseLatencySamples() == defb::NoiseSuppressor::kLatencySamples,
           "Full-Band-Preset meldet 2047 Samples Latenz",
           juce::String (processor.getLatencySamples()));
    check (std::abs (parameterValue (processor, "noiseReduction") - 6.0f) < 0.01f
           && std::abs (parameterValue (processor, "noiseMode") - 2.0f) < 0.01f,
           "Full-Band-Preset setzt Netz B auf 6 dB Music");

    check (defb_test::watchWorks(), "Allokationswaechter erkennt eine Allokation (Positivkontrolle)");

    const int blockAllocations = pumpAndCountAllocations (processor, 4);
    check (blockAllocations == 0, "processBlock ohne Allokation (pluginval Stufe 9)",
           juce::String (blockAllocations));

    defb::SavedNotch before[defb::Engine::kMaxNotches] {};
    const int beforeCount = processor.getEngine().getSavedNotches (before, defb::Engine::kMaxNotches);

    check (beforeCount == 2, "Vorbedingung: zwei feste Filter sind gespeichert",
           juce::String (beforeCount));

    const float depth       = parameterValue (processor, "depth");
    const float sensitivity = parameterValue (processor, "sensitivity");
    const float width       = parameterValue (processor, "width");
    const float guard       = parameterValue (processor, "musicGuard");

    juce::MemoryBlock state;
    processor.getStateInformation (state);

    check (state.getSize() > 0, "getStateInformation schreibt einen Zustand");

    // Wipe everything the state has to bring back.
    processor.setCurrentProgram (0);
    processor.getEngine().clearNotches();
    setParameter (processor, "depth", 6.0f);
    setParameter (processor, "sensitivity", 4.0f);
    setParameter (processor, "width", 5.0f);
    setParameter (processor, "musicGuard", 1.0f);
    pump (processor, 4);

    check (processor.getLatencySamples() == 0,
           "Live-Vocal-Preset (0 dB) meldet 0 Samples Latenz",
           juce::String (processor.getLatencySamples()));

    processor.setStateInformation (state.getData(), (int) state.getSize());
    pump (processor, 3);

    check (processor.getCurrentProgram() == 4, "Preset-Index ueberlebt den Roundtrip",
           juce::String (processor.getCurrentProgram()));
    check (processor.getProgramName (processor.getCurrentProgram()) == "Full Band",
           "Preset-Name passt zum Index");
    check (std::abs (parameterValue (processor, "depth") - depth) < 0.01f,
           "Parameter 'depth' ueberlebt");
    check (std::abs (parameterValue (processor, "sensitivity") - sensitivity) < 0.01f,
           "Parameter 'sensitivity' ueberlebt");
    check (std::abs (parameterValue (processor, "width") - width) < 0.01f,
           "Parameter 'width' ueberlebt");
    check (std::abs (parameterValue (processor, "musicGuard") - guard) < 0.01f,
           "Schalter 'musicGuard' ueberlebt");
    check (std::abs (parameterValue (processor, "noiseReduction") - 6.0f) < 0.01f
           && std::abs (parameterValue (processor, "noiseMode") - 2.0f) < 0.01f,
           "Netz-B-Parameter ueberleben den Roundtrip");
    check (processor.getLatencySamples() == defb::NoiseSuppressor::kLatencySamples,
           "Latenz nach dem Roundtrip wieder 2047 Samples",
           juce::String (processor.getLatencySamples()));

    defb::SavedNotch after[defb::Engine::kMaxNotches] {};
    const int afterCount = processor.getEngine().getSavedNotches (after, defb::Engine::kMaxNotches);

    check (afterCount == 2, "beide festen Filter kommen zurueck",
           juce::String (afterCount));

    if (afterCount == 2)
    {
        check (std::abs (after[0].freq - 120.0f) < 1.0f
               && std::abs (after[1].freq - 4200.0f) < 1.0f,
               "Filterfrequenzen kommen in der richtigen Reihenfolge zurueck");
        check (std::abs (after[0].q - 20.0f) < 0.1f
               && std::abs (after[1].q - 12.0f) < 0.1f,
               "Filtergueten kommen zurueck");
        check (std::abs (after[0].depthDb - 18.0f) < 0.1f
               && std::abs (after[1].depthDb - 9.0f) < 0.1f,
               "Filtertiefen kommen zurueck");
        check (after[0].manual && after[1].manual, "Manual-Flag kommt zurueck");
    }

    // Saving the restored state again must be byte-identical: a host that
    // saves on every change must not drift.
    juce::MemoryBlock again;
    processor.getStateInformation (again);

    check (again == state, "zweiter Speichervorgang ist identisch",
           juce::String ((int) again.getSize()) + " vs " + juce::String ((int) state.getSize()));
}

static void testPresetRoundTrip()
{
    std::printf ("\nAudioProcessor: Presets\n");

    DeFeedbackAudioProcessor processor;
    processor.prepareToPlay (48000.0, 256);

    const int programs[] = { 0, 4, 17 };

    for (const int program : programs)
    {
        processor.setCurrentProgram (program);

        const float depth       = parameterValue (processor, "depth");
        const float sensitivity = parameterValue (processor, "sensitivity");
        const auto  name        = juce::String (processor.getProgramName (program));

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        processor.setCurrentProgram ((program + 1) % 18);
        pump (processor, 2);

        processor.setStateInformation (state.getData(), (int) state.getSize());
        pump (processor, 2);

        check (processor.getCurrentProgram() == program,
               "Preset-Index ueberlebt",
               "Programm " + juce::String (program));
        check (processor.getProgramName (processor.getCurrentProgram()) == name,
               "Preset-Name ueberlebt",
               name);
        check (std::abs (parameterValue (processor, "depth") - depth) < 0.01f
               && std::abs (parameterValue (processor, "sensitivity") - sensitivity) < 0.01f,
               "Preset-Werte ueberleben",
               name);
    }
}

static void testProcessorLatencyAndNoise()
{
    std::printf ("\nAudioProcessor: Netz-B-Latenz und Presets\n");

    DeFeedbackAudioProcessor processor;
    processor.prepareToPlay (48000.0, 256);

    check (processor.getLatencySamples() == 0
           && std::abs (parameterValue (processor, "noiseReduction")) < 0.01f
           && std::abs (parameterValue (processor, "noiseMode")) < 0.01f,
           "Default: 0 dB Noise, Speech, 0 Samples Latenz");

    // Podcast Studio (program 14): Dynamic, 18 dB, Speech -> stage active.
    processor.setCurrentProgram (14);
    pump (processor, 1);
    check (processor.getLatencySamples() == defb::NoiseSuppressor::kLatencySamples
           && std::abs (parameterValue (processor, "noiseReduction") - 18.0f) < 0.01f
           && std::abs (parameterValue (processor, "noiseMode")) < 0.01f,
           "Podcast-Studio-Preset aktiviert Netz B (18 dB Speech) mit 2047 Samples Latenz",
           juce::String (processor.getLatencySamples()));

    setParameter (processor, "mode", 3.0f); // Analyze
    pump (processor, 1);
    check (processor.getLatencySamples() == 0 && processor.getEngine().getNoiseLatencySamples() == 0,
           "Analyze: 0 Samples Latenz trotz Noise-Einstellung",
           juce::String (processor.getLatencySamples()));

    setParameter (processor, "mode", 4.0f); // Manual
    pump (processor, 1);
    check (processor.getLatencySamples() == 0,
           "Manual: 0 Samples Latenz", juce::String (processor.getLatencySamples()));

    setParameter (processor, "mode", 1.0f); // Hunt
    pump (processor, 1);
    check (processor.getLatencySamples() == defb::NoiseSuppressor::kLatencySamples,
           "Hunt: 2047 Samples Latenz", juce::String (processor.getLatencySamples()));

    setParameter (processor, "noiseReduction", 0.0f);
    pump (processor, 1);
    check (processor.getLatencySamples() == 0,
           "0 dB: 0 Samples Latenz", juce::String (processor.getLatencySamples()));

    setParameter (processor, "noiseReduction", 9.0f);
    setParameter (processor, "noiseMode", 1.0f); // Vocals
    pump (processor, 1);
    check (processor.getLatencySamples() == defb::NoiseSuppressor::kLatencySamples
           && std::abs (parameterValue (processor, "noiseMode") - 1.0f) < 0.01f,
           "9 dB Vocals: 2047 Samples Latenz", juce::String (processor.getLatencySamples()));

    const int allocations = pumpAndCountAllocations (processor, 4);
    check (allocations == 0, "processBlock mit aktivem NoiseSuppressor ohne Allokation",
           juce::String (allocations));

    // Every factory preset must report the latency that matches its noise
    // settings and detector mode.
    bool latenciesMatch = true;
    int activePresets = 0;
    juce::String detail;

    for (int program = 0; program < processor.getNumPrograms(); ++program)
    {
        processor.setCurrentProgram (program);
        pump (processor, 1);

        const float noise     = parameterValue (processor, "noiseReduction");
        const int noiseMode   = (int) std::lround (parameterValue (processor, "noiseMode"));
        const int mode        = (int) std::lround (parameterValue (processor, "mode"));
        const bool active     = noise > 0.05f && (mode == 1 || mode == 2);
        const int expected    = active ? defb::NoiseSuppressor::kLatencySamples : 0;

        if (active)
            ++activePresets;

        if (noise < -0.01f || noise > 24.01f || noiseMode < 0 || noiseMode > 2
            || processor.getLatencySamples() != expected
            || processor.getEngine().getNoiseLatencySamples() != expected)
        {
            latenciesMatch = false;
            detail << program << ":" << processor.getLatencySamples() << " ";
        }
    }

    check (latenciesMatch, "Latenz passt zu allen 18 Presets", detail);
    check (activePresets == 8, "acht Presets aktivieren die Noise Reduction",
           juce::String (activePresets));
}

static void testProcessorRejectsForeignState()
{
    std::printf ("\nAudioProcessor: fremder Zustand\n");

    DeFeedbackAudioProcessor processor;
    processor.prepareToPlay (48000.0, 256);

    processor.setCurrentProgram (6);
    setParameter (processor, "depth", 21.0f);
    processor.getEngine().addManualNotch (900.0f, 25.0f, 15.0f);
    pump (processor, 3);

    const float depth = parameterValue (processor, "depth");
    const int   program = processor.getCurrentProgram();

    // Garbage bytes must be ignored.
    const char garbage[] = "this is not a host state";
    processor.setStateInformation (garbage, (int) sizeof garbage);
    pump (processor, 1);

    check (std::abs (parameterValue (processor, "depth") - depth) < 0.01f,
           "unlesbare Daten lassen die Parameter stehen");
    check (processor.getCurrentProgram() == program, "unlesbare Daten lassen das Preset stehen");

    // A valid binary state with the wrong root element must be ignored too.
    juce::XmlElement foreign ("SOME_OTHER_PLUGIN");
    juce::MemoryBlock block;
    juce::AudioProcessor::copyXmlToBinary (foreign, block);

    processor.setStateInformation (block.getData(), (int) block.getSize());
    pump (processor, 1);

    defb::SavedNotch saved[defb::Engine::kMaxNotches] {};
    const int count = processor.getEngine().getSavedNotches (saved, defb::Engine::kMaxNotches);

    check (std::abs (parameterValue (processor, "depth") - depth) < 0.01f,
           "fremder Wurzelknoten laesst die Parameter stehen");
    check (processor.getCurrentProgram() == program,
           "fremder Wurzelknoten laesst das Preset stehen");
    check (count == 1, "fremder Wurzelknoten laesst die Filter stehen",
           juce::String (count));
}
#endif

//==============================================================================
int main()
{
#ifdef DEFB_STATE_TEST_PROCESSOR
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    std::printf ("De-Feedback State-Tests (Codec + AudioProcessor)\n");
#else
    std::printf ("De-Feedback State-Tests (Codec)\n");
#endif
    std::printf ("==========================================\n");

    testParameterRoundTrip();
    testNotchRoundTrip();
    testStateEdges();

#ifdef DEFB_STATE_TEST_PROCESSOR
    testProcessorRoundTrip();
    testPresetRoundTrip();
    testProcessorLatencyAndNoise();
    testProcessorRejectsForeignState();
#endif

    std::printf ("\n-----------------------------\n");
    std::printf ("%d Checks, %d Fehler\n", gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}
