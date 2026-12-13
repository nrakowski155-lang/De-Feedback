#pragma once

// Text exports for the feedback history. Kept outside the engine so the same
// bytes can be tested without JUCE and a host/DAW is never involved.
//
// CSV is for spreadsheets; JSON is for ticket attachments and support. Both
// use a dot as decimal separator and fixed field names.

#include <iomanip>
#include <locale>
#include <sstream>
#include <string>

#include "DeFeedbackEngine.h"

namespace defb
{

inline std::string historyToCsv (const HistoryEvent* events, int count)
{
    std::ostringstream out;
    out.imbue (std::locale::classic());

    out << "time_s,event,frequency_hz,depth_db,q,notch_id,manual,pinned,confidence\n";

    if (events == nullptr || count <= 0)
        return out.str();

    out << std::fixed << std::setprecision (3);

    for (int i = 0; i < count; ++i)
    {
        const auto& e = events[i];

        out << e.timeSeconds << ','
            << historyEventName (e.type) << ','
            << e.freqHz << ','
            << e.depthDb << ','
            << e.q << ','
            << e.id << ','
            << (e.manual ? 1 : 0) << ','
            << (e.pinned ? 1 : 0) << ','
            << e.confidence << '\n';
    }

    return out.str();
}

inline std::string historyToJson (const HistoryEvent* events, int count)
{
    std::ostringstream out;
    out.imbue (std::locale::classic());
    out << std::fixed << std::setprecision (3);

    out << "{\n"
        << "  \"schema\": \"defeedback.history.v1\",\n"
        << "  \"eventCount\": " << (events == nullptr ? 0 : count) << ",\n"
        << "  \"events\": [\n";

    if (events != nullptr)
    {
        for (int i = 0; i < count; ++i)
        {
            const auto& e = events[i];

            out << "    {\"time_s\": " << e.timeSeconds
                << ", \"event\": \"" << historyEventName (e.type) << "\""
                << ", \"frequency_hz\": " << e.freqHz
                << ", \"depth_db\": " << e.depthDb
                << ", \"q\": " << e.q
                << ", \"notch_id\": " << e.id
                << ", \"manual\": " << (e.manual ? "true" : "false")
                << ", \"pinned\": " << (e.pinned ? "true" : "false")
                << ", \"confidence\": " << e.confidence
                << "}" << (i + 1 < count ? "," : "") << '\n';
        }
    }

    out << "  ]\n}\n";
    return out.str();
}

} // namespace defb
