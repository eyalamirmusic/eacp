// What every platform's choosers share: the single-file choosers over the
// multi-file ones, and the file chooser that stands in for a photo library. No
// case shows a chooser.

#include "Common.h"

using namespace nano;

namespace FilePickerTests
{
using eacp::Vector;
using eacp::Apps::FilePickerOptions;
using eacp::Apps::MediaKind;
using eacp::Apps::MediaPickerOptions;
using eacp::Apps::Detail::firstPath;
using eacp::Apps::Detail::imageFileExtensions;
using eacp::Apps::Detail::mediaFileOptions;
using eacp::Apps::Detail::singleFileOptions;
using eacp::Apps::Detail::videoFileExtensions;

bool lists(const Vector<std::string>& extensions, const std::string& extension)
{
    return extensions.contains(extension);
}

auto tImagesOnly = test("FilePicker/mediaFileOptionsForImagesListsOnlyImages") = []
{
    auto options = mediaFileOptions({.kind = MediaKind::images});

    check(options.allowedExtensions == imageFileExtensions());
    check(lists(options.allowedExtensions, "heic"));
    check(!lists(options.allowedExtensions, "mov"));
    check(!options.allowMultiple);
};

auto tVideosOnly = test("FilePicker/mediaFileOptionsForVideosListsOnlyVideos") = []
{
    auto options = mediaFileOptions({.kind = MediaKind::videos});

    check(options.allowedExtensions == videoFileExtensions());
    check(lists(options.allowedExtensions, "mov"));
    check(lists(options.allowedExtensions, "mp4"));
    check(!lists(options.allowedExtensions, "png"));
};

auto tBoth = test("FilePicker/mediaFileOptionsForBothListsImagesThenVideos") = []
{
    auto options = mediaFileOptions({});
    auto images = imageFileExtensions();
    auto videos = videoFileExtensions();

    check(options.allowedExtensions.size() == images.size() + videos.size());
    check(options.allowedExtensions.front() == images.front());
    check(options.allowedExtensions.back() == videos.back());
};

auto tMediaMultiple = test("FilePicker/mediaFileOptionsCarriesAllowMultiple") = []
{
    auto options =
        mediaFileOptions({.kind = MediaKind::images, .allowMultiple = true});

    check(options.allowMultiple);
};

auto tExtensionsLowerCase = test("FilePicker/mediaExtensionsAreLowerCaseNoDot") = []
{
    auto all = mediaFileOptions({}).allowedExtensions;

    for (const auto& extension: all)
    {
        check(!extension.empty());
        check(extension == eacp::Strings::toLower(extension));
        check(!extension.starts_with('.'));
    }
};

auto tSingleFile = test("FilePicker/singleFileOptionsKeepsAllButAllowMultiple") = []
{
    auto options = FilePickerOptions {};
    options.allowedExtensions = {"wav", "flac"};
    options.title = "Open";
    options.initialDirectory = "/data";
    options.allowMultiple = true;

    auto single = singleFileOptions(options);

    check(!single.allowMultiple);
    check(single.allowedExtensions == options.allowedExtensions);
    check(single.title == options.title);
    check(single.initialDirectory == options.initialDirectory);
};

auto tFirstPath = test("FilePicker/firstPathIsTheFirstOrNullopt") = []
{
    check(!firstPath({}).has_value());
    check(firstPath({"/a", "/b"}) == std::optional<std::string> {"/a"});
};
} // namespace FilePickerTests
