// The content types the macOS panels and the iOS document picker filter by,
// and the paths their URLs give. No case shows a chooser.

#include "Common.h"

#include <eacp/Core/App/FilePicker-Apple.h>
#include <eacp/Core/ObjC/Strings.h>

using namespace nano;

namespace FilePickerAppleTests
{
using eacp::Apps::Detail::contentTypesFor;
using eacp::Apps::Detail::documentTypesFor;
using eacp::Apps::Detail::pathsFrom;

auto tTypesInOrder = test("FilePicker/Apple/extensionsBecomeTypesInOrder") = []
{
    @autoreleasepool
    {
        auto* types = contentTypesFor({"png", "wav", "mov"});

        check(types.count == 3);
        check([types[0] isEqual:UTTypePNG]);
        check([types[1] isEqual:UTTypeWAV]);
        check([types[2] isEqual:UTTypeQuickTimeMovie]);
    }
};

auto tTypesDeduplicated = test("FilePicker/Apple/extensionsOfOneTypeGiveItOnce") = []
{
    @autoreleasepool
    {
        auto* types = contentTypesFor({"jpg", "jpeg", "JPG"});

        check(types.count == 1);
        check([types.firstObject isEqual:UTTypeJPEG]);
    }
};

auto tNoExtensions = test("FilePicker/Apple/noExtensionsGiveNoTypes") = []
{
    @autoreleasepool
    {
        check(contentTypesFor({}).count == 0);
    }
};

auto tDocumentAnyFile = test("FilePicker/Apple/documentTypesDefaultToAnyItem") = []
{
    @autoreleasepool
    {
        auto* types = documentTypesFor({});

        check(types.count == 1);
        check([types.firstObject isEqual:UTTypeItem]);
    }
};

auto tDocumentFiltered = test("FilePicker/Apple/documentTypesKeepTheFilter") = []
{
    @autoreleasepool
    {
        auto* types = documentTypesFor({"heic", "mp4"});

        check(types.count == 2);
        check([types[0] isEqual:UTTypeHEIC]);
        check([types[1] isEqual:UTTypeMPEG4Movie]);
    }
};

auto tPaths = test("FilePicker/Apple/urlsBecomePathsInOrder") = []
{
    @autoreleasepool
    {
        auto name = std::string {"/tmp/Session (2)/take 1.wav"};
        auto* urls = @[
            [NSURL fileURLWithPath:@"/tmp/a.png"],
            [NSURL URLWithString:@"https://example.com/b.png"],
            [NSURL fileURLWithPath:eacp::Strings::toNSString(name)],
        ];

        check(pathsFrom(urls) == eacp::Vector<std::string> {"/tmp/a.png", name});
        check(pathsFrom(@[]).empty());
    }
};
} // namespace FilePickerAppleTests
