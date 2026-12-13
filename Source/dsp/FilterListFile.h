#pragma once

// Filter list import/export. The UI wraps this in a file chooser; tests use the
// string functions directly. Format:
//
//   frequency_hz,q,depth_db,manual,pinned
//
// The last two columns are optional and default to 1 (a fixed, user filter).

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string>
#include <vector>

#include "DeFeedbackEngine.h"

namespace defb
{

inline std::string filtersToCsv (const SavedNotch* filters, int count)
{
    std::ostringstream out;
    out.imbue (std::locale::classic());
    out << "frequency_hz,q,depth_db,manual,pinned\n";
    out << std::fixed << std::setprecision (3);

    if (filters == nullptr)
        return out.str();

    for (int i = 0; i < count; ++i)
    {
        const auto& f = filters[i];
        out << std::clamp (f.freq, 20.0f, 20000.0f) << ','
            << std::clamp (f.q, 0.5f, 80.0f) << ','
            << std::clamp (std::abs (f.depthDb), 0.0f, 36.0f) << ','
            << (f.manual ? 1 : 0) << ','
            << (f.pinned ? 1 : 0) << '\n';
    }

    return out.str();
}

inline std::vector<std::string> splitCsvLine (const std::string& line)
{
    std::vector<std::string> fields;
    std::string field;

    for (char c : line)
    {
        if (c == ',' || c == ';' || c == '\t')
        {
            fields.push_back (field);
            field.clear();
        }
        else
        {
            field.push_back (c);
        }
    }

    fields.push_back (field);
    return fields;
}

inline bool parseFloatField (const std::string& text, float& value)
{
    if (text.empty())
        return false;

    char* end = nullptr;
    const float parsed = std::strtof (text.c_str(), &end);

    if (end == text.c_str() || ! std::isfinite (parsed))
        return false;

    while (end != nullptr && *end != '\0' && std::isspace ((unsigned char) *end))
        ++end;

    if (end == nullptr || *end != '\0')
        return false;

    value = parsed;
    return true;
}

inline int filtersFromCsv (const std::string& text, SavedNotch* out, int maxOut)
{
    if (out == nullptr || maxOut <= 0)
        return 0;

    std::istringstream input (text);
    std::string line;
    int count = 0;

    while (std::getline (input, line) && count < maxOut)
    {
        while (! line.empty() && (line.back() == '\r' || line.back() == ' '))
            line.pop_back();

        const auto first = line.find_first_not_of (" \t");

        if (first == std::string::npos || line[first] == '#')
            continue;

        auto fields = splitCsvLine (line);

        if (fields.size() < 3)
            continue;

        float freq = 0.0f;
        float q = 16.0f;
        float depth = 18.0f;

        if (! parseFloatField (fields[0], freq)
            || ! parseFloatField (fields[1], q)
            || ! parseFloatField (fields[2], depth))
        {
            continue; // header or malformed line
        }

        if (freq < 20.0f || freq > 20000.0f)
            continue;

        SavedNotch f;
        f.freq    = freq;
        f.q       = std::clamp (q, 1.0f, 80.0f);
        f.depthDb = std::clamp (std::abs (depth), 0.0f, 36.0f);
        f.manual  = fields.size() < 4 || fields[3].find ('0') == std::string::npos;
        f.pinned  = fields.size() < 5 || fields[4].find ('0') == std::string::npos;

        out[count++] = f;
    }

    return count;
}

} // namespace defb
