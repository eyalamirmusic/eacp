#pragma once

#include "../Component/Component.h"
#include "../Gestures/Gestures.h"
#include "EditorLines.h"
#include "ThemeKeys.h"
#include "TouchScroller.h"

#include <eacp/Core/Platform/Platform.h>

#include <optional>
#include <string>

namespace eacp::UI
{
class Label final : public Component
{
public:
    explicit Label(std::string textToUse = {});

    void setText(std::string newText);
    const std::string& getText() const;

    void setColour(const Color& colour);

    // Whichever of setColour and setThemeColour was called last is drawn.
    void setThemeColour(const ColourKey& key);

    void setJustification(Justification newJustification);

    // Unset, the label draws in the host's font.
    void setFont(const Font& font);

    // The host's font at another size or style.
    void setFontSize(float pointSize);
    void setFontStyle(FontStyle style);

    void paint(Graphics& g) override;

private:
    std::string text;
    std::optional<Color> colour;
    ColourKey colourKey = ThemeKeys::text;
    Justification justification = Justification::Left;

    std::optional<Font> font;
    std::optional<float> pointSize;
    std::optional<FontStyle> style;
};

class Button final : public Component
{
public:
    explicit Button(std::string textToUse = {});

    void setText(std::string newText);

    // Off by default: a momentary press.
    void setToggleable(bool shouldToggle);
    void setToggleState(bool shouldBeOn);
    bool getToggleState() const;

    void setAccentColour(const Color& colour);

    std::function<void()> onClick = [] {};

    void paint(Graphics& g) override;

    void mouseEnter(const MouseEvent&) override;
    void mouseExit(const MouseEvent&) override;
    void mouseDown(const MouseEvent&) override;
    void mouseUp(const MouseEvent& event) override;
    void mouseCancel(const MouseEvent&) override;

private:
    std::string text;
    std::optional<Color> accent;
    bool toggleable = false;
    bool toggledOn = false;
    bool down = false;
};

class Checkbox final : public Component
{
public:
    explicit Checkbox(std::string textToUse = {});

    void setText(std::string newText);
    const std::string& getText() const;

    void setChecked(bool shouldBeChecked, bool notify = false);
    bool isChecked() const;

    void setAccentColour(const Color& colour);

    std::function<void(bool)> onChange = [](bool) {};

    void paint(Graphics& g) override;

    void mouseEnter(const MouseEvent&) override;
    void mouseExit(const MouseEvent&) override;
    void mouseUp(const MouseEvent& event) override;

    // Space and Return toggle it; other keys are passed on.
    bool keyDown(const KeyEvent& event) override;

private:
    std::string text;
    std::optional<Color> accent;
    bool checked = false;
};

// Editable text, a single line by default. No input methods or right-to-left
// text.
class TextEditor : public Component
{
public:
    explicit TextEditor(std::string textToUse = {});

    // Return inserts an LF and never calls onReturnKey. CRLFs and CRs become LFs,
    // silently in the text already there. No effect with a password character.
    void setMultiLine(bool shouldBeMultiLine);
    bool isMultiLine() const;

    // For a multi-line editor, on by default. Off, a wide line scrolls with the
    // caret.
    void setWrapsLines(bool shouldWrapLines);
    bool getWrapsLines() const;

    // Where a multi-line editor may wrap.
    void setLineBreaker(EditorLines::LineBreaker breaker);

    // Moves the caret to the end, drops the selection and clears the undo history.
    void setText(std::string newText, bool notify = false);
    const std::string& getText() const;

    // The app's own edit, undone in one step. Never asks onBeforeEdit.
    void applyEdit(std::string newText, int newCaret, bool notify = false);

    // Shown dimmed while the text is empty; never returned by getText.
    void setPlaceholder(std::string newPlaceholder);

    void setReadOnly(bool shouldBeReadOnly);
    bool isReadOnly() const;

    void setFont(const Font& font);
    void setColour(const Color& colour);
    void setAccentColour(const Color& colour);

    // The panel and outline behind the text; on by default.
    void setDrawsFrame(bool shouldDrawFrame);
    bool getDrawsFrame() const;

    // From the editor's edges to the text; 6 points left and right by default.
    void setPadding(const Insets& paddingToUse);
    const Insets& getPadding() const;

    // In points, the baseline from the top of the line.
    struct LineMetrics
    {
        float height = 0.f;
        float baseline = 0.f;
    };

    // The line the text, caret and selection share, centred between the paddings,
    // or stacked from the top one in a multi-line editor. Unset, the default, the
    // text uses the font's own and a single line's bars fill the height.
    void setLineMetrics(std::optional<LineMetrics> metricsToUse);
    const std::optional<LineMetrics>& getLineMetrics() const;

    // Text wider than the padded width scrolls with the caret instead.
    void setJustification(Justification justificationToUse);
    Justification getJustification() const;

    // Drawn in place of every character; getText still returns the typed text.
    // Empty, the default, draws the text.
    void setPasswordCharacter(std::string mask);
    const std::string& getPasswordCharacter() const;

    // In bytes, clamped, and never inside a UTF-8 sequence.
    void setCaretPosition(int position);
    int getCaretPosition() const;

    // Each placed as setCaretPosition does, in either order. Scrolls to the caret,
    // as setCaretPosition does, and needs no focus; losing it drops the selection.
    void setSelection(int anchor, int caretPosition);

    // The end that stays when the selection is extended; the caret's own position
    // when nothing is selected.
    int getSelectionAnchor() const;

    // In points from the top-left of the text, clamped. Reported to onScroll.
    void setScrollPosition(Point newPosition);
    Point getScrollPosition() const;

    // Zero on an axis the text fits on, and down a single line.
    Point getMaximumScrollPosition() const;

    // For a multi-line editor, on by default. Off, the wheel goes to the parent.
    void setScrollsByWheel(bool shouldScrollByWheel);
    bool getScrollsByWheel() const;

    // For a multi-line editor taller than its box, on by default.
    void setDrawsScrollbar(bool shouldDrawScrollbar);
    bool getDrawsScrollbar() const;

    // Report onTextChange but never ask onBeforeEdit, which the keys do. Losing
    // focus, setText and a single line's Return clear the history.
    void undo();
    void redo();
    bool canUndo() const;
    bool canRedo() const;
    void clearUndo();

    // Apple: Command by line, Option by word. Standard: Control by word. The
    // default is the platform's own.
    enum class KeyMap
    {
        Apple,
        Standard
    };

    void setKeyMap(KeyMap keyMapToUse);
    KeyMap getKeyMap() const;

    void selectAll();
    void deselect();
    bool hasSelection() const;
    std::string getSelectedText() const;

    // What the clipboard keys do. cut and paste ask onBeforeEdit, which may delete
    // the editor. A password's characters are copied as typed.
    void cut();
    void copy() const;
    void paste();

    enum class EditKind
    {
        Typing,
        LineBreak,
        Paste,
        Cut,
        DeleteBackwards,
        DeleteForwards,
        DeleteWordBackwards,
        DeleteLineBackwards,
        DeleteLineForwards,
        Undo,
        Redo
    };

    // Before the editor's own handling; true consumes the key. May delete the
    // editor.
    std::function<bool(const KeyEvent&)> onKeyDown = [](const KeyEvent&)
    { return false; };

    // Before a user's edit, with the text going in (empty when deleting, undoing
    // or redoing); false refuses it. May delete the editor.
    std::function<bool(EditKind, const std::string&)> onBeforeEdit =
        [](EditKind, const std::string&) { return true; };

    std::function<void(const std::string&)> onTextChange = [](const std::string&) {};

    // Once for each change of the anchor or caret position, the setters' included.
    // After onScroll and before onTextChange. Must not delete the editor.
    std::function<void()> onSelectionChange = [] {};

    std::function<void(bool focused)> onFocusChange = [](bool) {};

    // Once for each change of the scroll position, setScrollPosition's included.
    // Must not delete the editor.
    std::function<void(Point)> onScroll = [](Point) {};

    std::function<void(const std::string&)> onReturnKey = [](const std::string&) {};
    std::function<void()> onEscapeKey = [] {};

    void paint(Graphics& g) override;
    void resized() override;
    void hostFontChanged() override;

    // False once it can move no further that way.
    bool mouseWheelMove(const MouseEvent& event) override;

    bool keyDown(const KeyEvent& event) override;

    // A touch focuses the editor when it lifts, and only if it was a tap. How it
    // selects and opens the edit menu: README.md, "Text editing".
    void mouseDown(const MouseEvent& event) override;
    void mouseDrag(const MouseEvent& event) override;
    void mouseUp(const MouseEvent& event) override;

    void focusGained() override;
    void focusLost() override;

    bool wantsTextInput() const override;

private:
    const Font& fontToDrawIn() const;

    // A character never reaches past a newline, even in invalid UTF-8.
    bool isInsideCharacter(int position) const;
    int nextCharacter(int from) const;
    int previousCharacter(int from) const;
    int nearestCaretPosition(int position) const;

    int previousWordStart(int from) const;
    int nextWordEnd(int from) const;

    int paragraphStart(int from) const;

    int wordDeleteStart(int from) const;
    int lineDeleteStart(int from) const;
    int lineDeleteEnd(int from) const;

    using Boundary = int (TextEditor::*)(int from) const;

    int selectionLeft() const;
    int selectionRight() const;

    struct SelectionEnds
    {
        bool operator==(const SelectionEnds&) const = default;

        int anchor = 0;
        int caret = 0;
    };

    void reportSelectionChange();

    enum class UndoRun
    {
        Typing,
        Deleting,
        None
    };

    // Puts `text` in place of `length` bytes.
    struct TextChange
    {
        int start = 0;
        int length = 0;
        std::string text;
    };

    static TextChange changeBetween(std::string_view from, std::string_view to);
    static void applyTo(std::string& content, const TextChange& change);

    TextChange inverseOf(const TextChange& change) const;
    void changeText(const TextChange& change);

    struct UndoStep
    {
        TextChange change;
        int caret = 0;
        int selectionStart = 0;
    };

    struct CaretPlace
    {
        int position = 0;
        EditorLines::Affinity affinity = EditorLines::Affinity::LowerLine;
    };

    void placeCaret(const CaretPlace& place);
    void placeCaret(const CaretPlace& place, bool extendSelection);
    void placeCaretLinesAway(int lineCountDown, bool extendSelection);

    // These scroll to the caret as well.
    void moveCaret(int position, bool extendSelection);
    void moveCaret(const CaretPlace& place, bool extendSelection);

    enum class VerticalDirection
    {
        Up,
        Down
    };

    void moveCaretVertically(VerticalDirection direction, bool extendSelection);
    void moveCaretByPage(VerticalDirection direction, bool extendSelection);
    int linesPerPage() const;

    // False once the editor is deleted, too: touch no member after it.
    bool allowsEdit(EditKind kind, const std::string& textGoingIn);

    void replaceSelection(const std::string& with, UndoRun run);
    void replaceRange(int left, int right, const std::string& with, UndoRun run);

    bool canDeleteTo(Boundary boundary) const;
    void deleteTo(Boundary boundary, EditKind kind);

    // Before the change is made.
    void recordEdit(UndoRun run, const TextChange& change);
    void addToLastStep(const TextChange& undoing);
    void dropStepsOverLimit();
    bool continuesLastRun(UndoRun run, const std::string& inserted) const;
    bool isStartOfNewWord(const std::string& inserted) const;
    void restoreLastStep(Vector<UndoStep>& from, Vector<UndoStep>& to);

    bool laysOutLines() const;
    std::string withLineEndingsToKeep(std::string incoming) const;

    // In the text and its undo history, once the editor lays out lines.
    void normalizeLineEndings();
    void normalizeLineEndings(Vector<UndoStep>& steps) const;

    // Laid out for the text shown and the current font and width, or while there is
    // no width, the last one.
    const EditorLines& upToDateLines() const;

    EditorLines::Line lineRange(int line) const;
    int lineCount() const;
    int caretLine() const;
    CaretPlace caretLineStart() const;
    CaretPlace caretLineEnd() const;

    CaretPlace positionAt(Point point) const;

    // An end of the text for a line above the first or below the last.
    CaretPlace placeOnLine(int line, float xInEditor) const;
    int positionInLine(int line, float x) const;
    int lineAtHeight(float y) const;

    struct VerticalSpan
    {
        float top = 0.f;
        float height = 0.f;
    };

    // Where a line of text is drawn, in the editor's own space.
    struct LinePlacement
    {
        float left = 0.f;
        float baseline = 0.f;
        VerticalSpan selection;
        VerticalSpan caret;
    };

    Rect contentArea() const;
    Rect textClip() const;

    struct LineSpan
    {
        int first = 0;
        int end = 0;
    };

    LineSpan visibleLines() const;

    LineMetrics lineBox() const;
    float lineWidth(int line) const;
    float lineLeft(int line) const;
    LinePlacement placeLine(int line) const;

    // From the line's left, where the drawn text puts the position.
    float xInLine(int line, int position) const;
    float xInFragment(const EditorLines::Fragment& fragment, int position) const;

    std::string_view laidOutText(int start, int end) const;

    // Letter spacing follows every run, so that widths add up.
    float widthOfLaidOut(std::string_view run) const;

    float caretLeftWithinClip(float left) const;

    void scrollToCaret();
    void limitScroll();
    void limitScrollOfLines();
    void changeScroll(Point newPosition);

    Point withinScrollLimits(Point wanted) const;
    Point nearestShowingCaret(Point scrolledTo) const;

    bool scrollsSideways() const;
    float scrollableWidth() const;
    float heightOfLines() const;

    void paintText(Graphics& g) const;
    void paintScrollbar(Graphics& g) const;
    void paintLine(Graphics& g, int line) const;

    // Empty when nothing on the line is selected.
    std::optional<Rect> selectionOnLine(int line) const;
    Rect caretRect() const;

    bool isOverSelection(Point point) const;
    SelectionEnds wordAt(int position) const;
    void selectWordAt(Point point);

    void openEditMenu();
    void closeEditMenu();
    Vector<eacp::Graphics::EditAction> availableEditActions() const;
    void perform(eacp::Graphics::EditAction action);

    // In the coordinates of the host's view.
    Rect editMenuTarget() const;

    bool handleClipboardKey(const KeyEvent& event);
    bool handleShortcutKey(const KeyEvent& event);
    bool handleTextEndKey(const KeyEvent& event);
    bool handleLineKey(const KeyEvent& event);
    bool handleWholeLineKey(const KeyEvent& event);
    bool handleWordKey(const KeyEvent& event);
    bool handleUndoKey(const KeyEvent& event);
    void handleReturnKey();

    std::string displayedPrefix(int bytes) const;
    std::string displayed() const;

    bool showsPlaceholder() const;
    std::string shownText() const;

    std::string text;
    std::string placeholder;
    std::string passwordCharacter;

    std::optional<Color> colour;
    std::optional<Color> accent;
    std::optional<Font> font;

    int caret = 0;
    int selectionStart = 0;
    SelectionEnds reportedSelection;
    EditorLines::Affinity caretAffinity = EditorLines::Affinity::LowerLine;

    // In the editor's space before scrolling, until the caret moves another way.
    std::optional<float> verticalMoveX;

    // What a width measured for the lines depends on.
    struct MeasuredWith
    {
        const ComponentHost* host = nullptr;
        float scale = 0.f;
        Font font;
    };

    mutable EditorLines lines;
    mutable MeasuredWith linesMeasuredWith;
    mutable bool shownTextChanged = true;

    Vector<UndoStep> undoSteps;
    Vector<UndoStep> redoSteps;
    UndoRun lastRun = UndoRun::None;
    int caretAfterLastEdit = 0;

    KeyMap keyMap = Platform::isApple() ? KeyMap::Apple : KeyMap::Standard;

    Insets padding {0.f, 6.f, 0.f, 6.f};
    std::optional<LineMetrics> lineMetrics;
    Justification justification = Justification::Left;

    Point scrollPosition;
    bool scrollsByWheel = true;
    bool drawsScrollbar = true;
    bool multiLine = false;
    bool wrapsLines = true;
    bool readOnly = false;
    bool drawsFrame = true;

    bool touchBeganFocused = false;
    LongPressGesture longPress {*this};
};

// A vertical slider runs bottom to top.
class Slider final : public Component
{
public:
    enum class Orientation
    {
        Horizontal,
        Vertical
    };

    explicit Slider(Orientation orientationToUse = Orientation::Horizontal);

    // 0 to 1, clamped.
    void setValue(float newValue, bool notify = false);
    float getValue() const;

    // Where a double-click puts the value; unset, a double-click is a press.
    void setDefaultValue(std::optional<float> newDefault);
    const std::optional<float>& getDefaultValue() const;

    void setAccentColour(const Color& colour);

    std::function<void(float)> onValueChange = [](float) {};

    // One onDragEnd for every onDragStart; a double-click reset is a pair too.
    std::function<void()> onDragStart = [] {};
    std::function<void()> onDragEnd = [] {};

    void paint(Graphics& g) override;

    void mouseEnter(const MouseEvent&) override;
    void mouseExit(const MouseEvent&) override;
    void mouseDown(const MouseEvent& event) override;
    void mouseDrag(const MouseEvent& event) override;
    void mouseUp(const MouseEvent&) override;

    // Claims a touch moving along the track. A cancelled press restores the
    // value it started from.
    bool claimsTouchDrag(const MouseEvent& event) override;
    void mouseCancel(const MouseEvent&) override;

private:
    void setValueFromPosition(Point position);

    Orientation orientation;
    float value = 0.5f;
    float valueAtDragStart = 0.5f;
    std::optional<float> defaultValue;
    std::optional<Color> accent;
    bool dragging = false;
};

// A rotary control, turned by dragging vertically.
class Knob final : public Component
{
public:
    Knob();

    // 0 to 1, clamped.
    void setValue(float newValue, bool notify = false);
    float getValue() const;

    void setDefaultValue(std::optional<float> newDefault);
    const std::optional<float>& getDefaultValue() const;

    void setAccentColour(const Color& colour);

    std::function<void(float)> onValueChange = [](float) {};

    std::function<void()> onDragStart = [] {};
    std::function<void()> onDragEnd = [] {};

    void paint(Graphics& g) override;
    void resized() override;

    void mouseEnter(const MouseEvent&) override;
    void mouseExit(const MouseEvent&) override;
    void mouseDown(const MouseEvent& event) override;
    void mouseDrag(const MouseEvent& event) override;
    void mouseUp(const MouseEvent&) override;

    // Claims a touch moving vertically, even inside a ScrollPanel.
    bool claimsTouchDrag(const MouseEvent& event) override;
    void mouseCancel(const MouseEvent&) override;

private:
    void rebuildTrack();
    void rebuildArc();

    float value = 0.5f;
    float valueAtDragStart = 0.5f;
    std::optional<float> defaultValue;
    std::optional<Color> accent;
    bool dragging = false;

    PathShape track {*this};
    PathShape arc {*this};
};

// Scrolls a taller content component vertically, by the wheel or by touch.
// A touch drag cancels a press on the content; see TouchScroller.
class ScrollPanel final : public Component
{
public:
    ScrollPanel();

    // Not owned. The panel sets its width; the caller sets its height.
    void setContent(Component& newContent);

    void setScrollPosition(float newOffset);
    float getScrollPosition() const;

    bool isFlinging() const;

    void paint(Graphics& g) override;
    void paintOverChildren(Graphics& g) override;

    // Shrinking keeps the focused component in view.
    void resized() override;
    bool mouseWheelMove(const MouseEvent& event) override;

    void mouseDown(const MouseEvent& event) override;
    void mouseDrag(const MouseEvent& event) override;
    void mouseUp(const MouseEvent& event) override;
    void mouseCancel(const MouseEvent&) override;

    bool interceptsTouch(const MouseEvent& event) override;
    bool claimsTouchDrag(const MouseEvent& event) override;
    bool advanceAnimation(double seconds) override;

private:
    float maximumScroll() const;
    void keepFocusedInView();

    Component* content = nullptr;
    float scrollOffset = 0.f;
    float lastHeight = 0.f;

    TouchScrolling touchScroll {*this};
};
} // namespace eacp::UI
