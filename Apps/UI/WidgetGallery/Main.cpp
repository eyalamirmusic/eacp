#include <eacp/Core/App/Args.h>
#include <eacp/Core/Platform/Platform.h>
#include <eacp/UI/UI.h>

#include <Gallery/Demo.h>
#include <Gallery/HostStatsBar.h>
#include <Gallery/LabelledControl.h>

#include <cmath>
#include <string>

// The stock widgets, in one window, doing the things that are hard to see from
// a header.
//
// The window is a TabbedComponent filling it, so the tabs are not a page of the
// demo but the demo's own frame: the page that is not showing is hidden, and a
// hidden subtree is stepped over by the recording walk, so the list of ten
// thousand rows on the second page costs nothing at all while the first is up.
//
// "Controls" is about gestures. Every callback of every control on it writes a
// line into the log beside them, so what a host recording automation would see
// is on screen: a knob drag is exactly one dragStart, a run of values and
// exactly one dragEnd, and a double-click reset -- every control here has a
// default value to reset to -- is all three at once rather than a bare value
// arriving with no gesture around it. The second combo box is hard against the
// bottom edge on purpose. A component tree may be a plugin editor inside
// somebody else's window, so its list has nowhere to spill: it opens upward,
// and being longer than the page is tall, it scrolls.
//
// "List" is about the other kind of cost. The left-hand list is ten thousand
// rows and one component, because a row is something a model paints rather
// than something the tree holds; the right-hand one is the same widget with
// columns, which is what makes it a table. The footer reports the same figures
// ComponentTree does, and the one to read is the component count -- it is a
// three-digit number with ten thousand rows on screen.

namespace WidgetGalleryDemo
{
using namespace eacp;

namespace
{
constexpr auto padding = 12.f;
constexpr auto editorKeysGap = 4.f;
constexpr auto editorKeysLineHeight = 20.f;
constexpr auto editorCaptionWidth = 70.f;
constexpr auto generatedRowCount = 10000;

std::string percentText(float value)
{
    return Strings::format("{}%", std::lround(value * 100.f));
}

std::string hertzText(float hertz)
{
    return Strings::format("{:.2f} Hz", hertz);
}

std::string midiNoteName(int note)
{
    constexpr const char* names[] = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

    return Strings::format("{}{}", names[note % 12], note / 12 - 1);
}

float midiNoteHertz(int note)
{
    return 440.f * std::pow(2.f, (float) (note - 69) / 12.f);
}

std::string generatedRowText(int row)
{
    return Strings::format(
        "Row {}   voice {}   {}", row + 1, row % 64 + 1, midiNoteName(row % 128));
}

UI::Rect centredStrip(const UI::Rect& area, float height)
{
    return {area.x, area.y + (area.h - height) * 0.5f, area.w, height};
}

UI::Rect centredColumn(const UI::Rect& area, float width)
{
    return {area.x + (area.w - width) * 0.5f, area.y, width, area.h};
}

// Selection and banding, which every model here draws the same way so the two
// lists look like one widget rather than two.
void paintRowBackground(UI::Graphics& g,
                        int row,
                        const UI::Rect& bounds,
                        bool selected)
{
    const auto& theme = UI::defaultTheme();

    if (selected)
    {
        g.setColour(theme.get(UI::ThemeKeys::accentDim));
        g.fillRect(bounds);
    }
    else if (row % 2 == 1)
    {
        g.setColour(theme.get(UI::ThemeKeys::panel));
        g.fillRect(bounds);
    }
}

// The log every control on the first page writes to: a ListBox over a vector of
// strings, newest last and scrolled to.
struct EventLog final
    : UI::Component
    , UI::ListBoxModel
{
    EventLog()
    {
        title.setThemeColour(UI::ThemeKeys::dimText);

        list.setModel(this);
        list.setRowHeight(18.f);

        addChildren({title, list});
    }

    void add(const std::string& widget, const std::string& event)
    {
        lines.add(Strings::format("{}   {}   {}", lines.size() + 1, widget, event));

        list.updateContent();
        list.scrollToRow(lines.size() - 1);
    }

    int getNumRows() override { return lines.size(); }

    void paintRow(UI::Graphics& g,
                  int row,
                  const UI::Rect& rowBounds,
                  bool selected) override
    {
        paintRowBackground(g, row, rowBounds, selected);

        g.setColour(getHostTheme().get(UI::ThemeKeys::dimText));
        g.drawText(lines[row], rowBounds.inset(8.f, 0.f));
    }

    // The list fills itself with the background colour, so an empty one is
    // invisible without a frame drawn over it.
    void paintOverChildren(UI::Graphics& g) override
    {
        g.setColour(getHostTheme().get(UI::ThemeKeys::outline));
        g.drawRect(list.getBounds());
    }

    void resized() override
    {
        auto area = getLocalBounds();

        title.setBounds(area.removeFromTop(20.f));
        list.setBounds(area);
    }

    UI::Label title {"Event log — every callback, in order"};
    UI::ListBox list;
    Vector<std::string> lines;
};

// Every gesture on a knob or a fader, as a line in the log under its name.
template <typename Control>
void logGestures(EventLog& log, Gallery::LabelledControl<Control>& labelled)
{
    const auto& name = labelled.name;

    labelled.onDragStart = [&log, &name] { log.add(name, "dragStart"); };
    labelled.onDragEnd = [&log, &name] { log.add(name, "dragEnd"); };

    labelled.onValueChange = [&log, &name](float value)
    { log.add(name, "value " + percentText(value)); };
}

// The line, word and undo keys the name field takes on this platform.
std::string getEditorMoveKeysText()
{
    if constexpr (Platform::isApple())
        return "Cmd/Option + Left, Right, Delete: by line, by word";

    return "Ctrl + Left, Right, Backspace: by word";
}

std::string getEditorUndoKeysText()
{
    if constexpr (Platform::isApple())
        return "Cmd+Z, Shift+Cmd+Z: undo, redo until Return";

    return "Ctrl+Z, Ctrl+Y: undo, redo until Return";
}

std::string makeNotes()
{
    auto result = std::string {
        "Several lines, wrapped at the width of the box: type, drag past an edge, "
        "turn the wheel, or press Page Up and Page Down.\n"};

    for (auto line = 1; line <= 20; ++line)
        result += Strings::format("\nNote {}", line);

    return result;
}

struct ControlsPage final : UI::Component
{
    ControlsPage()
    {
        presetCaption.setThemeColour(UI::ThemeKeys::dimText);
        editorCaption.setThemeColour(UI::ThemeKeys::dimText);
        editorMoveKeys.setThemeColour(UI::ThemeKeys::dimText);
        editorUndoKeys.setThemeColour(UI::ThemeKeys::dimText);
        programCaption.setThemeColour(UI::ThemeKeys::dimText);

        logGestures(log, gain);
        logGestures(log, tone);
        logGestures(log, mix);
        logGestures(log, level);
        logGestures(log, leftFader);
        logGestures(log, rightFader);

        preset.addItems({"Init", "Warm", "Bright", "Hollow", "Bell"});
        preset.setSelectedIndex(0);
        preset.onChange = [this](int index)
        { log.add("preset", "change " + preset.getItemText(index)); };

        for (auto index = 0; index < 40; ++index)
            program.addItem(Strings::format("Program {}", index + 1));

        program.setSelectedIndex(0);
        program.onChange = [this](int index)
        { log.add("program", "change " + program.getItemText(index)); };

        trigger.onClick = [this] { log.add("trigger", "click"); };

        latch.setToggleable(true);
        latch.onClick = [this]
        { log.add("latch", latch.getToggleState() ? "click on" : "click off"); };

        bypass.onChange = [this](bool on)
        { log.add("bypass", on ? "change on" : "change off"); };

        link.onChange = [this](bool on)
        { log.add("link", on ? "change on" : "change off"); };

        editor.setPlaceholder("patch name");
        editor.onReturnKey = [this](const std::string& text)
        { log.add("name", "return \"" + text + "\""); };
        editor.onTextChange = [this](const std::string& text)
        { log.add("name", "text \"" + text + "\""); };

        notesCaption.setThemeColour(UI::ThemeKeys::dimText);
        notes.setMultiLine(true);
        notes.setPadding({4.f, 8.f, 4.f, 8.f});
        notes.setText(makeNotes());

        level.shapeControl = [](const UI::Rect& area)
        { return centredStrip(area, 22.f); };

        leftFader.shapeControl = [](const UI::Rect& area)
        { return centredColumn(area, 24.f); };

        rightFader.shapeControl = [](const UI::Rect& area)
        { return centredColumn(area, 24.f); };

        addChildren({log, presetCaption, preset, gain, tone, mix});
        addChildren({level, leftFader, rightFader, trigger, latch, bypass, link});
        addChildren({editorCaption,
                     editor,
                     editorMoveKeys,
                     editorUndoKeys,
                     notesCaption,
                     notes,
                     programCaption,
                     program});
    }

    void resized() override
    {
        auto area = getLocalBounds().inset(padding);

        log.setBounds(area.removeFromRight(340.f));
        area.removeFromRight(padding);

        auto top = area.removeFromTop(26.f);
        presetCaption.setBounds(top.removeFromLeft(70.f));
        preset.setBounds(top.removeFromLeft(190.f));

        area.removeFromTop(padding);

        auto knobs = area.removeFromTop(112.f);
        gain.setBounds(knobs.removeFromLeft(110.f));
        tone.setBounds(knobs.removeFromLeft(110.f));
        mix.setBounds(knobs.removeFromLeft(110.f));

        area.removeFromTop(8.f);

        auto faders = area.removeFromTop(132.f);
        level.setBounds(centredStrip(faders.removeFromLeft(220.f), 70.f));
        faders.removeFromLeft(16.f);
        leftFader.setBounds(faders.removeFromLeft(70.f));
        rightFader.setBounds(faders.removeFromLeft(70.f));

        area.removeFromTop(12.f);

        auto buttons = area.removeFromTop(30.f);
        trigger.setBounds(buttons.removeFromLeft(100.f));
        buttons.removeFromLeft(8.f);
        latch.setBounds(buttons.removeFromLeft(100.f));
        buttons.removeFromLeft(20.f);
        bypass.setBounds(buttons.removeFromLeft(100.f));
        buttons.removeFromLeft(8.f);
        link.setBounds(buttons.removeFromLeft(150.f));

        area.removeFromTop(12.f);

        auto field = area.removeFromTop(28.f);
        editorCaption.setBounds(field.removeFromLeft(editorCaptionWidth));
        editor.setBounds(field.removeFromLeft(260.f));

        area.removeFromTop(editorKeysGap);
        for (auto* keys: {&editorMoveKeys, &editorUndoKeys})
        {
            auto line = area.removeFromTop(editorKeysLineHeight);
            line.removeFromLeft(editorCaptionWidth);
            keys->setBounds(line);
        }

        // Hard against the bottom edge, which is the whole point of it: there
        // is no room under the box, so the list opens over it instead.
        auto bottom = area.removeFromBottom(26.f);
        program.setBounds(bottom.removeFromLeft(190.f));
        bottom.removeFromLeft(10.f);
        programCaption.setBounds(bottom);

        area.removeFromTop(padding);
        area.removeFromBottom(padding);
        notesCaption.setBounds(area.removeFromLeft(editorCaptionWidth));
        notes.setBounds(area);
    }

    EventLog log;

    UI::Label presetCaption {"Preset"};
    UI::ComboBox preset {"choose"};

    Gallery::LabelledControl<UI::Knob> gain {"gain", 0.7f};
    Gallery::LabelledControl<UI::Knob> tone {"tone", 0.5f};
    Gallery::LabelledControl<UI::Knob> mix {"mix", 0.35f};

    Gallery::LabelledControl<UI::Slider> level {"level", 0.6f};
    Gallery::LabelledControl<UI::Slider> leftFader {
        "left", 0.8f, UI::Slider::Orientation::Vertical};
    Gallery::LabelledControl<UI::Slider> rightFader {
        "right", 0.8f, UI::Slider::Orientation::Vertical};

    UI::Button trigger {"Trigger"};
    UI::Button latch {"Latch"};
    UI::Checkbox bypass {"Bypass"};
    UI::Checkbox link {"Link channels"};

    UI::Label editorCaption {"Name"};
    UI::TextEditor editor;
    UI::Label editorMoveKeys {getEditorMoveKeysText()};
    UI::Label editorUndoKeys {getEditorUndoKeysText()};

    UI::Label notesCaption {"Notes"};
    UI::TextEditor notes;

    UI::Label programCaption {"40 items at the bottom edge: opens upward, scrolls"};
    UI::ComboBox program {"choose"};
};

// Ten thousand rows that are not stored anywhere: the model is asked for the
// text of the rows on screen and for nothing else.
struct GeneratedRows final : UI::ListBoxModel
{
    int getNumRows() override { return generatedRowCount; }

    void paintRow(UI::Graphics& g,
                  int row,
                  const UI::Rect& bounds,
                  bool selected) override
    {
        const auto& theme = UI::defaultTheme();

        paintRowBackground(g, row, bounds, selected);

        g.setColour(
            theme.get(selected ? UI::ThemeKeys::text : UI::ThemeKeys::dimText));
        g.drawText(generatedRowText(row), bounds.inset(8.f, 0.f));
    }

    void selectedRowChanged(int row) override { onSelect(row); }

    std::function<void(int)> onSelect = [](int) {};
};

// The same widget with columns, which is the difference between a list and a
// table: the header appears and the model is asked for cells.
struct NoteTable final : UI::ListBoxModel
{
    int getNumRows() override { return 128; }

    void paintRow(UI::Graphics& g,
                  int row,
                  const UI::Rect& bounds,
                  bool selected) override
    {
        paintRowBackground(g, row, bounds, selected);
    }

    void paintCell(UI::Graphics& g,
                   int row,
                   int column,
                   const UI::Rect& bounds,
                   bool selected) override
    {
        const auto& theme = UI::defaultTheme();

        g.setColour(
            theme.get(selected ? UI::ThemeKeys::text : UI::ThemeKeys::dimText));
        g.drawText(cellText(row, column), bounds.inset(6.f, 0.f));
    }

    std::string cellText(int note, int column) const
    {
        if (column == 0)
            return midiNoteName(note);

        if (column == 1)
            return hertzText(midiNoteHertz(note));

        return Strings::toString(note);
    }

    void selectedRowChanged(int row) override { onSelect(row); }

    std::function<void(int)> onSelect = [](int) {};
};

// The footer's line; the count to read here is the first one.
std::string describeFrame(const UI::ComponentHost& host)
{
    return Strings::format("{} components   {} batch breaks   {} painted   {} rows",
                           host.getLastComponentCount(),
                           host.getLastClipChangeCount(),
                           host.getLastPaintedComponentCount(),
                           generatedRowCount);
}

struct ListPage final : UI::Component
{
    ListPage()
    {
        for (auto* label:
             {&rowsCaption, &notesCaption, &rowsSelection, &notesSelection})
            label->setThemeColour(UI::ThemeKeys::dimText);

        rows.onSelect = [this](int row)
        { rowsSelection.setText(Strings::format("selected row {}", row)); };

        notes.onSelect = [this](int row)
        {
            notesSelection.setText("selected " + midiNoteName(row) + " at "
                                   + hertzText(midiNoteHertz(row)));
        };

        rowsList.setRowHeight(20.f);
        rowsList.setModel(&rows);
        rowsList.setSelectedRow(0, true);

        notesList.setRowHeight(20.f);
        notesList.setColumns({{"Note", 80.f}, {"Frequency", 130.f}, {"MIDI", 60.f}});
        notesList.setModel(&notes);
        notesList.setSelectedRow(69, true);
        notesList.scrollToRow(69);

        stats.describe = describeFrame;

        addChildren({rowsCaption, rowsList, rowsSelection});
        addChildren({notesCaption, notesList, notesSelection, stats});
    }

    void resized() override
    {
        auto area = getLocalBounds().inset(padding);

        stats.setBounds(area.removeFromBottom(20.f));
        area.removeFromBottom(6.f);

        auto left = area.removeFromLeft(area.w * 0.5f - 6.f);
        area.removeFromLeft(padding);

        rowsCaption.setBounds(left.removeFromTop(20.f));
        rowsSelection.setBounds(left.removeFromBottom(20.f));
        rowsList.setBounds(left);

        notesCaption.setBounds(area.removeFromTop(20.f));
        notesSelection.setBounds(area.removeFromBottom(20.f));
        notesList.setBounds(area);
    }

    UI::Label rowsCaption {"Ten thousand rows, one component"};
    UI::Label notesCaption {"The same widget with columns and a header"};
    UI::Label rowsSelection;
    UI::Label notesSelection;

    GeneratedRows rows;
    NoteTable notes;

    UI::ListBox rowsList;
    UI::ListBox notesList;

    Gallery::HostStatsBar stats;
};

struct DemoRoot final : UI::Component
{
    explicit DemoRoot(int startupTab)
    {
        tabs.addTab("Controls", controls);
        tabs.addTab("List", lists);
        tabs.setCurrentTabIndex(startupTab);

        addAndMakeVisible(tabs);
    }

    void resized() override { tabs.setBounds(getLocalBounds()); }

    ControlsPage controls;
    ListPage lists;
    UI::TabbedComponent tabs;
};

Graphics::WindowOptions makeOptions()
{
    return {.title = "eacp UI — widget gallery",
            .width = 1120,
            .height = 620,
            .minWidth = 720,
            .minHeight = 520};
}

} // namespace
} // namespace WidgetGalleryDemo

EACP_DEMO(WidgetGallery)
{
    Apps::setCommandLineArgs(argc, argv);

    // Which page the window opens on, so a picture of the second one costs no
    // click. The pages are a fixed pair: 0 is Controls, 1 is List.
    auto startupTab = 0;

    auto cli = Args::Parser {"WidgetGallery", "The stock widgets, in one window."};
    cli.positional(startupTab, "tab", "the page to open on: 0 Controls, 1 List")
        .atLeast(0)
        .atMost(1);

    if (auto code = cli.exitCodeFor(cli.parse()))
        return *code;

    return Graphics::runWindowedApp<UI::HostFor<DemoRoot>>(
        makeOptions(), UI::HostOptions {.fontPointSize = 13.f}, startupTab);
}
