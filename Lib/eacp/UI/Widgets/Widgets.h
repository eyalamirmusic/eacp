#pragma once

#include "../Component/Component.h"
#include "ThemeKeys.h"
#include "TouchScroller.h"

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

// A single line of editable text. No input methods, right-to-left text or undo.
class TextEditor final : public Component
{
public:
    explicit TextEditor(std::string textToUse = {});

    // Moves the caret to the end and drops the selection.
    void setText(std::string newText, bool notify = false);
    const std::string& getText() const;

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

    // Drawn in place of every character; getText still returns the typed text.
    // Empty, the default, draws the text.
    void setPasswordCharacter(std::string mask);
    const std::string& getPasswordCharacter() const;

    // In bytes, clamped, and never inside a UTF-8 sequence.
    void setCaretPosition(int position);
    int getCaretPosition() const;

    void selectAll();
    void deselect();
    bool hasSelection() const;
    std::string getSelectedText() const;

    enum class EditKind
    {
        Typing,
        Paste,
        Cut,
        DeleteBackwards,
        DeleteForwards
    };

    // Before the editor's own handling; true consumes the key. May delete the
    // editor.
    std::function<bool(const KeyEvent&)> onKeyDown = [](const KeyEvent&)
    { return false; };

    // Before a user's edit, with the text going in (empty when deleting); false
    // refuses it. May delete the editor.
    std::function<bool(EditKind, const std::string&)> onBeforeEdit =
        [](EditKind, const std::string&) { return true; };

    std::function<void(const std::string&)> onTextChange = [](const std::string&) {};

    std::function<void(bool focused)> onFocusChange = [](bool) {};

    std::function<void(const std::string&)> onReturnKey = [](const std::string&) {};
    std::function<void()> onEscapeKey = [] {};

    void paint(Graphics& g) override;

    bool keyDown(const KeyEvent& event) override;

    // A touch focuses the editor when it lifts, and only if it was a tap.
    void mouseDown(const MouseEvent& event) override;
    void mouseDrag(const MouseEvent& event) override;
    void mouseUp(const MouseEvent& event) override;

    void focusGained() override;
    void focusLost() override;

    bool wantsTextInput() const override;

private:
    Font fontToDrawIn() const;

    int nextCharacter(int from) const;
    int previousCharacter(int from) const;

    int selectionLeft() const;
    int selectionRight() const;

    void moveCaret(int position, bool extendSelection);

    // False once the editor is deleted, too: touch no member after it.
    bool allowsEdit(EditKind kind, const std::string& textGoingIn);

    void replaceSelection(const std::string& with);
    void deleteBackwards();
    void deleteForwards();

    int positionAt(float x) const;

    float textOrigin() const;
    void scrollToCaret();

    bool handleClipboardKey(const KeyEvent& event);

    std::string displayedPrefix(int bytes) const;
    std::string displayed() const;

    std::string text;
    std::string placeholder;
    std::string passwordCharacter;

    std::optional<Color> colour;
    std::optional<Color> accent;
    std::optional<Font> font;

    int caret = 0;
    int selectionStart = 0;

    float scrollOffset = 0.f;
    bool readOnly = false;
    bool drawsFrame = true;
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
