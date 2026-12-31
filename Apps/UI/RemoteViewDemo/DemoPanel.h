#pragma once

#include <eacp/UI/UI.h>

#include <string>

namespace RemoteViewDemoDemo
{
using namespace eacp;

constexpr auto fontPointSize = 13.f;

// A marker going round and round, once every two seconds.
struct Sweep final : UI::Component
{
    void paint(UI::Graphics& g) override;
    void resized() override;
    bool advanceAnimation(double seconds) override;

    float progress = 0.f;
};

// Follows the pointer with a crosshair and says where it is.
struct HoverPad final : UI::Component
{
    HoverPad();

    void paint(UI::Graphics& g) override;
    void mouseEnter(const UI::MouseEvent& event) override;
    void mouseExit(const UI::MouseEvent& event) override;
    void mouseMove(const UI::MouseEvent& event) override;

    UI::Point pointer;
};

struct Rows final : UI::ListBoxModel
{
    int getNumRows() override;
    void paintRow(UI::Graphics& g,
                  int row,
                  const UI::Rect& bounds,
                  bool selected) override;
};

// What both sides of the window show, one of them from another process.
struct DemoPanel final : UI::Component
{
    DemoPanel();

    void paint(UI::Graphics& g) override;
    void resized() override;

private:
    void showClicks();
    void showLevel();

    int clicks = 0;

    UI::Button button {"Click me"};
    UI::Label clickCount;
    UI::Slider level;
    UI::Label levelText;
    UI::TextEditor field;
    HoverPad pad;
    Sweep sweep;

    Rows rows;
    UI::ListBox list;
};
} // namespace RemoteViewDemoDemo
