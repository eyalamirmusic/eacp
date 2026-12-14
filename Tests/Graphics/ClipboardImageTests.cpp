#include "ImagePatterns.h"

#include <eacp/Graphics/Image/ClipboardImage.h>

// The image half of the system clipboard, for real: these write to the
// clipboard everything else on the machine shares, so they put the text that
// was there back afterwards, as Tests/Core's Clipboard group does. Where there
// is no image clipboard copyImage is false and each case stops there.

using namespace nano;
using namespace eacp;

namespace
{
struct ClipboardImageGuard
{
    ClipboardImageGuard()
        : previous(Clipboard::getText())
    {
    }

    ~ClipboardImageGuard()
    {
        if (!previous.empty())
            Clipboard::copyText(previous);
    }

    std::string previous;
};
} // namespace

auto tClipboardImageRoundTrips = test("ClipboardImage/imageSurvivesARoundTrip") = []
{
    const auto guard = ClipboardImageGuard {};
    const auto image = ImagePatterns::makeOpaquePattern(5, 3);
    const auto copied = Clipboard::copyImage(image);

    // A Mac always has a clipboard, so there this must not quietly skip; a
    // Windows service session may have none.
    if (Platform::isMac())
        check(copied);

    if (!copied)
        return;

    check(Clipboard::hasImage());

    const auto pasted = Clipboard::getImage();

    check(pasted.width() == 5);
    check(pasted.height() == 3);
    check(pasted == image);
};

auto tClipboardImageKeepsAlpha = test("ClipboardImage/alphaSurvivesARoundTrip") = []
{
    const auto guard = ClipboardImageGuard {};
    const auto image = ImagePatterns::makeTranslucentPattern(4, 4);

    if (!Clipboard::copyImage(image))
        return;

    check(Clipboard::getImage() == image);
};

auto tClipboardImageReplacesText =
    test("ClipboardImage/copyingAnImageReplacesText") = []
{
    const auto guard = ClipboardImageGuard {};

    Clipboard::copyText("words");

    if (!Clipboard::copyImage(ImagePatterns::makeOpaquePattern(2, 2)))
        return;

    check(!Clipboard::hasText());
    check(Clipboard::getText().empty());
};

auto tClipboardTextIsNotAnImage = test("ClipboardImage/textIsNotReadAsAnImage") = []
{
    const auto guard = ClipboardImageGuard {};

    if (!Clipboard::copyText("not a picture") || !Clipboard::hasText())
        return;

    check(!Clipboard::hasImage());
    check(!Clipboard::getImage().isValid());
};

auto tClipboardEmptyImageIsRefused = test("ClipboardImage/emptyImageIsRefused") = []
{ check(!Clipboard::copyImage(Graphics::Image {})); };
