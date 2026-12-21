#include "PluginEditor.h"

#include <algorithm>
#include <cmath>

#include "ManagerLayout.h"
#include "dsp/FeedbackHistory.h"
#include "dsp/FilterListFile.h"

using namespace defbui;

namespace
{
    // Exact magnitude of one RBJ peaking notch at an arbitrary frequency. The
    // display sums the filters in dB, which is exact for cascaded biquads.
    float notchResponseDb (const defb::NotchInfo& notch, double sampleRate, double freq)
    {
        if (notch.q <= 0.0f || notch.freq <= 0.0f || std::abs (notch.gainDb) < 0.01f)
            return 0.0f;

        const auto c = defb::makePeaking (sampleRate, (double) notch.freq,
                                          (double) notch.q, (double) notch.gainDb);
        const double w  = 2.0 * defb::Fft::kPi * freq / sampleRate;
        const double cw = std::cos (w);
        const double sw = std::sin (w);
        const double c2 = cw * cw - sw * sw;
        const double s2 = 2.0 * sw * cw;

        const double nr = c.b0 + c.b1 * cw + c.b2 * c2;
        const double ni = -(c.b1 * sw + c.b2 * s2);
        const double dr = 1.0 + c.a1 * cw + c.a2 * c2;
        const double di = -(c.a1 * sw + c.a2 * s2);
        const double mag2 = (nr * nr + ni * ni) / std::max (1.0e-12, dr * dr + di * di);

        return (float) (10.0 * std::log10 (std::max (mag2, 1.0e-12)));
    }
}

//==============================================================================
// Filter manager and feedback history, shown in the spectrum area. The list is
// a view: every action goes through the same engine commands as the spectrum,
// so the audio thread never sees a direct edit.
class ManagerPanel final : public juce::Component,
                           private juce::ListBoxModel
{
public:
    explicit ManagerPanel (DeFeedbackAudioProcessor& p) : processor (p)
    {
        addAndMakeVisible (filtersTitle);
        addAndMakeVisible (historyTitle);

        filtersTitle.setText ("FILTER MANAGER   #   FREQ   DEPTH   Q   TYPE   LOCK", juce::dontSendNotification);
        filtersTitle.setFont (font (9.0f, true));
        filtersTitle.setColour (juce::Label::textColourId, text);
        historyTitle.setText ("FEEDBACK HISTORY", juce::dontSendNotification);
        historyTitle.setFont (font (10.0f, true));
        historyTitle.setColour (juce::Label::textColourId, text);

        filterList.setModel (this);
        filterList.setMultipleSelectionEnabled (true);
        filterList.setRowHeight (19);
        filterList.setColour (juce::ListBox::backgroundColourId, panelHi);
        filterList.setColour (juce::ListBox::outlineColourId, stroke);
        filterList.setOutlineThickness (1);
        addAndMakeVisible (filterList);

        historyView.setMultiLine (true, true);
        historyView.setReadOnly (true);
        historyView.setScrollbarsShown (true);
        historyView.setCaretVisible (false);
        historyView.setFont (font (9.5f));
        historyView.setColour (juce::TextEditor::backgroundColourId, panelHi);
        historyView.setColour (juce::TextEditor::textColourId, text.withAlpha (0.88f));
        historyView.setColour (juce::TextEditor::outlineColourId, stroke);
        addAndMakeVisible (historyView);

        auto setup = [this] (juce::TextButton& b, const juce::String& tip)
        {
            b.setTooltip (tip);
            addAndMakeVisible (b);
        };

        setup (duplicateButton, "Copy the selected filters with a small frequency offset.");
        setup (lockButton, "Freeze or release the selected filters.");
        setup (deleteButton, "Remove the selected filters with a short fade.");
        setup (sortButton, "Sort the list by frequency.");
        setup (undoButton, "Undo the last filter edit.");
        setup (redoButton, "Redo the last undone filter edit.");
        setup (exportFiltersButton, "Save the fixed filters as a room profile (CSV).");
        setup (importFiltersButton, "Load a room profile from CSV and make its filters fixed.");
        setup (csvButton, "Export the feedback history as CSV.");
        setup (jsonButton, "Export the feedback history as JSON.");
        setup (clearHistoryButton, "Clear the feedback history.");

        duplicateButton.onClick = [this] { duplicateSelected(); };
        lockButton.onClick      = [this] { lockSelected(); };
        deleteButton.onClick    = [this] { deleteSelected(); };
        sortButton.onClick      = [this] { sortDescending = ! sortDescending; refresh(); };
        undoButton.onClick      = [this] { undoLast(); };
        redoButton.onClick      = [this] { redoLast(); };
        exportFiltersButton.onClick = [this] { exportFilters(); };
        importFiltersButton.onClick = [this] { importFilters(); };
        csvButton.onClick  = [this] { exportHistory (false); };
        jsonButton.onClick = [this] { exportHistory (true); };
        clearHistoryButton.onClick = [this] { processor.getEngine().clearHistory(); };

        setOpaque (false);
    }

    ~ManagerPanel() override
    {
        filterList.setModel (nullptr);
    }

    void refresh()
    {
        if (! isVisible())
            return;

        std::vector<defb::NotchInfo> next (defb::Engine::kMaxNotches);
        const int count = processor.getEngine().getNotchInfo (next.data(), (int) next.size());
        next.resize ((size_t) count);

        if (sortDescending)
            std::sort (next.begin(), next.end(), [] (const auto& a, const auto& b)
                       { return a.freq > b.freq; });
        else
            std::sort (next.begin(), next.end(), [] (const auto& a, const auto& b)
                       { return a.freq < b.freq; });

        bool changed = next.size() != rows.size();

        if (! changed)
            for (size_t i = 0; i < next.size(); ++i)
                changed = changed || next[i].id != rows[i].id
                                  || std::abs (next[i].freq - rows[i].freq) > 0.05f
                                  || std::abs (next[i].targetDb - rows[i].targetDb) > 0.05f
                                  || std::abs (next[i].q - rows[i].q) > 0.01f
                                  || next[i].pinned != rows[i].pinned
                                  || next[i].manual != rows[i].manual;

        if (changed)
        {
            const auto keep = selectedIds();
            rows = std::move (next);
            filterList.updateContent();

            for (uint32_t id : keep)
                for (int i = 0; i < (int) rows.size(); ++i)
                    if (rows[(size_t) i].id == id)
                        filterList.selectRow (i, true, false);
        }

        const uint32_t revision = processor.getEngine().getHistoryRevision();

        if (revision != lastHistoryRevision)
        {
            lastHistoryRevision = revision;
            rebuildHistoryText();
        }

        updateButtons();
    }

    void paint (juce::Graphics& g) override
    {
        auto area = getLocalBounds().toFloat();
        g.setColour (panel);
        g.fillRoundedRectangle (area, 10.0f);
        g.setColour (stroke.withAlpha (0.85f));
        g.drawRoundedRectangle (area.reduced (0.5f), 10.0f, 1.0f);
    }

    void resized() override
    {
        const auto layout = defbui::ManagerLayout::forSize (getWidth(), getHeight());

        auto place = [] (juce::Component& c, const defbui::ManagerRect& r)
        {
            c.setBounds (r.x, r.y, r.w, r.h);
        };

        place (filtersTitle, layout.filtersTitle);
        place (filterList, layout.filterList);
        place (historyTitle, layout.historyTitle);
        place (historyView, layout.historyView);

        juce::TextButton* filterButtons[] = { &duplicateButton, &lockButton, &deleteButton, &sortButton,
                                              &undoButton, &redoButton, &exportFiltersButton, &importFiltersButton };

        for (int i = 0; i < defbui::ManagerLayout::filterButtonCount; ++i)
            place (*filterButtons[i], layout.filterButtons[(size_t) i]);

        juce::TextButton* historyButtons[] = { &csvButton, &jsonButton, &clearHistoryButton };

        for (int i = 0; i < defbui::ManagerLayout::historyButtonCount; ++i)
            place (*historyButtons[i], layout.historyButtons[(size_t) i]);
    }

private:
    int getNumRows() override { return (int) rows.size(); }

    void paintListBoxItem (int rowNumber, juce::Graphics& g, int width, int height,
                           bool rowIsSelected) override
    {
        if (rowNumber < 0 || rowNumber >= (int) rows.size())
            return;

        const auto& n = rows[(size_t) rowNumber];

        g.fillAll (rowIsSelected ? accent.withAlpha (0.20f)
                                 : (rowNumber % 2 ? panelHi.brighter (0.015f) : panelHi));
        g.setFont (font (9.0f));
        g.setColour (rowIsSelected ? text : muted.brighter (0.25f));

        const float depth = std::abs (n.targetDb) > 0.01f ? std::abs (n.targetDb) : std::abs (n.gainDb);
        const int   c0 = 6;
        const int   c1 = width * 20 / 100;
        const int   c2 = width * 42 / 100;
        const int   c3 = width * 56 / 100;
        const int   c4 = width * 70 / 100;
        const int   c5 = width * 84 / 100;

        g.drawText ("#" + juce::String (n.id), c0, 0, c1 - c0, height, juce::Justification::centredLeft, false);
        g.drawText (juce::String (n.freq, n.freq >= 1000.0f ? 1 : 0) + " Hz",
                    c1, 0, c2 - c1, height, juce::Justification::centredLeft, false);
        g.drawText (juce::String (-depth, 1) + " dB", c2, 0, c3 - c2, height,
                    juce::Justification::centredLeft, false);
        g.drawText ("Q" + juce::String (n.q, 0), c3, 0, c4 - c3, height,
                    juce::Justification::centredLeft, false);
        g.drawText (n.manual ? "MAN" : "AUTO", c4, 0, c5 - c4, height,
                    juce::Justification::centredLeft, false);
        g.drawText (n.pinned ? "LOCK" : "FREE", c5, 0, width - c5 - 4, height,
                    juce::Justification::centredLeft, false);
    }

    void selectedRowsChanged (int) override { updateButtons(); }

    std::vector<uint32_t> selectedIds() const
    {
        std::vector<uint32_t> ids;
        const auto selected = filterList.getSelectedRows();

        for (int i = 0; i < selected.size(); ++i)
        {
            const int row = selected[i];
            if (row >= 0 && row < (int) rows.size())
                ids.push_back (rows[(size_t) row].id);
        }

        return ids;
    }

    void updateButtons()
    {
        const int selected = filterList.getSelectedRows().size();
        const bool hasSelection = selected > 0;

        duplicateButton.setEnabled (hasSelection);
        lockButton.setEnabled (hasSelection);
        deleteButton.setEnabled (hasSelection);
        undoButton.setEnabled (! undoStack.empty());
        redoButton.setEnabled (! redoStack.empty());
        exportFiltersButton.setEnabled (! rows.empty());
    }

    void duplicateSelected()
    {
        const auto ids = selectedIds();
        if (ids.empty())
            return;

        pushUndo();

        for (uint32_t id : ids)
            for (const auto& n : rows)
                if (n.id == id)
                {
                    const float depth = std::abs (n.targetDb) > 0.01f ? std::abs (n.targetDb)
                                                                     : std::abs (n.gainDb);
                    processor.getEngine().addManualNotch (std::clamp (n.freq * 1.03f, 20.0f, 20000.0f),
                                                          n.q, std::max (3.0f, depth));
                }
    }

    void lockSelected()
    {
        const auto ids = selectedIds();
        if (ids.empty())
            return;

        bool allPinned = true;
        for (const auto& n : rows)
            if (std::find (ids.begin(), ids.end(), n.id) != ids.end())
                allPinned = allPinned && n.pinned;

        pushUndo();

        for (uint32_t id : ids)
            processor.getEngine().setNotchPinned (id, ! allPinned);
    }

    void deleteSelected()
    {
        const auto ids = selectedIds();
        if (ids.empty())
            return;

        pushUndo();

        for (uint32_t id : ids)
            processor.getEngine().removeNotch (id);
    }

    // Undo/Redo manages the fixed filter set. Dynamic notches are transient
    // detector state; restoring an unpinned notch without its track would leave
    // a filter that can never release. getSavedNotches returns exactly the
    // filters that belong to the session.
    std::vector<defb::SavedNotch> captureFilters() const
    {
        defb::SavedNotch saved[defb::Engine::kMaxNotches] {};
        const int count = processor.getEngine().getSavedNotches (saved, defb::Engine::kMaxNotches);
        return { saved, saved + count };
    }

    void pushUndo()
    {
        undoStack.push_back (captureFilters());
        if (undoStack.size() > 20)
            undoStack.erase (undoStack.begin());
        redoStack.clear();
        updateButtons();
    }

    void undoLast()
    {
        if (undoStack.empty())
            return;

        redoStack.push_back (captureFilters());
        const auto state = undoStack.back();
        undoStack.pop_back();
        processor.getEngine().restoreNotches (state.data(), (int) state.size());
        updateButtons();
    }

    void redoLast()
    {
        if (redoStack.empty())
            return;

        undoStack.push_back (captureFilters());
        const auto state = redoStack.back();
        redoStack.pop_back();
        processor.getEngine().restoreNotches (state.data(), (int) state.size());
        updateButtons();
    }

    void rebuildHistoryText()
    {
        defb::HistoryEvent events[defb::Engine::kMaxHistory] {};
        const int count = processor.getEngine().getHistory (events, defb::Engine::kMaxHistory);
        juce::String text;

        for (int i = 0; i < count; ++i)
        {
            const auto& e = events[i];
            text << juce::String (e.timeSeconds, 2).paddedLeft (' ', 7) << " s  "
                 << juce::String (defb::historyEventName (e.type)).paddedRight (' ', 11)
                 << (e.freqHz > 0.0f ? juce::String (e.freqHz, 1).paddedLeft (' ', 7) : juce::String ("      -").paddedLeft (' ', 7))
                 << " Hz  ";

            if (e.depthDb > 0.0f)
                text << juce::String (-e.depthDb, 1).paddedLeft (' ', 6) << " dB";
            else
                text << "        ";

            if (e.q > 0.0f)
                text << "  Q" << juce::String (e.q, 1);

            text << "\n";
        }

        if (text.isEmpty())
            text = "No events yet.\nFeedback detections, releases and manual edits appear here.";

        historyView.setText (text, false);
        historyView.moveCaretToEnd();
    }

    void exportHistory (bool json)
    {
        defb::HistoryEvent events[defb::Engine::kMaxHistory] {};
        const int count = processor.getEngine().getHistory (events, defb::Engine::kMaxHistory);

        if (count == 0)
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon,
                                                    "Feedback History", "The history is empty.");
            return;
        }

        const auto file = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                              .getChildFile (json ? "De-Feedback-History.json"
                                                  : "De-Feedback-History.csv");

        auto chooser = std::make_shared<juce::FileChooser> ("Export feedback history", file,
                                                           json ? "*.json" : "*.csv");
        juce::Component::SafePointer<ManagerPanel> safe (this);

        chooser->launchAsync (juce::FileBrowserComponent::saveMode
                                | juce::FileBrowserComponent::canSelectFiles
                                | juce::FileBrowserComponent::warnAboutOverwriting,
                              [safe, chooser, json, count, events] (const juce::FileChooser& fc)
                              {
                                  if (safe == nullptr)
                                      return;

                                  const auto target = fc.getResult();
                                  if (target == juce::File())
                                      return;

                                  const auto text = json ? defb::historyToJson (events, count)
                                                         : defb::historyToCsv (events, count);

                                  if (! target.replaceWithText (juce::String (text)))
                                      juce::AlertWindow::showMessageBoxAsync (
                                          juce::MessageBoxIconType::WarningIcon, "Export failed",
                                          "Could not write " + target.getFullPathName());
                              });
    }

    void exportFilters()
    {
        // A room profile is the fixed (ring-out) set, not the transient detector
        // state. Dynamic notches are re-learned in the room and would pollute a
        // profile that is loaded in another venue.
        defb::SavedNotch filters[defb::Engine::kMaxNotches] {};
        const int count = processor.getEngine().getSavedNotches (filters, defb::Engine::kMaxNotches);

        if (count == 0)
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon,
                                                    "Filter Manager",
                                                    "There are no fixed filters. Lock a filter first, then save the room profile.");
            return;
        }

        const auto file = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                              .getChildFile ("De-Feedback-Filters.csv");

        auto chooser = std::make_shared<juce::FileChooser> ("Export filter list", file, "*.csv");
        juce::Component::SafePointer<ManagerPanel> safe (this);

        chooser->launchAsync (juce::FileBrowserComponent::saveMode
                                | juce::FileBrowserComponent::canSelectFiles
                                | juce::FileBrowserComponent::warnAboutOverwriting,
                              [safe, chooser, count, filters] (const juce::FileChooser& fc)
                              {
                                  if (safe == nullptr)
                                      return;

                                  const auto target = fc.getResult();
                                  if (target == juce::File())
                                      return;

                                  if (! target.replaceWithText (juce::String (defb::filtersToCsv (filters, count))))
                                      juce::AlertWindow::showMessageBoxAsync (
                                          juce::MessageBoxIconType::WarningIcon, "Export failed",
                                          "Could not write " + target.getFullPathName());
                              });
    }

    void importFilters()
    {
        auto chooser = std::make_shared<juce::FileChooser> (
            "Import filter list", juce::File::getSpecialLocation (juce::File::userDocumentsDirectory),
            "*.csv");
        juce::Component::SafePointer<ManagerPanel> safe (this);

        chooser->launchAsync (juce::FileBrowserComponent::openMode
                                | juce::FileBrowserComponent::canSelectFiles,
                              [safe, chooser] (const juce::FileChooser& fc)
                              {
                                  if (safe == nullptr)
                                      return;

                                  const auto source = fc.getResult();
                                  if (source == juce::File())
                                      return;

                                  defb::SavedNotch filters[defb::Engine::kMaxNotches] {};
                                  const int count = defb::filtersFromCsv (source.loadFileAsString().toStdString(),
                                                                         filters, defb::Engine::kMaxNotches);

                                  if (count <= 0)
                                  {
                                      juce::AlertWindow::showMessageBoxAsync (
                                          juce::MessageBoxIconType::WarningIcon, "Import failed",
                                          "No valid filters found in " + source.getFileName());
                                      return;
                                  }

                                  // A filter list is a room/ring-out profile: every
                                  // imported filter is fixed and survives a reload.
                                  for (int i = 0; i < count; ++i)
                                      filters[i].pinned = true;

                                  safe->pushUndo();
                                  safe->processor.getEngine().restoreNotches (filters, count);
                              });
    }

    DeFeedbackAudioProcessor& processor;
    juce::Label filtersTitle;
    juce::Label historyTitle;
    juce::ListBox filterList;
    juce::TextEditor historyView;
    juce::TextButton duplicateButton { "DUP" };
    juce::TextButton lockButton { "LOCK" };
    juce::TextButton deleteButton { "DEL" };
    juce::TextButton sortButton { "SORT" };
    juce::TextButton undoButton { "UNDO" };
    juce::TextButton redoButton { "REDO" };
    juce::TextButton exportFiltersButton { "EXP" };
    juce::TextButton importFiltersButton { "IMP" };
    juce::TextButton csvButton { "CSV" };
    juce::TextButton jsonButton { "JSON" };
    juce::TextButton clearHistoryButton { "CLEAR" };

    std::vector<defb::NotchInfo> rows;
    std::vector<std::vector<defb::SavedNotch>> undoStack, redoStack;
    uint32_t lastHistoryRevision = 0;
    bool sortDescending = false;
};

//==============================================================================
DeFeedbackLookAndFeel::DeFeedbackLookAndFeel()
{
    setColourScheme ({ bg, panel, bg, stroke, text, panel, bg, accent, text });

    setColour (juce::TextButton::buttonColourId,   panel);
    setColour (juce::TextButton::buttonOnColourId, accent);
    setColour (juce::TextButton::textColourOffId,  muted);
    setColour (juce::TextButton::textColourOnId,   bg);
    setColour (juce::ToggleButton::textColourId,   muted);
    setColour (juce::ToggleButton::tickColourId,   accent);
}

void DeFeedbackLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height,
                                              float sliderPos, float startAngle, float endAngle,
                                              juce::Slider& slider)
{
    auto bounds = juce::Rectangle<float> ((float) x, (float) y, (float) width, (float) height).reduced (3.0f);
    const auto centre = bounds.getCentre();
    const float radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const float lineW  = juce::jmax (2.0f, radius * 0.085f);
    const float angle  = startAngle + sliderPos * (endAngle - startAngle);

    // recessed body
    g.setColour (panel);
    g.fillEllipse (juce::Rectangle<float> (radius * 1.72f, radius * 1.72f).withCentre (centre));
    g.setColour (stroke.withAlpha (0.7f));
    g.drawEllipse (juce::Rectangle<float> (radius * 1.72f, radius * 1.72f).withCentre (centre), 1.0f);

    // track
    juce::Path track;
    track.addCentredArc (centre.x, centre.y, radius - lineW, radius - lineW,
                         0.0f, startAngle, endAngle, true);
    g.setColour (stroke);
    g.strokePath (track, juce::PathStrokeType (lineW, juce::PathStrokeType::curved,
                                               juce::PathStrokeType::rounded));

    // value arc
    if (sliderPos > 0.001f)
    {
        juce::Path arc;
        arc.addCentredArc (centre.x, centre.y, radius - lineW, radius - lineW,
                           0.0f, startAngle, angle, true);
        g.setColour (accent.withAlpha (slider.isEnabled() ? 0.95f : 0.35f));
        g.strokePath (arc, juce::PathStrokeType (lineW, juce::PathStrokeType::curved,
                                                 juce::PathStrokeType::rounded));
    }

    // pointer
    juce::Path pointer;
    pointer.startNewSubPath (0.0f, -(radius * 0.30f));
    pointer.lineTo (0.0f, -(radius - lineW * 2.0f));
    g.setColour (text);
    g.strokePath (pointer, juce::PathStrokeType (juce::jmax (1.6f, lineW * 0.55f),
                                                 juce::PathStrokeType::curved,
                                                 juce::PathStrokeType::rounded),
                  juce::AffineTransform::rotation (angle).translated (centre));

    // value
    g.setFont (font (juce::jmax (9.0f, radius * 0.30f), false));
    g.setColour (text.withAlpha (0.9f));
    g.drawText (slider.getTextFromValue (slider.getValue()),
                bounds.withTrimmedTop (radius * 0.55f).translated (0.0f, -radius * 0.12f),
                juce::Justification::centred, false);
}

void DeFeedbackLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& button,
                                                  const juce::Colour&, bool highlighted, bool down)
{
    auto bounds = button.getLocalBounds().toFloat().reduced (0.5f);
    const bool on = button.getToggleState();

    auto fill = on ? accent : panel.brighter (0.05f);
    if (down)          fill = fill.brighter (0.10f);
    else if (highlighted) fill = fill.brighter (0.05f);

    g.setColour (fill);
    g.fillRoundedRectangle (bounds, 5.0f);
    g.setColour (on ? accent.brighter (0.25f) : stroke);
    g.drawRoundedRectangle (bounds, 5.0f, 1.0f);
}

void DeFeedbackLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& button,
                                            bool, bool)
{
    g.setFont (font (10.0f, true));
    g.setColour (button.getToggleState() ? bg : muted.brighter (0.45f));
    g.drawText (button.getButtonText(), button.getLocalBounds(),
                juce::Justification::centred, false);
}

//==============================================================================
SpectrumDisplay::SpectrumDisplay (DeFeedbackAudioProcessor& p) : processor (p)
{
    smoothed.fill (-96.0f);
    floorCurve.fill (-96.0f);
    setInterceptsMouseClicks (true, true);
    setMouseCursor (juce::MouseCursor::CrosshairCursor);
    setTooltip ("Double-click: add a filter at this frequency. Drag a filter: move it / change depth. "
                "Mouse wheel: change Q. Right-click: remove. LOCK keeps the current set with the session.");
    syncNotches();
}

float SpectrumDisplay::xForFreq (float freq, juce::Rectangle<float> area)
{
    const float t = std::log (juce::jlimit (20.0f, 20000.0f, freq) / 20.0f) / std::log (1000.0f);
    return area.getX() + juce::jlimit (0.0f, 1.0f, t) * area.getWidth();
}

float SpectrumDisplay::yForDb (float db, juce::Rectangle<float> area)
{
    const float t = juce::jlimit (0.0f, 1.0f, (db + 84.0f) / 84.0f);
    return area.getBottom() - t * area.getHeight();
}

juce::Rectangle<float> SpectrumDisplay::plotArea() const
{
    return getLocalBounds().toFloat().reduced (16.0f, 14.0f).withTrimmedBottom (16.0f);
}

float SpectrumDisplay::freqForX (float x, juce::Rectangle<float> area) const
{
    const float t = juce::jlimit (0.0f, 1.0f, (x - area.getX()) / std::max (1.0f, area.getWidth()));
    return 20.0f * std::pow (1000.0f, t);
}

int SpectrumDisplay::findNotchAt (juce::Point<float> position) const
{
    const auto plot = plotArea();

    if (! plot.contains (position))
        return -1;

    int   best         = -1;
    float bestDistance = 12.0f;

    for (int i = 0; i < numNotches; ++i)
    {
        const float distance = std::abs (xForFreq (notches[i].freq, plot) - position.x);

        if (distance < bestDistance)
        {
            bestDistance = distance;
            best         = i;
        }
    }

    return best;
}

void SpectrumDisplay::syncNotches()
{
    numNotches = processor.getEngine().getNotchInfo (notches, defb::Engine::kMaxNotches);

    auto exists = [this] (uint32_t id)
    {
        for (int i = 0; i < numNotches; ++i)
            if (notches[i].id == id)
                return true;

        return false;
    };

    if (selectedId != 0 && ! exists (selectedId))
        selectedId = 0;

    if (dragId != 0 && ! exists (dragId))
        dragId = 0;
}

void SpectrumDisplay::refresh()
{
    if (! processor.getEngine().isAnalyzing())
    {
        for (auto& value : smoothed)
            value += (-100.0f - value) * 0.08f;

        for (auto& value : floorCurve)
            value += (-100.0f - value) * 0.08f;

        syncNotches();
        repaint();
        return;
    }

    std::array<float, defb::Engine::kDisplayBins> raw {};
    std::array<float, defb::Engine::kDisplayBins> floor {};
    const int n = processor.getEngine().getDisplaySpectrum (raw.data(), (int) raw.size(), floor.data());

    if (n > 0)
    {
        for (int i = 0; i < n; ++i)
        {
            const float target = std::isfinite (raw[(size_t) i])
                                   ? juce::jlimit (-100.0f, 6.0f, raw[(size_t) i])
                                   : -100.0f;
            const float floorTarget = std::isfinite (floor[(size_t) i])
                                        ? juce::jlimit (-100.0f, 6.0f, floor[(size_t) i])
                                        : -100.0f;

            float& value = smoothed[(size_t) i];
            float& floorValue = floorCurve[(size_t) i];

            if (! primed)
            {
                value = target;
                floorValue = floorTarget;
            }
            else
            {
                value += (target - value) * (target > value ? 0.55f : 0.16f);
                floorValue += (floorTarget - floorValue) * (floorTarget > floorValue ? 0.50f : 0.12f);
            }
        }

        primed = true;
    }

    syncNotches();
    repaint();
}

void SpectrumDisplay::mouseMove (const juce::MouseEvent& event)
{
    setMouseCursor (findNotchAt (event.position) >= 0
                      ? juce::MouseCursor::PointingHandCursor
                      : juce::MouseCursor::CrosshairCursor);
}

void SpectrumDisplay::mouseDown (const juce::MouseEvent& event)
{
    const int index = findNotchAt (event.position);

    if (event.mods.isPopupMenu())
    {
        if (index >= 0)
        {
            processor.getEngine().removeNotch (notches[index].id);
            selectedId = 0;
            dragId     = 0;
            syncNotches();
            repaint();
        }

        return;
    }

    if (index >= 0)
    {
        selectedId     = notches[index].id;
        dragId         = selectedId;
        dragStartDepth = std::clamp (-notches[index].gainDb, 0.1f, 36.0f);
        dragStartY     = event.position.y;
    }
    else
    {
        selectedId = 0;
    }

    repaint();
}

void SpectrumDisplay::mouseDrag (const juce::MouseEvent& event)
{
    if (dragId == 0)
        return;

    int index = -1;
    for (int i = 0; i < numNotches; ++i)
        if (notches[i].id == dragId)
            index = i;

    if (index < 0)
        return;

    const auto plot = plotArea();
    const float freq = juce::jlimit (20.0f, 20000.0f, freqForX (event.position.x, plot));
    const float depth = juce::jlimit (3.0f, 36.0f,
                                      dragStartDepth + (dragStartY - event.position.y)
                                                         / std::max (1.0f, plot.getHeight()) * 48.0f);

    processor.getEngine().updateNotch (dragId, freq, notches[index].q, depth);

    // draw the new position immediately; the engine snapshot follows within a block
    notches[index].freq    = freq;
    notches[index].gainDb  = -depth;
    notches[index].pinned  = true;
    notches[index].manual  = true;
    repaint();
}

void SpectrumDisplay::mouseUp (const juce::MouseEvent&)
{
    dragId = 0;
    syncNotches();
    repaint();
}

void SpectrumDisplay::mouseDoubleClick (const juce::MouseEvent& event)
{
    if (event.mods.isPopupMenu() || findNotchAt (event.position) >= 0)
        return;

    const auto plot = plotArea();

    if (! plot.contains (event.position))
        return;

    const auto& apvts = processor.getApvts();
    const float width = apvts.getRawParameterValue ("width")->load();
    const float depth = apvts.getRawParameterValue ("depth")->load();

    processor.getEngine().addManualNotch (freqForX (event.position.x, plot), width, depth);
    syncNotches();
    repaint();
}

void SpectrumDisplay::mouseWheelMove (const juce::MouseEvent& event,
                                      const juce::MouseWheelDetails& wheel)
{
    const int index = findNotchAt (event.position);

    if (index < 0)
        return;

    const float factor = wheel.deltaY >= 0.0f ? 1.25f : 1.0f / 1.25f;
    const float q      = juce::jlimit (2.0f, 80.0f, notches[index].q * factor);
    const float depth  = juce::jlimit (3.0f, 36.0f, -notches[index].gainDb);

    processor.getEngine().updateNotch (notches[index].id, notches[index].freq, q, depth);
    notches[index].q = q;
    notches[index].pinned = true;
    notches[index].manual = true;
    repaint();
}

void SpectrumDisplay::paint (juce::Graphics& g)
{
    auto area = getLocalBounds().toFloat();

    g.setColour (panel);
    g.fillRoundedRectangle (area, 10.0f);
    g.setColour (stroke.withAlpha (0.85f));
    g.drawRoundedRectangle (area.reduced (0.5f), 10.0f, 1.0f);

    auto inner = area.reduced (16.0f, 14.0f);
    auto plot  = inner.withTrimmedBottom (16.0f);

    // grid
    const float freqs[] = { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f };
    g.setFont (font (8.5f));

    for (float f : freqs)
    {
        const float x = xForFreq (f, plot);
        g.setColour (stroke.withAlpha (0.45f));
        g.drawVerticalLine ((int) x, plot.getY(), plot.getBottom());

        const juce::String label = f >= 1000.0f ? juce::String (f / 1000.0f, 0) + "k"
                                                : juce::String ((int) f);
        g.setColour (muted.withAlpha (0.75f));
        g.drawText (label, juce::Rectangle<float> (x - 18.0f, plot.getBottom() + 2.0f, 36.0f, 14.0f),
                    juce::Justification::centred, false);
    }

    for (int db = -12; db >= -72; db -= 12)
    {
        const float y = yForDb ((float) db, plot);
        g.setColour (stroke.withAlpha (0.35f));
        g.drawHorizontalLine ((int) y, plot.getX(), plot.getRight());
        g.setColour (muted.withAlpha (0.6f));
        g.drawText (juce::String (db), juce::Rectangle<float> (plot.getX(), y - 7.0f, 26.0f, 14.0f),
                    juce::Justification::centredLeft, false);
    }

    const int steps = juce::jmax (2, (int) plot.getWidth());

    // local spectral floor: the level a peak has to stand out of
    juce::Path floorPath;
    bool floorStarted = false;

    for (int i = 0; i <= steps; ++i)
    {
        const float t = (float) i / (float) steps;
        const float freq = 20.0f * std::pow (1000.0f, t);
        const float bin = freq * (float) defb::Engine::kFftSize
                            / juce::jmax (8000.0f, processor.getEngine().getDisplaySampleRate());
        const int index = juce::jlimit (0, (int) floorCurve.size() - 1, (int) std::lround (bin));
        const float x = plot.getX() + t * plot.getWidth();
        const float y = yForDb (floorCurve[(size_t) index], plot);

        if (! floorStarted)
        {
            floorPath.startNewSubPath (x, y);
            floorStarted = true;
        }
        else
        {
            floorPath.lineTo (x, y);
        }
    }

    if (floorStarted)
    {
        g.setColour (muted.withAlpha (0.38f));
        g.strokePath (floorPath, juce::PathStrokeType (1.0f));
    }

    // spectrum
    juce::Path curve;
    bool started = false;

    for (int i = 0; i <= steps; ++i)
    {
        const float t = (float) i / (float) steps;
        const float freq = 20.0f * std::pow (1000.0f, t);
        const float bin = freq * (float) defb::Engine::kFftSize
                            / juce::jmax (8000.0f, processor.getEngine().getDisplaySampleRate());
        const int index = juce::jlimit (0, (int) smoothed.size() - 1, (int) std::lround (bin));

        const float x = plot.getX() + t * plot.getWidth();
        const float y = yForDb (smoothed[(size_t) index], plot);

        if (! started)
        {
            curve.startNewSubPath (x, y);
            started = true;
        }
        else
        {
            curve.lineTo (x, y);
        }
    }

    if (started)
    {
        auto filled = curve;
        filled.lineTo (plot.getRight(), plot.getBottom());
        filled.lineTo (plot.getX(), plot.getBottom());
        filled.closeSubPath();

        g.setGradientFill (juce::ColourGradient (accent.withAlpha (0.30f), plot.getX(), plot.getY(),
                                                 accent.withAlpha (0.015f), plot.getX(), plot.getBottom(),
                                                 false));
        g.fillPath (filled);

        g.setColour (accent.withAlpha (0.85f));
        g.strokePath (curve, juce::PathStrokeType (1.3f));
    }

    // sum of all notch filters: what the plugin actually does to the signal
    if (numNotches > 0)
    {
        const double sampleRate = juce::jmax (8000.0f, processor.getEngine().getDisplaySampleRate());
        const int eqSteps = juce::jmax (2, (int) (plot.getWidth() * 0.5f));
        juce::Path eq;
        bool eqStarted = false;

        for (int i = 0; i <= eqSteps; ++i)
        {
            const float t = (float) i / (float) eqSteps;
            const float freq = 20.0f * std::pow (1000.0f, t);
            float sumDb = 0.0f;

            for (int n = 0; n < numNotches; ++n)
                sumDb += notchResponseDb (notches[n], sampleRate, (double) freq);

            const float x = plot.getX() + t * plot.getWidth();
            const float y = yForDb (juce::jlimit (-48.0f, 6.0f, sumDb), plot);

            if (! eqStarted)
            {
                eq.startNewSubPath (x, y);
                eqStarted = true;
            }
            else
            {
                eq.lineTo (x, y);
            }
        }

        if (eqStarted)
        {
            auto filled = eq;
            filled.lineTo (plot.getRight(), plot.getY());
            filled.lineTo (plot.getX(), plot.getY());
            filled.closeSubPath();

            g.setColour (warn.withAlpha (0.06f));
            g.fillPath (filled);

            g.setColour (warn.withAlpha (0.72f));
            g.strokePath (eq, juce::PathStrokeType (1.2f));
        }
    }

    // active notches
    g.setFont (font (8.5f, true));

    juce::Rectangle<float> usedLabels[defb::Engine::kMaxNotches];
    int usedLabelCount = 0;

    for (int i = 0; i < numNotches; ++i)
    {
        const auto& notch = notches[i];
        const float x = xForFreq (notch.freq, plot);

        if (x < plot.getX() - 4.0f || x > plot.getRight() + 4.0f)
            continue;

        const bool selected = notch.id == selectedId;
        const float y = yForDb (juce::jlimit (-48.0f, 0.0f, notch.gainDb), plot);

        if (selected)
        {
            g.setColour (text.withAlpha (0.07f));
            g.fillRoundedRectangle (juce::Rectangle<float> (x - 10.0f, plot.getY(), 20.0f, plot.getHeight()), 3.0f);
        }

        g.setColour ((selected ? text : warn).withAlpha (selected ? 0.95f : 0.65f));
        g.drawVerticalLine ((int) x, plot.getY(), y);

        const float handle = selected ? 9.0f : 6.0f;
        g.fillEllipse (juce::Rectangle<float> (handle, handle).withCentre ({ x, y }));

        if (notch.pinned)
        {
            g.setColour (accent.withAlpha (0.9f));
            g.fillRect (x - 1.5f, plot.getY() + 1.0f, 3.0f, 5.0f);
        }

        juce::String label = notch.freq >= 1000.0f
                               ? juce::String (notch.freq / 1000.0f, notch.freq >= 10000.0f ? 1 : 2) + "k"
                               : juce::String ((int) std::lround (notch.freq));

        if (selected)
            label << "  " << juce::String (notch.gainDb, 1) << " dB  Q"
                  << juce::String (notch.q, 0);

        const float labelWidth = selected ? 122.0f : 52.0f;
        const float centreX = juce::jlimit (plot.getX() + labelWidth * 0.5f,
                                            plot.getRight() - labelWidth * 0.5f, x);
        const auto labelArea = juce::Rectangle<float> (centreX - labelWidth * 0.5f,
                                                      plot.getY() + 6.0f, labelWidth, 12.0f);

        bool collides = false;
        for (int k = 0; k < usedLabelCount; ++k)
            collides = collides || labelArea.intersects (usedLabels[k]);

        if (selected || ! collides)
        {
            g.setColour (selected ? text : muted.withAlpha (0.92f));
            g.drawText (label, labelArea, juce::Justification::centred, false);

            if (usedLabelCount < defb::Engine::kMaxNotches)
                usedLabels[usedLabelCount++] = labelArea;
        }
    }

    // state caption
    const int mode = (int) std::lround (processor.getApvts().getRawParameterValue ("mode")->load());

    if (mode == 0)
    {
        g.setFont (font (11.0f, true));
        g.setColour (muted.withAlpha (0.65f));
        g.drawText ("BYPASSED", plot, juce::Justification::centred, false);
    }
    else if (numNotches == 0)
    {
        g.setFont (font (10.0f, true));
        g.setColour (muted.withAlpha (0.55f));
        g.drawText (juce::String::fromUTF8 ("LISTENING  ·  DOUBLE-CLICK ADDS A FILTER"), plot,
                    juce::Justification::centred, false);
    }
}

//==============================================================================
DeFeedbackAudioProcessorEditor::DeFeedbackAudioProcessorEditor (DeFeedbackAudioProcessor& p)
    : AudioProcessorEditor (&p), processor (p), spectrum (p)
{
    setLookAndFeel (&lookAndFeel);

    addKnob ("sensitivity", "SENSITIVITY", [] (double v) { return juce::String (v, 1); });
    addKnob ("maxNotches",  "NOTCHES",     [] (double v) { return juce::String ((int) std::lround (v)); });
    addKnob ("depth",       "DEPTH",       [] (double v) { return juce::String ((int) std::lround (v)); });
    addKnob ("width",       "WIDTH",       [] (double v) { return juce::String ((int) std::lround (v)); });
    addKnob ("attack",      "ATTACK",      [] (double v) { return v < 999.0 ? juce::String ((int) std::lround (v))
                                                                           : juce::String (v / 1000.0, 1) + "s"; });
    addKnob ("release",     "RELEASE",     [] (double v) { return v < 999.0 ? juce::String ((int) std::lround (v))
                                                                           : juce::String (v / 1000.0, 1) + "s"; });
    addKnob ("noiseReduction", "DENOISE",  [] (double v) { return v < 0.05 ? juce::String ("OFF")
                                                                             : juce::String ((int) std::lround (v)); });
    knobs.back()->slider.setTooltip ("Network B noise reduction: 0 dB = bypass (no latency). Active in Hunt and Dynamic: one STFT frame (2047 samples = 42.65 ms at 48 kHz) of latency.");
    addKnob ("lowFreq",     "LOW",         [] (double v) { return juce::String ((int) std::lround (v)); });
    addKnob ("highFreq",    "HIGH",        [] (double v) { return v >= 1000.0 ? juce::String (v / 1000.0, 1) + "k"
                                                                             : juce::String ((int) std::lround (v)); });

    addAndMakeVisible (spectrum);

    const juce::StringArray names { "OFF", "HUNT", "DYNAMIC", "ANALYZE", "MANUAL" };

    const juce::StringArray modeTips {
        "Bypass: no analysis, bit-exact output.",
        "Hunt: detect and hold filters. The stage / soundcheck mode.",
        "Dynamic: release a filter when its feedback has stopped. Studio mode.",
        "Analyze: detect and display only. The audio is not changed.",
        "Manual: only the filters you place yourself. No detection."
    };

    for (int i = 0; i < 5; ++i)
    {
        modeButtons[i].setButtonText (names[i]);
        modeButtons[i].setTooltip (modeTips[i]);
        modeButtons[i].setClickingTogglesState (false);
        modeButtons[i].onClick = [this, i]
        {
            auto* param = processor.getApvts().getParameter ("mode");
            param->setValueNotifyingHost (param->convertTo0to1 ((float) i));
            updateModeButtons();
            spectrum.repaint();
        };
        addAndMakeVisible (modeButtons[i]);
    }

    const juce::StringArray noiseNames { "SPEECH", "VOCALS", "MUSIC" };

    const juce::StringArray noiseTips {
        "Noise mode Speech: full reduction, strongest voice protection (presence >= 0.85 leaves a band untouched).",
        "Noise mode Vocals: gentler reduction (80 %), keeps breath and sustain; presence >= 0.50 protects a band.",
        "Noise mode Music: most conservative (50 %), only clearly noise-only bands (presence < 0.25) are attenuated."
    };

    for (int i = 0; i < 3; ++i)
    {
        noiseModeButtons[i].setButtonText (noiseNames[i]);
        noiseModeButtons[i].setTooltip (noiseTips[i]);
        noiseModeButtons[i].setClickingTogglesState (false);
        noiseModeButtons[i].onClick = [this, i]
        {
            auto* param = processor.getApvts().getParameter ("noiseMode");
            param->setValueNotifyingHost (param->convertTo0to1 ((float) i));
            updateNoiseModeButtons();
        };
        addAndMakeVisible (noiseModeButtons[i]);
    }

    guardButton.setClickingTogglesState (true);
    guardButton.setTooltip ("Reject musical tones with the harmonic and growth checks.");
    addAndMakeVisible (guardButton);
    guardAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
        processor.getApvts(), "musicGuard", guardButton);

    aiButton.setClickingTogglesState (true);
    aiButton.setTooltip ("Use the ResonanceAI band mask as additional evidence.");
    addAndMakeVisible (aiButton);
    aiAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
        processor.getApvts(), "aiAssist", aiButton);

    autoQButton.setClickingTogglesState (true);
    autoQButton.setTooltip ("Derive the notch width from the measured peak. WIDTH is the upper bound.");
    addAndMakeVisible (autoQButton);
    autoQAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
        processor.getApvts(), "autoQ", autoQButton);

    lockButton.setClickingTogglesState (true);
    lockButton.setTooltip ("Freeze the current filters with the session. New feedback is still suppressed dynamically.");
    lockButton.onClick = [this]
    {
        processor.setNotchesLocked (lockButton.getToggleState());
        spectrum.repaint();
    };
    addAndMakeVisible (lockButton);

    clearButton.setTooltip ("Release every filter with a short fade.");
    clearButton.onClick = [this] { processor.clearNotches(); spectrum.repaint(); };
    addAndMakeVisible (clearButton);

    statusLabel.setFont (font (10.0f));
    statusLabel.setColour (juce::Label::textColourId, muted);
    statusLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (statusLabel);

    manager = std::make_unique<ManagerPanel> (p);
    addChildComponent (*manager);

    managerButton.setClickingTogglesState (true);
    managerButton.setTooltip ("Open the filter manager and the feedback history.");
    managerButton.onClick = [this] { setManagerVisible (managerButton.getToggleState()); };
    addAndMakeVisible (managerButton);

    setResizable (true, true);
    setResizeLimits (672, 464, 1680, 1160);
    if (auto* constrainer = getConstrainer())
        constrainer->setFixedAspectRatio (840.0 / 580.0);

    setSize (840, 580);
    updateLockButton();
    startTimerHz (30);
}

DeFeedbackAudioProcessorEditor::~DeFeedbackAudioProcessorEditor()
{
    stopTimer();
    manager.reset();
    setLookAndFeel (nullptr);
}

void DeFeedbackAudioProcessorEditor::addKnob (const juce::String& paramID, const juce::String& name,
                                              std::function<juce::String (double)> format)
{
    auto knob = std::make_unique<Knob>();

    knob->slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    knob->slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    knob->slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.2f,
                                      juce::MathConstants<float>::pi * 2.8f, true);
    knob->label.setText (name, juce::dontSendNotification);
    knob->label.setFont (font (9.0f, true));
    knob->label.setJustificationType (juce::Justification::centred);
    knob->label.setColour (juce::Label::textColourId, muted);

    addAndMakeVisible (knob->slider);
    addAndMakeVisible (knob->label);

    knob->attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        processor.getApvts(), paramID, knob->slider);

    // SliderAttachment (JUCE 8) replaces textFromValueFunction with the raw
    // parameter text, which shows float artefacts such as "24.0000038" for
    // skewed ranges. Install the compact display format after the attachment.
    knob->slider.textFromValueFunction = std::move (format);

    knobs.push_back (std::move (knob));
}

void DeFeedbackAudioProcessorEditor::paint (juce::Graphics& g)
{
    const float w = (float) getWidth();
    const float h = (float) getHeight();
    const float u = w / 840.0f;

    g.setGradientFill (juce::ColourGradient (bg.brighter (0.035f), 0.0f, 0.0f,
                                             bg.darker (0.25f), 0.0f, h, false));
    g.fillAll();

    // header
    g.setFont (font (23.0f * u, true));
    g.setColour (text);
    g.drawText ("DE", juce::Rectangle<float> (24.0f * u, 16.0f * u, 60.0f * u, 30.0f * u),
                juce::Justification::centredLeft, false);

    g.setColour (accent);
    g.drawText ("FEEDBACK",
                juce::Rectangle<float> (80.0f * u, 16.0f * u, 220.0f * u, 30.0f * u),
                juce::Justification::centredLeft, false);

    g.setFont (font (8.5f * u, true));
    g.setColour (muted);
    g.drawText (juce::String::fromUTF8 ("ADAPTIVE FEEDBACK SUPPRESSOR  ·  RESONANCE AI  ·  NOISE AI"),
                juce::Rectangle<float> (24.0f * u, 46.0f * u, 420.0f * u, 14.0f * u),
                juce::Justification::centredLeft, false);

    g.setColour (accent.withAlpha (0.85f));
    g.fillRect (juce::Rectangle<float> (24.0f * u, 66.0f * u, 46.0f * u, 2.0f * u));

    g.setColour (stroke.withAlpha (0.65f));
    g.drawHorizontalLine ((int) (74.0f * u), 24.0f * u, w - 24.0f * u);

    // footer rule
    g.setColour (stroke.withAlpha (0.5f));
    g.drawHorizontalLine ((int) (h - 104.0f * u), 24.0f * u, w - 24.0f * u);
}

void DeFeedbackAudioProcessorEditor::resized()
{
    const float w = (float) getWidth();
    const float h = (float) getHeight();
    const float u = w / 840.0f;

    const auto spectrumBounds = juce::Rectangle<float> (24.0f * u, 84.0f * u,
                                                        w - 48.0f * u, 264.0f * u).toNearestInt();
    spectrum.setBounds (spectrumBounds);
    manager->setBounds (spectrumBounds);

    // main knob row (feedback controls + DENOISE)
    const float top   = 362.0f * u;
    const float size  = 76.0f * u;
    const float cell  = (w - 48.0f * u) / 7.0f;

    for (int i = 0; i < 7; ++i)
    {
        const float cx = 24.0f * u + cell * ((float) i + 0.5f);
        knobs[(size_t) i]->slider.setBounds (
            juce::Rectangle<float> (cx - size * 0.5f, top, size, size).toNearestInt());
        knobs[(size_t) i]->label.setBounds (
            juce::Rectangle<float> (cx - cell * 0.5f, top + size + 2.0f * u, cell, 14.0f * u).toNearestInt());
    }

    // small range knobs
    const float bottomTop = h - 88.0f * u;
    const float small = 50.0f * u;

    for (int i = 7; i < 9; ++i)
    {
        const float cx = 24.0f * u + small * 0.5f + (float) (i - 7) * (small + 26.0f * u);
        knobs[(size_t) i]->slider.setBounds (
            juce::Rectangle<float> (cx - small * 0.5f, bottomTop, small, small).toNearestInt());
        knobs[(size_t) i]->label.setBounds (
            juce::Rectangle<float> (cx - 26.0f * u, bottomTop + small + 2.0f * u, 52.0f * u, 12.0f * u).toNearestInt());
    }

    guardButton.setBounds (juce::Rectangle<float> (168.0f * u, bottomTop + 12.0f * u,
                                                   120.0f * u, 26.0f * u).toNearestInt());

    aiButton.setBounds (juce::Rectangle<float> (296.0f * u, bottomTop + 12.0f * u,
                                                 44.0f * u, 26.0f * u).toNearestInt());

    autoQButton.setBounds (juce::Rectangle<float> (348.0f * u, bottomTop + 12.0f * u,
                                                    72.0f * u, 26.0f * u).toNearestInt());

    const float clearW = 64.0f * u;
    const float lockW  = 64.0f * u;
    const float gap    = 6.0f * u;
    const float clearX = w - 24.0f * u - clearW;
    const float lockX  = clearX - gap - lockW;

    lockButton.setBounds (juce::Rectangle<float> (lockX, bottomTop + 12.0f * u,
                                                  lockW, 26.0f * u).toNearestInt());

    clearButton.setBounds (juce::Rectangle<float> (clearX, bottomTop + 12.0f * u,
                                                   clearW, 26.0f * u).toNearestInt());

    // noise mode buttons (lower row, between AUTO Q and LOCK)
    {
        const float noiseX    = 430.0f * u;
        const float noiseEndX = lockX - 12.0f * u;
        const float noiseGap  = 4.0f * u;
        const float noiseW    = (noiseEndX - noiseX - 2.0f * noiseGap) / 3.0f;

        for (int i = 0; i < 3; ++i)
            noiseModeButtons[i].setBounds (juce::Rectangle<float> (noiseX + (float) i * (noiseW + noiseGap),
                                                                   bottomTop + 12.0f * u,
                                                                   noiseW, 26.0f * u).toNearestInt());
    }

    // status line above the footer rule
    statusLabel.setBounds (juce::Rectangle<float> (24.0f * u, top + size + 18.0f * u,
                                                   w - 48.0f * u, 16.0f * u).toNearestInt());

    // mode buttons (header, right)
    const float bw = 58.0f * u;
    const float bh = 27.0f * u;
    const float modeGap = 4.0f * u;
    const float startX = w - 24.0f * u - (bw * 5.0f + modeGap * 4.0f);

    for (int i = 0; i < 5; ++i)
        modeButtons[i].setBounds (juce::Rectangle<float> (startX + (float) i * (bw + modeGap),
                                                          26.0f * u, bw, bh).toNearestInt());

    managerButton.setBounds (juce::Rectangle<float> (startX - 78.0f * u, 26.0f * u,
                                                      72.0f * u, bh).toNearestInt());
}

void DeFeedbackAudioProcessorEditor::timerCallback()
{
    updateModeButtons();
    updateNoiseModeButtons();
    updateStatus();
    updateLockButton();
    if (spectrum.isVisible())
        spectrum.refresh();

    if (manager != nullptr && manager->isVisible())
        manager->refresh();
}

void DeFeedbackAudioProcessorEditor::setManagerVisible (bool visible)
{
    if (managerButton.getToggleState() != visible)
        managerButton.setToggleState (visible, juce::dontSendNotification);

    spectrum.setVisible (! visible);

    if (manager != nullptr)
    {
        manager->setVisible (visible);

        if (visible)
            manager->refresh();
    }
}


void DeFeedbackAudioProcessorEditor::updateLockButton()
{
    defb::NotchInfo info[defb::Engine::kMaxNotches] {};
    const int count = processor.getEngine().getNotchInfo (info, defb::Engine::kMaxNotches);
    int pinned = 0;

    for (int i = 0; i < count; ++i)
        if (info[i].pinned)
            ++pinned;

    const bool allFixed = count > 0 && pinned == count;
    const bool enabled  = count > 0;
    const juce::String text = allFixed ? "LOCKED" : "LOCK";

    if (lockButton.isEnabled() != enabled)
        lockButton.setEnabled (enabled);

    if (lockButton.getButtonText() != text)
        lockButton.setButtonText (text);

    if (lockButton.getToggleState() != allFixed)
        lockButton.setToggleState (allFixed, juce::dontSendNotification);
}

void DeFeedbackAudioProcessorEditor::updateModeButtons()
{
    const int mode = (int) std::lround (processor.getApvts().getRawParameterValue ("mode")->load());

    for (int i = 0; i < 5; ++i)
        modeButtons[i].setToggleState (i == mode, juce::dontSendNotification);
}

void DeFeedbackAudioProcessorEditor::updateNoiseModeButtons()
{
    const int noiseMode = (int) std::lround (processor.getApvts().getRawParameterValue ("noiseMode")->load());

    for (int i = 0; i < 3; ++i)
        noiseModeButtons[i].setToggleState (i == noiseMode, juce::dontSendNotification);
}

void DeFeedbackAudioProcessorEditor::updateStatus()
{
    const int mode = (int) std::lround (processor.getApvts().getRawParameterValue ("mode")->load());

    juce::String text;

    if (mode == 0)
    {
        text = "BYPASSED  ·  NO PROCESSING";
    }
    else
    {
        defb::NotchInfo info[defb::Engine::kMaxNotches] {};
        const int count = processor.getEngine().getNotchInfo (info, defb::Engine::kMaxNotches);

        int pinned = 0;
        for (int i = 0; i < count; ++i)
            if (info[i].pinned)
                ++pinned;

        if (count == 0)
        {
            text = mode == 2 ? "LISTENING  ·  DYNAMIC  ·  DBL-CLICK ADDS"
                             : "LISTENING  ·  DBL-CLICK ADDS A FILTER";
        }
        else
        {
            text << count << (count == 1 ? " NOTCH  ·  " : " NOTCHES  ·  ");

            for (int i = 0; i < count && i < 4; ++i)
            {
                if (i > 0)
                    text << "  ";

                text << (info[i].freq >= 1000.0 ? juce::String (info[i].freq / 1000.0f, 2) + "k"
                                                : juce::String ((int) std::lround (info[i].freq)));
            }

            text << " Hz";

            if (pinned > 0)
                text << "  ·  " << pinned << " FIXED";
        }
    }

    const bool aiEnabled = processor.getApvts().getRawParameterValue ("aiAssist")->load() > 0.5f;

    if (aiEnabled)
    {
        const auto ai = processor.getAiRuntimeInfo();

        text << "  ·  " << (ai.modelKind == defb::ai::kModelCoreMl ? "CORE ML"
                             : ai.modelKind == defb::ai::kModelNeural ? "NEURAL"
                                                                      : "BUILTIN");

        if (ai.maskFresh)
            text << " " << (int) std::lround (ai.confidence * 100.0f) << "%";
    }
    else
    {
        text << "  ·  AI OFF";
    }

    // Network B status: shows the reduction, the mode and the effective
    // latency while the stage actually runs (STANDBY in Analyze/Manual/Off).
    const float noiseReduction = processor.getApvts().getRawParameterValue ("noiseReduction")->load();

    if (noiseReduction > 0.05f)
    {
        const int noiseMode = (int) std::lround (processor.getApvts().getRawParameterValue ("noiseMode")->load());
        const char* noiseModeName = noiseMode == 1 ? "VOCALS" : noiseMode == 2 ? "MUSIC" : "SPEECH";

        text << "  ·  DENOISE " << (int) std::lround (noiseReduction) << " dB " << noiseModeName;

        if (processor.getEngine().isNoiseStageActive())
        {
            text << "  +" << juce::String (processor.getEngine().getNoiseLatencyMs(), 1) << " ms";

            // Live readout: how much the stage attenuates right now and
            // whether the neural mask (NN) or the classical fallback (DSP) is
            // in charge (integrated from the parallel editor change on main).
            const float applied = processor.getEngine().getNoiseReductionDb();

            if (applied > 0.05f)
                text << "  ·  -" << juce::String (applied, 1) << " dB "
                     << (processor.getEngine().isNoiseUsingAiMask() ? "NN" : "DSP");
        }
        else
        {
            text << "  STANDBY";
        }
    }

    statusLabel.setText (text, juce::dontSendNotification);
}
