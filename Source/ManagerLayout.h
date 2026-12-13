#pragma once

#include <algorithm>
#include <array>

namespace defbui
{
// Framework-free geometry for the MANAGER panel. The editor applies this
// layout, and the DSP test target checks it at the minimum and maximum window
// sizes. Keeping the numbers out of juce::Component makes the layout testable
// without a display.
struct ManagerRect
{
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;

    int right() const noexcept  { return x + w; }
    int bottom() const noexcept { return y + h; }

    bool empty() const noexcept { return w <= 0 || h <= 0; }

    bool intersects (const ManagerRect& other) const noexcept
    {
        return w > 0 && h > 0 && other.w > 0 && other.h > 0
            && x < other.right() && other.x < right()
            && y < other.bottom() && other.y < bottom();
    }
};

struct ManagerLayout
{
    static constexpr int marginX = 10;
    static constexpr int marginY = 8;
    static constexpr int titleHeight = 18;
    static constexpr int buttonHeight = 24;
    static constexpr int gap = 4;
    static constexpr int buttonGap = 2;
    static constexpr int filterButtonCount = 8;
    static constexpr int historyButtonCount = 3;
    static constexpr int leftColumnPercent = 53;

    ManagerRect filtersTitle;
    ManagerRect filterList;
    ManagerRect historyTitle;
    ManagerRect historyView;
    std::array<ManagerRect, filterButtonCount> filterButtons {};
    std::array<ManagerRect, historyButtonCount> historyButtons {};

    static ManagerLayout forSize (int width, int height) noexcept
    {
        ManagerLayout layout;

        const int innerX = marginX;
        const int innerY = marginY;
        const int innerW = std::max (0, width - 2 * marginX);
        const int innerH = std::max (0, height - 2 * marginY);
        const int leftW = (innerW * leftColumnPercent) / 100;
        const int rightW = std::max (0, innerW - leftW);
        const int leftContentW = std::max (0, leftW - gap);
        const int contentH = std::max (0, innerH - titleHeight - buttonHeight - gap);
        const int buttonsY = innerY + innerH - buttonHeight;

        layout.filtersTitle = { innerX, innerY, leftContentW, titleHeight };
        layout.filterList   = { innerX, innerY + titleHeight, leftContentW, contentH };
        layout.historyTitle = { innerX + leftW, innerY, rightW, titleHeight };
        layout.historyView  = { innerX + leftW, innerY + titleHeight, rightW, contentH };

        const int filterButtonW = std::max (0,
            (leftContentW - (filterButtonCount - 1) * buttonGap) / filterButtonCount);

        for (int i = 0; i < filterButtonCount; ++i)
            layout.filterButtons[(size_t) i] = { innerX + i * (filterButtonW + buttonGap),
                                                 buttonsY, filterButtonW, buttonHeight };

        const int historyButtonW = std::max (0,
            (rightW - (historyButtonCount - 1) * gap) / historyButtonCount);

        for (int i = 0; i < historyButtonCount; ++i)
            layout.historyButtons[(size_t) i] = { innerX + leftW + i * (historyButtonW + gap),
                                                  buttonsY, historyButtonW, buttonHeight };

        return layout;
    }
};

} // namespace defbui
