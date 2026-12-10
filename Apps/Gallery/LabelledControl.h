#pragma once

#include <eacp/UI/UI.h>

#include <cmath>
#include <functional>
#include <string>
#include <utility>

namespace eacp::Gallery
{
// A control with its name over it and its value under it, as a percentage,
// which is what a knob or a fader on a panel is. Knob and Slider answer the
// same calls, so it takes either; the arguments after the start value build the
// control. The start value is also what a double-click resets to.
template <typename Control>
struct LabelledControl final : UI::Component
{
    template <typename... ControlArgs>
    LabelledControl(std::string nameToUse, float startValue, ControlArgs&&... args)
        : name(std::move(nameToUse))
        , control(std::forward<ControlArgs>(args)...)
        , caption(name)
    {
        caption.setThemeColour(UI::ThemeKeys::dimText);
        caption.setJustification(UI::Justification::Centred);
        readout.setJustification(UI::Justification::Centred);

        control.setDefaultValue(startValue);
        control.setValue(startValue);
        showValue();

        control.onDragStart = [this] { onDragStart(); };
        control.onDragEnd = [this] { onDragEnd(); };

        control.onValueChange = [this](float value)
        {
            showValue();
            onValueChange(value);
        };

        addChildren({caption, control, readout});
    }

    void resized() override
    {
        auto area = getLocalBounds();

        caption.setBounds(area.removeFromTop(16.f));
        readout.setBounds(area.removeFromBottom(16.f));
        control.setBounds(shapeControl(area.inset(6.f, 4.f)));
    }

    // The control's own callbacks, passed on once the readout is up to date.
    std::function<void(float)> onValueChange = [](float) {};
    std::function<void()> onDragStart = [] {};
    std::function<void()> onDragEnd = [] {};

    // What the control takes out of the middle: a knob fills it, a fader is a
    // strip or a column across it, the track being the whole of its bounds.
    std::function<UI::Rect(const UI::Rect&)> shapeControl = [](const UI::Rect& area)
    { return area; };

    std::string name;
    Control control;
    UI::Label caption;
    UI::Label readout;

private:
    void showValue()
    {
        readout.setText(
            Strings::format("{}%", std::lround(control.getValue() * 100.f)));
    }
};
} // namespace eacp::Gallery
