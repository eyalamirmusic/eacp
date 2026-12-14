#include <eacp/Core/Sensors/Motion.h>
#include <eacp/UI/UI.h>

#include <Gallery/Demo.h>

#include <algorithm>
#include <string>

// Motion::Sensor at 60 Hz: the DeviceOrientationEvent angles, the attitude,
// rotation rate, gravity and user acceleration written out, and a bubble level
// whose bubble gravity moves. Where there is no device motion (anything but an
// iPhone or iPad, the simulator included) it says so and nothing moves.

namespace MotionDemoDemo
{
using namespace eacp;

namespace
{
constexpr auto bubbleRadius = 22.f;
constexpr auto levelRadius = 120.f;

std::string formatVector(std::string_view name, const Maths::Vec3& value)
{
    return Strings::format(
        "{}: x {:+.3f}  y {:+.3f}  z {:+.3f}", name, value.x, value.y, value.z);
}

struct Level final : UI::Component
{
    void setGravity(const Maths::Vec3& newGravity)
    {
        gravity = newGravity;
        repaint();
    }

    void paint(UI::Graphics& g) override
    {
        auto centre = getLocalBounds().center();
        auto ring = UI::Rect {centre.x - levelRadius,
                              centre.y - levelRadius,
                              levelRadius * 2.f,
                              levelRadius * 2.f};

        g.setColour(UI::Color::gray(0.5f));
        g.drawRoundedRect(ring, levelRadius, 2.f);

        // A bubble floats away from gravity: tilting the right edge down
        // (gravity.x positive) sends it left, the top down sends it up the
        // screen.
        auto offsetX =
            -std::clamp(gravity.x, -1.f, 1.f) * (levelRadius - bubbleRadius);
        auto offsetY =
            -std::clamp(gravity.y, -1.f, 1.f) * (levelRadius - bubbleRadius);
        auto bubble = UI::Rect {centre.x + offsetX - bubbleRadius,
                                centre.y + offsetY - bubbleRadius,
                                bubbleRadius * 2.f,
                                bubbleRadius * 2.f};

        g.setColour({0.36f, 0.72f, 0.98f});
        g.fillRoundedRect(bubble, bubbleRadius);
    }

private:
    Maths::Vec3 gravity;
};

struct Content final : UI::Component
{
    Content()
    {
        for (auto* label: labels())
        {
            label->setFontSize(15.f);
            addAndMakeVisible(*label);
        }

        addAndMakeVisible(level);

        sensor.onSample = [this](const Motion::Sample& sample) { show(sample); };

        if (sensor.start({.updateInterval = 1.0 / 60.0}))
            status.setText("Device motion running, 60 Hz");
        else
            status.setText("No device motion on this device");
    }

    void paint(UI::Graphics& g) override
    {
        g.fillAll(getHostTheme().get(UI::ThemeKeys::background));
    }

    void resized() override
    {
        auto area = getLocalBounds().inset(24.f);

        for (auto* label: labels())
        {
            label->setBounds(area.removeFromTop(28.f));
            area.removeFromTop(4.f);
        }

        level.setBounds(area);
    }

private:
    Vector<UI::Label*> labels()
    {
        return {&status, &angles, &attitude, &rotation, &gravity, &acceleration};
    }

    void show(const Motion::Sample& sample)
    {
        auto tilt = sample.deviceOrientation();
        auto& att = sample.attitude;

        angles.setText(
            Strings::format("alpha {:6.1f}  beta {:+6.1f}  gamma {:+6.1f}",
                            tilt.alpha,
                            tilt.beta,
                            tilt.gamma));
        attitude.setText(
            Strings::format("roll {:+.3f}  pitch {:+.3f}  yaw {:+.3f} rad",
                            att.roll,
                            att.pitch,
                            att.yaw));
        rotation.setText(formatVector("rotation rate (rad/s)", sample.rotationRate));
        gravity.setText(formatVector("gravity (g)", sample.gravity));
        acceleration.setText(
            formatVector("user acceleration (g)", sample.userAcceleration));
        level.setGravity(sample.gravity);
    }

    UI::Label status;
    UI::Label angles {"alpha, beta, gamma: -"};
    UI::Label attitude {"roll, pitch, yaw: -"};
    UI::Label rotation {"rotation rate: -"};
    UI::Label gravity {"gravity: -"};
    UI::Label acceleration {"user acceleration: -"};
    Level level;
    Motion::Sensor sensor;
};

Graphics::WindowOptions makeOptions()
{
    return {.title = "Motion Demo", .width = 560, .height = 640};
}

struct App
{
    UI::HostFor<Content> host {{.fontPointSize = 13.f}};
    Graphics::Window window {host, makeOptions()};
};
} // namespace
} // namespace MotionDemoDemo

EACP_DEMO(MotionDemo)
{
    return eacp::Apps::run<App>();
}
