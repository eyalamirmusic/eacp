#include <eacp/Share/Share.h>
#include <eacp/UI/UI.h>
#include <eacp/Video/SyntheticClip.h>

#include <Gallery/Demo.h>

// Share::shareAsync and saveToPhotosAsync, by hand: a short generated clip and
// a generated image, each shared through the system sheet or added to the
// photo library, and a text with a link shared alone. Each share button
// anchors the sheet to itself, which is where the iPad popover and the macOS
// picker point. The answer is written beside the buttons.

namespace ShareDemoDemo
{
using namespace eacp;

namespace
{
Video::SyntheticClipOptions clipOptions()
{
    auto options = Video::SyntheticClipOptions {};
    options.width = 640;
    options.height = 360;
    options.duration = 3.0;
    return options;
}

FilePath sampleImage()
{
    auto path = FilePath::tempDirectory() / "eacp-share-demo.png";
    auto image = Graphics::Image {256, 256};

    for (auto y = 0; y < image.height(); ++y)
        for (auto x = 0; x < image.width(); ++x)
            image.set(x, y, Graphics::Color(x / 255.f, y / 255.f, 0.6f, 1.f));

    image.save(path);
    return path;
}

std::string describe(Share::ShareResult result)
{
    switch (result)
    {
        case Share::ShareResult::shared:
            return "shared";
        case Share::ShareResult::cancelled:
            return "cancelled";
        case Share::ShareResult::failed:
            return "failed";
        case Share::ShareResult::unsupported:
            return "unsupported here";
    }

    return {};
}

std::string describe(Share::SaveToPhotosResult result)
{
    switch (result)
    {
        case Share::SaveToPhotosResult::saved:
            return "saved to Photos";
        case Share::SaveToPhotosResult::denied:
            return "access to Photos denied";
        case Share::SaveToPhotosResult::failed:
            return "failed";
        case Share::SaveToPhotosResult::unsupported:
            return "unsupported here";
    }

    return {};
}

struct Content final : UI::Component
{
    Content()
    {
        addButton("Share the clip", [this](UI::Button& b) { shareFile(clip, b); });
        addButton("Save the clip to Photos", [this](UI::Button&) { save(clip); });
        addButton("Share the image", [this](UI::Button& b) { shareFile(image, b); });
        addButton("Save the image to Photos", [this](UI::Button&) { save(image); });
        addButton("Share a text and a link",
                  [this](UI::Button& b) { shareText(b); });

        answer.setFontSize(15.f);
        addAndMakeVisible(answer);
    }

    void paint(UI::Graphics& g) override
    {
        g.fillAll(getHostTheme().get(UI::ThemeKeys::background));
    }

    void resized() override
    {
        auto area = getLocalBounds().inset(24.f);
        auto isNarrow = area.w < 560.f;
        auto column = isNarrow ? area : area.removeFromLeft(260.f);

        for (auto& button: buttons)
        {
            button->setBounds(column.removeFromTop(36.f));
            column.removeFromTop(10.f);
        }

        if (isNarrow)
            area = column;
        else
            area.removeFromLeft(24.f);

        answer.setBounds(area.removeFromTop(36.f));
    }

private:
    void addButton(const std::string& label,
                   std::function<void(UI::Button&)> onClick)
    {
        auto& button = buttons.createNew(label);
        button.onClick = [&button, onClick] { onClick(button); };
        addAndMakeVisible(button);
    }

    static Share::ShareOptions anchoredTo(UI::Button& button)
    {
        auto origin = button.localPointToRoot({});
        auto options = Share::ShareOptions {};
        options.anchorView = button.getHost();
        options.anchorBounds =
            button.getLocalBounds().withPosition(origin.x, origin.y);
        return options;
    }

    void shareFile(const FilePath& file, UI::Button& button)
    {
        auto options = anchoredTo(button);
        options.files = {file};
        share(options);
    }

    void shareText(UI::Button& button)
    {
        auto options = anchoredTo(button);
        options.text = "Shared from eacp's ShareDemo";
        options.url = "https://github.com/eyalamirmusic/eacp";
        share(options);
    }

    void share(const Share::ShareOptions& options)
    {
        Share::shareAsync(options,
                          [this](Share::ShareResult result)
                          { answer.setText("Share: " + describe(result)); });
    }

    void save(const FilePath& file)
    {
        Share::saveToPhotosAsync(file,
                                 [this](Share::SaveToPhotosResult result)
                                 { answer.setText("Photos: " + describe(result)); });
    }

    FilePath clip = Video::cachedSyntheticClip(clipOptions());
    FilePath image = sampleImage();
    OwnedVector<UI::Button> buttons;
    UI::Label answer {Share::canShare() ? "Nothing shared yet"
                                        : "No share sheet on this platform"};
};

Graphics::WindowOptions makeOptions()
{
    return {.title = "Share Demo", .width = 760, .height = 420};
}

struct App
{
    UI::HostFor<Content> host {{.fontPointSize = 13.f}};
    Graphics::Window window {host, makeOptions()};
};
} // namespace
} // namespace ShareDemoDemo

EACP_DEMO(ShareDemo)
{
    return eacp::Apps::run<App>();
}
