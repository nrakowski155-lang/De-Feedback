#pragma once

#include <algorithm>

#include <juce_data_structures/juce_data_structures.h>

#include "dsp/DeFeedbackEngine.h"

namespace defb
{

// Host state of the plug-in, independent of AudioProcessorValueTreeState so a
// plain JUCE test can build and read it without an audio device or host.
//
// Layout written by DeFeedbackAudioProcessor::getStateInformation:
//
//   <PARAMETERS stateVersion="2" program="3">
//     ... one PARAMETER child per host parameter ...
//     <NOTCHES>
//       <NOTCH freq="..." q="..." depth="..." manual="0"/>
//     </NOTCHES>
//   </PARAMETERS>
//
// Only fixed (pinned) filters are written. Engine::getSavedNotches() removes
// the transient dynamic notches before this codec sees the list.
struct HostState
{
    juce::ValueTree parameterState;
    int program = 0;
    SavedNotch notches[Engine::kMaxNotches] {};
    int numNotches = 0;
};

// Builds a copy of the parameter state plus the fixed filters. The input tree
// keeps its own NOTCHES child out of the result: the list is rebuilt, so a
// state read twice can never nest two NOTCHES elements.
inline juce::ValueTree makeHostState (const juce::ValueTree& parameterState,
                                      int program,
                                      const SavedNotch* notches,
                                      int count)
{
    auto state = parameterState.createCopy();
    state.removeChild (state.getChildWithName ("NOTCHES"), nullptr);
    state.setProperty ("stateVersion", 2, nullptr);
    state.setProperty ("program", program, nullptr);

    juce::ValueTree list ("NOTCHES");

    if (notches != nullptr)
    {
        const int n = std::clamp (count, 0, (int) Engine::kMaxNotches);

        for (int i = 0; i < n; ++i)
        {
            juce::ValueTree notch ("NOTCH");
            notch.setProperty ("freq",   (double) notches[i].freq, nullptr);
            notch.setProperty ("q",      (double) notches[i].q, nullptr);
            notch.setProperty ("depth",  (double) notches[i].depthDb, nullptr);
            notch.setProperty ("manual", notches[i].manual ? 1 : 0, nullptr);
            list.appendChild (notch, nullptr);
        }
    }

    state.appendChild (list, nullptr);
    return state;
}

// Reads a host state tree. Returns false and leaves out untouched when the
// root is not the parameter tree the host gave us. An unknown program index
// (older state, other plug-in) falls back to the first preset, as before.
inline bool readHostState (const juce::ValueTree& tree,
                           const juce::Identifier& parameterStateType,
                           int programCount,
                           HostState& out)
{
    if (! tree.isValid() || tree.getType() != parameterStateType)
        return false;

    out.parameterState = tree.createCopy();
    out.parameterState.removeChild (out.parameterState.getChildWithName ("NOTCHES"), nullptr);

    const int program = (int) tree.getProperty ("program", 0);
    out.program = program >= 0 && program < programCount ? program : 0;
    out.numNotches = 0;

    const auto list = tree.getChildWithName ("NOTCHES");

    if (list.isValid())
    {
        for (int i = 0; i < list.getNumChildren() && out.numNotches < (int) Engine::kMaxNotches; ++i)
        {
            const auto notch = list.getChild (i);

            if (! notch.hasType ("NOTCH"))
                continue;

            auto& saved = out.notches[out.numNotches];
            saved.freq    = (float) (double) notch.getProperty ("freq", 1000.0);
            saved.q       = (float) (double) notch.getProperty ("q", 16.0);
            saved.depthDb = (float) (double) notch.getProperty ("depth", 18.0);
            saved.pinned  = true;
            saved.manual  = (int) notch.getProperty ("manual", 0) != 0;
            ++out.numNotches;
        }
    }

    return true;
}

} // namespace defb
