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
constexpr auto editorTextInset = 6.f;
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

bool isUndoModifier(const ModifierKeys& modifiers, TextEditor::KeyMap keyMap)
{
    const auto isShortcutHeld =
        keyMap == TextEditor::KeyMap::Apple ? modifiers.command : modifiers.control;

    return isShortcutHeld && !modifiers.alt;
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
}

Font TextEditor::fontToDrawIn() const
{
    return font.has_value() ? *font : getHostFont();
}

void TextEditor::setText(std::string newText, bool notify)
{
    clearUndo();
    text = std::move(newText);

    caret = (int) text.size();
    selectionStart = caret;
    scrollOffset = 0.f;

    repaint();

    if (notify)
        onTextChange(text);
}

void TextEditor::applyEdit(std::string newText, int newCaret, bool notify)
{
    if (newText != text)
        recordEdit(UndoRun::None, {});

    text = std::move(newText);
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

    auto step = std::move(from.back());
    from.pop_back();
    to.push_back({text, caret, selectionStart});

    text = std::move(step.text);
    caret = step.caret;
    selectionStart = step.selectionStart;
    lastRun = UndoRun::None;

    scrollToCaret();
    repaint();
    onTextChange(text);
}

void TextEditor::recordEdit(UndoRun run, const std::string& inserted)
{
    if (!continuesLastRun(run, inserted))
        undoSteps.push_back({text, caret, selectionStart});

    redoSteps.clear();
    lastRun = run;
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

void TextEditor::setPasswordCharacter(std::string mask)
{
    passwordCharacter = std::move(mask);
    scrollToCaret();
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

int TextEditor::nextCharacter(int from) const
{
    auto position = std::clamp(from, 0, (int) text.size());

    if (position >= (int) text.size())
        return (int) text.size();

    ++position;

    while (position < (int) text.size()
           && Strings::isUtf8Continuation(text[(std::size_t) position]))
        ++position;

    return position;
}

int TextEditor::previousCharacter(int from) const
{
    auto position = std::clamp(from, 0, (int) text.size());

    if (position <= 0)
        return 0;

    --position;

    while (position > 0 && Strings::isUtf8Continuation(text[(std::size_t) position]))
        --position;

    return position;
}

int TextEditor::previousWordStart(int from) const
{
    if (!passwordCharacter.empty())
        return lineStart(from);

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
        return lineEnd(from);

    auto position = std::clamp(from, 0, (int) text.size());

    while (position < (int) text.size() && !isWordByte(text[(std::size_t) position]))
        ++position;

    while (position < (int) text.size() && isWordByte(text[(std::size_t) position]))
        ++position;

    return position;
}

int TextEditor::lineStart(int) const
{
    return 0;
}

int TextEditor::lineEnd(int) const
{
    return (int) text.size();
}

void TextEditor::setCaretPosition(int position)
{
    moveCaret(position, false);
}

void TextEditor::moveCaret(int position, bool extendSelection)
{
    caret = std::clamp(position, 0, (int) text.size());

    while (caret > 0 && caret < (int) text.size()
           && Strings::isUtf8Continuation(text[(std::size_t) caret]))
        --caret;

    if (!extendSelection)
        selectionStart = caret;

    scrollToCaret();
    repaint();
}

void TextEditor::selectAll()
{
    selectionStart = 0;
    caret = (int) text.size();

    scrollToCaret();
    repaint();
}

void TextEditor::deselect()
{
    selectionStart = caret;
    repaint();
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

    if (left != right || !with.empty())
        recordEdit(run, with);

    text.replace((std::size_t) left, (std::size_t) (right - left), with);

    caret = left + (int) with.size();
    selectionStart = caret;
    caretAfterLastEdit = caret;

    scrollToCaret();
    repaint();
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

float TextEditor::textOrigin() const
{
    return editorTextInset - scrollOffset;
}

void TextEditor::scrollToCaret()
{
    auto visibleWidth = getWidth() - editorTextInset * 2.f;

    if (visibleWidth <= 0.f)
        return;

    auto caretX = measureText(displayedPrefix(caret), fontToDrawIn());

    scrollOffset = std::clamp(scrollOffset, caretX - visibleWidth, caretX);
    scrollOffset = std::max(0.f, scrollOffset);

    auto full = measureText(displayed(), fontToDrawIn());

    if (full - scrollOffset < visibleWidth)
        scrollOffset = std::max(0.f, full - visibleWidth);
}

int TextEditor::positionAt(float x) const
{
    auto target = x - textOrigin();

    if (target <= 0.f)
        return 0;

    auto face = fontToDrawIn();
    auto position = 0;

    while (position < (int) text.size())
    {
        auto next = nextCharacter(position);

        auto before = measureText(displayedPrefix(position), face);
        auto after = measureText(displayedPrefix(next), face);

        if (target < (before + after) * 0.5f)
            return position;

        position = next;
    }

    return (int) text.size();
}

void TextEditor::mouseDown(const MouseEvent& event)
{
    if (event.fromTouch)
        return;

    grabKeyboardFocus();

    auto position = positionAt(event.position.x);

    moveCaret(position, event.modifiers.shift);
}

void TextEditor::mouseDrag(const MouseEvent& event)
{
    if (event.fromTouch)
        return;

    moveCaret(positionAt(event.position.x), true);
}

void TextEditor::mouseUp(const MouseEvent& event)
{
    if (!isTouchTap(event))
        return;

    grabKeyboardFocus();
    moveCaret(positionAt(event.position.x), false);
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

    if (pressed == "c" || pressed == "x")
    {
        if (hasSelection())
            Clipboard::copyText(getSelectedText());

        if (pressed == "x" && !readOnly
            && (!hasSelection() || allowsEdit(EditKind::Cut, {})))
            replaceSelection({}, UndoRun::None);

        return true;
    }

    if (pressed == "v")
    {
        if (!readOnly && Clipboard::hasText())
        {
            auto pasted = Clipboard::getText();

            if (allowsEdit(EditKind::Paste, pasted))
                replaceSelection(pasted, UndoRun::None);
        }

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
            moveCaret(lineStart(caret), extend);
            return true;

        case KeyCode::RightArrow:
            moveCaret(lineEnd(caret), extend);
            return true;

        case KeyCode::Delete:
            deleteTo(&TextEditor::lineStart, EditKind::DeleteLineBackwards);
            return true;

        case KeyCode::ForwardDelete:
            deleteTo(&TextEditor::lineEnd, EditKind::DeleteLineForwards);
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
            deleteTo(&TextEditor::previousWordStart, EditKind::DeleteWordBackwards);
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

bool TextEditor::handleShortcutKey(const KeyEvent& event)
{
    return handleUndoKey(event) || handleClipboardKey(event) || handleLineKey(event);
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

        case KeyCode::Home:
        case KeyCode::UpArrow:
            moveCaret(lineStart(caret), extend);
            return true;

        case KeyCode::End:
        case KeyCode::DownArrow:
            moveCaret(lineEnd(caret), extend);
            return true;

        case KeyCode::Delete:
            deleteTo(&TextEditor::previousCharacter, EditKind::DeleteBackwards);
            return true;

        case KeyCode::ForwardDelete:
            deleteTo(&TextEditor::nextCharacter, EditKind::DeleteForwards);
            return true;

        case KeyCode::Return:
        case KeyCode::KeypadEnter:
            clearUndo();
            onReturnKey(text);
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

    auto face = fontToDrawIn();
    g.setFont(face);

    auto scope = Graphics::ScopedState {g};
    g.reduceClipRegion(area.inset(editorTextInset * 0.5f, 1.f));

    auto baseline = (area.h - g.lineHeight()) * 0.5f + g.ascent();
    auto origin = textOrigin();

    if (text.empty() && !placeholder.empty())
    {
        g.setColour(theme.get(ThemeKeys::dimText));
        g.drawText(placeholder, {origin, baseline});
        return;
    }

    if (hasSelection() && focused)
    {
        auto left = g.measureText(displayedPrefix(selectionLeft()));
        auto right = g.measureText(displayedPrefix(selectionRight()));

        g.setColour(accentColour.withAlpha(0.35f));
        g.fillRect({origin + left, 2.f, right - left, area.h - 4.f});
    }

    g.setColour(colour.value_or(theme.get(ThemeKeys::text)));
    g.drawText(displayed(), {origin, baseline});

    if (!focused || readOnly)
        return;

    auto caretX = origin + g.measureText(displayedPrefix(caret));

    g.setColour(accentColour);
    g.fillRect({caretX, 3.f, 1.5f, area.h - 6.f});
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

    const auto& theme = getHostTheme();
    auto area = getLocalBounds();
    auto trackWidth = 4.f;
    auto track = area.fromRight(trackWidth);

    auto visibleProportion = getHeight() / content->getHeight();
    auto thumbHeight = std::max(24.f, area.h * visibleProportion);
    auto thumbY = (area.h - thumbHeight) * (scrollOffset / maximum);

    g.setColour(theme.get(ThemeKeys::outline));
    g.fillRoundedRect(track, trackWidth * 0.5f);

    g.setColour(theme.get(ThemeKeys::dimText));
    g.fillRoundedRect({track.x, thumbY, trackWidth, thumbHeight}, trackWidth * 0.5f);
}

bool ScrollPanel::mouseWheelMove(const MouseEvent& event)
{
    if (maximumScroll() <= 0.f)
        return false;

    auto step = event.preciseWheel ? event.wheelDelta.y : event.wheelDelta.y * 40.f;

    touchScroll.stop();
    setScrollPosition(scrollOffset - step);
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

bool TextEditor::wantsTextInput() const
{
    return !readOnly;
}

bool TextEditor::getDrawsFrame() const
{
    return drawsFrame;
}

const std::string& TextEditor::getPasswordCharacter() const
{
    return passwordCharacter;
}

int TextEditor::getCaretPosition() const
{
    return caret;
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
