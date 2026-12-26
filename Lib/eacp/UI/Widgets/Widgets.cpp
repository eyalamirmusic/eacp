#include "Widgets.h"

#include "../Host/ComponentHost.h"

#include <eacp/Core/App/Clipboard.h>
#include <eacp/Core/Utils/Strings.h>

#include <algorithm>
#include <cmath>

namespace eacp::UI
{
namespace
{
constexpr auto caretWidth = 1.5f;

Point wheelStepInPoints(const MouseEvent& event)
{
    constexpr auto pointsPerWheelLine = 40.f;

    if (event.preciseWheel)
        return event.wheelDelta;

    return {event.wheelDelta.x * pointsPerWheelLine,
            event.wheelDelta.y * pointsPerWheelLine};
}

// Along the right of the area; both proportions run from 0 to 1.
void paintVerticalScrollbar(Graphics& g,
                            const Theme& theme,
                            const Rect& area,
                            float visibleProportion,
                            float scrolledProportion)
{
    constexpr auto trackWidth = 4.f;
    constexpr auto shortestThumb = 24.f;

    auto track = area.fromRight(trackWidth);
    auto thumbHeight = std::max(shortestThumb, area.h * visibleProportion);
    auto thumbY = area.y + (area.h - thumbHeight) * scrolledProportion;

    g.setColour(theme.get(ThemeKeys::outline));
    g.fillRoundedRect(track, trackWidth * 0.5f);

    g.setColour(theme.get(ThemeKeys::dimText));
    g.fillRoundedRect({track.x, thumbY, trackWidth, thumbHeight}, trackWidth * 0.5f);
}
} // namespace

Label::Label(std::string textToUse)
    : text(std::move(textToUse))
{
}

void Label::setText(std::string newText)
{
    text = std::move(newText);
    repaint();
}

void Label::setColour(const Color& colourToUse)
{
    colour = colourToUse;
    repaint();
}

void Label::setThemeColour(const ColourKey& key)
{
    colourKey = key;
    colour.reset();
    repaint();
}

void Label::setJustification(Justification newJustification)
{
    justification = newJustification;
    repaint();
}

void Label::setFont(const Font& fontToUse)
{
    font = fontToUse;
    repaint();
}

void Label::setFontSize(float pointSizeToUse)
{
    pointSize = pointSizeToUse;
    repaint();
}

void Label::setFontStyle(FontStyle styleToUse)
{
    style = styleToUse;
    repaint();
}

void Label::paint(Graphics& g)
{
    if (font.has_value())
        g.setFont(*font);

    if (pointSize.has_value())
        g.setFontSize(*pointSize);

    if (style.has_value())
        g.setFontStyle(*style);

    g.setColour(colour ? *colour : getHostTheme().get(colourKey));
    g.drawText(text, getLocalBounds(), justification);
}

Button::Button(std::string textToUse)
    : text(std::move(textToUse))
{
    setInterceptsMouseClicks(true);
    setMouseCursor(eacp::Graphics::MouseCursor::PointingHand);
}

void Button::setText(std::string newText)
{
    text = std::move(newText);
    repaint();
}

void Button::setToggleable(bool shouldToggle)
{
    toggleable = shouldToggle;
    repaint();
}

void Button::setToggleState(bool shouldBeOn)
{
    if (toggledOn == shouldBeOn)
        return;

    toggledOn = shouldBeOn;
    repaint();
}

void Button::setAccentColour(const Color& colour)
{
    accent = colour;
    repaint();
}

void Button::paint(Graphics& g)
{
    const auto& theme = getHostTheme();
    auto area = getLocalBounds();
    auto corner = theme.get(ThemeKeys::buttonCorner);

    g.setColour(toggledOn ? accent.value_or(theme.get(ThemeKeys::accent))
                          : theme.get(ThemeKeys::panel));
    g.fillRoundedRect(area, corner);

    if (down)
    {
        g.setColour(theme.get(ThemeKeys::pressed));
        g.fillRoundedRect(area, corner);
    }
    else if (isMouseOver())
    {
        g.setColour(theme.get(ThemeKeys::hover));
        g.fillRoundedRect(area, corner);
    }

    g.setColour(theme.get(ThemeKeys::outline));
    g.drawRoundedRect(area, corner);

    g.setColour(theme.get(toggledOn ? ThemeKeys::accentText : ThemeKeys::text));
    g.drawText(text, area, Justification::Centred);
}

void Button::mouseEnter(const MouseEvent&)
{
    repaint();
}

void Button::mouseExit(const MouseEvent&)
{
    down = false;
    repaint();
}

void Button::mouseDown(const MouseEvent&)
{
    down = true;
    repaint();
}

void Button::mouseUp(const MouseEvent& event)
{
    auto wasDown = down;
    down = false;

    if (wasDown && hitTest(event.position))
    {
        if (toggleable)
            toggledOn = !toggledOn;

        onClick();
    }

    repaint();
}

void Button::mouseCancel(const MouseEvent&)
{
    down = false;
    repaint();
}

namespace
{
// Command or Control, on every platform.
bool isShortcutModifier(const ModifierKeys& modifiers)
{
    return modifiers.command || modifiers.control;
}

bool isPartOfMultiByteCharacter(char byte)
{
    return (static_cast<unsigned char>(byte) & 0x80) != 0;
}

bool isWordByte(char byte)
{
    return Strings::isAsciiAlphanumeric(byte) || isPartOfMultiByteCharacter(byte);
}

bool isLetterKeyInEitherCase(const KeyEvent& event, char letter)
{
    const auto& pressed = event.charactersIgnoringModifiers;

    return pressed.size() == 1 && Strings::toLowerAscii(pressed.front()) == letter;
}

bool isLineModifier(const ModifierKeys& modifiers, TextEditor::KeyMap keyMap)
{
    return keyMap == TextEditor::KeyMap::Apple && modifiers.command;
}

bool isWordModifier(const ModifierKeys& modifiers, TextEditor::KeyMap keyMap)
{
    return keyMap == TextEditor::KeyMap::Apple ? modifiers.alt : modifiers.control;
}

bool isMainModifier(const ModifierKeys& modifiers, TextEditor::KeyMap keyMap)
{
    return keyMap == TextEditor::KeyMap::Apple ? modifiers.command
                                               : modifiers.control;
}

bool isUndoModifier(const ModifierKeys& modifiers, TextEditor::KeyMap keyMap)
{
    return isMainModifier(modifiers, keyMap) && !modifiers.alt;
}

bool isUndoKey(const KeyEvent& event, TextEditor::KeyMap keyMap)
{
    return isUndoModifier(event.modifiers, keyMap) && !event.modifiers.shift
           && isLetterKeyInEitherCase(event, 'z');
}

bool isRedoKey(const KeyEvent& event, TextEditor::KeyMap keyMap)
{
    if (!isUndoModifier(event.modifiers, keyMap))
        return false;

    if (event.modifiers.shift)
        return isLetterKeyInEitherCase(event, 'z');

    return keyMap == TextEditor::KeyMap::Standard
           && isLetterKeyInEitherCase(event, 'y');
}

std::string withOnlyLineFeeds(std::string_view text)
{
    auto result = std::string {};
    result.reserve(text.size());

    for (auto index = std::size_t {0}; index < text.size(); ++index)
    {
        if (text[index] != '\r')
        {
            result += text[index];
            continue;
        }

        result += '\n';

        if (index + 1 < text.size() && text[index + 1] == '\n')
            ++index;
    }

    return result;
}

int positionWithOnlyLineFeeds(std::string_view text, int position)
{
    const auto before =
        text.substr(0, (std::size_t) std::clamp(position, 0, (int) text.size()));

    return (int) withOnlyLineFeeds(before).size();
}
} // namespace

Checkbox::Checkbox(std::string textToUse)
    : text(std::move(textToUse))
{
    setInterceptsMouseClicks(true);
    setWantsKeyboardFocus(true);
    setMouseCursor(eacp::Graphics::MouseCursor::PointingHand);
}

void Checkbox::setText(std::string newText)
{
    text = std::move(newText);
    repaint();
}

void Checkbox::setChecked(bool shouldBeChecked, bool notify)
{
    if (checked == shouldBeChecked)
        return;

    checked = shouldBeChecked;
    repaint();

    if (notify)
        onChange(checked);
}

void Checkbox::setAccentColour(const Color& colour)
{
    accent = colour;
    repaint();
}

void Checkbox::mouseEnter(const MouseEvent&)
{
    repaint();
}

void Checkbox::mouseExit(const MouseEvent&)
{
    repaint();
}

void Checkbox::mouseUp(const MouseEvent& event)
{
    if (getLocalBounds().contains(event.position))
        setChecked(!checked, true);
}

bool Checkbox::keyDown(const KeyEvent& event)
{
    if (event.keyCode != eacp::Graphics::KeyCode::Space
        && event.keyCode != eacp::Graphics::KeyCode::Return)
        return false;

    setChecked(!checked, true);

    return true;
}

void Checkbox::paint(Graphics& g)
{
    const auto& theme = getHostTheme();
    auto area = getLocalBounds();

    auto boxSize = std::min(18.f, area.h);
    auto box = Rect {0.f, (area.h - boxSize) * 0.5f, boxSize, boxSize};

    auto corner = theme.get(ThemeKeys::checkboxCorner);

    auto tickedFill = [&]
    {
        return accent.value_or(
            theme.get(ThemeKeys::checkboxTickedFill, theme.get(ThemeKeys::accent)));
    };

    g.setColour(checked ? tickedFill() : theme.get(ThemeKeys::panel));
    g.fillRoundedRect(box, corner);

    g.setColour(theme.get(isMouseOver() ? ThemeKeys::text : ThemeKeys::outline));
    g.drawRoundedRect(box, corner, hasKeyboardFocus() ? 2.f : 1.f);

    if (checked)
    {
        g.setColour(
            theme.get(ThemeKeys::checkboxTick, theme.get(ThemeKeys::background)));

        auto inset = boxSize * 0.26f;
        auto left = Point {box.x + inset, box.y + boxSize * 0.52f};
        auto middle = Point {box.x + boxSize * 0.42f, box.bottom() - inset};
        auto right = Point {box.right() - inset, box.y + inset};

        g.drawLine(left, middle, 2.f);
        g.drawLine(middle, right, 2.f);
    }

    if (text.empty())
        return;

    auto textArea = area;
    textArea.x = box.right() + 8.f;
    textArea.w -= textArea.x;

    g.setColour(theme.get(ThemeKeys::text));
    g.drawText(text, textArea);
}

TextEditor::TextEditor(std::string textToUse)
    : text(std::move(textToUse))
{
    setInterceptsMouseClicks(true);
    setWantsKeyboardFocus(true);
    setMouseCursor(eacp::Graphics::MouseCursor::IBeam);

    caret = (int) text.size();
    selectionStart = caret;
    reportedSelection = {selectionStart, caret};

    longPress.setTouchOnly(true);
    longPress.onLongPress = [this](const LongPressEvent& event)
    {
        if (event.phase != GesturePhase::began)
            return;

        grabKeyboardFocus();
        selectWordAt(event.position);
        openEditMenu();
    };
}

const Font& TextEditor::fontToDrawIn() const
{
    static const auto fontWithoutAHost = Font {};

    if (font.has_value())
        return *font;

    const auto* currentHost = getHost();

    return currentHost != nullptr ? currentHost->getFont() : fontWithoutAHost;
}

void TextEditor::setMultiLine(bool shouldBeMultiLine)
{
    if (multiLine == shouldBeMultiLine)
        return;

    multiLine = shouldBeMultiLine;
    normalizeLineEndings();
    scrollToCaret();
    repaint();
    reportSelectionChange();
}

void TextEditor::setWrapsLines(bool shouldWrapLines)
{
    if (wrapsLines == shouldWrapLines)
        return;

    wrapsLines = shouldWrapLines;
    limitScroll();
    repaint();
}

void TextEditor::setLineBreaker(EditorLines::LineBreaker breaker)
{
    lines.setLineBreaker(std::move(breaker));
    limitScrollOfLines();
    repaint();
}

bool TextEditor::laysOutLines() const
{
    return multiLine && passwordCharacter.empty();
}

std::string TextEditor::withLineEndingsToKeep(std::string incoming) const
{
    return laysOutLines() ? withOnlyLineFeeds(incoming) : std::move(incoming);
}

void TextEditor::normalizeLineEndings()
{
    if (!laysOutLines())
        return;

    normalizeLineEndings(undoSteps);
    normalizeLineEndings(redoSteps);
    lastRun = UndoRun::None;

    caret = positionWithOnlyLineFeeds(text, caret);
    selectionStart = positionWithOnlyLineFeeds(text, selectionStart);
    changeText(changeBetween(text, withOnlyLineFeeds(text)));
}

void TextEditor::normalizeLineEndings(Vector<UndoStep>& steps) const
{
    auto hasCarriageReturn = [](const std::string& content)
    { return content.find('\r') != std::string::npos; };

    const auto isInSteps = std::any_of(
        steps.begin(),
        steps.end(),
        [&](const UndoStep& step) { return hasCarriageReturn(step.change.text); });

    if (!isInSteps && !hasCarriageReturn(text))
        return;

    auto after = text;
    auto normalizedAfter = withOnlyLineFeeds(after);

    for (auto index = steps.size() - 1; index >= 0; --index)
    {
        auto& step = steps[index];
        applyTo(after, step.change);

        auto normalizedBefore = withOnlyLineFeeds(after);
        step = {changeBetween(normalizedAfter, normalizedBefore),
                positionWithOnlyLineFeeds(after, step.caret),
                positionWithOnlyLineFeeds(after, step.selectionStart)};

        normalizedAfter = std::move(normalizedBefore);
    }
}

TextEditor::TextChange TextEditor::changeBetween(std::string_view from,
                                                 std::string_view to)
{
    const auto shorter = std::min(from.size(), to.size());
    auto leading = std::size_t {0};
    auto trailing = std::size_t {0};

    while (leading < shorter && from[leading] == to[leading])
        ++leading;

    while (trailing < shorter - leading
           && from[from.size() - 1 - trailing] == to[to.size() - 1 - trailing])
        ++trailing;

    return {(int) leading,
            (int) (from.size() - leading - trailing),
            std::string {to.substr(leading, to.size() - leading - trailing)}};
}

void TextEditor::applyTo(std::string& content, const TextChange& change)
{
    content.replace(
        (std::size_t) change.start, (std::size_t) change.length, change.text);
}

TextEditor::TextChange TextEditor::inverseOf(const TextChange& change) const
{
    return {change.start,
            (int) change.text.size(),
            text.substr((std::size_t) change.start, (std::size_t) change.length)};
}

void TextEditor::changeText(const TextChange& change)
{
    applyTo(text, change);
    shownTextChanged = true;
    closeEditMenu();
}

void TextEditor::setText(std::string newText, bool notify)
{
    clearUndo();
    changeText({0, (int) text.size(), withLineEndingsToKeep(std::move(newText))});

    placeCaret({(int) text.size()});
    selectionStart = caret;

    changeScroll({});
    repaint();
    reportSelectionChange();

    if (notify)
        onTextChange(text);
}

void TextEditor::applyEdit(std::string newText, int newCaret, bool notify)
{
    if (laysOutLines())
    {
        newCaret = positionWithOnlyLineFeeds(newText, newCaret);
        newText = withOnlyLineFeeds(newText);
    }

    if (newText != text)
    {
        const auto change = changeBetween(text, newText);
        recordEdit(UndoRun::None, change);
        changeText(change);
    }

    moveCaret(newCaret, false);
    caretAfterLastEdit = caret;

    if (notify)
        onTextChange(text);
}

void TextEditor::undo()
{
    restoreLastStep(undoSteps, redoSteps);
}

void TextEditor::redo()
{
    restoreLastStep(redoSteps, undoSteps);
}

void TextEditor::clearUndo()
{
    undoSteps.clear();
    redoSteps.clear();
    lastRun = UndoRun::None;
}

void TextEditor::restoreLastStep(Vector<UndoStep>& from, Vector<UndoStep>& to)
{
    if (readOnly || from.empty())
        return;

    const auto step = std::move(from.back());
    from.pop_back();
    to.push_back({inverseOf(step.change), caret, selectionStart});

    changeText(step.change);
    placeCaret({step.caret});
    selectionStart = step.selectionStart;
    lastRun = UndoRun::None;

    scrollToCaret();
    repaint();
    reportSelectionChange();
    onTextChange(text);
}

void TextEditor::recordEdit(UndoRun run, const TextChange& change)
{
    if (continuesLastRun(run, change.text))
        addToLastStep(inverseOf(change));
    else
        undoSteps.push_back({inverseOf(change), caret, selectionStart});

    dropStepsOverLimit();
    redoSteps.clear();
    lastRun = run;
}

void TextEditor::addToLastStep(const TextChange& undoing)
{
    auto& last = undoSteps.back().change;

    if (undoing.start < last.start)
        last.text.insert(0, undoing.text);
    else
        last.text += undoing.text;

    last.start = std::min(last.start, undoing.start);
    last.length += undoing.length;
}

void TextEditor::dropStepsOverLimit()
{
    constexpr auto mostBytes = std::size_t {16 * 1024 * 1024};

    auto bytes = std::size_t {0};
    auto oldestKept = undoSteps.size();

    while (oldestKept > 0)
    {
        bytes += sizeof(UndoStep) + undoSteps[oldestKept - 1].change.text.size();

        if (bytes > mostBytes && oldestKept < undoSteps.size())
            break;

        --oldestKept;
    }

    if (oldestKept > 0)
        undoSteps.erase(undoSteps.begin(), undoSteps.begin() + oldestKept);
}

bool TextEditor::continuesLastRun(UndoRun run, const std::string& inserted) const
{
    if (run == UndoRun::None || lastRun != run)
        return false;

    if (caret != caretAfterLastEdit || hasSelection())
        return false;

    return run != UndoRun::Typing || !isStartOfNewWord(inserted);
}

bool TextEditor::isStartOfNewWord(const std::string& inserted) const
{
    return !inserted.empty() && caret > 0 && isWordByte(inserted.front())
           && !isWordByte(text[(std::size_t) caret - 1]);
}

void TextEditor::setPlaceholder(std::string newPlaceholder)
{
    placeholder = std::move(newPlaceholder);
    shownTextChanged = true;
    limitScrollOfLines();
    repaint();
}

void TextEditor::setReadOnly(bool shouldBeReadOnly)
{
    readOnly = shouldBeReadOnly;
    repaint();
}

void TextEditor::setFont(const Font& fontToUse)
{
    font = fontToUse;
    limitScrollOfLines();
    repaint();
}

void TextEditor::setColour(const Color& colourToUse)
{
    colour = colourToUse;
    repaint();
}

void TextEditor::setAccentColour(const Color& colourToUse)
{
    accent = colourToUse;
    repaint();
}

void TextEditor::setDrawsFrame(bool shouldDrawFrame)
{
    drawsFrame = shouldDrawFrame;
    repaint();
}

void TextEditor::setPadding(const Insets& paddingToUse)
{
    if (padding == paddingToUse)
        return;

    padding = paddingToUse;

    if (hasKeyboardFocus() && !laysOutLines())
        scrollToCaret();
    else
        limitScroll();

    repaint();
}

void TextEditor::setLineMetrics(std::optional<LineMetrics> metricsToUse)
{
    lineMetrics = metricsToUse;
    limitScrollOfLines();
    repaint();
}

void TextEditor::setJustification(Justification justificationToUse)
{
    justification = justificationToUse;
    repaint();
}

void TextEditor::setPasswordCharacter(std::string mask)
{
    passwordCharacter = std::move(mask);
    normalizeLineEndings();
    scrollToCaret();
    reportSelectionChange();
    repaint();
}

std::string TextEditor::displayedPrefix(int bytes) const
{
    auto prefix = std::string_view {text}.substr(0, (std::size_t) bytes);

    if (passwordCharacter.empty())
        return std::string {prefix};

    auto masked = std::string {};

    for (auto c: prefix)
        if (!Strings::isUtf8Continuation(c))
            masked += passwordCharacter;

    return masked;
}

bool TextEditor::isInsideCharacter(int position) const
{
    if (position <= 0 || position >= (int) text.size()
        || !Strings::isUtf8Continuation(text[(std::size_t) position]))
        return false;

    return !laysOutLines() || text[(std::size_t) position - 1] != '\n';
}

int TextEditor::nextCharacter(int from) const
{
    auto position = std::clamp(from, 0, (int) text.size());

    if (position >= (int) text.size())
        return (int) text.size();

    ++position;

    while (isInsideCharacter(position))
        ++position;

    return position;
}

int TextEditor::previousCharacter(int from) const
{
    auto position = std::clamp(from, 0, (int) text.size());

    if (position <= 0)
        return 0;

    --position;

    while (isInsideCharacter(position))
        --position;

    return position;
}

int TextEditor::previousWordStart(int from) const
{
    if (!passwordCharacter.empty())
        return 0;

    auto position = std::clamp(from, 0, (int) text.size());

    while (position > 0 && !isWordByte(text[(std::size_t) position - 1]))
        --position;

    while (position > 0 && isWordByte(text[(std::size_t) position - 1]))
        --position;

    return position;
}

int TextEditor::nextWordEnd(int from) const
{
    if (!passwordCharacter.empty())
        return (int) text.size();

    auto position = std::clamp(from, 0, (int) text.size());

    while (position < (int) text.size() && !isWordByte(text[(std::size_t) position]))
        ++position;

    while (position < (int) text.size() && isWordByte(text[(std::size_t) position]))
        ++position;

    return position;
}

int TextEditor::paragraphStart(int from) const
{
    if (!laysOutLines() || from <= 0)
        return 0;

    const auto newline = text.rfind('\n', (std::size_t) from - 1);

    return newline == std::string::npos ? 0 : (int) newline + 1;
}

int TextEditor::wordDeleteStart(int from) const
{
    const auto start = paragraphStart(from);

    return from == start ? previousCharacter(from)
                         : std::max(start, previousWordStart(from));
}

int TextEditor::lineDeleteStart(int from) const
{
    const auto start = caretLineStart().position;

    return from == start ? previousCharacter(from) : start;
}

int TextEditor::lineDeleteEnd(int from) const
{
    const auto end = caretLineEnd().position;

    return from == end ? nextCharacter(from) : end;
}

void TextEditor::setCaretPosition(int position)
{
    moveCaret(position, false);
}

void TextEditor::setSelection(int anchor, int caretPosition)
{
    const auto wanted = SelectionEnds {nearestCaretPosition(anchor),
                                       nearestCaretPosition(caretPosition)};

    if (wanted != SelectionEnds {selectionStart, caret})
        lastRun = UndoRun::None;

    if (wanted.caret != caret)
        placeCaret({wanted.caret});

    selectionStart = wanted.anchor;

    scrollToCaret();
    repaint();
    reportSelectionChange();
}

void TextEditor::reportSelectionChange()
{
    const auto current = SelectionEnds {selectionStart, caret};

    if (current == reportedSelection)
        return;

    reportedSelection = current;
    closeEditMenu();
    onSelectionChange();
}

int TextEditor::nearestCaretPosition(int position) const
{
    position = std::clamp(position, 0, (int) text.size());

    while (isInsideCharacter(position))
        --position;

    return position;
}

void TextEditor::placeCaret(const CaretPlace& place)
{
    caret = place.position;
    caretAffinity = place.affinity;
    verticalMoveX.reset();
}

void TextEditor::moveCaret(int position, bool extendSelection)
{
    moveCaret(CaretPlace {position}, extendSelection);
}

void TextEditor::moveCaret(const CaretPlace& place, bool extendSelection)
{
    placeCaret(place, extendSelection);
    scrollToCaret();
    repaint();
    reportSelectionChange();
}

void TextEditor::placeCaret(const CaretPlace& place, bool extendSelection)
{
    placeCaret({nearestCaretPosition(place.position), place.affinity});

    if (!extendSelection)
        selectionStart = caret;
}

void TextEditor::placeCaretLinesAway(int lineCountDown, bool extendSelection)
{
    const auto isUp = lineCountDown < 0;
    const auto nearEnd = isUp ? selectionLeft() : selectionRight();

    if (!extendSelection && caret != nearEnd)
        placeCaret({nearEnd,
                    isUp ? EditorLines::Affinity::LowerLine
                         : EditorLines::Affinity::UpperLine},
                   false);

    const auto line = caretLine();
    const auto x = verticalMoveX.has_value()
                       ? *verticalMoveX
                       : lineLeft(line) + xInLine(line, caret) + scrollPosition.x;

    placeCaret(placeOnLine(line + lineCountDown, x - scrollPosition.x),
               extendSelection);

    verticalMoveX = x;
}

void TextEditor::moveCaretVertically(VerticalDirection direction,
                                     bool extendSelection)
{
    placeCaretLinesAway(direction == VerticalDirection::Up ? -1 : 1,
                        extendSelection);
    scrollToCaret();
    repaint();
    reportSelectionChange();
}

void TextEditor::moveCaretByPage(VerticalDirection direction, bool extendSelection)
{
    const auto lineCountDown =
        direction == VerticalDirection::Up ? -linesPerPage() : linesPerPage();

    placeCaretLinesAway(lineCountDown, extendSelection);

    const auto pageAway =
        scrollPosition + Point {0.f, (float) lineCountDown * lineBox().height};

    changeScroll(withinScrollLimits(nearestShowingCaret(pageAway)));
    repaint();
    reportSelectionChange();
}

int TextEditor::linesPerPage() const
{
    constexpr auto linesKeptInView = 1;

    const auto height = lineBox().height;

    if (height <= 0.f)
        return 1;

    return std::max(1, (int) (contentArea().h / height) - linesKeptInView);
}

void TextEditor::selectAll()
{
    selectionStart = 0;
    placeCaret({(int) text.size()});

    scrollToCaret();
    repaint();
    reportSelectionChange();
}

void TextEditor::deselect()
{
    selectionStart = caret;
    repaint();
    reportSelectionChange();
}

std::string TextEditor::getSelectedText() const
{
    if (!hasSelection())
        return {};

    return text.substr((std::size_t) selectionLeft(),
                       (std::size_t) (selectionRight() - selectionLeft()));
}

bool TextEditor::allowsEdit(EditKind kind, const std::string& textGoingIn)
{
    auto self = SafePointer<TextEditor> {this};
    auto handler = onBeforeEdit;

    return handler(kind, textGoingIn) && self.get() != nullptr;
}

void TextEditor::replaceSelection(const std::string& with, UndoRun run)
{
    replaceRange(selectionLeft(), selectionRight(), with, run);
}

void TextEditor::replaceRange(int left,
                              int right,
                              const std::string& with,
                              UndoRun run)
{
    if (readOnly)
        return;

    const auto change = TextChange {left, right - left, with};

    if (left != right || !with.empty())
        recordEdit(run, change);

    changeText(change);

    placeCaret({left + (int) with.size()});
    selectionStart = caret;
    caretAfterLastEdit = caret;

    scrollToCaret();
    repaint();
    reportSelectionChange();
    onTextChange(text);
}

bool TextEditor::canDeleteTo(Boundary boundary) const
{
    return !readOnly && (hasSelection() || (this->*boundary)(caret) != caret);
}

void TextEditor::deleteTo(Boundary boundary, EditKind kind)
{
    if (!canDeleteTo(boundary) || !allowsEdit(kind, {}) || !canDeleteTo(boundary))
        return;

    if (hasSelection())
    {
        replaceSelection({}, UndoRun::None);
        return;
    }

    const auto position = (this->*boundary)(caret);
    const auto isOneCharacter =
        kind == EditKind::DeleteBackwards || kind == EditKind::DeleteForwards;

    replaceRange(std::min(position, caret),
                 std::max(position, caret),
                 {},
                 isOneCharacter ? UndoRun::Deleting : UndoRun::None);
}

Rect TextEditor::contentArea() const
{
    return getLocalBounds().inset(padding);
}

Rect TextEditor::textClip() const
{
    auto vertical = lineMetrics.has_value() ? 0.f : 1.f;

    return getLocalBounds().inset(
        Insets {vertical, padding.left * 0.5f, vertical, padding.right * 0.5f});
}

bool TextEditor::showsPlaceholder() const
{
    return text.empty() && !placeholder.empty();
}

std::string TextEditor::shownText() const
{
    return showsPlaceholder() ? placeholder : displayed();
}

const EditorLines& TextEditor::upToDateLines() const
{
    const auto* measuringHost = getHost();
    const auto scale =
        measuringHost != nullptr ? measuringHost->backingScale() : 0.f;

    const auto& face = fontToDrawIn();

    if (linesMeasuredWith.host != measuringHost || linesMeasuredWith.scale != scale
        || linesMeasuredWith.font != face)
    {
        linesMeasuredWith = {measuringHost, scale, face};

        lines.setMeasure([this](std::string_view run)
                         { return widthOfLaidOut(run); });
    }

    const auto width = contentArea().w;

    if (!wrapsLines)
        lines.setWrapWidth(std::nullopt);
    else if (width > 0.f)
        lines.setWrapWidth(width);

    if (shownTextChanged)
    {
        lines.setText(showsPlaceholder() ? placeholder : text);
        shownTextChanged = false;
    }

    return lines;
}

EditorLines::Line TextEditor::lineRange(int line) const
{
    if (laysOutLines())
        return upToDateLines().getLine(line);

    return {.start = 0, .end = (int) text.size()};
}

int TextEditor::lineCount() const
{
    return laysOutLines() ? upToDateLines().getLineCount() : 1;
}

int TextEditor::caretLine() const
{
    return laysOutLines() ? upToDateLines().lineAt(caret, caretAffinity) : 0;
}

TextEditor::CaretPlace TextEditor::caretLineStart() const
{
    return {std::min(lineRange(caretLine()).start, (int) text.size())};
}

TextEditor::CaretPlace TextEditor::caretLineEnd() const
{
    const auto range = lineRange(caretLine());

    return {std::min(range.end, (int) text.size()),
            range.wrapsSoftly ? EditorLines::Affinity::UpperLine
                              : EditorLines::Affinity::LowerLine};
}

int TextEditor::lineAtHeight(float y) const
{
    const auto height = lineBox().height;

    if (!laysOutLines() || height <= 0.f)
        return 0;

    const auto line = std::floor((y + scrollPosition.y - contentArea().y) / height);

    return (int) std::clamp(line, 0.f, (float) (lineCount() - 1));
}

TextEditor::LineSpan TextEditor::visibleLines() const
{
    // The glyphs of a line may reach past its box.
    constexpr auto linesReachedInto = 1;

    const auto clip = textClip();

    return {
        std::max(0, lineAtHeight(clip.y) - linesReachedInto),
        std::min(lineCount(), lineAtHeight(clip.bottom()) + linesReachedInto + 1)};
}

TextEditor::LineMetrics TextEditor::lineBox() const
{
    if (lineMetrics.has_value())
        return *lineMetrics;

    const auto metrics = getFontMetrics(fontToDrawIn());

    return {metrics.lineHeight(), metrics.ascent};
}

float TextEditor::lineWidth(int line) const
{
    return laysOutLines() ? upToDateLines().getLine(line).width
                          : measureText(shownText(), fontToDrawIn());
}

float TextEditor::lineLeft(int line) const
{
    auto area = contentArea();

    if (justification != Justification::Left)
    {
        auto spare = area.w - lineWidth(line);
        auto scrolledBy = laysOutLines() ? scrollPosition.x : 0.f;

        if (spare > 0.f)
            return area.x
                   + (justification == Justification::Centred ? spare * 0.5f : spare)
                   - scrolledBy;
    }

    return area.x - scrollPosition.x;
}

TextEditor::LinePlacement TextEditor::placeLine(int line) const
{
    auto area = contentArea();
    auto left = lineLeft(line);

    if (laysOutLines())
    {
        auto box = lineBox();
        auto top = area.y + (float) line * box.height - scrollPosition.y;
        auto span = VerticalSpan {top, box.height};

        return {left, top + box.baseline, span, span};
    }

    if (lineMetrics.has_value())
    {
        auto top = area.y + (area.h - lineMetrics->height) * 0.5f;
        auto span = VerticalSpan {top, lineMetrics->height};

        return {left, top + lineMetrics->baseline, span, span};
    }

    auto metrics = getFontMetrics(fontToDrawIn());
    auto top = area.y + (area.h - metrics.lineHeight()) * 0.5f;

    auto shrunkBy = [&](float amount)
    { return VerticalSpan {area.y + amount, area.h - amount * 2.f}; };

    return {left, top + metrics.ascent, shrunkBy(2.f), shrunkBy(3.f)};
}

float TextEditor::caretLeftWithinClip(float left) const
{
    auto roomAfterText = contentArea().right() + caretWidth - textClip().right();
    auto furthestShift = std::max(0.f, roomAfterText);

    return left
           - std::clamp(left + caretWidth - textClip().right(), 0.f, furthestShift);
}

void TextEditor::setScrollPosition(Point newPosition)
{
    changeScroll(withinScrollLimits(newPosition));
}

Point TextEditor::getMaximumScrollPosition() const
{
    const auto area = contentArea();
    const auto visibleWidth = std::max(0.f, area.w);
    const auto visibleHeight = std::max(0.f, area.h);

    return {scrollsSideways() ? std::max(0.f, scrollableWidth() - visibleWidth)
                              : 0.f,
            laysOutLines() ? std::max(0.f, heightOfLines() - visibleHeight) : 0.f};
}

void TextEditor::changeScroll(Point newPosition)
{
    if (newPosition == scrollPosition)
        return;

    scrollPosition = newPosition;
    closeEditMenu();
    repaint();
    onScroll(scrollPosition);
}

Point TextEditor::withinScrollLimits(Point wanted) const
{
    const auto maximum = getMaximumScrollPosition();
    const auto hasNoWidthYet = scrollsSideways() && contentArea().w <= 0.f;

    return {hasNoWidthYet ? scrollPosition.x : std::clamp(wanted.x, 0.f, maximum.x),
            std::clamp(wanted.y, 0.f, maximum.y)};
}

Point TextEditor::nearestShowingCaret(Point scrolledTo) const
{
    const auto area = contentArea();
    const auto line = caretLine();

    if (scrollsSideways())
    {
        const auto indent =
            laysOutLines() ? lineLeft(line) + scrollPosition.x - area.x : 0.f;
        const auto caretX = indent + xInLine(line, caret);

        scrolledTo.x =
            std::clamp(scrolledTo.x, caretX - std::max(0.f, area.w), caretX);
    }

    if (laysOutLines())
    {
        const auto height = lineBox().height;
        const auto top = (float) line * height;
        const auto showingBottom = std::min(top, top + height - area.h);

        scrolledTo.y = std::clamp(scrolledTo.y, showingBottom, top);
    }

    return scrolledTo;
}

void TextEditor::scrollToCaret()
{
    if (contentArea().w > 0.f)
        changeScroll(withinScrollLimits(nearestShowingCaret(scrollPosition)));
    else
        limitScroll();
}

bool TextEditor::scrollsSideways() const
{
    return !laysOutLines() || !wrapsLines;
}

void TextEditor::limitScroll()
{
    if (scrollPosition != Point {})
        changeScroll(withinScrollLimits(scrollPosition));
}

void TextEditor::limitScrollOfLines()
{
    if (laysOutLines())
        limitScroll();
}

float TextEditor::heightOfLines() const
{
    return (float) lineCount() * lineBox().height;
}

float TextEditor::scrollableWidth() const
{
    return laysOutLines() ? lineWidth(upToDateLines().getWidestLine())
                          : measureText(displayed(), fontToDrawIn());
}

float TextEditor::widthOfLaidOut(std::string_view run) const
{
    const auto& face = linesMeasuredWith.font;

    return run.empty() ? 0.f : measureText(run, face) + face.letterSpacing;
}

float TextEditor::xInFragment(const EditorLines::Fragment& fragment,
                              int position) const
{
    if (!laysOutLines())
        return measureText(displayedPrefix(position), fontToDrawIn());

    const auto end = std::min(position, fragment.end);

    return fragment.x + widthOfLaidOut(laidOutText(fragment.start, end));
}

std::string_view TextEditor::laidOutText(int start, int end) const
{
    return std::string_view {lines.getText()}.substr((std::size_t) start,
                                                     (std::size_t) (end - start));
}

float TextEditor::xInLine(int line, int position) const
{
    if (!laysOutLines())
        return xInFragment({}, position);

    const auto holding = upToDateLines().getFragmentBefore(line, position);
    const auto x = holding.has_value() ? xInFragment(*holding, position) : 0.f;

    if (scrollsSideways())
        return x;

    return std::min(x, contentArea().right() - lineLeft(line));
}

TextEditor::CaretPlace TextEditor::positionAt(Point point) const
{
    return placeOnLine(lineAtHeight(point.y), point.x);
}

TextEditor::CaretPlace TextEditor::placeOnLine(int line, float xInEditor) const
{
    if (line < 0)
        return {0};

    if (line >= lineCount())
        return {(int) text.size()};

    const auto position = positionInLine(line, xInEditor - lineLeft(line));

    const auto range = lineRange(line);
    const auto isAtWrap = range.wrapsSoftly && position == range.end;

    return {position,
            isAtWrap ? EditorLines::Affinity::UpperLine
                     : EditorLines::Affinity::LowerLine};
}

int TextEditor::positionInLine(int line, float x) const
{
    const auto range = lineRange(line);
    const auto end = std::min(range.end, (int) text.size());

    if (x <= 0.f || range.start >= end)
        return std::min(range.start, end);

    const auto wholeLine = EditorLines::Fragment {range.start, end};
    const auto reached =
        laysOutLines() ? upToDateLines().getFragmentAt(line, x).value_or(wholeLine)
                       : wholeLine;

    auto position = reached.start;

    while (position < reached.end)
    {
        auto next = nextCharacter(position);
        auto before = xInFragment(reached, position);
        auto after = xInFragment(reached, next);

        if (x < (before + after) * 0.5f)
            return position;

        position = next;
    }

    return reached.end;
}

void TextEditor::mouseDown(const MouseEvent& event)
{
    if (event.fromTouch)
    {
        touchBeganFocused = hasKeyboardFocus();
        return;
    }

    grabKeyboardFocus();

    moveCaret(positionAt(event.position), event.modifiers.shift);
}

void TextEditor::mouseDrag(const MouseEvent& event)
{
    if (event.fromTouch)
        return;

    moveCaret(positionAt(event.position), true);
}

void TextEditor::mouseUp(const MouseEvent& event)
{
    if (!isTouchTap(event))
        return;

    grabKeyboardFocus();

    if (event.clickCount == 2)
    {
        selectWordAt(event.position);
        openEditMenu();
        return;
    }

    const auto* owner = getHost();
    const auto menuWasOpen = owner != nullptr && owner->didPressFindEditMenuOpen();
    const auto isOnSelection = touchBeganFocused && isOverSelection(event.position);

    if (!isOnSelection || menuWasOpen)
        moveCaret(positionAt(event.position), false);

    if (touchBeganFocused && !(isOnSelection && menuWasOpen))
        openEditMenu();
}

bool TextEditor::isOverSelection(Point point) const
{
    auto selected = selectionOnLine(lineAtHeight(point.y));

    if (!selected.has_value())
        return false;

    if (!laysOutLines())
    {
        selected->y = 0.f;
        selected->h = getHeight();
    }

    return selected->contains(point);
}

TextEditor::SelectionEnds TextEditor::wordAt(int position) const
{
    const auto size = (int) text.size();

    if (!passwordCharacter.empty())
        return {0, size};

    const auto isAt = [&](int index, auto&& matches)
    { return index >= 0 && index < size && matches(text[(std::size_t) index]); };

    const auto runAround = [&](auto&& matches)
    {
        auto run = SelectionEnds {position, position};

        while (isAt(run.anchor - 1, matches))
            --run.anchor;

        while (isAt(run.caret, matches))
            ++run.caret;

        return run;
    };

    const auto word = runAround(isWordByte);

    if (word.anchor != word.caret)
        return word;

    return runAround([](char byte) { return !isWordByte(byte) && byte != '\n'; });
}

void TextEditor::selectWordAt(Point point)
{
    const auto word = wordAt(positionAt(point).position);
    setSelection(word.anchor, word.caret);
}

void TextEditor::openEditMenu()
{
    auto* owner = getHost();

    if (owner == nullptr || !hasKeyboardFocus())
        return;

    auto self = SafePointer<TextEditor> {this};

    owner->showEditMenu(
        {.target = [self]
         { return self.get() != nullptr ? self->editMenuTarget() : Rect {}; },
         .actions = availableEditActions(),
         .onAction =
             [self](eacp::Graphics::EditAction action)
         {
             if (self.get() != nullptr)
                 self->perform(action);
         }});
}

void TextEditor::closeEditMenu()
{
    if (hasKeyboardFocus())
        getHost()->hideEditMenu();
}

Vector<eacp::Graphics::EditAction> TextEditor::availableEditActions() const
{
    using eacp::Graphics::EditAction;

    auto actions = Vector<EditAction> {};

    const auto showsText = passwordCharacter.empty();
    const auto selected = selectionRight() - selectionLeft();

    if (selected > 0 && showsText && !readOnly)
        actions.add(EditAction::Cut);

    if (selected > 0 && showsText)
        actions.add(EditAction::Copy);

    if (!readOnly && Clipboard::hasText())
        actions.add(EditAction::Paste);

    if (selected < (int) text.size())
        actions.add(EditAction::SelectAll);

    return actions;
}

void TextEditor::perform(eacp::Graphics::EditAction action)
{
    using eacp::Graphics::EditAction;

    switch (action)
    {
        case EditAction::Cut:
            cut();
            break;
        case EditAction::Copy:
            copy();
            break;
        case EditAction::Paste:
            paste();
            break;
        case EditAction::SelectAll:
            selectAll();
            openEditMenu();
            break;
    }
}

Rect TextEditor::editMenuTarget() const
{
    const auto* owner = getHost();

    if (owner == nullptr)
        return {};

    auto target = std::optional<Rect> {};
    const auto linesInView = visibleLines();

    for (auto line = linesInView.first; line < linesInView.end; ++line)
    {
        const auto selected = selectionOnLine(line);

        if (!selected.has_value())
            continue;

        if (!target.has_value())
        {
            target = selected;
            continue;
        }

        const auto left = std::min(target->x, selected->x);
        const auto top = std::min(target->y, selected->y);

        target = Rect {left,
                       top,
                       std::max(target->right(), selected->right()) - left,
                       std::max(target->bottom(), selected->bottom()) - top};
    }

    const auto shown = target.value_or(caretRect());
    const auto clip = textClip();

    const auto left = std::clamp(shown.x, clip.x, std::max(clip.x, clip.right()));
    const auto top = std::clamp(shown.y, clip.y, std::max(clip.y, clip.bottom()));
    const auto right = std::clamp(shown.right(), left, std::max(left, clip.right()));
    const auto bottom =
        std::clamp(shown.bottom(), top, std::max(top, clip.bottom()));

    const auto rootBounds = owner->getRootBounds();
    const auto origin =
        localPointToRoot({left, top}) + Point {rootBounds.x, rootBounds.y};

    return {origin.x, origin.y, right - left, bottom - top};
}

bool TextEditor::mouseWheelMove(const MouseEvent& event)
{
    if (!scrollsByWheel || !laysOutLines())
        return false;

    const auto target =
        withinScrollLimits(scrollPosition - wheelStepInPoints(event));

    if (target == scrollPosition)
        return false;

    changeScroll(target);
    return true;
}

void TextEditor::resized()
{
    limitScrollOfLines();
}

void TextEditor::hostFontChanged()
{
    limitScrollOfLines();
}

void TextEditor::focusGained()
{
    repaint();
    onFocusChange(true);
}

void TextEditor::focusLost()
{
    clearUndo();
    deselect();
    repaint();
    onFocusChange(false);
}

void TextEditor::cut()
{
    copy();

    if (!readOnly && (!hasSelection() || allowsEdit(EditKind::Cut, {})))
        replaceSelection({}, UndoRun::None);
}

void TextEditor::copy() const
{
    if (hasSelection())
        Clipboard::copyText(getSelectedText());
}

void TextEditor::paste()
{
    if (readOnly || !Clipboard::hasText())
        return;

    const auto pasted = withLineEndingsToKeep(Clipboard::getText());

    if (allowsEdit(EditKind::Paste, pasted))
        replaceSelection(pasted, UndoRun::None);
}

bool TextEditor::handleClipboardKey(const KeyEvent& event)
{
    if (!isShortcutModifier(event.modifiers))
        return false;

    const auto& pressed = event.charactersIgnoringModifiers;

    if (pressed == "a")
    {
        selectAll();
        return true;
    }

    if (pressed == "c")
    {
        copy();
        return true;
    }

    if (pressed == "x")
    {
        cut();
        return true;
    }

    if (pressed == "v")
    {
        paste();
        return true;
    }

    return false;
}

bool TextEditor::handleTextEndKey(const KeyEvent& event)
{
    using namespace eacp::Graphics;

    if (!laysOutLines() || !isMainModifier(event.modifiers, keyMap))
        return false;

    const auto isApple = keyMap == KeyMap::Apple;

    if (event.keyCode == (isApple ? KeyCode::UpArrow : KeyCode::Home))
    {
        moveCaret(0, event.modifiers.shift);
        return true;
    }

    if (event.keyCode == (isApple ? KeyCode::DownArrow : KeyCode::End))
    {
        moveCaret((int) text.size(), event.modifiers.shift);
        return true;
    }

    return false;
}

bool TextEditor::handleLineKey(const KeyEvent& event)
{
    if (isLineModifier(event.modifiers, keyMap))
        return handleWholeLineKey(event);

    if (isWordModifier(event.modifiers, keyMap))
        return handleWordKey(event);

    return false;
}

bool TextEditor::handleWholeLineKey(const KeyEvent& event)
{
    using namespace eacp::Graphics;

    const auto extend = event.modifiers.shift;

    switch (event.keyCode)
    {
        case KeyCode::LeftArrow:
            moveCaret(caretLineStart(), extend);
            return true;

        case KeyCode::RightArrow:
            moveCaret(caretLineEnd(), extend);
            return true;

        case KeyCode::Delete:
            deleteTo(&TextEditor::lineDeleteStart, EditKind::DeleteLineBackwards);
            return true;

        case KeyCode::ForwardDelete:
            deleteTo(&TextEditor::lineDeleteEnd, EditKind::DeleteLineForwards);
            return true;

        default:
            return false;
    }
}

bool TextEditor::handleWordKey(const KeyEvent& event)
{
    using namespace eacp::Graphics;

    const auto extend = event.modifiers.shift;

    switch (event.keyCode)
    {
        case KeyCode::LeftArrow:
            moveCaret(previousWordStart(caret), extend);
            return true;

        case KeyCode::RightArrow:
            moveCaret(nextWordEnd(caret), extend);
            return true;

        case KeyCode::Delete:
            deleteTo(&TextEditor::wordDeleteStart, EditKind::DeleteWordBackwards);
            return true;

        default:
            return false;
    }
}

bool TextEditor::handleUndoKey(const KeyEvent& event)
{
    if (isUndoKey(event, keyMap) && canUndo())
    {
        if (!readOnly && allowsEdit(EditKind::Undo, {}))
            undo();

        return true;
    }

    if (isRedoKey(event, keyMap) && canRedo())
    {
        if (!readOnly && allowsEdit(EditKind::Redo, {}))
            redo();

        return true;
    }

    return false;
}

void TextEditor::handleReturnKey()
{
    if (!laysOutLines())
    {
        clearUndo();
        onReturnKey(text);
        return;
    }

    const auto newline = std::string {"\n"};

    if (!readOnly && allowsEdit(EditKind::LineBreak, newline))
        replaceSelection(newline, UndoRun::None);
}

bool TextEditor::handleShortcutKey(const KeyEvent& event)
{
    return handleUndoKey(event) || handleClipboardKey(event)
           || handleTextEndKey(event) || handleLineKey(event);
}

bool TextEditor::keyDown(const KeyEvent& event)
{
    using namespace eacp::Graphics;

    auto self = SafePointer<TextEditor> {this};
    auto handler = onKeyDown;

    if (handler(event) || self.get() == nullptr)
        return true;

    if (handleShortcutKey(event))
        return true;

    if (isShortcutModifier(event.modifiers))
        return false;

    const auto extend = event.modifiers.shift;

    switch (event.keyCode)
    {
        case KeyCode::LeftArrow:
            moveCaret(previousCharacter(caret), extend);
            return true;

        case KeyCode::RightArrow:
            moveCaret(nextCharacter(caret), extend);
            return true;

        case KeyCode::UpArrow:
            moveCaretVertically(VerticalDirection::Up, extend);
            return true;

        case KeyCode::DownArrow:
            moveCaretVertically(VerticalDirection::Down, extend);
            return true;

        case KeyCode::PageUp:
        case KeyCode::PageDown:
            if (!laysOutLines())
                break;

            moveCaretByPage(event.keyCode == KeyCode::PageUp
                                ? VerticalDirection::Up
                                : VerticalDirection::Down,
                            extend);
            return true;

        case KeyCode::Home:
            moveCaret(caretLineStart(), extend);
            return true;

        case KeyCode::End:
            moveCaret(caretLineEnd(), extend);
            return true;

        case KeyCode::Delete:
            deleteTo(&TextEditor::previousCharacter, EditKind::DeleteBackwards);
            return true;

        case KeyCode::ForwardDelete:
            deleteTo(&TextEditor::nextCharacter, EditKind::DeleteForwards);
            return true;

        case KeyCode::Return:
        case KeyCode::KeypadEnter:
            handleReturnKey();
            return true;

        case KeyCode::Escape:
            onEscapeKey();
            return true;

        default:
            break;
    }

    if (readOnly || event.characters.empty())
        return false;

    if (static_cast<unsigned char>(event.characters.front()) < 0x20)
        return false;

    if (allowsEdit(EditKind::Typing, event.characters))
        replaceSelection(event.characters, UndoRun::Typing);

    return true;
}

void TextEditor::paint(Graphics& g)
{
    const auto& theme = getHostTheme();
    auto accentColour = accent.value_or(theme.get(ThemeKeys::accent));
    auto area = getLocalBounds();
    auto focused = hasKeyboardFocus();

    if (drawsFrame)
    {
        auto corner = theme.get(ThemeKeys::textEditorCorner);

        g.setColour(theme.get(ThemeKeys::panel));
        g.fillRoundedRect(area, corner);

        g.setColour(focused ? accentColour : theme.get(ThemeKeys::outline));
        g.drawRoundedRect(area, corner, focused ? 2.f : 1.f);
    }

    paintText(g);
    paintScrollbar(g);
}

void TextEditor::paintScrollbar(Graphics& g) const
{
    constexpr auto thickestFrame = 2.f;

    if (!drawsScrollbar || !laysOutLines())
        return;

    const auto maximum = getMaximumScrollPosition().y;

    if (maximum <= 0.f)
        return;

    paintVerticalScrollbar(g,
                           getHostTheme(),
                           getLocalBounds().inset(drawsFrame ? thickestFrame : 0.f),
                           1.f - maximum / heightOfLines(),
                           scrollPosition.y / maximum);
}

void TextEditor::paintText(Graphics& g) const
{
    const auto& theme = getHostTheme();
    const auto accentColour = accent.value_or(theme.get(ThemeKeys::accent));
    const auto focused = hasKeyboardFocus();

    g.setFont(fontToDrawIn());

    auto scope = Graphics::ScopedState {g};
    g.reduceClipRegion(textClip());

    const auto linesInView = visibleLines();

    if (hasSelection() && focused)
    {
        g.setColour(accentColour.withAlpha(0.35f));

        for (auto line = linesInView.first; line < linesInView.end; ++line)
            if (const auto selected = selectionOnLine(line))
                g.fillRect(*selected);
    }

    g.setColour(showsPlaceholder() ? theme.get(ThemeKeys::dimText)
                                   : colour.value_or(theme.get(ThemeKeys::text)));

    for (auto line = linesInView.first; line < linesInView.end; ++line)
        paintLine(g, line);

    if (!focused || readOnly || showsPlaceholder())
        return;

    const auto line = caretLine();

    if (line < linesInView.first || line >= linesInView.end)
        return;

    g.setColour(accentColour);
    g.fillRect(caretRect());
}

Rect TextEditor::caretRect() const
{
    const auto line = caretLine();
    const auto placed = placeLine(line);

    return {caretLeftWithinClip(placed.left + xInLine(line, caret)),
            placed.caret.top,
            caretWidth,
            placed.caret.height};
}

std::optional<Rect> TextEditor::selectionOnLine(int line) const
{
    const auto range = lineRange(line);
    const auto start = std::max(selectionLeft(), range.start);
    const auto end = std::min(selectionRight(), range.end);
    const auto takesNewline = !range.wrapsSoftly && line + 1 < lineCount()
                              && start <= range.end && selectionRight() > range.end;

    if (start >= end && !takesNewline)
        return {};

    const auto placed = placeLine(line);
    const auto left = xInLine(line, start);
    const auto width = xInLine(line, end) - left;
    const auto newlineWidth = takesNewline ? measureText(" ", fontToDrawIn()) : 0.f;

    return Rect {placed.left + left,
                 placed.selection.top,
                 width + newlineWidth,
                 placed.selection.height};
}

void TextEditor::paintLine(Graphics& g, int line) const
{
    constexpr auto lineHeightsAGlyphOverhangs = 2.f;

    const auto placed = placeLine(line);

    if (!laysOutLines())
    {
        g.drawText(shownText(), {placed.left, placed.baseline});
        return;
    }

    const auto clip = g.getClipBounds();
    const auto glyphOverhang =
        getFontMetrics(fontToDrawIn()).lineHeight() * lineHeightsAGlyphOverhangs;

    for (const auto& fragment:
         upToDateLines().getFragments(line,
                                      clip.x - placed.left - glyphOverhang,
                                      clip.right() - placed.left + glyphOverhang))
        g.drawText(laidOutText(fragment.start, fragment.end),
                   {placed.left + fragment.x, placed.baseline});
}

Slider::Slider(Orientation orientationToUse)
    : orientation(orientationToUse)
{
    setInterceptsMouseClicks(true);
    setMouseCursor(orientationToUse == Orientation::Horizontal
                       ? eacp::Graphics::MouseCursor::ResizeLeftRight
                       : eacp::Graphics::MouseCursor::ResizeUpDown);
}

void Slider::setValue(float newValue, bool notify)
{
    auto clamped = std::clamp(newValue, 0.f, 1.f);

    if (clamped == value)
        return;

    value = clamped;
    repaint();

    if (notify)
        onValueChange(value);
}

void Slider::setDefaultValue(std::optional<float> newDefault)
{
    defaultValue = newDefault;
}

void Slider::setAccentColour(const Color& colour)
{
    accent = colour;
    repaint();
}

void Slider::paint(Graphics& g)
{
    const auto& theme = getHostTheme();
    auto accentColour = accent.value_or(theme.get(ThemeKeys::accent));
    auto area = getLocalBounds();
    auto trackCorner = theme.get(ThemeKeys::sliderCorner);

    g.setColour(theme.get(ThemeKeys::panel));
    g.fillRoundedRect(area, trackCorner);

    if (orientation == Orientation::Horizontal)
    {
        g.setColour(accentColour);
        g.fillRoundedRect(area.withWidth(area.w * value), trackCorner);

        auto thumbX = area.w * value;
        g.setColour(theme.get(ThemeKeys::text));
        g.fillRoundedRect({thumbX - 1.5f, area.y + 2.f, 3.f, area.h - 4.f}, 1.5f);
    }
    else
    {
        auto filledHeight = area.h * value;

        g.setColour(accentColour);
        g.fillRoundedRect(
            {area.x, area.bottom() - filledHeight, area.w, filledHeight},
            trackCorner);

        g.setColour(theme.get(ThemeKeys::text));
        g.fillRoundedRect(
            {area.x + 2.f, area.bottom() - filledHeight - 1.5f, area.w - 4.f, 3.f},
            1.5f);
    }

    g.setColour(theme.get(isMouseOver() || dragging ? ThemeKeys::accent
                                                    : ThemeKeys::outline));
    g.drawRoundedRect(area, trackCorner);
}

void Slider::setValueFromPosition(Point position)
{
    auto area = getLocalBounds();

    if (orientation == Orientation::Horizontal)
        setValue(area.w > 0.f ? position.x / area.w : 0.f, true);
    else
        setValue(area.h > 0.f ? 1.f - position.y / area.h : 0.f, true);
}

namespace
{
template <typename Control>
bool resetToDefault(Control& control, const MouseEvent& event)
{
    if (event.clickCount < 2 || !control.getDefaultValue().has_value())
        return false;

    control.onDragStart();
    control.setValue(*control.getDefaultValue(), true);
    control.onDragEnd();

    return true;
}
} // namespace

void Slider::mouseEnter(const MouseEvent&)
{
    repaint();
}

void Slider::mouseExit(const MouseEvent&)
{
    repaint();
}

void Slider::mouseDown(const MouseEvent& event)
{
    if (resetToDefault(*this, event))
        return;

    dragging = true;
    valueAtDragStart = value;
    onDragStart();
    setValueFromPosition(event.position);
    repaint();
}

void Slider::mouseDrag(const MouseEvent& event)
{
    if (dragging)
        setValueFromPosition(event.position);
}

void Slider::mouseUp(const MouseEvent&)
{
    if (!dragging)
        return;

    dragging = false;
    onDragEnd();
    repaint();
}

namespace
{
bool isTouchDragAlong(const MouseEvent& event, bool horizontal)
{
    auto movement = event.position - event.downPosition;
    auto along = std::abs(horizontal ? movement.x : movement.y);
    auto across = std::abs(horizontal ? movement.y : movement.x);

    return along > touchSlop && along >= across;
}
} // namespace

bool Slider::claimsTouchDrag(const MouseEvent& event)
{
    return dragging
           && isTouchDragAlong(event, orientation == Orientation::Horizontal);
}

void Slider::mouseCancel(const MouseEvent& event)
{
    if (dragging)
        setValue(valueAtDragStart, true);

    mouseUp(event);
}

namespace
{
// Radians clockwise from straight up.
constexpr auto knobStartAngle = 1.2f * GPUWidgets::pi;
constexpr auto knobEndAngle = 2.8f * GPUWidgets::pi;

constexpr auto knobInset = 10.f;
constexpr auto knobMaxLineWidth = 8.f;

constexpr auto knobDragPointsPerSweep = 200.f;

Point onCircle(Point centre, float radius, float angle)
{
    return {centre.x + std::sin(angle) * radius,
            centre.y - std::cos(angle) * radius};
}

struct KnobGeometry
{
    Point centre;
    float arcRadius = 0.f;
    float lineWidth = 0.f;

    bool isEmpty() const { return arcRadius <= 0.f; }
};

KnobGeometry knobGeometry(const Rect& bounds)
{
    auto size = std::min(bounds.w, bounds.h);

    auto inset = std::min(knobInset, size * 0.125f);
    auto radius = size * 0.5f - inset;

    if (radius <= 0.f)
        return {};

    auto lineWidth = std::min(knobMaxLineWidth, radius * 0.5f);

    return {{bounds.x + bounds.w * 0.5f, bounds.y + bounds.h * 0.5f},
            radius - lineWidth * 0.5f,
            lineWidth};
}

GPUWidgets::Path
    arcPath(const KnobGeometry& geometry, float fromAngle, float toAngle)
{
    auto path = GPUWidgets::Path {};
    auto sweep = toAngle - fromAngle;

    if (sweep <= 0.f)
        return path;

    auto outerRadius = geometry.arcRadius + geometry.lineWidth * 0.5f;
    auto tolerance = std::min(path.getFlatness(), outerRadius * 0.5f);
    auto stepAngle = 2.f * std::acos(1.f - tolerance / outerRadius);
    auto steps = std::max(2, (int) std::ceil(sweep / stepAngle));

    path.moveTo(onCircle(geometry.centre, geometry.arcRadius, fromAngle));

    for (auto i = 1; i <= steps; ++i)
        path.lineTo(onCircle(geometry.centre,
                             geometry.arcRadius,
                             fromAngle + sweep * (float) i / (float) steps));

    return path;
}

GPUWidgets::StrokeStyle knobStroke(const KnobGeometry& geometry)
{
    return {.width = geometry.lineWidth,
            .cap = GPUWidgets::LineCap::Round,
            .join = GPUWidgets::LineJoin::Round};
}
} // namespace

Knob::Knob()
{
    setInterceptsMouseClicks(true);
    setMouseCursor(eacp::Graphics::MouseCursor::ResizeUpDown);
}

void Knob::setValue(float newValue, bool notify)
{
    auto clamped = std::clamp(newValue, 0.f, 1.f);

    if (clamped == value)
        return;

    value = clamped;
    rebuildArc();
    repaint();

    if (notify)
        onValueChange(value);
}

void Knob::setDefaultValue(std::optional<float> newDefault)
{
    defaultValue = newDefault;
}

void Knob::setAccentColour(const Color& colour)
{
    accent = colour;
    repaint();
}

void Knob::resized()
{
    rebuildTrack();
    rebuildArc();
}

void Knob::rebuildTrack()
{
    auto geometry = knobGeometry(getLocalBounds());

    if (geometry.isEmpty())
    {
        track.clear();
        return;
    }

    track.setStroke(arcPath(geometry, knobStartAngle, knobEndAngle),
                    knobStroke(geometry));
}

void Knob::rebuildArc()
{
    auto geometry = knobGeometry(getLocalBounds());
    auto toAngle = knobStartAngle + (knobEndAngle - knobStartAngle) * value;

    if (geometry.isEmpty() || toAngle <= knobStartAngle)
    {
        arc.clear();
        return;
    }

    arc.setStroke(arcPath(geometry, knobStartAngle, toAngle), knobStroke(geometry));
}

void Knob::paint(Graphics& g)
{
    const auto& theme = getHostTheme();
    auto geometry = knobGeometry(getLocalBounds());

    if (geometry.isEmpty())
        return;

    g.setColour(theme.get(ThemeKeys::outline));
    g.fillPath(track);

    g.setColour(isMouseOver() || dragging
                    ? theme.get(ThemeKeys::text)
                    : accent.value_or(theme.get(ThemeKeys::accent)));
    g.fillPath(arc);

    auto angle = knobStartAngle + (knobEndAngle - knobStartAngle) * value;
    auto thumbCentre = onCircle(geometry.centre, geometry.arcRadius, angle);
    auto thumbRadius = geometry.lineWidth;

    g.setColour(theme.get(ThemeKeys::text));
    g.fillRoundedRect({thumbCentre.x - thumbRadius,
                       thumbCentre.y - thumbRadius,
                       thumbRadius * 2.f,
                       thumbRadius * 2.f},
                      thumbRadius);
}

void Knob::mouseEnter(const MouseEvent&)
{
    repaint();
}

void Knob::mouseExit(const MouseEvent&)
{
    repaint();
}

void Knob::mouseDown(const MouseEvent& event)
{
    if (resetToDefault(*this, event))
        return;

    dragging = true;
    valueAtDragStart = value;
    onDragStart();
    repaint();
}

void Knob::mouseDrag(const MouseEvent& event)
{
    if (!dragging)
        return;

    auto travel = event.downPosition.y - event.position.y;
    setValue(valueAtDragStart + travel / knobDragPointsPerSweep, true);
}

void Knob::mouseUp(const MouseEvent&)
{
    if (!dragging)
        return;

    dragging = false;
    onDragEnd();
    repaint();
}

bool Knob::claimsTouchDrag(const MouseEvent& event)
{
    return dragging && isTouchDragAlong(event, false);
}

void Knob::mouseCancel(const MouseEvent& event)
{
    if (dragging)
        setValue(valueAtDragStart, true);

    mouseUp(event);
}

ScrollPanel::ScrollPanel()
{
    setInterceptsMouseClicks(true);
}

void ScrollPanel::setContent(Component& newContent)
{
    content = &newContent;
    addAndMakeVisible(newContent);
    resized();
}

float ScrollPanel::maximumScroll() const
{
    if (content == nullptr)
        return 0.f;

    return std::max(0.f, content->getHeight() - getHeight());
}

void ScrollPanel::setScrollPosition(float newOffset)
{
    auto clamped = std::clamp(newOffset, 0.f, maximumScroll());

    if (clamped == scrollOffset)
        return;

    scrollOffset = clamped;
    resized();
    repaint();
}

void ScrollPanel::resized()
{
    if (content == nullptr)
        return;

    auto shrank = getHeight() < lastHeight;
    lastHeight = getHeight();

    scrollOffset = std::clamp(scrollOffset, 0.f, maximumScroll());

    content->setBounds({0.f, -scrollOffset, getWidth(), content->getHeight()});

    if (shrank)
        keepFocusedInView();
}

void ScrollPanel::keepFocusedInView()
{
    auto* owner = getHost();
    auto* focused = owner != nullptr ? owner->getFocusedComponent() : nullptr;

    if (focused == nullptr || content == nullptr)
        return;

    auto* ancestor = focused->getParentComponent();

    while (ancestor != nullptr && ancestor != content)
        ancestor = ancestor->getParentComponent();

    if (ancestor == nullptr && focused != content)
        return;

    auto top = focused->localPointToRoot({}).y - content->localPointToRoot({}).y;
    auto bottom = top + focused->getHeight();

    auto wanted = std::max(scrollOffset, bottom - getHeight());
    wanted = std::min(wanted, top);

    setScrollPosition(wanted);
}

void ScrollPanel::paint(Graphics& g)
{
    g.fillAll(getHostTheme().get(ThemeKeys::background));
}

void ScrollPanel::paintOverChildren(Graphics& g)
{
    auto maximum = maximumScroll();

    if (maximum <= 0.f)
        return;

    paintVerticalScrollbar(g,
                           getHostTheme(),
                           getLocalBounds(),
                           getHeight() / content->getHeight(),
                           scrollOffset / maximum);
}

bool ScrollPanel::mouseWheelMove(const MouseEvent& event)
{
    if (maximumScroll() <= 0.f)
        return false;

    touchScroll.stop();
    setScrollPosition(scrollOffset - wheelStepInPoints(event).y);
    return true;
}

void ScrollPanel::mouseDown(const MouseEvent& event)
{
    if (event.fromTouch)
        touchScroll.press(event);
}

void ScrollPanel::mouseDrag(const MouseEvent& event)
{
    if (event.fromTouch)
        setScrollPosition(touchScroll.drag(event, scrollOffset));
}

void ScrollPanel::mouseUp(const MouseEvent& event)
{
    if (event.fromTouch)
        touchScroll.release(event);
}

void ScrollPanel::mouseCancel(const MouseEvent&)
{
    touchScroll.stop();
}

bool ScrollPanel::interceptsTouch(const MouseEvent& event)
{
    return touchScroll.isFlinging()
           || TouchScrolling::isScrollDrag(event, maximumScroll());
}

bool ScrollPanel::claimsTouchDrag(const MouseEvent& event)
{
    return interceptsTouch(event);
}

bool ScrollPanel::advanceAnimation(double seconds)
{
    setScrollPosition(touchScroll.advance(seconds, scrollOffset, maximumScroll()));

    return touchScroll.isFlinging();
}

const std::string& Label::getText() const
{
    return text;
}

bool Button::getToggleState() const
{
    return toggledOn;
}

const std::string& Checkbox::getText() const
{
    return text;
}

bool Checkbox::isChecked() const
{
    return checked;
}

const std::string& TextEditor::getText() const
{
    return text;
}

bool TextEditor::isReadOnly() const
{
    return readOnly;
}

bool TextEditor::isMultiLine() const
{
    return multiLine;
}

bool TextEditor::getWrapsLines() const
{
    return wrapsLines;
}

bool TextEditor::wantsTextInput() const
{
    return !readOnly;
}

bool TextEditor::getDrawsFrame() const
{
    return drawsFrame;
}

const Insets& TextEditor::getPadding() const
{
    return padding;
}

const std::optional<TextEditor::LineMetrics>& TextEditor::getLineMetrics() const
{
    return lineMetrics;
}

Justification TextEditor::getJustification() const
{
    return justification;
}

const std::string& TextEditor::getPasswordCharacter() const
{
    return passwordCharacter;
}

int TextEditor::getCaretPosition() const
{
    return caret;
}

int TextEditor::getSelectionAnchor() const
{
    return selectionStart;
}

Point TextEditor::getScrollPosition() const
{
    return scrollPosition;
}

void TextEditor::setScrollsByWheel(bool shouldScrollByWheel)
{
    scrollsByWheel = shouldScrollByWheel;
}

bool TextEditor::getScrollsByWheel() const
{
    return scrollsByWheel;
}

void TextEditor::setDrawsScrollbar(bool shouldDrawScrollbar)
{
    drawsScrollbar = shouldDrawScrollbar;
    repaint();
}

bool TextEditor::getDrawsScrollbar() const
{
    return drawsScrollbar;
}

bool TextEditor::canUndo() const
{
    return !undoSteps.empty();
}

bool TextEditor::canRedo() const
{
    return !redoSteps.empty();
}

void TextEditor::setKeyMap(KeyMap keyMapToUse)
{
    keyMap = keyMapToUse;
}

TextEditor::KeyMap TextEditor::getKeyMap() const
{
    return keyMap;
}

bool TextEditor::hasSelection() const
{
    return selectionStart != caret;
}

int TextEditor::selectionLeft() const
{
    return std::min(selectionStart, caret);
}

int TextEditor::selectionRight() const
{
    return std::max(selectionStart, caret);
}

std::string TextEditor::displayed() const
{
    return displayedPrefix((int) text.size());
}

float Slider::getValue() const
{
    return value;
}

const std::optional<float>& Slider::getDefaultValue() const
{
    return defaultValue;
}

float Knob::getValue() const
{
    return value;
}

const std::optional<float>& Knob::getDefaultValue() const
{
    return defaultValue;
}

float ScrollPanel::getScrollPosition() const
{
    return scrollOffset;
}

bool ScrollPanel::isFlinging() const
{
    return touchScroll.isFlinging();
}
} // namespace eacp::UI
