#include "Common.h"

#include <NanoTest/NanoTest.h>
#include <eacp/Core/App/Clipboard.h>
#include <eacp/Core/Utils/Strings.h>

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <utility>

// What an editor does to its own string, which is the half that has nothing to
// do with drawing.
//
// Caret arithmetic is where a text field is actually wrong: a caret left inside
// a UTF-8 sequence splits a character the next time the string is cut at it, and
// a selection that forgets which end it grew from deletes the wrong side. Both
// are invisible until someone types an accent, so they are pinned here rather
// than tried by hand.
//
// The editor is put in a host so it can hold focus and measure text; nothing is
// rendered.

using namespace nano;
using namespace eacp;
using namespace eacp::UI;

namespace
{
KeyEvent typed(const std::string& characters)
{
    return keyOf(0, characters);
}

KeyEvent shifted(std::uint16_t code)
{
    auto event = keyOf(code);
    event.modifiers.shift = true;

    return event;
}

KeyEvent withModifiers(KeyEvent event, ModifierKeys modifiers)
{
    event.modifiers = modifiers;
    return event;
}

// What moves by word: Option on Apple, Control everywhere else.
ModifierKeys byWord()
{
    if constexpr (Platform::isApple())
        return {.alt = true};

    return {.control = true};
}

ModifierKeys byWordExtendingTheSelection()
{
    auto modifiers = byWord();
    modifiers.shift = true;
    return modifiers;
}

struct TextEditorHarness
{
    TextEditorHarness(std::string startingText = {})
        : editor(std::move(startingText))
    {
        host.setBounds({0.f, 0.f, 300.f, 40.f});
        host.setRootComponent(root);

        root.setBounds({0.f, 0.f, 300.f, 40.f});
        root.addAndMakeVisible(editor);
        editor.setBounds({0.f, 0.f, 300.f, 30.f});

        editor.grabKeyboardFocus();
    }

    void press(const KeyEvent& event) { host.keyDown(event); }

    ComponentHost host;
    Component root;
    TextEditor editor;
};

const auto wideText = std::string(200, 'w');

struct GeometryHarness : TextEditorHarness
{
    explicit GeometryHarness(std::string startingText)
        : TextEditorHarness(std::move(startingText))
    {
    }

    // False on a machine where no font resolves.
    bool measures() const { return widthOf("a") > 0.f; }

    float widthOf(std::string_view text) const
    {
        return host.measureText(text, host.getFont());
    }

    float centredBaseline(float height) const
    {
        auto metrics = host.getFontMetrics(host.getFont());
        return (height - metrics.lineHeight()) * 0.5f + metrics.ascent;
    }
};

struct PaintedEditor
{
    explicit PaintedEditor(TextEditor& editor)
        : recorder(editor.getLocalBounds())
    {
        editor.paint(recorder.g);
    }

    const Vector<ShapeDraw>& shapes() const { return recorder.list.getShapes(); }

    // The caret, in a focused editor.
    Rect lastShape() const { return shapes().back().rect; }

    // Whether the glyphs are the ones drawText places at that point.
    bool textIsAt(std::string_view text, float x, float baseline)
    {
        auto expected = Vector<Text::PlacedGlyph> {};
        recorder.text.layoutInto(
            expected, text, {x, baseline}, recorder.g.getFont());

        const auto& glyphs = recorder.list.getGlyphs();

        if (glyphs.size() != expected.size() || glyphs.empty())
            return false;

        for (auto i = 0; i < glyphs.size(); ++i)
            if (!(glyphs[i].key == expected[i].key)
                || !isNear(glyphs[i].pen.x, expected[i].pen.x)
                || !isNear(glyphs[i].pen.y, expected[i].pen.y))
                return false;

        return true;
    }

    Recorder recorder;
};

KeyEvent editorShortcut(const std::string& characters)
{
    auto event = typed(characters);
    event.modifiers.command = true;

    return event;
}

struct EditorClipboardGuard
{
    ~EditorClipboardGuard()
    {
        if (!previous.empty())
            Clipboard::copyText(previous);
    }

    bool holds(const std::string& text) const
    {
        return Clipboard::copyText(text) && Clipboard::getText() == text;
    }

    std::string previous = Clipboard::getText();
};

struct EditRecorder
{
    EditRecorder(TextEditor& editor, bool allow)
    {
        editor.onBeforeEdit =
            [this, allow](TextEditor::EditKind kindToUse, const std::string& text)
        {
            ++asked;
            kind = kindToUse;
            textGoingIn = text;
            return allow;
        };

        editor.onTextChange = [this](const std::string&) { ++changed; };
    }

    int asked = 0;
    int changed = 0;
    std::optional<TextEditor::EditKind> kind;
    std::string textGoingIn;
};

void checkRefused(const KeyEvent& event,
                  TextEditor::EditKind kind,
                  const std::string& textGoingIn,
                  bool withSelection)
{
    auto harness = TextEditorHarness {"abcd"};
    auto& editor = harness.editor;

    editor.setCaretPosition(1);

    if (withSelection)
    {
        harness.press(shifted(eacp::Graphics::KeyCode::RightArrow));
        harness.press(shifted(eacp::Graphics::KeyCode::RightArrow));
    }

    auto caret = editor.getCaretPosition();
    auto selected = editor.getSelectedText();
    auto recorder = EditRecorder {editor, false};

    check(editor.keyDown(event), "a refused edit still takes the key");

    check(recorder.asked == 1);
    check(recorder.kind == kind);
    check(recorder.textGoingIn == textGoingIn);
    check(recorder.changed == 0);

    check(editor.getText() == "abcd");
    check(editor.getCaretPosition() == caret);
    check(editor.getSelectedText() == selected);
}

struct DeletableEditorHarness
{
    DeletableEditorHarness()
    {
        host.setBounds({0.f, 0.f, 300.f, 40.f});
        host.setRootComponent(root);

        root.setBounds({0.f, 0.f, 300.f, 40.f});
        root.addAndMakeVisible(*editor);
        editor->setBounds({0.f, 0.f, 300.f, 30.f});
        editor->grabKeyboardFocus();
    }

    ComponentHost host;
    Component root;
    std::optional<TextEditor> editor {std::in_place, "abc"};
};

// A two-byte character, so anything treating the string as bytes shows up.
const auto accented = std::string {"café"};
} // namespace

auto tTypingInserts = test("TextEditor/typingInsertsAtTheCaret") = []
{
    auto harness = TextEditorHarness {};

    harness.press(typed("a"));
    harness.press(typed("b"));

    check(harness.editor.getText() == "ab");
    check(harness.editor.getCaretPosition() == 2);
};

auto tTypingIsReported = test("TextEditor/everyEditIsReportedOnce") = []
{
    auto harness = TextEditorHarness {};
    auto changes = 0;

    harness.editor.onTextChange = [&changes](const std::string&) { ++changes; };

    harness.press(typed("a"));
    harness.press(typed("b"));

    check(changes == 2);
};

auto tControlCharactersAreNotTyped =
    test("TextEditor/aControlCharacterIsNotInsertedAsText") = []
{
    auto harness = TextEditorHarness {};

    // Tab produces a character, and an editor that inserted it would swallow
    // the key that moves focus out of the field.
    check(!harness.editor.keyDown(keyOf(eacp::Graphics::KeyCode::Tab, "\t")));
    check(harness.editor.getText().empty());
};

auto tBackspaceDeletesBackwards =
    test("TextEditor/backspaceTakesTheCharacterBefore") = []
{
    auto harness = TextEditorHarness {"abc"};

    harness.press(keyOf(eacp::Graphics::KeyCode::Delete));

    check(harness.editor.getText() == "ab");
    check(harness.editor.getCaretPosition() == 2);
};

auto tForwardDeleteTakesTheOneAfter =
    test("TextEditor/forwardDeleteTakesTheCharacterAfter") = []
{
    auto harness = TextEditorHarness {"abc"};

    harness.editor.setCaretPosition(0);
    harness.press(keyOf(eacp::Graphics::KeyCode::ForwardDelete));

    check(harness.editor.getText() == "bc");
    check(harness.editor.getCaretPosition() == 0);
};

auto tBackspaceAtTheStartDoesNothing =
    test("TextEditor/backspaceAtTheStartIsNotAnEdit") = []
{
    auto harness = TextEditorHarness {"abc"};
    auto changes = 0;

    harness.editor.onTextChange = [&changes](const std::string&) { ++changes; };
    harness.editor.setCaretPosition(0);
    harness.press(keyOf(eacp::Graphics::KeyCode::Delete));

    check(harness.editor.getText() == "abc");
    check(changes == 0, "and reports nothing, so a listener sees only real edits");
};

// The whole reason the caret is moved a sequence at a time: one backspace takes
// one character, not one byte of one.
auto tDeletesWholeCharacters =
    test("TextEditor/backspaceTakesAWholeUtf8Character") = []
{
    auto harness = TextEditorHarness {accented};

    harness.press(keyOf(eacp::Graphics::KeyCode::Delete));

    check(harness.editor.getText() == "cafe");
};

auto tCaretNeverLandsInsideACharacter =
    test("TextEditor/theCaretIsNeverLeftInsideASequence") = []
{
    auto harness = TextEditorHarness {accented};

    // Straight into the middle of the two-byte accent, which is what a click
    // measured against the wrong metrics would ask for.
    harness.editor.setCaretPosition((int) accented.size() - 1);

    check(harness.editor.getCaretPosition() == (int) accented.size() - 2);
};

auto tArrowsMoveByCharacter = test("TextEditor/arrowsMoveByCharacterNotByByte") = []
{
    auto harness = TextEditorHarness {accented};

    harness.editor.setCaretPosition((int) accented.size());
    harness.press(keyOf(eacp::Graphics::KeyCode::LeftArrow));

    check(harness.editor.getCaretPosition() == (int) accented.size() - 2);

    harness.press(keyOf(eacp::Graphics::KeyCode::RightArrow));

    check(harness.editor.getCaretPosition() == (int) accented.size());
};

auto tHomeAndEnd = test("TextEditor/homeAndEndGoToTheEnds") = []
{
    auto harness = TextEditorHarness {"abc"};

    harness.press(keyOf(eacp::Graphics::KeyCode::Home));
    check(harness.editor.getCaretPosition() == 0);

    harness.press(keyOf(eacp::Graphics::KeyCode::End));
    check(harness.editor.getCaretPosition() == 3);
};

auto tShiftArrowSelects = test("TextEditor/shiftAndAnArrowGrowsASelection") = []
{
    auto harness = TextEditorHarness {"abc"};

    check(!harness.editor.hasSelection());

    harness.press(shifted(eacp::Graphics::KeyCode::LeftArrow));

    check(harness.editor.hasSelection());
    check(harness.editor.getSelectedText() == "c");

    harness.press(shifted(eacp::Graphics::KeyCode::LeftArrow));

    check(harness.editor.getSelectedText() == "bc");
};

// A selection grown leftwards has its caret at the *left* end, so what it
// replaces is still the range between them and not one side of it.
auto tTypingReplacesASelection =
    test("TextEditor/typingOverASelectionReplacesIt") = []
{
    auto harness = TextEditorHarness {"abc"};

    harness.press(shifted(eacp::Graphics::KeyCode::LeftArrow));
    harness.press(shifted(eacp::Graphics::KeyCode::LeftArrow));
    harness.press(typed("Z"));

    check(harness.editor.getText() == "aZ");
    check(harness.editor.getCaretPosition() == 2);
    check(!harness.editor.hasSelection(), "and the selection is gone with it");
};

auto tBackspaceDeletesTheSelection =
    test("TextEditor/backspaceOverASelectionTakesAllOfIt") = []
{
    auto harness = TextEditorHarness {"abcdef"};

    harness.editor.selectAll();
    harness.press(keyOf(eacp::Graphics::KeyCode::Delete));

    check(harness.editor.getText().empty());
};

auto tSelectAll = test("TextEditor/selectAllTakesTheWholeString") = []
{
    auto harness = TextEditorHarness {"abc"};

    harness.editor.selectAll();

    check(harness.editor.getSelectedText() == "abc");

    harness.editor.deselect();

    check(!harness.editor.hasSelection());
};

auto tSettingTextMovesTheCaretToTheEnd =
    test("TextEditor/settingTheTextPutsTheCaretAtTheEnd") = []
{
    auto harness = TextEditorHarness {"abc"};

    harness.editor.selectAll();
    harness.editor.setText("longer text");

    check(harness.editor.getCaretPosition() == 11);
    check(!harness.editor.hasSelection());
};

auto tSetTextCanNotify = test("TextEditor/settingTheTextReportsOnlyWhenAsked") = []
{
    auto harness = TextEditorHarness {};
    auto changes = 0;

    harness.editor.onTextChange = [&changes](const std::string&) { ++changes; };

    harness.editor.setText("quiet");
    check(changes == 0);

    harness.editor.setText("loud", true);
    check(changes == 1);
};

auto tReturnAndEscape =
    test("TextEditor/returnAndEscapeAreReportedRatherThanTyped") = []
{
    auto harness = TextEditorHarness {"abc"};

    auto committed = std::string {};
    auto escapes = 0;

    harness.editor.onReturnKey = [&committed](const std::string& value)
    { committed = value; };
    harness.editor.onEscapeKey = [&escapes] { ++escapes; };

    harness.press(keyOf(eacp::Graphics::KeyCode::Return));
    harness.press(keyOf(eacp::Graphics::KeyCode::Escape));

    check(committed == "abc");
    check(escapes == 1);
    check(harness.editor.getText() == "abc", "and neither changed the text");
};

auto tEscapeIsKept = test("TextEditor/escapeIsKeptAndTheEditorStaysFocused") = []
{
    auto harness = TextEditorHarness {"abc"};

    auto escapes = 0;
    harness.editor.onEscapeKey = [&escapes] { ++escapes; };

    check(harness.host.getProperties().wantsTextInput);
    check(harness.host.dispatchKeyEvent(typed("d")), "typing is kept");

    check(harness.host.dispatchKeyEvent(keyOf(eacp::Graphics::KeyCode::Escape)),
          "escape is the editor's");
    check(escapes == 1);
    check(harness.editor.hasKeyboardFocus());
    check(harness.host.getProperties().wantsTextInput);
    check(harness.editor.getText() == "abcd");
};

// Android's soft keyboard takes the first Back itself and goes away; the second
// reaches the app, and an editor that kept it would be why the app could never
// be left.
auto tBackPassesOn = test("TextEditor/backIsPassedOnByAFocusedEditor") = []
{
    auto harness = TextEditorHarness {"abc"};

    auto escapes = 0;
    harness.editor.onEscapeKey = [&escapes] { ++escapes; };

    check(!harness.host.dispatchKeyEvent(keyOf(eacp::Graphics::KeyCode::Back)),
          "back is passed on");
    check(escapes == 0, "and is not an escape");
    check(harness.editor.getText() == "abc");
};

auto tReadOnlyRefusesEdits = test("TextEditor/aReadOnlyEditorTakesNoEdits") = []
{
    auto harness = TextEditorHarness {"abc"};

    harness.editor.setReadOnly(true);

    harness.press(typed("z"));
    harness.press(keyOf(eacp::Graphics::KeyCode::Delete));

    check(harness.editor.getText() == "abc");

    // Still navigable, which is what makes read-only different from disabled.
    harness.press(keyOf(eacp::Graphics::KeyCode::Home));
    check(harness.editor.getCaretPosition() == 0);
};

// An editor that swallowed Cmd+S would be why a document could not be saved
// while a field had focus.
auto tUnknownShortcutsAreLeftAlone =
    test("TextEditor/aShortcutTheEditorDoesNotUseCarriesOn") = []
{
    auto harness = TextEditorHarness {"abc"};

    auto event = typed("s");
    event.modifiers.command = true;

    check(!harness.editor.keyDown(event));
    check(harness.editor.getText() == "abc");
};

auto tSelectAllShortcut = test("TextEditor/theSelectAllShortcutIsTaken") = []
{
    auto harness = TextEditorHarness {"abc"};

    auto event = typed("a");
    event.modifiers.command = true;

    check(harness.editor.keyDown(event));
    check(harness.editor.getSelectedText() == "abc");
};

// Focus is what the caret and the selection are drawn from, so losing it has to
// leave the editor in the state it will be painted in.
auto tLosingFocusDropsTheSelection =
    test("TextEditor/losingFocusDropsTheSelection") = []
{
    auto harness = TextEditorHarness {"abc"};

    harness.editor.selectAll();
    harness.editor.giveAwayKeyboardFocus();

    check(!harness.editor.hasSelection());
    check(harness.editor.getText() == "abc");
};

auto tPasswordMask =
    test("TextEditor/aPasswordFieldKeepsTheTextAndDrawsTheMask") = []
{
    auto harness = TextEditorHarness {};

    harness.editor.setPasswordCharacter("\xE2\x80\xA2");
    harness.press(typed("a"));
    harness.press(typed(accented));

    check(harness.editor.getText() == "a" + accented, "the value is what was typed");
    check(harness.editor.getCaretPosition() == 1 + (int) accented.size());

    harness.press(keyOf(KeyCode::LeftArrow));
    check(harness.editor.getCaretPosition() == 1 + (int) accented.size() - 2,
          "and the caret still moves by the text's own characters");

    if (!hasDevice())
        return;

    auto list = DrawList {};
    auto ramps = GradientRamps {};
    auto text = Text::TextRenderer {};
    auto g = UI::Graphics {list, ramps, text, harness.editor.getLocalBounds()};

    harness.editor.paint(g);

    const auto& glyphs = list.getGlyphs();
    auto characters = 0;

    for (auto c: harness.editor.getText())
        if (!Strings::isUtf8Continuation(c))
            ++characters;

    check(glyphs.size() == characters, "one glyph per character");

    auto allTheSame = true;

    for (const auto& glyph: glyphs)
        allTheSame =
            allTheSame && glyph.key == glyphs[0].key && glyph.face == glyphs[0].face;

    check(allTheSame, "and every one is the mask, not the letters typed");
};

auto tFrameless = test("TextEditor/anEditorWithoutAFrameDrawsOnlyItsText") = []
{
    if (!hasDevice())
        return;

    auto harness = TextEditorHarness {};
    harness.editor.setText("abc");
    harness.editor.giveAwayKeyboardFocus();

    auto record = [&]
    {
        auto list = DrawList {};
        auto ramps = GradientRamps {};
        auto text = Text::TextRenderer {};
        auto g = UI::Graphics {list, ramps, text, harness.editor.getLocalBounds()};

        harness.editor.paint(g);

        return list.getShapes().size();
    };

    check(record() == 2, "the panel and its outline");

    harness.editor.setDrawsFrame(false);
    check(record() == 0, "and neither without the frame");
};

auto tDefaultGeometry = test("TextEditor/theDefaultsDrawSixPointsInAndCentred") = []
{
    auto harness = GeometryHarness {"abcdef"};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    editor.setCaretPosition(3);

    auto drawn = PaintedEditor {editor};
    const auto& clips = drawn.recorder.list.getClips();

    check(clips.size() == 1);
    check(clips.back().region == Rect {3.f, 1.f, 294.f, 28.f});

    check(drawn.shapes().size() == 3, "the panel, its outline and the caret");
    check(drawn.lastShape()
          == Rect {6.f + harness.widthOf("abc"), 3.f, 1.5f, 24.f});
    check(drawn.textIsAt("abcdef", 6.f, harness.centredBaseline(30.f)));

    editor.selectAll();
    auto selected = PaintedEditor {editor};

    check(selected.shapes().size() == 4);
    check(selected.shapes()[2].rect
          == Rect {6.f, 2.f, harness.widthOf("abcdef"), 26.f});

    editor.setText({});
    editor.setPlaceholder("hint");

    check(PaintedEditor {editor}.textIsAt(
        "hint", 6.f, harness.centredBaseline(30.f)));

    editor.setText(wideText);
    editor.setCaretPosition((int) wideText.size());

    auto scrolled = PaintedEditor {editor};

    check(isNear(scrolled.lastShape().x, 294.f));
    check(scrolled.textIsAt(wideText,
                            6.f - (harness.widthOf(wideText) - 288.f),
                            harness.centredBaseline(30.f)));
};

auto tGeometryGetters = test("TextEditor/theGeometrySettersAreReadBack") = []
{
    auto editor = TextEditor {};

    check(editor.getPadding() == Insets {0.f, 6.f, 0.f, 6.f});
    check(!editor.getLineMetrics().has_value());
    check(editor.getJustification() == Justification::Left);

    editor.setPadding({1.f, 2.f, 3.f, 4.f});
    editor.setLineMetrics(TextEditor::LineMetrics {20.f, 15.f});
    editor.setJustification(Justification::Right);

    check(editor.getPadding() == Insets {1.f, 2.f, 3.f, 4.f});
    check(editor.getLineMetrics()->height == 20.f);
    check(editor.getLineMetrics()->baseline == 15.f);
    check(editor.getJustification() == Justification::Right);

    editor.setLineMetrics({});
    check(!editor.getLineMetrics().has_value());
};

auto tZeroPadding = test("TextEditor/withoutPaddingTheTextStartsAtTheEdge") = []
{
    auto harness = GeometryHarness {"abcdef"};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    check(PaintedEditor {editor}.textIsAt(
        "abcdef", 6.f, harness.centredBaseline(30.f)));

    editor.setPadding({});
    editor.setCaretPosition(0);

    auto drawn = PaintedEditor {editor};

    check(drawn.textIsAt("abcdef", 0.f, harness.centredBaseline(30.f)));
    check(drawn.lastShape() == Rect {0.f, 3.f, 1.5f, 24.f});
    check(drawn.recorder.list.getClips().back().region
          == Rect {0.f, 1.f, 300.f, 28.f});
};

auto tUnevenPadding = test("TextEditor/theTextIsCentredBetweenUnevenPadding") = []
{
    auto harness = GeometryHarness {"abc"};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    editor.setPadding({8.f, 20.f, 2.f, 10.f});
    editor.setCaretPosition(0);

    auto drawn = PaintedEditor {editor};

    check(drawn.textIsAt("abc", 20.f, 8.f + harness.centredBaseline(20.f)));
    check(drawn.lastShape() == Rect {20.f, 11.f, 1.5f, 14.f});
};

auto tLineMetrics =
    test("TextEditor/lineMetricsPlaceTheCaretSelectionAndBaseline") = []
{
    auto harness = GeometryHarness {"abcdef"};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    editor.setLineMetrics(TextEditor::LineMetrics {18.f, 13.f});
    editor.setCaretPosition(3);

    auto drawn = PaintedEditor {editor};

    check(drawn.lastShape()
          == Rect {6.f + harness.widthOf("abc"), 6.f, 1.5f, 18.f});
    check(drawn.textIsAt("abcdef", 6.f, 19.f));

    editor.selectAll();
    check(PaintedEditor {editor}.shapes()[2].rect
          == Rect {6.f, 6.f, harness.widthOf("abcdef"), 18.f});

    editor.setPadding({10.f, 0.f, 0.f, 0.f});
    check(PaintedEditor {editor}.textIsAt("abcdef", 0.f, 24.f),
          "the line is centred below the top padding");

    editor.setLineMetrics({});
    editor.setPadding({});
    check(PaintedEditor {editor}.textIsAt(
              "abcdef", 0.f, harness.centredBaseline(30.f)),
          "and unset goes back to the font's own");
};

auto tFullHeightLine = test("TextEditor/aLineAsTallAsTheEditorIsNotClipped") = []
{
    auto harness = GeometryHarness {"abc"};
    auto& editor = harness.editor;

    editor.setPadding({});
    editor.setLineMetrics(TextEditor::LineMetrics {30.f, 22.f});

    auto drawn = PaintedEditor {editor};

    check(drawn.recorder.list.getClips().size() == 0);
    check(drawn.lastShape().h == 30.f);
};

auto tJustification = test("TextEditor/justificationMovesTheTextAndItsBars") = []
{
    auto harness = GeometryHarness {"abcdef"};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    editor.setPadding({0.f, 10.f, 0.f, 30.f});

    auto spare = 260.f - harness.widthOf("abcdef");
    auto baseline = harness.centredBaseline(30.f);

    auto checkStartsAt = [&](float left)
    {
        editor.setCaretPosition(3);
        auto drawn = PaintedEditor {editor};

        check(drawn.textIsAt("abcdef", left, baseline));
        check(isNear(drawn.lastShape().x, left + harness.widthOf("abc")));

        editor.selectAll();
        check(isNear(PaintedEditor {editor}.shapes()[2].rect.x, left));
    };

    editor.setJustification(Justification::Centred);
    checkStartsAt(10.f + spare * 0.5f);

    editor.setJustification(Justification::Right);
    checkStartsAt(10.f + spare);

    editor.setJustification(Justification::Left);
    checkStartsAt(10.f);
};

auto tJustifiedStandIns =
    test("TextEditor/thePlaceholderAndTheMaskAreJustifiedByTheirOwnWidth") = []
{
    auto harness = GeometryHarness {""};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    auto baseline = harness.centredBaseline(30.f);

    editor.setJustification(Justification::Right);
    editor.setPlaceholder("hint");

    check(PaintedEditor {editor}.textIsAt(
        "hint", 294.f - harness.widthOf("hint"), baseline));

    editor.setText("iii");
    editor.setPasswordCharacter("W");

    check(PaintedEditor {editor}.textIsAt(
        "WWW", 294.f - harness.widthOf("WWW"), baseline));
};

auto tClicksFollowGeometry =
    test("TextEditor/clicksLandOnTheRightOffsetWhereverTheTextIs") = []
{
    auto harness = GeometryHarness {"abcdef"};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    auto width = harness.widthOf("abcdef");

    auto checkClicks = [&](float left)
    {
        for (auto offset = 0; offset <= 6; ++offset)
        {
            auto prefix = editor.getText().substr(0, (std::size_t) offset);

            click(harness.host, {left + harness.widthOf(prefix), 15.f});
            check(editor.getCaretPosition() == offset);
        }

        click(harness.host, {left - 1.f, 15.f});
        check(editor.getCaretPosition() == 0);

        click(harness.host, {left + width + 1.f, 15.f});
        check(editor.getCaretPosition() == 6);
    };

    for (auto padding: {Insets {0.f, 6.f, 0.f, 6.f}, Insets {4.f, 40.f, 2.f, 20.f}})
    {
        editor.setPadding(padding);

        auto spare = 300.f - padding.left - padding.right - width;

        editor.setJustification(Justification::Left);
        checkClicks(padding.left);

        editor.setJustification(Justification::Centred);
        checkClicks(padding.left + spare * 0.5f);

        editor.setJustification(Justification::Right);
        checkClicks(padding.left + spare);
    }
};

auto tWideTextScrolls =
    test("TextEditor/textWiderThanTheEditorScrollsWhateverTheJustification") = []
{
    for (auto justification:
         {Justification::Left, Justification::Centred, Justification::Right})
    {
        auto harness = GeometryHarness {wideText};
        auto& editor = harness.editor;

        if (!harness.measures())
            return;

        auto baseline = harness.centredBaseline(30.f);
        auto width = harness.widthOf(wideText);

        editor.setPadding({});
        editor.setJustification(justification);

        editor.setCaretPosition(0);
        check(PaintedEditor {editor}.textIsAt(wideText, 0.f, baseline));

        editor.setCaretPosition((int) wideText.size());
        auto drawn = PaintedEditor {editor};

        check(drawn.textIsAt(wideText, 300.f - width, baseline));
        check(isNear(drawn.lastShape().x, 298.5f),
              "the caret stays inside an edge with no padding");

        click(harness.host, {299.9f, 15.f});
        check(editor.getCaretPosition() == (int) wideText.size());
    }
};

auto tPaddingAfterScrolling =
    test("TextEditor/paddingSetAfterScrollingKeepsTheTextInView") = []
{
    auto harness = GeometryHarness {wideText};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    auto baseline = harness.centredBaseline(30.f);
    auto width = harness.widthOf(wideText);

    editor.setCaretPosition((int) wideText.size());
    editor.setPadding({0.f, 50.f, 0.f, 50.f});

    check(PaintedEditor {editor}.textIsAt(wideText, 250.f - width, baseline),
          "the caret is still in view while focused");

    editor.giveAwayKeyboardFocus();
    editor.setPadding({});

    check(PaintedEditor {editor}.textIsAt(wideText, 300.f - width, baseline),
          "and no gap opens after the text");

    editor.setText(wideText);
    editor.setPadding({0.f, 4.f, 0.f, 4.f});

    check(PaintedEditor {editor}.textIsAt(wideText, 4.f, baseline),
          "an unfocused editor still shows the start");
};

auto tFocusIsReported = test("TextEditor/takingAndLosingTheKeyboardIsReported") = []
{
    auto harness = TextEditorHarness {};
    auto reported = Vector<int> {};

    harness.editor.onFocusChange = [&](bool focused) { reported.add(focused); };

    harness.editor.giveAwayKeyboardFocus();
    harness.editor.grabKeyboardFocus();

    check(reported.size() == 2 && !reported[0] && reported[1]);
};

auto tConsumedKey = test("TextEditor/aConsumedKeyNeverReachesTheEditor") = []
{
    auto harness = TextEditorHarness {"abc"};
    auto returns = 0;

    harness.editor.onKeyDown = [](const KeyEvent&) { return true; };
    harness.editor.onReturnKey = [&returns](const std::string&) { ++returns; };

    check(harness.editor.keyDown(typed("z")));
    check(harness.editor.keyDown(keyOf(eacp::Graphics::KeyCode::Home)));
    check(harness.editor.keyDown(keyOf(eacp::Graphics::KeyCode::Return)));
    check(harness.editor.keyDown(editorShortcut("a")));

    check(harness.editor.getText() == "abc");
    check(harness.editor.getCaretPosition() == 3);
    check(!harness.editor.hasSelection());
    check(returns == 0);
};

auto tPassedKey = test("TextEditor/aKeyTheHandlerPassesOnIsHandledAsUsual") = []
{
    auto harness = TextEditorHarness {};
    auto seen = std::string {};

    harness.editor.onKeyDown = [&](const KeyEvent& event)
    {
        check(harness.editor.getText().empty(), "called before the edit");
        seen += event.characters;
        return false;
    };

    check(harness.editor.keyDown(typed("a")));
    check(seen == "a");
    check(harness.editor.getText() == "a");

    harness.editor.setText({});
    check(!harness.editor.keyDown(keyOf(eacp::Graphics::KeyCode::Tab, "\t")));
};

auto tRefusedTyping = test("TextEditor/refusedTypingChangesNothing") = []
{
    checkRefused(typed("é"), TextEditor::EditKind::Typing, "é", false);
    checkRefused(typed("z"), TextEditor::EditKind::Typing, "z", true);
};

auto tRefusedDeletes = test("TextEditor/aRefusedDeleteChangesNothing") = []
{
    const auto backwards = keyOf(eacp::Graphics::KeyCode::Delete);
    const auto forwards = keyOf(eacp::Graphics::KeyCode::ForwardDelete);

    for (auto withSelection: {false, true})
    {
        checkRefused(
            backwards, TextEditor::EditKind::DeleteBackwards, {}, withSelection);
        checkRefused(
            forwards, TextEditor::EditKind::DeleteForwards, {}, withSelection);
    }
};

auto tRefusedClipboardEdits =
    test("TextEditor/aRefusedCutOrPasteChangesNothing") = []
{
    const auto clipboard = EditorClipboardGuard {};

    checkRefused(editorShortcut("x"), TextEditor::EditKind::Cut, {}, true);

    if (!clipboard.holds("pasted"))
        return;

    checkRefused(
        editorShortcut("v"), TextEditor::EditKind::Paste, "pasted", false);
    checkRefused(editorShortcut("v"), TextEditor::EditKind::Paste, "pasted", true);
};

auto tAllowedEdits = test("TextEditor/anAllowedEditIsAskedAboutOnceAndMade") = []
{
    auto harness = TextEditorHarness {"abc"};
    auto recorder = EditRecorder {harness.editor, true};

    harness.press(typed("d"));
    check(harness.editor.getText() == "abcd");
    check(recorder.asked == 1 && recorder.changed == 1);

    harness.press(keyOf(eacp::Graphics::KeyCode::Delete));
    check(harness.editor.getText() == "abc");
    check(recorder.asked == 2 && recorder.changed == 2);
};

auto tNothingToEdit = test("TextEditor/onlyAUsersRealEditIsAskedAbout") = []
{
    auto harness = TextEditorHarness {"abc"};
    auto recorder = EditRecorder {harness.editor, true};

    harness.press(keyOf(eacp::Graphics::KeyCode::ForwardDelete));
    harness.press(editorShortcut("x"));
    harness.editor.setText("def", true);

    harness.editor.setReadOnly(true);
    harness.press(typed("z"));
    harness.press(keyOf(eacp::Graphics::KeyCode::Delete));

    check(recorder.asked == 0);
    check(harness.editor.getText() == "def");
};

auto tEditAfterHandlerSetsText =
    test("TextEditor/anAllowedEditAppliesToWhatTheHandlerLeft") = []
{
    auto harness = TextEditorHarness {"a long text"};

    harness.editor.onBeforeEdit = [&](TextEditor::EditKind, const std::string&)
    {
        harness.editor.setText("xy");
        return true;
    };

    harness.press(keyOf(eacp::Graphics::KeyCode::Delete));

    check(harness.editor.getText() == "x");
    check(harness.editor.getCaretPosition() == 1);
};

auto tKeyHandlerDeletesEditor =
    test("TextEditor/theKeyHandlerMayDeleteTheEditor") = []
{
    for (auto consumed: {true, false})
    {
        auto harness = DeletableEditorHarness {};

        harness.editor->onKeyDown = [&harness, consumed](const KeyEvent&)
        {
            harness.editor.reset();
            return consumed;
        };

        check(harness.host.dispatchKeyEvent(typed("z")), "the key is taken");
        check(!harness.editor.has_value());
    }
};

auto tEditHandlerDeletesEditor =
    test("TextEditor/theEditHandlerMayDeleteTheEditor") = []
{
    const auto clipboard = EditorClipboardGuard {};
    clipboard.holds("pasted");

    for (const auto& event: {typed("z"),
                             keyOf(eacp::Graphics::KeyCode::Delete),
                             keyOf(eacp::Graphics::KeyCode::ForwardDelete),
                             editorShortcut("x"),
                             editorShortcut("v")})
    {
        for (auto allowed: {true, false})
        {
            auto harness = DeletableEditorHarness {};
            harness.editor->selectAll();

            harness.editor->onBeforeEdit =
                [&harness, allowed](TextEditor::EditKind, const std::string&)
            {
                harness.editor.reset();
                return allowed;
            };

            check(harness.host.dispatchKeyEvent(event), "the key is taken");
        }
    }
};

auto tCommandArrowsGoToTheEnds =
    test("TextEditor/commandAndAnArrowGoesToTheEndOfTheLine") = []
{
    auto harness = TextEditorHarness {"hello world"};

    harness.editor.setKeyMap(TextEditor::KeyMap::Apple);
    harness.editor.setCaretPosition(5);
    harness.press(withModifiers(keyOf(KeyCode::LeftArrow), {.command = true}));
    check(harness.editor.getCaretPosition() == 0);

    harness.press(withModifiers(keyOf(KeyCode::RightArrow), {.command = true}));
    check(harness.editor.getCaretPosition() == 11);

    harness.press(
        withModifiers(keyOf(KeyCode::LeftArrow), {.shift = true, .command = true}));
    check(harness.editor.getSelectedText() == "hello world",
          "and with Shift it selects the way it went");
};

auto tCommandDeleteTakesTheLine =
    test("TextEditor/commandAndDeleteTakesTheLineToOneSide") = []
{
    auto harness = TextEditorHarness {"hello world"};

    harness.editor.setKeyMap(TextEditor::KeyMap::Apple);
    harness.editor.setCaretPosition(5);
    harness.press(withModifiers(keyOf(KeyCode::Delete), {.command = true}));

    check(harness.editor.getText() == " world");
    check(harness.editor.getCaretPosition() == 0);

    harness.editor.setText("hello world");
    harness.editor.setCaretPosition(5);
    harness.press(withModifiers(keyOf(KeyCode::ForwardDelete), {.command = true}));

    check(harness.editor.getText() == "hello");
    check(harness.editor.getCaretPosition() == 5);
};

auto tCommandDeleteTakesOnlyASelection =
    test("TextEditor/commandAndDeleteOverASelectionTakesOnlyTheSelection") = []
{
    auto harness = TextEditorHarness {"hello world"};

    harness.editor.setKeyMap(TextEditor::KeyMap::Apple);
    harness.press(shifted(KeyCode::LeftArrow));
    harness.press(withModifiers(keyOf(KeyCode::Delete), {.command = true}));

    check(harness.editor.getText() == "hello worl");
};

auto tTheWindowsKeyIsNotCommand =
    test("TextEditor/theWindowsKeyIsNotTakenForCommand") = []
{
    auto harness = TextEditorHarness {"hello world"};

    harness.editor.setKeyMap(TextEditor::KeyMap::Standard);
    harness.editor.setCaretPosition(5);

    check(!harness.editor.keyDown(
        withModifiers(keyOf(KeyCode::LeftArrow), {.command = true})));
    check(!harness.editor.keyDown(
        withModifiers(keyOf(KeyCode::Delete), {.command = true})));
    check(harness.editor.getText() == "hello world");
    check(harness.editor.getCaretPosition() == 5);
};

auto tArrowsMoveByWord = test("TextEditor/wordArrowsStopAtEachWord") = []
{
    // Accented, so a boundary is never found inside a character, and with
    // punctuation between words, which is skipped rather than stopped at.
    auto harness = TextEditorHarness {"caf\xC3\xA9 au-lait"};

    harness.press(withModifiers(keyOf(KeyCode::LeftArrow), byWord()));
    check(harness.editor.getCaretPosition() == 9);

    harness.press(withModifiers(keyOf(KeyCode::LeftArrow), byWord()));
    check(harness.editor.getCaretPosition() == 6);

    harness.press(withModifiers(keyOf(KeyCode::LeftArrow), byWord()));
    check(harness.editor.getCaretPosition() == 0);

    harness.press(withModifiers(keyOf(KeyCode::RightArrow), byWord()));
    check(harness.editor.getCaretPosition() == 5);

    harness.press(withModifiers(keyOf(KeyCode::RightArrow), byWord()));
    check(harness.editor.getCaretPosition() == 8);

    harness.press(
        withModifiers(keyOf(KeyCode::RightArrow), byWordExtendingTheSelection()));
    check(harness.editor.getSelectedText() == "-lait");
};

auto tDeleteTakesAWord = test("TextEditor/wordDeleteTakesTheWordBeforeTheCaret") = []
{
    auto harness = TextEditorHarness {"hello, world"};

    harness.press(withModifiers(keyOf(KeyCode::Delete), byWord()));
    check(harness.editor.getText() == "hello, ");

    harness.press(withModifiers(keyOf(KeyCode::Delete), byWord()));
    check(harness.editor.getText().empty());
};

auto tPasswordWordsAreTheLine =
    test("TextEditor/aPasswordFieldMovesByWordToTheEnds") = []
{
    auto harness = TextEditorHarness {"hello world"};

    harness.editor.setPasswordCharacter("*");
    harness.press(withModifiers(keyOf(KeyCode::LeftArrow), byWord()));

    check(harness.editor.getCaretPosition() == 0);
};

namespace
{
// Command on Apple, Control everywhere else: what undo and redo are held with.
KeyEvent withShortcutModifier(KeyEvent event)
{
    if constexpr (Platform::isApple())
        event.modifiers.command = true;
    else
        event.modifiers.control = true;

    return event;
}

KeyEvent undoKey()
{
    auto event = typed("z");
    event.keyCode = KeyCode::Z;
    return withShortcutModifier(event);
}

KeyEvent redoKey()
{
    auto event = typed("Z");
    event.keyCode = KeyCode::Z;
    event.modifiers.shift = true;
    return withShortcutModifier(event);
}

void typeEach(TextEditorHarness& harness, const std::string& characters)
{
    for (auto c: characters)
        harness.press(typed(std::string(1, c)));
}
} // namespace

auto tUndoAndRedo = test("TextEditor/undoAndRedoStepThroughTheEdits") = []
{
    auto harness = TextEditorHarness {"abc"};

    harness.editor.setCaretPosition(1);
    harness.press(shifted(KeyCode::RightArrow));
    harness.press(keyOf(KeyCode::Delete));

    check(harness.editor.getText() == "ac");

    check(harness.editor.keyDown(undoKey()));
    check(harness.editor.getText() == "abc");
    check(harness.editor.getSelectedText() == "b",
          "undo puts back the selection the edit was made over");

    check(harness.editor.keyDown(redoKey()));
    check(harness.editor.getText() == "ac");
    check(harness.editor.getCaretPosition() == 1);
};

auto tNothingToUndoCarriesOn =
    test("TextEditor/undoWithNothingToUndoCarriesOnToTheWindow") = []
{
    auto harness = TextEditorHarness {"abc"};

    check(!harness.editor.keyDown(undoKey()));
    check(!harness.editor.keyDown(redoKey()));
    check(harness.editor.getText() == "abc");
};

auto tTypingCoalesces = test("TextEditor/typingUndoesAWordAtATime") = []
{
    auto harness = TextEditorHarness {};

    typeEach(harness, "hello world");

    harness.press(undoKey());
    check(harness.editor.getText() == "hello ");

    harness.press(undoKey());
    check(harness.editor.getText().empty());
    check(!harness.editor.canUndo());
};

auto tMovingTheCaretStartsAStep =
    test("TextEditor/movingTheCaretOrSwitchingToDeletingStartsAStep") = []
{
    auto harness = TextEditorHarness {};

    typeEach(harness, "abc");
    harness.press(keyOf(KeyCode::LeftArrow));
    typeEach(harness, "xy");

    check(harness.editor.getText() == "abxyc");

    harness.press(keyOf(KeyCode::Delete));
    harness.press(keyOf(KeyCode::Delete));

    check(harness.editor.getText() == "abc");

    harness.press(undoKey());
    check(harness.editor.getText() == "abxyc", "the deletes are one step");

    harness.press(undoKey());
    check(harness.editor.getText() == "abc", "the typing after the move another");

    harness.press(undoKey());
    check(harness.editor.getText().empty());
};

auto tLineKeysAreSteps = test("TextEditor/aLineOrWordDeleteIsAStepOfItsOwn") = []
{
    auto harness = TextEditorHarness {};

    typeEach(harness, "abc");
    harness.press(keyOf(KeyCode::Delete));
    harness.press(withModifiers(keyOf(KeyCode::Delete), byWord()));

    check(harness.editor.getText().empty());

    harness.press(undoKey());
    check(harness.editor.getText() == "ab");
};

auto tANewEditDropsRedo = test("TextEditor/aNewEditDropsTheRedo") = []
{
    auto harness = TextEditorHarness {};

    typeEach(harness, "ab");
    harness.press(undoKey());
    check(harness.editor.canRedo());

    harness.press(typed("c"));

    check(!harness.editor.canRedo());
    check(!harness.editor.keyDown(redoKey()));
    check(harness.editor.getText() == "c");
};

auto tCommitClearsUndo = test("TextEditor/returnAndLosingFocusEndTheHistory") = []
{
    auto harness = TextEditorHarness {};

    typeEach(harness, "ab");
    harness.press(keyOf(KeyCode::Return));

    check(!harness.editor.canUndo(), "Return commits");

    harness.press(typed("c"));
    harness.editor.giveAwayKeyboardFocus();

    check(!harness.editor.canUndo(), "and so does losing focus");
    check(harness.editor.getText() == "abc");
};

auto tSetTextClearsUndo = test("TextEditor/setTextStartsANewHistory") = []
{
    auto harness = TextEditorHarness {};

    typeEach(harness, "ab");
    harness.press(undoKey());
    harness.editor.setText("other");

    check(!harness.editor.canUndo());
    check(!harness.editor.canRedo());
};

auto tApplyEditIsUndoable = test("TextEditor/anAppliedEditUndoesLikeTyping") = []
{
    auto harness = TextEditorHarness {"hello world"};

    harness.editor.setCaretPosition(5);
    harness.editor.applyEdit("hello", 2);

    check(harness.editor.getText() == "hello");
    check(harness.editor.getCaretPosition() == 2);

    harness.press(undoKey());
    check(harness.editor.getText() == "hello world");
    check(harness.editor.getCaretPosition() == 5);

    harness.press(redoKey());
    check(harness.editor.getText() == "hello");
};

auto tClearUndo = test("TextEditor/clearUndoIsTheAppsOwnCommit") = []
{
    auto harness = TextEditorHarness {};

    typeEach(harness, "ab");
    harness.editor.clearUndo();

    check(!harness.editor.canUndo());
    check(harness.editor.getText() == "ab");
};

namespace
{
struct EditingKeys
{
    TextEditor::KeyMap keyMap;
    ModifierKeys byWord;
    ModifierKeys undo;
    ModifierKeys redo;
};

const auto appleKeys = EditingKeys {.keyMap = TextEditor::KeyMap::Apple,
                                    .byWord = {.alt = true},
                                    .undo = {.command = true},
                                    .redo = {.shift = true, .command = true}};

const auto standardKeys = EditingKeys {.keyMap = TextEditor::KeyMap::Standard,
                                       .byWord = {.control = true},
                                       .undo = {.control = true},
                                       .redo = {.shift = true, .control = true}};

struct NewEdit
{
    TextEditor::KeyMap keyMap;
    KeyEvent key;
    TextEditor::EditKind kind;
    std::string result;
};

Vector<NewEdit> everyNewEdit()
{
    using Kind = TextEditor::EditKind;

    auto edits = Vector<NewEdit> {};

    for (const auto& keys: {appleKeys, standardKeys})
    {
        edits.add({keys.keyMap,
                   withModifiers(keyOf(KeyCode::Delete), keys.byWord),
                   Kind::DeleteWordBackwards,
                   "one "});
        edits.add(
            {keys.keyMap, withModifiers(typed("z"), keys.undo), Kind::Undo, "one"});
        edits.add({keys.keyMap,
                   withModifiers(typed("Z"), keys.redo),
                   Kind::Redo,
                   "one two three"});
    }

    edits.add({TextEditor::KeyMap::Apple,
               withModifiers(keyOf(KeyCode::Delete), {.command = true}),
               Kind::DeleteLineBackwards,
               {}});
    edits.add({TextEditor::KeyMap::Apple,
               withModifiers(keyOf(KeyCode::ForwardDelete), {.command = true}),
               Kind::DeleteLineForwards,
               "one two"});
    edits.add({TextEditor::KeyMap::Standard,
               withModifiers(typed("y"), {.control = true}),
               Kind::Redo,
               "one two three"});

    return edits;
}

// Leaves "one two", with "one" to undo to and "one two three" to redo to.
void prepareForNewEdit(TextEditor& editor, TextEditor::KeyMap keyMap)
{
    editor.setKeyMap(keyMap);
    editor.setText("one");
    editor.applyEdit("one two", 7);
    editor.applyEdit("one two three", 13);
    editor.undo();
}

// A forward delete needs text after the caret, which costs it the redo step.
void prepareForNewEdit(TextEditor& editor, const NewEdit& edit)
{
    prepareForNewEdit(editor, edit.keyMap);

    if (edit.kind == TextEditor::EditKind::DeleteLineForwards)
        editor.applyEdit("one two three", 7);
}
} // namespace

auto tNewEditsAreAskedAbout =
    test("TextEditor/wordLineUndoAndRedoEditsAreAskedAboutOnce") = []
{
    for (const auto& edit: everyNewEdit())
    {
        auto harness = TextEditorHarness {};
        prepareForNewEdit(harness.editor, edit);

        auto recorder = EditRecorder {harness.editor, true};
        check(harness.editor.keyDown(edit.key));

        check(recorder.asked == 1 && recorder.changed == 1);
        check(recorder.kind == edit.kind);
        check(recorder.textGoingIn.empty());
        check(harness.editor.getText() == edit.result);
    }
};

auto tRefusedNewEdits =
    test("TextEditor/aRefusedWordLineUndoOrRedoEditChangesNothing") = []
{
    for (const auto& edit: everyNewEdit())
    {
        auto harness = TextEditorHarness {};
        auto& editor = harness.editor;
        prepareForNewEdit(editor, edit);

        const auto text = editor.getText();
        const auto couldRedo = editor.canRedo();

        auto recorder = EditRecorder {editor, false};
        check(editor.keyDown(edit.key), "a refused edit still takes the key");

        check(recorder.asked == 1 && recorder.changed == 0);
        check(recorder.kind == edit.kind);
        check(editor.getText() == text);
        check(editor.getCaretPosition() == 7);
        check(!editor.hasSelection());
        check(editor.canRedo() == couldRedo);

        editor.undo();
        check(editor.getText() == (couldRedo ? "one" : "one two"),
              "the history is as it was");
    }
};

auto tRefusedDeleteOverSelection =
    test("TextEditor/aRefusedWordOrLineDeleteKeepsTheSelection") = []
{
    for (const auto& edit: everyNewEdit())
    {
        if (edit.kind == TextEditor::EditKind::Undo
            || edit.kind == TextEditor::EditKind::Redo)
            continue;

        auto harness = TextEditorHarness {"abcd"};
        harness.editor.setKeyMap(edit.keyMap);
        harness.press(shifted(KeyCode::LeftArrow));

        auto recorder = EditRecorder {harness.editor, false};
        harness.press(edit.key);

        check(recorder.kind == edit.kind);
        check(harness.editor.getText() == "abcd");
        check(harness.editor.getSelectedText() == "d");
        check(harness.editor.getCaretPosition() == 3);
    }
};

auto tConsumedNewKeys = test("TextEditor/aConsumedEditingKeyDoesNothing") = []
{
    for (const auto& edit: everyNewEdit())
    {
        auto harness = TextEditorHarness {};
        prepareForNewEdit(harness.editor, edit);

        const auto text = harness.editor.getText();
        auto recorder = EditRecorder {harness.editor, true};
        harness.editor.onKeyDown = [](const KeyEvent&) { return true; };

        check(harness.editor.keyDown(edit.key));
        check(recorder.asked == 0 && recorder.changed == 0);
        check(harness.editor.getText() == text);
        check(harness.editor.getCaretPosition() == 7);
    }
};

auto tNewEditHandlerDeletesEditor =
    test("TextEditor/aWordLineUndoOrRedoHandlerMayDeleteTheEditor") = []
{
    for (const auto& edit: everyNewEdit())
    {
        for (auto allowed: {true, false})
        {
            auto harness = DeletableEditorHarness {};
            prepareForNewEdit(*harness.editor, edit);

            harness.editor->onBeforeEdit =
                [&harness, allowed](TextEditor::EditKind, const std::string&)
            {
                harness.editor.reset();
                return allowed;
            };

            check(harness.host.dispatchKeyEvent(edit.key), "the key is taken");
            check(!harness.editor.has_value());
        }
    }
};

auto tNewEditAfterHandlerSetsText =
    test("TextEditor/anAllowedWordLineOrUndoEditAppliesToWhatTheHandlerLeft") = []
{
    for (const auto& edit: everyNewEdit())
    {
        auto harness = TextEditorHarness {};
        prepareForNewEdit(harness.editor, edit);

        harness.editor.onBeforeEdit = [&](TextEditor::EditKind, const std::string&)
        {
            harness.editor.setText("x y");
            harness.editor.setCaretPosition(1);
            return true;
        };

        harness.press(edit.key);

        const auto isHistory = edit.kind == TextEditor::EditKind::Undo
                               || edit.kind == TextEditor::EditKind::Redo;
        const auto isForwards =
            edit.kind == TextEditor::EditKind::DeleteLineForwards;
        const auto expected = std::string {isHistory    ? "x y"
                                           : isForwards ? "x"
                                                        : " y"};

        check(harness.editor.getText() == expected);
    }
};

auto tNothingNewToEdit =
    test("TextEditor/anEditingKeyWithNothingToDoIsNotAskedAbout") = []
{
    for (const auto& edit: everyNewEdit())
    {
        auto empty = TextEditorHarness {};
        empty.editor.setKeyMap(edit.keyMap);
        auto emptyRecorder = EditRecorder {empty.editor, true};
        empty.press(edit.key);
        check(emptyRecorder.asked == 0 && emptyRecorder.changed == 0);

        auto locked = TextEditorHarness {};
        prepareForNewEdit(locked.editor, edit);
        locked.editor.setReadOnly(true);

        const auto text = locked.editor.getText();
        auto lockedRecorder = EditRecorder {locked.editor, true};
        locked.press(edit.key);
        check(lockedRecorder.asked == 0 && lockedRecorder.changed == 0);
        check(locked.editor.getText() == text);
    }
};

auto tAppEditsAreNotAskedAbout =
    test("TextEditor/theAppsOwnEditsAreNotAskedAbout") = []
{
    auto harness = TextEditorHarness {"abc"};
    auto recorder = EditRecorder {harness.editor, false};

    harness.editor.applyEdit("abcd", 4);
    check(harness.editor.getText() == "abcd");

    harness.editor.undo();
    check(harness.editor.getText() == "abc");

    harness.editor.redo();
    check(harness.editor.getText() == "abcd");
    check(recorder.asked == 0);
};

auto tHandlerSubstitutesEdit =
    test("TextEditor/theEditHandlerMayMakeItsOwnEditInstead") = []
{
    auto harness = TextEditorHarness {"abc"};

    harness.editor.onBeforeEdit = [&](TextEditor::EditKind, const std::string&)
    {
        harness.editor.applyEdit("abcX", 4);
        return false;
    };

    harness.press(typed("x"));
    check(harness.editor.getText() == "abcX");

    harness.editor.undo();
    check(harness.editor.getText() == "abc");
};

auto tChangeHandlerClearsHistory =
    test("TextEditor/theChangeHandlerMaySetTheTextDuringAnUndo") = []
{
    auto harness = TextEditorHarness {"abc"};
    harness.editor.applyEdit("abcd", 4);

    harness.editor.onTextChange = [&](const std::string&)
    { harness.editor.setText("other"); };

    harness.editor.undo();

    check(harness.editor.getText() == "other");
    check(!harness.editor.canUndo() && !harness.editor.canRedo());
};

auto tKeyMapsMoveByWord = test("TextEditor/eachKeyMapMovesByItsOwnWordKey") = []
{
    for (const auto& keys: {appleKeys, standardKeys})
    {
        auto harness = TextEditorHarness {"one two"};
        harness.editor.setKeyMap(keys.keyMap);

        harness.press(withModifiers(keyOf(KeyCode::LeftArrow), keys.byWord));
        check(harness.editor.getCaretPosition() == 4);

        harness.editor.setCaretPosition(0);
        harness.press(withModifiers(keyOf(KeyCode::RightArrow), keys.byWord));
        check(harness.editor.getCaretPosition() == 3);
    }
};

auto tDefaultKeyMap = test("TextEditor/theKeyMapIsThePlatformsOwnByDefault") = []
{
    const auto expected = Platform::isApple() ? TextEditor::KeyMap::Apple
                                              : TextEditor::KeyMap::Standard;

    check(TextEditor {}.getKeyMap() == expected);
};

namespace
{
constexpr auto lineHeight = 20.f;
constexpr auto baselineInLine = 15.f;

// No padding or frame, so the shapes drawn are the selection and the caret.
struct MultiLineHarness : GeometryHarness
{
    explicit MultiLineHarness(const std::string& startingText)
        : GeometryHarness({})
    {
        host.setBounds({0.f, 0.f, 600.f, 200.f});
        root.setBounds({0.f, 0.f, 600.f, 200.f});

        editor.setMultiLine(true);
        editor.setDrawsFrame(false);
        editor.setPadding({});
        editor.setLineMetrics(TextEditor::LineMetrics {lineHeight, baselineInLine});
        editor.setText(startingText);
        setWidth(600.f);
    }

    void setWidth(float width) { editor.setBounds({0.f, 0.f, width, 200.f}); }

    // Room for the longest line and a little more.
    void fitWidthTo(std::string_view longestLine)
    {
        setWidth(widthOf(longestLine) + 2.f);
    }

    Rect caretRect() { return PaintedEditor {editor}.lastShape(); }

    int caretLine() { return (int) (caretRect().y / lineHeight); }

    void clickAt(float x, int line)
    {
        click(host, {x, ((float) line + 0.5f) * lineHeight});
    }

    // Of the glyphs on a line, in order.
    Vector<float> penPositions(int line)
    {
        const auto drawn = PaintedEditor {editor};
        const auto baseline = (float) line * lineHeight + baselineInLine;
        auto result = Vector<float> {};

        for (const auto& glyph: drawn.recorder.list.getGlyphs())
            if (isNear(glyph.pen.y, baseline))
                result.add(glyph.pen.x);

        return result;
    }
};

bool isBar(const Rect& bar, float x, int line, float width)
{
    return isNear(bar.x, x, 0.05f) && isNear(bar.y, (float) line * lineHeight)
           && isNear(bar.w, width, 0.05f) && isNear(bar.h, lineHeight);
}
} // namespace

auto tMultiLineDefaults = test("TextEditor/anEditorIsASingleLineUntilAsked") = []
{
    auto harness = TextEditorHarness {"a\r\nb"};
    auto& editor = harness.editor;

    check(!editor.isMultiLine());
    check(editor.getWrapsLines());
    check(editor.getText() == "a\r\nb");

    auto returned = std::string {};
    editor.onReturnKey = [&](const std::string& text) { returned = text; };
    harness.press(keyOf(KeyCode::Return));
    check(returned == "a\r\nb" && editor.getText() == "a\r\nb");

    editor.setMultiLine(true);
    editor.setWrapsLines(false);
    check(editor.isMultiLine() && !editor.getWrapsLines());
};

auto tReturnInsertsALine = test("TextEditor/returnInsertsALineInMultiLineMode") = []
{
    for (const auto& key: {keyOf(KeyCode::Return),
                           keyOf(KeyCode::KeypadEnter),
                           shifted(KeyCode::Return)})
    {
        auto harness = MultiLineHarness {"abcd"};
        auto& editor = harness.editor;
        auto returned = false;

        editor.onReturnKey = [&](const std::string&) { returned = true; };
        editor.setCaretPosition(2);
        harness.press(typed("x"));

        auto recorder = EditRecorder {editor, true};
        check(editor.keyDown(key));

        check(editor.getText() == "abx\ncd" && editor.getCaretPosition() == 4);
        check(recorder.asked == 1 && recorder.changed == 1);
        check(recorder.kind == TextEditor::EditKind::LineBreak);
        check(recorder.textGoingIn == "\n");
        check(!returned);

        editor.undo();
        check(editor.getText() == "abxcd", "the line is a step of its own");
        editor.undo();
        check(editor.getText() == "abcd", "and the history before it is kept");
        editor.redo();
        editor.redo();
        check(editor.getText() == "abx\ncd");
    }
};

auto tRefusedLineBreak = test("TextEditor/aRefusedLineBreakChangesNothing") = []
{
    auto harness = MultiLineHarness {"abcd"};
    auto& editor = harness.editor;
    auto recorder = EditRecorder {editor, false};

    editor.setCaretPosition(2);
    check(editor.keyDown(keyOf(KeyCode::Return)));

    check(recorder.asked == 1 && recorder.changed == 0);
    check(recorder.kind == TextEditor::EditKind::LineBreak);
    check(editor.getText() == "abcd" && editor.getCaretPosition() == 2);
    check(!editor.canUndo());
};

auto tReturnNotInserted =
    test("TextEditor/returnInsertsNothingWhenReadOnlyConsumedOrACommand") = []
{
    auto harness = MultiLineHarness {"abcd"};
    auto& editor = harness.editor;
    auto recorder = EditRecorder {editor, true};

    for (auto modifiers:
         {ModifierKeys {.command = true}, ModifierKeys {.control = true}})
        check(!editor.keyDown(withModifiers(keyOf(KeyCode::Return), modifiers)),
              "a command is passed on");

    editor.setReadOnly(true);
    check(editor.keyDown(keyOf(KeyCode::Return)), "read-only takes the key");
    editor.setReadOnly(false);

    editor.onKeyDown = [](const KeyEvent&) { return true; };
    check(editor.keyDown(keyOf(KeyCode::Return)));

    check(recorder.asked == 0 && recorder.changed == 0);
    check(editor.getText() == "abcd");
};

auto tLineBreakHandlerDeletesEditor =
    test("TextEditor/aLineBreakHandlerMayDeleteTheEditor") = []
{
    for (auto allowed: {true, false})
    {
        auto harness = DeletableEditorHarness {};
        harness.editor->setMultiLine(true);

        harness.editor->onBeforeEdit =
            [&harness, allowed](TextEditor::EditKind, const std::string&)
        {
            harness.editor.reset();
            return allowed;
        };

        check(harness.host.dispatchKeyEvent(keyOf(KeyCode::Return)));
        check(!harness.editor.has_value());
    }
};

auto tLineEndings = test("TextEditor/multiLineTextKeepsOnlyLineFeeds") = []
{
    auto harness = MultiLineHarness {"a\r\nb\rc\n\r\r\n"};
    auto& editor = harness.editor;
    check(editor.getText() == "a\nb\nc\n\n\n");

    editor.applyEdit("a\r\nbc", 4);
    check(editor.getText() == "a\nbc" && editor.getCaretPosition() == 3);

    const auto clipboard = EditorClipboardGuard {};

    if (!clipboard.holds("x\r\ny\rz"))
        return;

    editor.setText({});
    auto recorder = EditRecorder {editor, true};
    harness.press(editorShortcut("v"));

    check(recorder.textGoingIn == "x\ny\nz");
    check(editor.getText() == "x\ny\nz");
};

auto tLineEndingsAlreadyThere =
    test("TextEditor/turningMultiLineOnKeepsOnlyLineFeeds") = []
{
    auto harness = TextEditorHarness {"a\r\nb\rcd"};
    auto& editor = harness.editor;

    editor.setCaretPosition(5);
    harness.press(shifted(KeyCode::RightArrow));

    auto recorder = EditRecorder {editor, true};
    editor.setMultiLine(true);

    check(editor.getText() == "a\nb\ncd");
    check(editor.getCaretPosition() == 5 && editor.getSelectedText() == "c");
    check(recorder.changed == 0);

    editor.setMultiLine(false);
    editor.setText("a\r\nb");
    harness.press(typed("x"));
    editor.setMultiLine(true);

    editor.undo();
    check(editor.getText() == "a\nb" && editor.getCaretPosition() == 3);

    editor.redo();
    check(editor.getText() == "a\nbx" && editor.getCaretPosition() == 4);

    editor.setPasswordCharacter("*");
    editor.setText("a\r\nb");
    check(editor.getText() == "a\r\nb", "a password is kept as it is");

    editor.setPasswordCharacter({});
    check(editor.getText() == "a\nb" && editor.getCaretPosition() == 3);
};

auto tStrayByteStartsALine =
    test("TextEditor/aStrayContinuationByteStartsItsOwnLine") = []
{
    const auto text = std::string {"a\n\x80"
                                   "b"};
    auto harness = MultiLineHarness {text};
    auto& editor = harness.editor;

    editor.setCaretPosition(2);
    check(editor.getCaretPosition() == 2);

    harness.press(keyOf(KeyCode::RightArrow));
    check(editor.getCaretPosition() == 3);

    harness.press(keyOf(KeyCode::Home));
    check(editor.getCaretPosition() == 2);

    harness.press(keyOf(KeyCode::LeftArrow));
    check(editor.getCaretPosition() == 1);

    harness.press(keyOf(KeyCode::RightArrow));
    check(editor.getCaretPosition() == 2);

    editor.setCaretPosition(3);
    harness.press(keyOf(KeyCode::Delete));
    check(editor.getText() == "a\nb" && editor.getCaretPosition() == 2);

    editor.setText(text);
    editor.setCaretPosition(1);
    harness.press(keyOf(KeyCode::ForwardDelete));
    check(editor.getText() == "a\x80"
                              "b");

    auto singleLine = TextEditorHarness {text};
    singleLine.editor.setCaretPosition(2);
    check(singleLine.editor.getCaretPosition() == 1);
};

auto tPasswordIsOneLine =
    test("TextEditor/aPasswordCharacterMakesAMultiLineEditorASingleLine") = []
{
    auto harness = MultiLineHarness {"ab"};
    auto& editor = harness.editor;
    auto returned = false;

    editor.onReturnKey = [&](const std::string&) { returned = true; };
    editor.setPasswordCharacter("*");
    harness.press(keyOf(KeyCode::Return));

    check(returned && editor.getText() == "ab" && editor.isMultiLine());
};

auto tDeletesAcrossNewlines =
    test("TextEditor/wordAndLineDeletesTakeANewlineOnlyFromBesideIt") = []
{
    struct Delete
    {
        std::uint16_t code;
        ModifierKeys modifiers;
        int caret;
        std::string result;
    };

    const auto byLine = ModifierKeys {.command = true};
    const auto word = appleKeys.byWord;

    for (const auto& edit:
         {Delete {KeyCode::Delete, byLine, 6, "one\no\nsix"},
          Delete {KeyCode::Delete, byLine, 4, "onetwo\nsix"},
          Delete {KeyCode::ForwardDelete, byLine, 5, "one\nt\nsix"},
          Delete {KeyCode::ForwardDelete, byLine, 7, "one\ntwosix"},
          Delete {KeyCode::Delete, word, 6, "one\no\nsix"},
          Delete {KeyCode::Delete, word, 4, "onetwo\nsix"},
          Delete {KeyCode::Delete, {}, 4, "onetwo\nsix"},
          Delete {KeyCode::ForwardDelete, {}, 3, "onetwo\nsix"}})
    {
        auto harness = MultiLineHarness {"one\ntwo\nsix"};
        auto& editor = harness.editor;

        editor.setKeyMap(TextEditor::KeyMap::Apple);
        editor.setCaretPosition(edit.caret);
        harness.press(withModifiers(keyOf(edit.code), edit.modifiers));
        check(editor.getText() == edit.result, edit.result);
    }

    auto harness = MultiLineHarness {"one\n  "};
    harness.editor.setKeyMap(TextEditor::KeyMap::Apple);
    harness.press(withModifiers(keyOf(KeyCode::Delete), word));
    check(harness.editor.getText() == "one\n", "a word delete stays on its line");
};

auto tLinesFromTheTop = test("TextEditor/linesAreDrawnFromTheTopEachOnItsOwn") = []
{
    auto harness = MultiLineHarness {"ab\n\ncdef"};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    check(harness.penPositions(0).size() == 2);
    check(harness.penPositions(1).empty());
    check(harness.penPositions(2).size() == 4);

    check(isBar(harness.caretRect(), harness.widthOf("cdef"), 2, 1.5f));

    editor.setCaretPosition(3);
    check(isBar(harness.caretRect(), 0.f, 1, 1.5f), "an empty line holds the caret");

    editor.setPadding({7.f, 9.f, 0.f, 0.f});
    check(harness.caretRect() == Rect {9.f, 27.f, 1.5f, lineHeight});

    editor.setPadding({});
    editor.setLineMetrics({});
    const auto metrics = harness.host.getFontMetrics(harness.host.getFont());
    check(isNear(harness.caretRect().y, metrics.lineHeight())
              && isNear(harness.caretRect().h, metrics.lineHeight()),
          "unset, a line is as tall as the font's");
};

auto tWrapping = test("TextEditor/aLineTooWideWrapsAndFollowsTheWidth") = []
{
    auto harness = MultiLineHarness {"aaaa bbbb cccc"};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    check(harness.caretLine() == 0);

    harness.fitWidthTo("aaaa bbbb");
    check(harness.caretLine() == 1);
    check(harness.penPositions(0).size() == 8);
    check(harness.penPositions(1).size() == 4);

    harness.fitWidthTo("bbbb");
    check(harness.caretLine() == 2);

    harness.press(typed("ccc"));
    check(harness.caretLine() == 3, "a word grown too wide is split");

    editor.setLineBreaker([](std::string_view) { return Vector<int> {}; });
    editor.setText("aa aaaaaa");
    editor.setCaretPosition(3);
    check(harness.caretLine() == 0, "only the breaker's breaks are used");

    editor.setWrapsLines(false);
    editor.setCaretPosition(9);
    check(harness.caretLine() == 0);
};

auto tLinesFollowTheFont = test("TextEditor/aFontChangeWrapsTheLinesAgain") = []
{
    auto harness = MultiLineHarness {"aaaa bbbb"};

    if (!harness.measures())
        return;

    harness.fitWidthTo("aaaa bbbb");
    check(harness.caretLine() == 0);

    auto font = harness.host.getFont();
    font.letterSpacing = 3.f;
    harness.editor.setFont(font);
    check(harness.caretLine() == 1, "letter spacing counts");

    harness.editor.setFont(harness.host.getFont());
    check(harness.caretLine() == 0);

    harness.host.setFontPointSize(harness.host.getFont().pointSize * 2.f);
    harness.editor.setFont(harness.host.getFont());
    check(harness.caretLine() == 1);
};

auto tLinesWithoutAHost = test("TextEditor/linesSetBeforeAHostAreMeasuredInIt") = []
{
    auto editor = TextEditor {};
    editor.setMultiLine(true);
    editor.setText("aaaa bbbb");
    editor.setBounds({0.f, 0.f, 20.f, 200.f});
    editor.setDrawsFrame(false);
    editor.setPadding({});
    editor.setLineMetrics(TextEditor::LineMetrics {lineHeight, baselineInLine});
    editor.setCaretPosition(9);

    auto harness = TextEditorHarness {};
    harness.root.addAndMakeVisible(editor);
    editor.grabKeyboardFocus();

    if (harness.host.measureText("aaaa", harness.host.getFont()) <= 20.f)
        return;

    check(PaintedEditor {editor}.lastShape().y >= lineHeight * 2.f);
};

auto tCaretMeetsTheLetters =
    test("TextEditor/theCaretStaysWithTheLettersOfALongLine") = []
{
    auto kerned = std::string {};

    for (auto index = 0; index < 60; ++index)
        kerned += index < 15 ? "AV" : "To";

    for (auto width: {600.f, 97.f})
        for (auto spacing: {0.f, 2.f})
            for (const auto& text: {kerned, std::string {"AV To. Yo P. AWAY, VA"}})
            {
                auto harness = MultiLineHarness {text};
                auto& editor = harness.editor;

                if (!harness.measures())
                    return;

                auto font = harness.host.getFont();
                font.family = "Arial";
                font.pointSize = 16.f;
                font.letterSpacing = spacing;
                editor.setFont(font);
                editor.setBounds({0.f, 0.f, width, 1000.f});

                auto widthInFont = [&](std::string_view run)
                { return harness.host.measureText(run, font); };

                auto pens = Vector<Vector<float>> {};
                for (auto line = 0; line < 10; ++line)
                    pens.add(harness.penPositions(line));

                auto worst = 0.f;
                auto nextOnLine = std::array<int, 10> {};

                for (auto index = 0; index < (int) text.size(); ++index)
                {
                    if (text[(std::size_t) index] == ' ')
                        continue;

                    editor.setCaretPosition(index);
                    const auto bar = harness.caretRect();
                    const auto line = (int) (bar.y / lineHeight);

                    if (line >= 10)
                        break;

                    const auto pen = pens[line][nextOnLine[(std::size_t) line]++];
                    auto pairKerning = 0.f;

                    if (index > 0)
                    {
                        const auto pair = std::string_view {text}.substr(
                            (std::size_t) index - 1, 2);

                        pairKerning = std::abs(widthInFont(pair) - spacing
                                               - widthInFont(pair.substr(0, 1))
                                               - widthInFont(pair.substr(1)));
                    }

                    worst = std::max(worst, std::abs(bar.x - pen) - pairKerning);
                }

                check(worst < 0.1f, "at most the kerning of the pair it is in");
            }
};

auto tOnlyVisibleLines = test("TextEditor/onlyTheLinesInViewAreDrawn") = []
{
    auto text = std::string {};
    for (auto line = 0; line < 1000; ++line)
        text += "a\n";

    auto harness = MultiLineHarness {text};

    if (!harness.measures())
        return;

    const auto glyphs = PaintedEditor {harness.editor}.recorder.list.getGlyphs();
    check(glyphs.size() >= 10 && glyphs.size() <= 12);

    harness.editor.selectAll();
    check(PaintedEditor {harness.editor}.shapes().size() <= 13);
};

auto tSelectionPerLine = test("TextEditor/aSelectionIsDrawnLineByLine") = []
{
    auto harness = MultiLineHarness {"aaaa     bbbb\n\ncc"};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    harness.fitWidthTo("bbbb");
    const auto newline = harness.widthOf(" ");
    const auto box = editor.getWidth();

    editor.selectAll();
    const auto shapes = PaintedEditor {editor}.shapes();

    check(shapes.size() == 5, "a bar for each line, and the caret");
    check(isBar(shapes[0].rect, 0.f, 0, box), "hanging spaces stop at the edge");
    check(isBar(shapes[1].rect, 0.f, 1, harness.widthOf("bbbb") + newline));
    check(isBar(shapes[2].rect, 0.f, 2, newline), "an empty line shows a sliver");
    check(isBar(shapes[3].rect, 0.f, 3, harness.widthOf("cc")));

    editor.setCaretPosition(11);
    harness.press(shifted(KeyCode::RightArrow));
    const auto within = PaintedEditor {editor}.shapes();
    check(within.size() == 2
          && isBar(within[0].rect,
                   harness.widthOf("bb"),
                   1,
                   harness.widthOf("bbb") - harness.widthOf("bb")));
};

auto tJustifiedLines = test("TextEditor/eachLineIsJustified") = []
{
    auto harness = MultiLineHarness {"aaaa\nb"};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    for (auto justification: {Justification::Centred, Justification::Right})
    {
        editor.setJustification(justification);
        const auto share = justification == Justification::Centred ? 0.5f : 1.f;

        for (const auto& [line, text]:
             {std::pair {0, std::string {"aaaa"}}, std::pair {1, std::string {"b"}}})
        {
            const auto left = (600.f - harness.widthOf(text)) * share;

            check(isNear(harness.penPositions(line)[0], left, 0.05f));

            harness.clickAt(left + 0.5f, line);
            check(editor.getCaretPosition() == line * 5);
            check(isBar(harness.caretRect(), left, line, 1.5f));
        }
    }
};

auto tHangingSpaceCaret =
    test("TextEditor/theCaretAfterHangingSpacesStaysInTheBox") = []
{
    auto harness = MultiLineHarness {"aaaa" + std::string(20, ' ')};

    if (!harness.measures())
        return;

    harness.fitWidthTo("bbbb");

    const auto bar = harness.caretRect();
    check(isNear(bar.y, 0.f));
    check(bar.right() <= harness.editor.getWidth() + 0.01f);
};

auto tClicksPickLines = test("TextEditor/clicksAndDragsSelectByLine") = []
{
    auto harness = MultiLineHarness {"aaaa\nbbbb\ncccc"};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    const auto two = harness.widthOf("aa");

    harness.clickAt(two, 1);
    check(editor.getCaretPosition() == 7);

    harness.clickAt(500.f, 0);
    check(editor.getCaretPosition() == 4);

    harness.clickAt(two, 7);
    check(editor.getCaretPosition() == 12, "below the text is its last line");

    harness.host.mouseDown(mouseAt({two, 1.5f * lineHeight}));
    harness.host.mouseDragged(mouseAt({two, 2.5f * lineHeight}));
    check(editor.getSelectedText() == "bb\ncc");

    harness.host.mouseDragged(mouseAt({two, -50.f}));
    check(editor.getSelectedText() == "aa\nbb", "above the text is its first line");
    harness.host.mouseUp(mouseAt({two, -50.f}));
};

auto tClickPastAWrap =
    test("TextEditor/aClickPastAWrappedLineKeepsTheCaretOnIt") = []
{
    auto harness = MultiLineHarness {"aaaa bbbb"};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    harness.setWidth(harness.widthOf("aaaa bb"));

    harness.clickAt(harness.widthOf("aaaa b"), 0);
    check(editor.getCaretPosition() == 5);
    check(isBar(harness.caretRect(), harness.widthOf("aaaa "), 0, 1.5f));

    harness.clickAt(0.f, 1);
    check(editor.getCaretPosition() == 5);
    check(isBar(harness.caretRect(), 0.f, 1, 1.5f));

    harness.clickAt(harness.widthOf("aaaa b"), 0);
    harness.press(typed("b"));
    check(harness.caretLine() == 1, "typing continues where the text goes");
};

auto tUnwrappedLinesScroll = test("TextEditor/unwrappedLinesScrollTogether") = []
{
    const auto text = wideText + "\n" + wideText;
    auto harness = MultiLineHarness {text};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    editor.setWrapsLines(false);
    editor.setCaretPosition((int) text.size());

    const auto lastPen = 600.f - harness.widthOf("w");
    const auto upper = harness.penPositions(0);
    const auto lower = harness.penPositions(1);

    check(!upper.empty() && isNear(upper.back(), lastPen, 0.1f));
    check(!lower.empty() && isNear(lower.back(), lastPen, 0.1f));
    check(isNear(editor.getScrollPosition().x,
                 harness.widthOf(wideText) - 600.f,
                 0.1f));
    check(isNear(harness.caretRect().x, 598.5f, 0.1f));

    editor.setCaretPosition(0);
    check(isNear(harness.penPositions(0)[0], 0.f));

    editor.setCaretPosition((int) text.size());
    editor.setWrapsLines(true);
    check(isNear(harness.penPositions(0)[0], 0.f), "wrapping needs no scrolling");
};

auto tMultiLinePlaceholder = test("TextEditor/aPlaceholderWrapsAsTheTextDoes") = []
{
    auto harness = MultiLineHarness {{}};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    editor.setPlaceholder("aaaa bbbb");
    harness.fitWidthTo("bbbb");
    check(harness.penPositions(0).size() == 4);
    check(harness.penPositions(1).size() == 4);

    harness.clickAt(harness.widthOf("bb"), 1);
    check(editor.getCaretPosition() == 0);

    harness.press(typed("c"));
    check(editor.getText() == "c" && harness.caretLine() == 0);
};

namespace
{
KeyEvent extending(KeyEvent event)
{
    event.modifiers.shift = true;
    return event;
}

struct MoveKeys
{
    TextEditor::KeyMap keyMap;
    KeyEvent start;
    KeyEvent end;
};

const auto lineKeys = std::array {
    MoveKeys {
        TextEditor::KeyMap::Apple, keyOf(KeyCode::Home), keyOf(KeyCode::End)},
    MoveKeys {TextEditor::KeyMap::Apple,
              withModifiers(keyOf(KeyCode::LeftArrow), {.command = true}),
              withModifiers(keyOf(KeyCode::RightArrow), {.command = true})},
    MoveKeys {
        TextEditor::KeyMap::Standard, keyOf(KeyCode::Home), keyOf(KeyCode::End)}};

const auto textKeys = std::array {
    MoveKeys {TextEditor::KeyMap::Apple,
              withModifiers(keyOf(KeyCode::UpArrow), {.command = true}),
              withModifiers(keyOf(KeyCode::DownArrow), {.command = true})},
    MoveKeys {TextEditor::KeyMap::Standard,
              withModifiers(keyOf(KeyCode::Home), {.control = true}),
              withModifiers(keyOf(KeyCode::End), {.control = true})}};

struct LineMoveHarness : MultiLineHarness
{
    using MultiLineHarness::MultiLineHarness;

    LineMoveHarness(const std::string& startingText, std::string_view longestLine)
        : MultiLineHarness(startingText)
    {
        fitWidthTo(longestLine);
    }

    void up() { press(keyOf(KeyCode::UpArrow)); }
    void down() { press(keyOf(KeyCode::DownArrow)); }

    bool caretIsAt(int position, int line)
    {
        return editor.getCaretPosition() == position && caretLine() == line;
    }

    bool presses(const KeyEvent& event, int position, int line)
    {
        press(event);
        return caretIsAt(position, line);
    }
};
} // namespace

auto tUpAndDownKeepTheirPlace =
    test("TextEditor/upAndDownKeepTheirPlaceThroughShorterLines") = []
{
    auto harness = LineMoveHarness {"aaaaaa\na\n\naaaaaa"};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    for (auto keyMap: {TextEditor::KeyMap::Apple, TextEditor::KeyMap::Standard})
    {
        editor.setKeyMap(keyMap);
        editor.setCaretPosition(5);

        const auto upKey = keyOf(KeyCode::UpArrow);
        const auto downKey = keyOf(KeyCode::DownArrow);

        check(harness.presses(downKey, 8, 1));
        check(harness.presses(downKey, 9, 2));
        check(harness.presses(downKey, 15, 3));
        check(harness.presses(downKey, 16, 3), "the last line's Down ends the text");
        check(harness.presses(downKey, 16, 3));

        check(harness.presses(upKey, 9, 2));
        check(harness.presses(upKey, 8, 1));
        check(harness.presses(upKey, 5, 0));
        check(harness.presses(upKey, 0, 0), "the first line's Up starts the text");
        check(harness.presses(upKey, 0, 0));
    }
};

auto tOtherMovesForgetThePlace =
    test("TextEditor/anotherMoveClickOrEditForgetsThePlaceUpAndDownKept") = []
{
    using Action = std::function<void(LineMoveHarness&)>;

    const auto actions = std::array {
        Action {[](auto& harness)
                {
                    harness.press(keyOf(KeyCode::LeftArrow));
                    harness.press(keyOf(KeyCode::RightArrow));
                }},
        Action {[](auto& harness) { harness.press(keyOf(KeyCode::End)); }},
        Action {[](auto& harness) { harness.clickAt(harness.widthOf("a"), 1); }},
        Action {[](auto& harness) { harness.editor.setCaretPosition(8); }},
        Action {[](auto& harness)
                {
                    harness.press(typed("a"));
                    harness.press(keyOf(KeyCode::Delete));
                }}};

    for (const auto& action: actions)
    {
        auto harness = LineMoveHarness {"aaaaaa\na\n\naaaaaa"};

        if (!harness.measures())
            return;

        harness.editor.setCaretPosition(5);
        harness.down();
        action(harness);
        check(harness.caretIsAt(8, 1));

        harness.down();
        harness.down();
        check(harness.caretIsAt(11, 3));
    }
};

auto tUpAndDownAcrossWraps =
    test("TextEditor/upAndDownMoveThroughTheLinesOfAWrappedParagraph") = []
{
    auto harness = LineMoveHarness {"aaaa aaaa aaaa", "aaaa aaaa"};

    if (!harness.measures())
        return;

    harness.editor.setCaretPosition(12);
    harness.up();
    check(harness.caretIsAt(2, 0));
    harness.down();
    check(harness.caretIsAt(12, 1));

    harness.editor.setCaretPosition(8);
    harness.down();
    check(harness.caretIsAt(14, 1));
    harness.up();
    check(harness.caretIsAt(8, 0));

    auto shortFirst = LineMoveHarness {"aaaa aaaaaaaa", "aaaaaaaa"};
    shortFirst.up();
    check(shortFirst.caretIsAt(5, 0), "past a wrapped line's end is its end");
    shortFirst.down();
    check(shortFirst.caretIsAt(13, 1));
};

auto tUpAndDownInJustifiedLines =
    test("TextEditor/upAndDownFollowWhereJustifiedLinesAreDrawn") = []
{
    auto harness = LineMoveHarness {"aaaaaa\naa"};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    editor.setJustification(Justification::Centred);

    for (const auto& [from, to]:
         {std::pair {3, 8}, std::pair {0, 7}, std::pair {6, 9}})
    {
        editor.setCaretPosition(from);
        harness.down();
        check(harness.caretIsAt(to, 1));
        harness.up();
        check(harness.caretIsAt(from, 0));
    }

    editor.setJustification(Justification::Right);
    editor.setCaretPosition(5);
    harness.down();
    check(harness.caretIsAt(8, 1));
};

auto tUpAndDownWhileScrolled =
    test("TextEditor/upAndDownKeepTheirPlaceWhileLinesScrollSideways") = []
{
    auto harness = LineMoveHarness {wideText + "\nw\n" + wideText};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    editor.setWrapsLines(false);
    editor.setCaretPosition(150);

    harness.down();
    check(harness.caretIsAt(202, 1));
    harness.down();
    check(harness.caretIsAt(203 + 150, 2));
};

auto tUpAndDownExtendOrLeaveASelection =
    test("TextEditor/upAndDownExtendASelectionOrLeaveItsNearEnd") = []
{
    auto harness = LineMoveHarness {"aaaa\naaaa\naaaa"};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    editor.setCaretPosition(7);
    harness.press(shifted(KeyCode::DownArrow));
    check(editor.getSelectedText() == "aa\naa");
    harness.press(shifted(KeyCode::UpArrow));
    check(!editor.hasSelection());
    harness.press(shifted(KeyCode::UpArrow));
    harness.press(shifted(KeyCode::UpArrow));
    check(editor.getSelectedText() == "aaaa\naa");

    for (const auto& [anchor, key]: {std::pair {6, KeyCode::RightArrow},
                                     std::pair {8, KeyCode::LeftArrow}})
    {
        for (const auto& [arrow, expected]:
             {std::pair {KeyCode::UpArrow, 1}, std::pair {KeyCode::DownArrow, 13}})
        {
            editor.setCaretPosition(anchor);
            harness.press(shifted(key));
            harness.press(shifted(key));
            check(editor.getSelectedText() == "aa");

            harness.press(keyOf(arrow));
            check(editor.getCaretPosition() == expected);
            check(!editor.hasSelection());
        }
    }

    auto wrapped = LineMoveHarness {"aaaa aaaa aaaa\naaaa aaaa", "aaaa aaaa"};
    wrapped.editor.setCaretPosition(10);
    wrapped.press(shifted(KeyCode::LeftArrow));
    wrapped.down();
    check(wrapped.caretIsAt(14, 1), "a selection ends on the line it is drawn on");
};

auto tLineKeysFollowWraps =
    test("TextEditor/lineKeysGoToTheEndsOfTheDrawnLineAndStay") = []
{
    for (const auto& keys: lineKeys)
    {
        auto harness = LineMoveHarness {"aaaa aaaa aaaa\n\naaa", "aaaa aaaa"};
        auto& editor = harness.editor;

        if (!harness.measures())
            return;

        editor.setKeyMap(keys.keyMap);

        struct DrawnLine
        {
            int line;
            int inside;
            int start;
            int end;
        };

        for (const auto& [line, inside, start, end]: {DrawnLine {0, 2, 0, 10},
                                                      DrawnLine {1, 12, 10, 14},
                                                      DrawnLine {2, 15, 15, 15},
                                                      DrawnLine {3, 17, 16, 19}})
        {
            editor.setCaretPosition(inside);

            check(harness.presses(keys.end, end, line));
            check(harness.presses(keys.end, end, line));
            check(harness.presses(keys.start, start, line));
            check(harness.presses(keys.start, start, line));

            editor.setCaretPosition(inside);
            check(harness.presses(extending(keys.end), end, line));
            check((int) editor.getSelectedText().size() == end - inside);

            editor.setCaretPosition(inside);
            check(harness.presses(extending(keys.start), start, line));
            check((int) editor.getSelectedText().size() == inside - start);
        }
    }
};

auto tTextKeys = test("TextEditor/eachKeyMapHasKeysForTheEndsOfTheText") = []
{
    const auto text = std::string {"aaaa aaaa aaaa\naaa"};

    for (const auto& keys: textKeys)
    {
        auto harness = LineMoveHarness {text, "aaaa aaaa"};
        auto& editor = harness.editor;

        editor.setKeyMap(keys.keyMap);
        editor.setCaretPosition(12);

        harness.press(keys.start);
        check(editor.getCaretPosition() == 0);
        harness.press(keys.end);
        check(editor.getCaretPosition() == (int) text.size());

        editor.setCaretPosition(12);
        harness.press(extending(keys.start));
        check(editor.getSelectedText() == text.substr(0, 12));

        editor.setCaretPosition(12);
        harness.press(extending(keys.end));
        check(editor.getSelectedText() == text.substr(12));

        auto singleLine = TextEditorHarness {"abc"};
        singleLine.editor.setKeyMap(keys.keyMap);
        check(!singleLine.editor.keyDown(keys.start),
              "a single line leaves them to its parent");
    }
};

auto tCharacterMovesCrossLines =
    test("TextEditor/leftAndRightCrossWrapsAndNewlinesOneCharacterAtATime") = []
{
    const auto text = std::string {"aaaa aaaa aaaa\n\naa"};
    auto harness = LineMoveHarness {text, "aaaa aaaa"};

    if (!harness.measures())
        return;

    const auto lineOf = [](int position)
    { return position < 10 ? 0 : position < 15 ? 1 : position < 16 ? 2 : 3; };

    harness.editor.setCaretPosition(0);

    for (auto position = 1; position <= (int) text.size(); ++position)
        check(harness.presses(
            keyOf(KeyCode::RightArrow), position, lineOf(position)));

    for (auto position = (int) text.size() - 1; position >= 0; --position)
        check(harness.presses(
            keyOf(KeyCode::LeftArrow), position, lineOf(position)));

    harness.press(keyOf(KeyCode::End));
    check(harness.presses(keyOf(KeyCode::RightArrow), 11, 1));

    harness.up();
    harness.press(keyOf(KeyCode::End));
    check(harness.presses(keyOf(KeyCode::LeftArrow), 9, 0));
};

auto tWordMovesCrossLines =
    test("TextEditor/wordMovesCrossWrapsAndNewlinesWithoutSticking") = []
{
    for (const auto& keys: {appleKeys, standardKeys})
    {
        auto harness =
            LineMoveHarness {"aaaa aaaa aaaa\naaaaaaaaaaaaaaa a", "aaaa aaaa"};
        auto& editor = harness.editor;

        if (!harness.measures())
            return;

        editor.setKeyMap(keys.keyMap);
        editor.setCaretPosition(0);

        const auto next = withModifiers(keyOf(KeyCode::RightArrow), keys.byWord);
        const auto previous = withModifiers(keyOf(KeyCode::LeftArrow), keys.byWord);

        for (auto position: {4, 9, 14, 30, 32})
        {
            harness.press(next);
            check(editor.getCaretPosition() == position);
        }

        for (auto position: {31, 15, 10, 5, 0})
        {
            harness.press(previous);
            check(editor.getCaretPosition() == position);
        }

        harness.press(keyOf(KeyCode::End));
        harness.press(next);
        check(editor.getCaretPosition() == 14);

        editor.setCaretPosition(2);
        harness.press(keyOf(KeyCode::End));
        harness.press(previous);
        check(editor.getCaretPosition() == 5);
    }
};

auto tTypingAfterLineMoves =
    test("TextEditor/typingAfterALineMoveGoesInAtTheCaret") = []
{
    struct Move
    {
        KeyEvent key;
        int from;
        std::string result;
    };

    for (const auto& move:
         {Move {keyOf(KeyCode::End), 2, "aaaa aaaa iaaaa"},
          Move {keyOf(KeyCode::Home), 12, "aaaa aaaa iaaaa"},
          Move {keyOf(KeyCode::UpArrow), 12, "aaiaa aaaa aaaa"},
          Move {keyOf(KeyCode::DownArrow), 2, "aaaa aaaa aaiaa"},
          Move {keyOf(KeyCode::RightArrow), 9, "aaaa aaaa iaaaa"},
          Move {keyOf(KeyCode::LeftArrow), 11, "aaaa aaaa iaaaa"}})
    {
        auto harness = LineMoveHarness {"aaaa aaaa aaaa", "aaaa aaaa"};
        auto& editor = harness.editor;

        if (!harness.measures())
            return;

        editor.setCaretPosition(move.from);
        harness.press(move.key);
        harness.press(typed("i"));

        check(editor.getText() == move.result, move.result);
        check(editor.getCaretPosition() == (int) move.result.find('i') + 1);
    }
};

auto tLineDeletesFollowWraps =
    test("TextEditor/lineDeletesStopAtTheEndsOfTheDrawnLine") = []
{
    struct Delete
    {
        std::uint16_t code;
        int caret;
        bool fromLineEnd;
        std::string result;
    };

    for (const auto& edit:
         {Delete {KeyCode::Delete, 12, false, "aaaa bbbb cc\ndd"},
          Delete {KeyCode::Delete, 10, false, "aaaa bbbbcccc\ndd"},
          Delete {KeyCode::Delete, 2, true, "cccc\ndd"},
          Delete {KeyCode::Delete, 15, false, "aaaa bbbb ccccdd"},
          Delete {KeyCode::ForwardDelete, 2, false, "aacccc\ndd"},
          Delete {KeyCode::ForwardDelete, 2, true, "aaaa bbbb ccc\ndd"},
          Delete {KeyCode::ForwardDelete, 14, false, "aaaa bbbb ccccdd"}})
    {
        auto harness = LineMoveHarness {"aaaa bbbb cccc\ndd", "aaaa bbbb"};
        auto& editor = harness.editor;

        if (!harness.measures())
            return;

        editor.setKeyMap(TextEditor::KeyMap::Apple);
        editor.setCaretPosition(edit.caret);

        if (edit.fromLineEnd)
            harness.press(keyOf(KeyCode::End));

        harness.press(withModifiers(keyOf(edit.code), {.command = true}));
        check(editor.getText() == edit.result, edit.result);
    }
};

namespace
{
constexpr auto linesInBox = 5;
constexpr auto bytesPerShortLine = 2;

std::string shortLines(int count)
{
    auto result = std::string {"a"};

    for (auto line = 1; line < count; ++line)
        result += "\na";

    return result;
}

// A box of five lines, counting what onScroll reports.
struct ScrollHarness : MultiLineHarness
{
    explicit ScrollHarness(const std::string& startingText)
        : MultiLineHarness(startingText)
    {
        editor.setBounds({0.f, 0.f, 600.f, linesInBox * lineHeight});

        editor.onScroll = [this](Point position)
        {
            reported = position;
            ++scrolls;
        };
    }

    // Whether everything since the last call was one scroll, ending there.
    bool scrolledOnceTo(Point position)
    {
        const auto count = std::exchange(scrolls, 0);

        return count == 1 && isAt(reported, position) && isAt(position);
    }

    bool stayedAt(Point position)
    {
        return std::exchange(scrolls, 0) == 0 && isAt(position);
    }

    void scrollQuietlyTo(Point position)
    {
        editor.setScrollPosition(position);
        scrolls = 0;
    }

    void putCaretOnLine(int line)
    {
        editor.setCaretPosition(line * bytesPerShortLine);
    }

    bool wheel(Point delta, bool precise = true)
    {
        auto event = MouseEvent {};
        event.wheelDelta = delta;
        event.preciseWheel = precise;

        return editor.mouseWheelMove(event);
    }

    bool isAt(Point position) const
    {
        return isAt(editor.getScrollPosition(), position);
    }

    static bool isAt(Point actual, Point expected)
    {
        return isNear(actual.x, expected.x, 0.1f)
               && isNear(actual.y, expected.y, 0.1f);
    }

    Point reported;
    int scrolls = 0;
};
} // namespace

auto tScrollPosition =
    test("TextEditor/theScrollPositionIsClampedAndReportedOnce") = []
{
    auto harness = ScrollHarness {shortLines(30)};
    auto& editor = harness.editor;

    check(harness.stayedAt({}), "a new text shows its start");
    check(harness.isAt(editor.getMaximumScrollPosition(), {0.f, 500.f}));

    editor.setScrollPosition({50.f, 70.f});
    check(harness.scrolledOnceTo({0.f, 70.f}), "wrapped text never moves across");

    editor.setScrollPosition({0.f, 70.f});
    check(harness.stayedAt({0.f, 70.f}));

    editor.setScrollPosition({0.f, 9999.f});
    check(harness.scrolledOnceTo({0.f, 500.f}));

    editor.setScrollPosition({-5.f, -5.f});
    check(harness.scrolledOnceTo({}));

    editor.setScrollPosition({0.f, 300.f});
    harness.scrolls = 0;
    editor.setText(shortLines(20));
    check(harness.scrolledOnceTo({}), "a new text starts at its top");

    editor.setText("a");
    check(harness.isAt(editor.getMaximumScrollPosition(), {}));
};

auto tScrollFollowsCaret =
    test("TextEditor/movesAndEditsScrollTheLeastThatShowsTheCaret") = []
{
    auto harness = ScrollHarness {shortLines(30)};
    auto& editor = harness.editor;

    harness.putCaretOnLine(10);
    check(harness.scrolledOnceTo({0.f, 120.f}), "to the bottom line of the box");

    harness.putCaretOnLine(8);
    check(harness.stayedAt({0.f, 120.f}), "a line in view needs no scroll");

    harness.putCaretOnLine(3);
    check(harness.scrolledOnceTo({0.f, 60.f}), "to the top line of the box");

    harness.press(keyOf(KeyCode::UpArrow));
    check(harness.scrolledOnceTo({0.f, 40.f}));

    editor.selectAll();
    check(harness.scrolledOnceTo({0.f, 500.f}));

    harness.press(keyOf(KeyCode::RightArrow));
    harness.scrollQuietlyTo({});
    harness.press(typed("b"));
    check(harness.scrolledOnceTo({0.f, 500.f}), "typing out of view");

    harness.press(keyOf(KeyCode::Return));
    check(harness.scrolledOnceTo({0.f, 520.f}), "a new line at the end");

    harness.scrollQuietlyTo({});
    editor.undo();
    check(harness.scrolledOnceTo({0.f, 500.f}));

    harness.scrollQuietlyTo({});
    editor.redo();
    check(harness.scrolledOnceTo({0.f, 520.f}));

    const auto clipboard = EditorClipboardGuard {};

    if (!clipboard.holds("x\nx\nx"))
        return;

    harness.press(editorShortcut("v"));
    check(harness.scrolledOnceTo({0.f, 560.f}), "a paste ends in view");
};

auto tScrollFollowsGeometry =
    test("TextEditor/changesOfShapeKeepTheScrollPositionInTheText") = []
{
    auto harness = ScrollHarness {shortLines(30)};
    auto& editor = harness.editor;

    harness.scrollQuietlyTo({0.f, 500.f});

    editor.setBounds({0.f, 0.f, 600.f, 200.f});
    check(harness.scrolledOnceTo({0.f, 400.f}), "a taller box");

    editor.setBounds({0.f, 0.f, 600.f, 100.f});
    check(harness.stayedAt({0.f, 400.f}), "a shorter one leaves room");

    editor.setLineMetrics(TextEditor::LineMetrics {10.f, 8.f});
    check(harness.scrolledOnceTo({0.f, 200.f}), "shorter lines");

    editor.setPadding({20.f, 0.f, 20.f, 0.f});
    check(harness.stayedAt({0.f, 200.f}));
    harness.scrollQuietlyTo({0.f, 9999.f});
    check(harness.isAt({0.f, 240.f}), "the paddings take from the box");

    editor.setPadding({});
    check(harness.scrolledOnceTo({0.f, 200.f}));

    if (!harness.measures())
        return;

    auto font = harness.host.getFont();
    font.pointSize = 40.f;
    editor.setLineMetrics(std::nullopt);
    editor.setFont(font);
    harness.scrollQuietlyTo({0.f, 9999.f});

    font.pointSize = 10.f;
    editor.setFont(font);
    check(harness.scrolledOnceTo(editor.getMaximumScrollPosition()));

    auto words = std::string {};
    for (auto word = 0; word < 100; ++word)
        words += "aaaa ";

    editor.setText(words);
    editor.setBounds({0.f, 0.f, 60.f, 100.f});
    harness.scrollQuietlyTo({0.f, 9999.f});
    check(editor.getScrollPosition().y > 0.f);

    editor.setWrapsLines(false);
    check(harness.scrolledOnceTo({}), "one line has nowhere to scroll down");
};

auto tHostFontChange =
    test("TextEditor/aHostFontChangeKeepsTheScrollPositionInTheText") = []
{
    auto harness = ScrollHarness {shortLines(30)};
    auto& editor = harness.editor;
    auto& host = harness.host;

    if (!harness.measures())
        return;

    editor.setLineMetrics(std::nullopt);

    auto scrollToTheEndOfLargeText = [&]
    {
        host.setFontPointSize(40.f);
        harness.scrollQuietlyTo({0.f, 9999.f});
    };

    auto movedToTheNewEnd = [&]
    { return harness.scrolledOnceTo(editor.getMaximumScrollPosition()); };

    scrollToTheEndOfLargeText();
    host.setFontPointSize(10.f);
    check(movedToTheNewEnd());

    const auto smallFont = host.getFont();

    scrollToTheEndOfLargeText();
    host.setFont(smallFont);
    check(movedToTheNewEnd());

    auto theme = Theme {};
    theme.set(ThemeKeys::font, smallFont);

    scrollToTheEndOfLargeText();
    host.setTheme(theme);
    check(movedToTheNewEnd());

    editor.setFont(smallFont);
    harness.scrollQuietlyTo({0.f, 9999.f});
    const auto end = editor.getScrollPosition();

    host.setFontPointSize(5.f);
    check(harness.stayedAt(end), "a font of its own keeps its lines");
};

auto tNoWidthForAWhile =
    test("TextEditor/losingItsWidthForAWhileKeepsTheScrollPosition") = []
{
    auto words = std::string {};
    for (auto word = 0; word < 100; ++word)
        words += "aaaa ";

    auto harness = ScrollHarness {words};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    const auto shown = Rect {0.f, 0.f, 60.f, 100.f};
    const auto position = Point {0.f, 170.f};

    editor.setBounds(shown);
    harness.scrollQuietlyTo(position);
    check(harness.stayedAt(position));

    for (const auto& hidden: {Rect {0.f, 0.f, 0.f, 100.f}, Rect {}})
    {
        editor.setBounds(hidden);
        check(harness.stayedAt(position));
        check(editor.getMaximumScrollPosition().y >= position.y);

        editor.setBounds(shown);
        check(harness.stayedAt(position));
    }
};

auto tScrolledLines = test("TextEditor/scrolledLinesAreDrawnAndClickedInPlace") = []
{
    auto harness = ScrollHarness {shortLines(30)};
    auto& editor = harness.editor;

    harness.scrollQuietlyTo({0.f, 110.f});

    if (harness.measures())
    {
        const auto glyphs = PaintedEditor {editor}.recorder.list.getGlyphs();

        check(glyphs.size() >= 6 && glyphs.size() <= 8, "only the lines in view");
        check(harness.penPositions(0).empty());
        check(isNear(glyphs[0].pen.y, 4 * lineHeight + baselineInLine - 110.f));
    }

    click(harness.host, {0.f, 5.f});
    check(editor.getCaretPosition() == 5 * bytesPerShortLine);
    check(harness.scrolledOnceTo({0.f, 100.f}), "the clicked line comes whole");
};

auto tSelectingScrolls =
    test("TextEditor/draggingPastAnEdgeScrollsAsThePointerMoves") = []
{
    auto harness = ScrollHarness {shortLines(30)};
    auto& editor = harness.editor;

    harness.scrollQuietlyTo({0.f, 200.f});
    harness.host.mouseDown(mouseAt({0.f, 50.f}));
    check(harness.stayedAt({0.f, 200.f}));

    harness.host.mouseDragged(mouseAt({0.f, -10.f}));
    check(harness.scrolledOnceTo({0.f, 180.f}));
    harness.host.mouseDragged(mouseAt({0.f, -10.f}));
    check(harness.scrolledOnceTo({0.f, 160.f}));
    check(editor.getSelectedText() == "a\na\na\na\n");

    harness.host.mouseDragged(mouseAt({0.f, 110.f}));
    check(harness.scrolledOnceTo({0.f, 180.f}));
    check(editor.getSelectedText() == "a\n");
};

auto tWheelScrolls = test("TextEditor/theWheelScrollsUntilTheParentShould") = []
{
    auto harness = ScrollHarness {shortLines(30)};
    auto& editor = harness.editor;
    editor.setCaretPosition(0);

    check(!harness.wheel({0.f, 30.f}), "already at the top");
    check(harness.stayedAt({}));

    check(harness.wheel({0.f, -30.f}));
    check(harness.scrolledOnceTo({0.f, 30.f}), "points as they come");
    check(harness.wheel({0.f, -2.f}, false));
    check(harness.scrolledOnceTo({0.f, 110.f}), "two lines of forty");
    check(editor.getCaretPosition() == 0, "the caret stays behind");

    check(harness.wheel({0.f, -9999.f}));
    check(harness.scrolledOnceTo({0.f, 500.f}));
    check(!harness.wheel({0.f, -30.f}) && harness.stayedAt({0.f, 500.f}));

    editor.setScrollsByWheel(false);
    check(!harness.wheel({0.f, 30.f}) && harness.stayedAt({0.f, 500.f}));

    editor.setScrollsByWheel(true);
    editor.setMultiLine(false);
    harness.scrolls = 0;
    check(!harness.wheel({0.f, -30.f}) && harness.scrolls == 0);
};

auto tPageKeys = test("TextEditor/pageKeysMoveTheCaretAndTheViewTogether") = []
{
    auto harness = ScrollHarness {shortLines(30)};
    auto& editor = harness.editor;
    const auto pageUp = keyOf(KeyCode::PageUp);
    const auto pageDown = keyOf(KeyCode::PageDown);

    const auto caretIsOnLine = [&](int line)
    { return editor.getCaretPosition() == line * bytesPerShortLine; };

    editor.setCaretPosition(0);

    harness.press(pageDown);
    check(caretIsOnLine(4) && harness.scrolledOnceTo({0.f, 80.f}));
    harness.press(pageDown);
    check(caretIsOnLine(8) && harness.scrolledOnceTo({0.f, 160.f}));

    harness.press(shifted(KeyCode::PageDown));
    check(caretIsOnLine(12) && harness.scrolledOnceTo({0.f, 240.f}));
    check(editor.getSelectedText() == "a\na\na\na\n");

    harness.press(pageUp);
    check(caretIsOnLine(4) && !editor.hasSelection(), "from the selection's start");
    check(harness.scrolledOnceTo({0.f, 80.f}));

    harness.press(pageUp);
    check(caretIsOnLine(0) && harness.scrolledOnceTo({}));

    harness.putCaretOnLine(28);
    harness.scrolls = 0;
    harness.press(pageDown);
    check(editor.getCaretPosition() == (int) editor.getText().size());
    check(harness.scrolledOnceTo({0.f, 500.f}));

    editor.setMultiLine(false);
    check(!editor.keyDown(pageUp) && !editor.keyDown(pageDown));
};

auto tPageKeysKeepTheirPlace =
    test("TextEditor/pageKeysKeepTheirPlaceThroughShorterLines") = []
{
    const auto fourLongLines = std::string {"aaaaaa\naaaaaa\naaaaaa\naaaaaa\n"};
    auto harness = ScrollHarness {fourLongLines + "a\n" + fourLongLines};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    const auto shortLine = (int) fourLongLines.size();

    editor.setCaretPosition(5);
    harness.press(keyOf(KeyCode::PageDown));
    check(editor.getCaretPosition() == shortLine + 1);

    harness.press(keyOf(KeyCode::DownArrow));
    check(editor.getCaretPosition() == shortLine + 2 + 5);

    harness.press(keyOf(KeyCode::UpArrow));
    harness.press(keyOf(KeyCode::PageUp));
    check(editor.getCaretPosition() == 5);
};

auto tScrollbar = test("TextEditor/aThumbShowsWhereATallTextIs") = []
{
    auto harness = ScrollHarness {shortLines(10)};
    auto& editor = harness.editor;
    editor.giveAwayKeyboardFocus();

    const auto shapeCount = [&] { return PaintedEditor {editor}.shapes().size(); };
    const auto thumbIsAt = [&](float y)
    {
        const auto thumb = PaintedEditor {editor}.lastShape();

        return isNear(thumb.x, 596.f) && isNear(thumb.y, y) && isNear(thumb.h, 50.f);
    };

    check(shapeCount() == 2, "a track and a thumb");
    check(thumbIsAt(0.f));

    editor.setScrollPosition({0.f, 50.f});
    check(thumbIsAt(25.f));
    editor.setScrollPosition({0.f, 100.f});
    check(thumbIsAt(50.f));

    editor.setDrawsScrollbar(false);
    check(shapeCount() == 0);

    editor.setDrawsScrollbar(true);
    editor.setText(shortLines(linesInBox));
    check(shapeCount() == 0, "none for a text that fits");
};

auto tUnwrappedScrollsBothWays =
    test("TextEditor/unwrappedTextScrollsAcrossAndDown") = []
{
    auto text = std::string {};
    for (auto line = 0; line < 20; ++line)
        text += wideText + "\n";

    auto harness = ScrollHarness {text + wideText};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    editor.setWrapsLines(false);

    const auto end = Point {harness.widthOf(wideText) - 600.f, 320.f};
    check(harness.isAt(editor.getMaximumScrollPosition(), end));

    editor.setCaretPosition((int) editor.getText().size());
    check(harness.scrolledOnceTo(end), "both ways in one report");

    check(harness.wheel({40.f, 30.f}));
    check(harness.scrolledOnceTo(end - Point {40.f, 30.f}));
    check(harness.wheel({-9999.f, 0.f}));
    check(!harness.wheel({-10.f, 0.f}), "no further across");
};

auto tSingleLineScroll = test("TextEditor/aSingleLineReportsItsScrollToo") = []
{
    auto harness = GeometryHarness {wideText};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    auto scrolls = 0;
    editor.onScroll = [&](Point) { ++scrolls; };

    const auto furthest = harness.widthOf(wideText) - (300.f - 12.f);
    editor.setCaretPosition((int) wideText.size());

    check(scrolls == 1 && isNear(editor.getScrollPosition().x, furthest, 0.1f));
    check(isNear(editor.getMaximumScrollPosition().x, furthest, 0.1f));

    editor.setScrollPosition({20.f, 50.f});
    check(scrolls == 2 && editor.getScrollPosition() == Point {20.f, 0.f});
};

auto tUndoRestoresEveryState =
    test("TextEditor/undoAndRedoGoThroughTheSameTexts") = []
{
    struct State
    {
        bool operator==(const State&) const = default;

        std::string text;
        int caret = 0;
    };

    auto harness = MultiLineHarness {"one two three"};
    auto& editor = harness.editor;

    auto state = [&] { return State {editor.getText(), editor.getCaretPosition()}; };

    editor.setCaretPosition(4);
    auto states = Vector<State> {state()};

    typeEach(harness, "abc");
    states.add(state());

    harness.press(keyOf(KeyCode::Delete));
    harness.press(keyOf(KeyCode::ForwardDelete));
    harness.press(keyOf(KeyCode::Delete));
    harness.press(keyOf(KeyCode::ForwardDelete));
    check(editor.getText() == "one ao three");
    states.add(state());

    harness.press(shifted(KeyCode::RightArrow));
    typeEach(harness, "xyz");
    check(editor.getText() == "one axyz three");
    states.add(state());

    harness.press(keyOf(KeyCode::Return));
    states.add(state());

    for (const auto* text:
         {"caf\u00E9 au lait", "caf\u00E8 au lait", "", "aaa", "aa"})
    {
        editor.applyEdit(text, (int) std::string_view {text}.size());
        states.add(state());
    }

    for (auto index = states.size() - 2; index >= 0; --index)
    {
        editor.undo();
        check(editor.getText() == states[index].text);
    }

    check(state() == states[0] && !editor.canUndo());

    for (auto index = 1; index < states.size(); ++index)
    {
        editor.redo();
        check(editor.getText() == states[index].text);
    }

    check(state() == states.back() && !editor.canRedo());
};

auto tUndoIsBounded = test("TextEditor/theOldestStepsAreDroppedPastTheLimit") = []
{
    constexpr auto megabyte = std::size_t {1024 * 1024};

    auto filledWith = [](char c) { return std::string(5 * megabyte, c); };
    auto editor = TextEditor {};

    for (auto c: {'a', 'b', 'c', 'd', 'e'})
        editor.applyEdit(filledWith(c), 0);

    for (auto c: {'d', 'c', 'b'})
    {
        check(editor.canUndo());
        editor.undo();
        check(editor.getText() == filledWith(c));
    }

    check(!editor.canUndo());

    for (auto c: {'c', 'd', 'e'})
    {
        editor.redo();
        check(editor.getText() == filledWith(c));
    }

    check(!editor.canRedo());

    const auto overTheLimit = std::string(20 * megabyte, 'x');
    editor.setText(overTheLimit);
    editor.applyEdit("a", 1);
    check(editor.canUndo(), "the latest step is kept, whatever its size");
    editor.undo();
    check(editor.getText() == overTheLimit);

    editor.redo();
    editor.applyEdit("b", 1);
    editor.undo();
    check(editor.getText() == "a" && !editor.canUndo());
};

auto tLineEndingsAcrossSteps =
    test("TextEditor/aLineEndingMadeInTwoStepsIsOneLineFeedInBoth") = []
{
    auto editor = TextEditor {};

    editor.applyEdit("a\r", 2);
    editor.applyEdit("a\r\n", 3);
    editor.applyEdit("a\r\nb", 4);
    editor.undo();
    editor.setMultiLine(true);
    check(editor.getText() == "a\n" && editor.getCaretPosition() == 2);

    editor.redo();
    check(editor.getText() == "a\nb" && editor.getCaretPosition() == 3);

    for (auto step = 0; step < 2; ++step)
    {
        editor.undo();
        check(editor.getText() == "a\n" && editor.getCaretPosition() == 2);
    }

    editor.undo();
    check(editor.getText().empty() && !editor.canUndo());
};

auto tDrawnTextIsCurrent = test("TextEditor/everyChangeOfTextIsDrawn") = []
{
    auto harness = MultiLineHarness {"aa"};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    auto draws = [&](int onFirstLine, int onSecondLine = 0)
    {
        return harness.penPositions(0).size() == onFirstLine
               && harness.penPositions(1).size() == onSecondLine;
    };

    check(draws(2));

    editor.applyEdit("aaa\naa", 6);
    check(draws(3, 2), "applyEdit");

    editor.undo();
    check(draws(2), "undo");

    editor.redo();
    check(draws(3, 2), "redo");

    harness.press(keyOf(KeyCode::Delete));
    check(draws(3, 1), "a key");

    editor.setText("a");
    check(draws(1), "setText");

    editor.setPlaceholder("pppp");
    check(draws(1), "a placeholder behind text");

    editor.setText({});
    check(draws(4), "the placeholder");

    editor.setPlaceholder("pp\nppp");
    check(draws(2, 3), "another placeholder");

    harness.press(typed("a"));
    check(draws(1), "text over the placeholder");

    editor.setPasswordCharacter("*");
    editor.setText("ab\r\ncdef");
    PaintedEditor {editor};
    editor.setPasswordCharacter({});
    check(draws(2, 4), "a password shown again");

    editor.setMultiLine(false);
    editor.setText("a\r\nbbb");
    PaintedEditor {editor};
    editor.setMultiLine(true);
    check(draws(1, 3), "line endings made line feeds");
};

auto tLinesFollowTheHost = test("TextEditor/aHostsFontOrAnotherHostWrapsAgain") = []
{
    auto harness = MultiLineHarness {"aaaa bbbb"};
    auto other = TextEditorHarness {};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    const auto points = harness.host.getFont().pointSize;
    auto isWrapped = [&] { return harness.penPositions(1).size() == 4; };

    harness.fitWidthTo("aaaa bbbb");
    check(!isWrapped());

    harness.host.setFontPointSize(points * 1.5f);
    check(isWrapped());

    other.root.addAndMakeVisible(editor);
    check(!isWrapped(), "a host with a smaller font");

    other.root.removeChildComponent(editor);
    PaintedEditor {editor};
    harness.root.addAndMakeVisible(editor);
    check(isWrapped(), "and back, after none");

    harness.host.setFontPointSize(points);
    check(!isWrapped());
};

auto tOffScreenFragments =
    test("TextEditor/onlyTheTextNearTheBoxIsDrawnOfALongLine") = []
{
    auto text = std::string {};
    for (auto index = 0; index < 2000; ++index)
        text += "word ";

    auto harness = MultiLineHarness {text};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    editor.setWrapsLines(false);
    editor.setCaretPosition(0);

    const auto furthest = editor.getMaximumScrollPosition().x;
    const auto mostGlyphs = (int) (4000.f / harness.widthOf("word ") * 4.f);
    check(mostGlyphs < 4000, "half of the line's glyphs");

    for (auto scroll: {0.f, furthest * 0.5f, furthest})
    {
        editor.setScrollPosition({scroll, 0.f});
        const auto pens = harness.penPositions(0);

        check(!pens.empty() && pens.size() < mostGlyphs);
        check(scroll == 0.f ? isNear(pens[0], 0.f) : pens[0] < 0.f);
        check(pens.back() > (scroll == furthest ? 560.f : 600.f));

        harness.clickAt(300.f, 0);
        check(std::abs(harness.caretRect().x - 300.f) < harness.widthOf("w"));
    }

    editor.selectAll();
    editor.setScrollPosition({furthest * 0.5f, 0.f});
    const auto selection = PaintedEditor {editor}.shapes()[0].rect;
    check(selection.x <= 0.f && selection.right() >= 600.f);
};

namespace
{
bool selects(const TextEditor& editor, int anchor, int caret)
{
    return editor.getSelectionAnchor() == anchor
           && editor.getCaretPosition() == caret
           && editor.hasSelection() == (anchor != caret);
}

struct SelectionReports
{
    explicit SelectionReports(TextEditor& editorToUse)
        : editor(editorToUse)
    {
        editor.onSelectionChange = [this]
        {
            ++count;
            anchor = editor.getSelectionAnchor();
            caret = editor.getCaretPosition();
        };
    }

    // Whether everything since the last call was one change, ending there.
    bool changedOnceTo(int expectedAnchor, int expectedCaret)
    {
        return std::exchange(count, 0) == 1 && anchor == expectedAnchor
               && caret == expectedCaret
               && selects(editor, expectedAnchor, expectedCaret);
    }

    bool stayed() { return std::exchange(count, 0) == 0; }

    TextEditor& editor;
    int count = 0;
    int anchor = 0;
    int caret = 0;
};
} // namespace

auto tSetSelection = test("TextEditor/aSetSelectionIsClampedToWholeCharacters") = []
{
    auto harness = TextEditorHarness {accented};
    auto& editor = harness.editor;
    const auto end = (int) accented.size();

    check(selects(editor, end, end), "without a selection the anchor is the caret");

    editor.setSelection(1, 3);
    check(selects(editor, 1, 3));
    check(editor.getSelectedText() == "af");

    editor.setSelection(-5, 99);
    check(selects(editor, 0, end));

    editor.setSelection(99, -5);
    check(selects(editor, end, 0));
    check(editor.getSelectedText() == accented);

    editor.setSelection(end - 1, 0);
    check(selects(editor, end - 2, 0), "the anchor is never inside the accent");

    editor.setSelection(0, end - 1);
    check(selects(editor, 0, end - 2), "nor is the caret");

    editor.setSelection(2, 2);
    check(selects(editor, 2, 2));
};

auto tSetSelectionExtends =
    test("TextEditor/aSetSelectionIsExtendedFromItsAnchor") = []
{
    auto harness = TextEditorHarness {"abcdef"};
    auto& editor = harness.editor;

    editor.setSelection(4, 2);
    harness.press(shifted(KeyCode::LeftArrow));
    check(selects(editor, 4, 1));

    for (auto press = 0; press < 4; ++press)
        harness.press(shifted(KeyCode::RightArrow));

    check(selects(editor, 4, 5), "past the anchor to its other side");

    editor.setSelection(2, 4);
    harness.press(shifted(KeyCode::RightArrow));
    check(selects(editor, 2, 5));
};

auto tSetSelectionAndEdits =
    test("TextEditor/aSetSelectionIsReplacedByTypingAndPutBackByUndo") = []
{
    auto harness = TextEditorHarness {"abcdef"};
    auto& editor = harness.editor;

    editor.setSelection(4, 1);
    check(!editor.canUndo());

    harness.press(typed("Z"));
    check(editor.getText() == "aZef");
    check(selects(editor, 2, 2));

    editor.setSelection(0, 3);
    check(editor.canUndo() && editor.getText() == "aZef");

    editor.undo();
    check(editor.getText() == "abcdef");
    check(selects(editor, 4, 1), "with its direction");

    editor.setSelection(0, 0);
    check(editor.canRedo());

    editor.redo();
    check(editor.getText() == "aZef");
};

auto tSetSelectionEndsTyping =
    test("TextEditor/aSetSelectionEndsTheRunOfTyping") = []
{
    auto harness = TextEditorHarness {};
    auto& editor = harness.editor;

    typeEach(harness, "ab");
    editor.setSelection(0, 1);
    editor.setSelection(2, 2);
    typeEach(harness, "cd");

    editor.undo();
    check(editor.getText() == "ab");

    editor.redo();
    editor.undo();
    editor.undo();
    check(editor.getText().empty());

    typeEach(harness, "ab");
    editor.setSelection(2, 2);
    typeEach(harness, "cd");

    editor.undo();
    check(editor.getText().empty(), "setting what is already there ends nothing");
};

auto tSetSelectionUnfocused =
    test("TextEditor/aSelectionIsSetReadOnlyAndWithoutFocus") = []
{
    auto harness = TextEditorHarness {"abcdef"};
    auto& editor = harness.editor;
    const auto shapesDrawn = [&] { return PaintedEditor {editor}.shapes().size(); };

    editor.setReadOnly(true);
    editor.setSelection(1, 3);
    check(selects(editor, 1, 3));

    auto reports = SelectionReports {editor};
    editor.giveAwayKeyboardFocus();
    check(reports.changedOnceTo(3, 3), "losing focus leaves only the caret");

    const auto unselected = shapesDrawn();

    editor.setSelection(5, 2);
    check(reports.changedOnceTo(5, 2));
    check(!editor.hasKeyboardFocus());
    check(editor.getSelectedText() == "cde");
    check(shapesDrawn() == unselected, "drawn only with focus");

    editor.grabKeyboardFocus();
    check(reports.stayed());
    check(selects(editor, 5, 2), "taking focus keeps it");
    check(editor.getText() == "abcdef");
};

auto tSelectionReports = test("TextEditor/eachSelectionChangeIsReportedOnce") = []
{
    auto harness = TextEditorHarness {"abcdef"};
    auto& editor = harness.editor;
    auto reports = SelectionReports {editor};

    editor.setCaretPosition(6);
    editor.setSelection(6, 99);
    editor.deselect();
    editor.setText("uvwxyz", true);
    harness.press(keyOf(KeyCode::RightArrow));
    check(reports.stayed(), "neither end moved");

    editor.setSelection(1, 4);
    check(reports.changedOnceTo(1, 4));

    editor.setSelection(1, 4);
    check(reports.stayed());

    editor.setSelection(4, 1);
    check(reports.changedOnceTo(4, 1), "the direction alone");

    editor.setSelection(3, 1);
    check(reports.changedOnceTo(3, 1), "the anchor alone");

    harness.press(typed("Z"));
    check(reports.changedOnceTo(2, 2));

    harness.press(keyOf(KeyCode::ForwardDelete));
    check(reports.stayed(), "a forward delete leaves the caret");

    harness.press(keyOf(KeyCode::Delete));
    check(reports.changedOnceTo(1, 1));

    editor.undo();
    check(reports.changedOnceTo(2, 2));

    editor.redo();
    check(reports.changedOnceTo(1, 1));

    harness.press(shifted(KeyCode::RightArrow));
    check(reports.changedOnceTo(1, 2));

    editor.deselect();
    check(reports.changedOnceTo(2, 2));

    editor.selectAll();
    check(reports.changedOnceTo(0, 3));

    editor.selectAll();
    check(reports.stayed());

    editor.applyEdit("hello", 1);
    check(reports.changedOnceTo(1, 1));

    editor.setText("hi");
    check(reports.changedOnceTo(2, 2));

    click(harness.host, {0.f, 15.f});
    check(reports.changedOnceTo(0, 0));

    editor.setPasswordCharacter("*");
    check(reports.stayed());

    editor.setSelection(2, 1);
    check(reports.changedOnceTo(2, 1));
};

auto tSelectionReportOrder =
    test("TextEditor/anEditReportsItsScrollThenSelectionThenText") = []
{
    auto harness = ScrollHarness {shortLines(30)};
    auto& editor = harness.editor;
    auto order = std::string {};
    auto isConsistent = true;

    const auto record = [&](const char* name)
    {
        order += name;
        isConsistent = isConsistent && editor.getText() == "x"
                       && selects(editor, 1, 1) && harness.isAt({});
    };

    editor.selectAll();
    editor.onScroll = [&](Point) { record("scroll "); };
    editor.onSelectionChange = [&] { record("selection "); };
    editor.onTextChange = [&](const std::string&) { record("text"); };

    harness.press(typed("x"));
    check(order == "scroll selection text");
    check(isConsistent);
};

auto tSelectionHandlerSelects =
    test("TextEditor/aSelectionHandlerMayChangeTheSelection") = []
{
    auto harness = TextEditorHarness {"abcdef"};
    auto& editor = harness.editor;
    auto calls = 0;

    editor.onSelectionChange = [&]
    {
        ++calls;
        editor.setSelection(0, 2);
    };

    editor.setCaretPosition(4);
    check(calls == 2);
    check(selects(editor, 0, 2));
};

auto tMultiLineSelection = test("TextEditor/aSelectionIsSetAcrossLines") = []
{
    auto harness = ScrollHarness {shortLines(30)};
    auto& editor = harness.editor;
    auto reports = SelectionReports {editor};
    const auto onLine = [](int line) { return line * bytesPerShortLine; };

    editor.setSelection(onLine(2), onLine(10));
    check(reports.changedOnceTo(onLine(2), onLine(10)));
    check(harness.scrolledOnceTo({0.f, 120.f}), "the caret's line is shown");

    editor.setSelection(onLine(10), onLine(3));
    check(harness.scrolledOnceTo({0.f, 60.f}));
    check(reports.changedOnceTo(onLine(10), onLine(3)));

    harness.press(shifted(KeyCode::DownArrow));
    check(reports.changedOnceTo(onLine(10), onLine(4)));

    harness.press(shifted(KeyCode::PageUp));
    check(reports.count == 1 && editor.getSelectionAnchor() == onLine(10));

    editor.setText("a\r\nb");
    editor.setSelection(0, 2);
    harness.press(typed("Z"));
    check(editor.getText() == "Zb");

    editor.setMultiLine(false);
    editor.setText("a\r\nb");
    editor.setSelection(4, 3);
    reports.count = 0;

    editor.setMultiLine(true);
    check(reports.changedOnceTo(3, 2), "line endings that move both ends");
};

auto tSelectionKeepsAffinity =
    test("TextEditor/settingTheSameCaretKeepsItsLineAtAWrap") = []
{
    auto harness = LineMoveHarness {"aaaa bbbb", "aaaa "};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    editor.setCaretPosition(0);
    harness.press(keyOf(KeyCode::End));

    const auto wrap = editor.getCaretPosition();
    check(harness.caretIsAt(5, 0));

    auto reports = SelectionReports {editor};

    editor.setSelection(wrap, wrap);
    check(harness.caretIsAt(wrap, 0));

    harness.press(keyOf(KeyCode::Home));
    harness.press(keyOf(KeyCode::End));
    reports.count = 0;

    editor.setSelection(2, wrap);
    check(harness.caretIsAt(wrap, 0));
    check(reports.changedOnceTo(2, wrap));

    editor.setSelection(0, 0);
    editor.setSelection(2, wrap);
    check(harness.caretIsAt(wrap, 1), "a moved caret starts the lower line");

    editor.setCaretPosition(wrap);
    reports.count = 0;
    harness.press(keyOf(KeyCode::Home));
    check(reports.stayed());
};

namespace
{
using eacp::Graphics::EditAction;

const auto address = std::string {"https://example.org/path"};
constexpr auto exampleStart = 8;
constexpr auto exampleEnd = 15;

struct EditorSelectingAllOnFocus : TextEditor
{
    using TextEditor::TextEditor;

    void mouseDown(const MouseEvent& event) override
    {
        wasFocused = hasKeyboardFocus();
        TextEditor::mouseDown(event);
    }

    void mouseUp(const MouseEvent& event) override
    {
        TextEditor::mouseUp(event);

        if (!wasFocused)
            selectAll();
    }

    bool wasFocused = false;
};

template <typename Editor = TextEditor>
struct EditMenuHarness
{
    explicit EditMenuHarness(std::string text = address)
        : editor(std::move(text))
    {
        host.setAnimationClockEnabled(false);
        host.setBounds({0.f, 0.f, 600.f, 100.f});
        host.setRootComponent(root);

        root.setBounds({0.f, 0.f, 600.f, 100.f});
        root.addAndMakeVisible(editor);
        editor.setBounds({0.f, 10.f, 600.f, 30.f});
    }

    // False on a machine where no font resolves.
    bool measures() const { return widthOf("a") > 0.f; }

    float widthOf(const std::string& text) const
    {
        return host.measureText(text, host.getFont());
    }

    Point pointAt(int position) const
    {
        return {editor.getPadding().left
                    + widthOf(editor.getText().substr(0, (std::size_t) position)),
                25.f};
    }

    Point pointIn(int character) const
    {
        const auto left = pointAt(character);
        const auto right = pointAt(character + 1);

        return {left.x + (right.x - left.x) * 0.25f, left.y};
    }

    eacp::Graphics::MouseEvent finger(Point position, int taps = 1) const
    {
        auto event = touchAt(position, time);
        event.clickCount = taps;

        return event;
    }

    void tap(Point position, int taps = 1)
    {
        time += 0.1;
        host.mouseDown(finger(position, taps));
        host.mouseUp(finger(position, taps));
    }

    void doubleTap(Point position)
    {
        tap(position, 1);
        tap(position, 2);
    }

    void hold(Point position, double seconds, bool fromTouch = true)
    {
        time += 0.1;
        host.mouseDown(pointerAt(position, time, fromTouch));
        host.advanceAnimations(seconds);
        time += seconds;
        host.mouseUp(pointerAt(position, time, fromTouch));
    }

    bool showsMenu() const { return host.getEditMenu().has_value(); }

    bool offers(const Vector<EditAction>& actions) const
    {
        auto expected = actions;

        if (!Clipboard::hasText())
            expected.removeAllMatches(EditAction::Paste);

        return showsMenu() && host.getEditMenu()->actions == expected;
    }

    ComponentHost host;
    Component root;
    Editor editor;
    double time = 10.0;
};

const auto caretActions =
    Vector<EditAction> {EditAction::Paste, EditAction::SelectAll};
const auto wordActions = Vector<EditAction> {
    EditAction::Cut, EditAction::Copy, EditAction::Paste, EditAction::SelectAll};
const auto wholeTextActions =
    Vector<EditAction> {EditAction::Cut, EditAction::Copy, EditAction::Paste};
} // namespace

auto tTapOpensEditMenu =
    test("TextEditor/aTapOnAFocusedEditorPlacesTheCaretAndOpensTheMenu") = []
{
    auto harness = EditMenuHarness {};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    harness.tap(harness.pointAt(3));
    check(editor.hasKeyboardFocus());
    check(selects(editor, 3, 3));
    check(!harness.showsMenu(), "the tap that focuses only places the caret");

    harness.tap(harness.pointAt(5));
    check(selects(editor, 5, 5));
    check(harness.offers(caretActions));

    const auto target = harness.host.getEditMenu()->target();
    check(isNear(target.x, harness.pointAt(5).x));
    check(target.y >= 10.f && target.bottom() <= 40.f, "the caret, in the host");
};

auto tDoubleTapSelectsWord =
    test("TextEditor/aDoubleTapSelectsTheWordAndOpensTheMenu") = []
{
    auto harness = EditMenuHarness {};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    harness.doubleTap(harness.pointIn(10));
    check(editor.hasKeyboardFocus());
    check(selects(editor, exampleStart, exampleEnd));
    check(harness.offers(wordActions));

    const auto target = harness.host.getEditMenu()->target();
    check(isNear(target.x, harness.pointAt(exampleStart).x));
    check(isNear(target.right(), harness.pointAt(exampleEnd).x, 0.1f));

    harness.doubleTap(harness.pointIn(6));
    check(selects(editor, 5, 8), "a run of punctuation");

    harness.doubleTap({590.f, 25.f});
    check(editor.getSelectedText() == "path", "past the end, the last word");

    editor.setText({});
    harness.doubleTap(harness.pointAt(0));
    check(selects(editor, 0, 0));
    check(harness.showsMenu() == Clipboard::hasText(), "nothing but a paste");
};

auto tLongPressSelectsWord =
    test("TextEditor/aLongPressSelectsTheWordAndOpensTheMenu") = []
{
    auto harness = EditMenuHarness {};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    harness.hold(harness.pointIn(10), 0.3);
    check(!editor.hasSelection(), "a short hold is a tap");

    editor.giveAwayKeyboardFocus();
    harness.hold(harness.pointIn(10), 0.6);

    check(editor.hasKeyboardFocus());
    check(selects(editor, exampleStart, exampleEnd), "the release leaves it");
    check(harness.offers(wordActions));
};

auto tMouseOpensNoMenu =
    test("TextEditor/theMouseNeitherOpensTheMenuNorSelectsAWord") = []
{
    auto harness = EditMenuHarness {};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    const auto position = harness.pointAt(10);

    click(harness.host, position);
    click(harness.host, position);
    click(harness.host, position, 2);
    check(selects(editor, 10, 10));

    harness.host.mouseDown(pointerAt(position, 20.0, false));
    check(!harness.host.isAnimating(), "no long press waits");

    harness.host.advanceAnimations(1.0);
    harness.host.mouseDragged(pointerAt(harness.pointAt(12), 21.0, false));
    harness.host.mouseUp(pointerAt(harness.pointAt(12), 21.1, false));

    check(selects(editor, 10, 12), "a drag still selects");
    check(!harness.showsMenu());
};

auto tTapInsideSelection =
    test("TextEditor/aTapOnTheSelectionOpensTheMenuThenPlacesTheCaret") = []
{
    auto harness = EditMenuHarness {};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    editor.grabKeyboardFocus();
    editor.setSelection(exampleStart, exampleEnd);

    harness.tap(harness.pointAt(10));
    check(selects(editor, exampleStart, exampleEnd), "kept");
    check(harness.offers(wordActions));

    harness.tap(harness.pointAt(10));
    check(selects(editor, 10, 10));
    check(!harness.showsMenu());

    editor.setSelection(exampleStart, exampleEnd);
    harness.tap(harness.pointAt(3));
    check(selects(editor, 3, 3), "a tap beside it places the caret at once");
    check(harness.offers(caretActions));

    editor.selectAll();
    harness.tap({590.f, 25.f});
    check(!editor.hasSelection(), "past the end is not on it");
};

auto tSystemClosesMenuFirst =
    test("TextEditor/aMenuTheSystemClosedForThisTapCountsAsOpen") = []
{
    auto harness = EditMenuHarness {};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    editor.grabKeyboardFocus();
    editor.setSelection(exampleStart, exampleEnd);
    harness.tap(harness.pointAt(10));
    check(harness.showsMenu());

    const auto nextTouch = harness.time + 0.1;
    harness.host.editMenuClosedBySystem(nextTouch + 0.01);
    check(!harness.showsMenu());

    harness.tap(harness.pointAt(10));
    check(selects(editor, 10, 10));
    check(!harness.showsMenu());

    editor.setSelection(exampleStart, exampleEnd);
    harness.tap(harness.pointAt(10));
    harness.host.editMenuClosedBySystem(harness.time + 0.01);

    harness.tap(harness.pointAt(10));
    check(selects(editor, exampleStart, exampleEnd), "closed before the touch");
    check(harness.showsMenu());
};

auto tSelectAllOnFocus =
    test("TextEditor/anEditorSelectingAllOnFocusOpensNoMenuUntilTheNextTap") = []
{
    auto harness = EditMenuHarness<EditorSelectingAllOnFocus> {};
    auto& editor = harness.editor;
    const auto end = (int) address.size();

    if (!harness.measures())
        return;

    harness.tap(harness.pointAt(10));
    check(selects(editor, 0, end));
    check(!harness.showsMenu());

    harness.tap(harness.pointAt(10));
    check(selects(editor, 0, end));
    check(harness.offers(wholeTextActions));

    harness.tap(harness.pointAt(10));
    check(selects(editor, 10, 10));

    editor.giveAwayKeyboardFocus();
    harness.doubleTap(harness.pointIn(10));
    check(selects(editor, exampleStart, exampleEnd), "only the word");
    check(harness.offers(wordActions));

    editor.selectAll();
    check(!harness.showsMenu(), "selecting from the app closes it");
};

auto tMenuActions = test("TextEditor/theMenusActionsEditTheText") = []
{
    const auto clipboard = EditorClipboardGuard {};
    auto harness = EditMenuHarness {};
    auto& editor = harness.editor;

    if (!harness.measures() || !clipboard.holds("other"))
        return;

    const auto choose = [&](EditAction action)
    { harness.host.chooseEditAction(action); };

    harness.doubleTap(harness.pointIn(10));
    choose(EditAction::Copy);
    check(Clipboard::getText() == "example");
    check(selects(editor, exampleStart, exampleEnd));
    check(!harness.showsMenu());

    harness.tap(harness.pointAt(0));
    choose(EditAction::Copy);
    check(harness.showsMenu(), "an action the menu lacks does nothing");

    choose(EditAction::SelectAll);
    check(selects(editor, 0, (int) address.size()));
    check(harness.offers(wholeTextActions), "and the menu is back");

    choose(EditAction::Cut);
    check(editor.getText().empty());
    check(Clipboard::getText() == address);
    check(!harness.showsMenu());

    harness.tap(harness.pointAt(0));
    check(harness.offers({EditAction::Paste}));

    choose(EditAction::Paste);
    check(editor.getText() == address);
    check(!harness.showsMenu());

    editor.undo();
    check(editor.getText().empty(), "one step");
};

auto tMenuActionsOffered =
    test("TextEditor/passwordsAndReadOnlyTextOfferLessInTheMenu") = []
{
    auto harness = EditMenuHarness {};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    editor.setPasswordCharacter("*");
    harness.doubleTap(harness.pointAt(1));
    check(selects(editor, 0, (int) address.size()), "no word shows in a password");
    check(harness.showsMenu() == Clipboard::hasText());
    check(!harness.showsMenu() || harness.offers({EditAction::Paste}));

    editor.setPasswordCharacter({});
    editor.setReadOnly(true);
    harness.doubleTap(harness.pointIn(10));
    check(harness.offers({EditAction::Copy, EditAction::SelectAll}));
};

auto tMenuCloses = test("TextEditor/typingScrollingOrLosingFocusClosesTheMenu") = []
{
    auto harness = EditMenuHarness {};
    auto& editor = harness.editor;

    if (!harness.measures())
        return;

    harness.tap(harness.pointAt(3));

    const auto open = [&]
    {
        harness.tap(harness.pointAt(3));
        return harness.showsMenu();
    };

    check(open());
    harness.host.keyDown(typed("x"));
    check(!harness.showsMenu(), "typing");

    check(open());
    harness.host.mouseWheel(mouseAt({300.f, 25.f}));
    check(!harness.showsMenu(), "the wheel");

    check(open());
    harness.host.mouseDown(harness.finger({300.f, 80.f}));
    check(!harness.showsMenu(), "a finger down anywhere");
    harness.host.mouseUp(harness.finger({300.f, 80.f}));

    check(open());
    editor.giveAwayKeyboardFocus();
    check(!harness.showsMenu(), "losing focus");

    harness.tap(harness.pointAt(3));
    check(open());
    harness.root.removeChildComponent(editor);
    check(!harness.showsMenu(), "leaving the tree");
};
