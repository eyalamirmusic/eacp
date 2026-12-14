#include <eacp/Core/Core.h>
#include <eacp/Core/Threads/Thread.h>
#include <eacp/Core/Threads/ThreadUtils.h>
#include <eacp/Core/Threads/Timer.h>
#include <eacp/Core/Utils/TemporaryFile.h>
#include <eacp/Share/Share.h>
#include <NanoTest/NanoTest.h>

// Share::shareAsync and saveToPhotosAsync without a sheet or a library: the
// argument checks every platform makes, the photo kinds, and the async
// contract (one answer, on the main thread, on a later turn). The suite runs
// headless, so even where the platform has a share sheet and a photo library
// nothing is shown or asked: Apple answers `failed`, everywhere else answers
// `unsupported`. The sheet and the library are checked by hand with ShareDemo.

using namespace nano;
using namespace eacp;

namespace ShareTests
{
using Share::SaveToPhotosResult;
using Share::ShareResult;
using Share::Detail::PhotoKind;

template <typename Ready>
bool pumpUntil(Ready ready)
{
    auto poll = Threads::Timer(
        [&]
        {
            if (ready())
                Threads::stopEventLoop();
        },
        Time::MS {5});

    Threads::runEventLoopFor(Time::MS {2000});
    return ready();
}

template <typename Result>
struct Answers
{
    Vector<Result> results;
    bool allOnMainThread = true;

    std::function<void(Result)> callback()
    {
        return [this](Result result)
        {
            allOnMainThread = allOnMainThread && Threads::isMainThread();
            results.add(result);
        };
    }

    // Waits for the first answer, then a little longer for a second that
    // must not come.
    bool answeredOnce()
    {
        pumpUntil([this] { return !results.empty(); });
        Threads::runEventLoopFor(Time::MS {50});
        return results.size() == 1 && allOnMainThread;
    }
};

// Bad arguments and headless both fail; the platform without a sheet says so
// first.
ShareResult shareAnswer()
{
    return Share::canShare() ? ShareResult::failed : ShareResult::unsupported;
}

SaveToPhotosResult photosAnswer()
{
    return Share::canSaveToPhotos() ? SaveToPhotosResult::failed
                                    : SaveToPhotosResult::unsupported;
}

struct WrittenFile
{
    explicit WrittenFile(std::string_view suffix)
        : file(suffix)
    {
        Files::writeFile(file.path(), std::string_view {"not really media"});
    }

    const FilePath& path() const { return file.path(); }

    TemporaryFile file;
};

Share::ShareOptions sharing(Vector<FilePath> files)
{
    auto options = Share::ShareOptions {};
    options.files = std::move(files);
    return options;
}

auto tShareOnlyOnApple = test("Share/shareSheetIsApplesAlone") = []
{
    check(Share::canShare() == Platform::isApple());

    if (!Platform::isApple())
        check(!Share::canSaveToPhotos());
};

auto tPhotoKinds = test("Share/photoKindIsJudgedByExtension") = []
{
    using Share::Detail::photoKindFor;

    check(photoKindFor("clip.mov") == PhotoKind::video);
    check(photoKindFor("dir/clip.MP4") == PhotoKind::video);
    check(photoKindFor("clip.m4v") == PhotoKind::video);
    check(photoKindFor("shot.png") == PhotoKind::image);
    check(photoKindFor("shot.JPG") == PhotoKind::image);
    check(photoKindFor("shot.heic") == PhotoKind::image);
    check(photoKindFor("notes.txt") == PhotoKind::neither);
    check(photoKindFor("clip") == PhotoKind::neither);
    check(photoKindFor("") == PhotoKind::neither);
};

auto tNothingToShare = test("Share/nothingToShareIsInvalid") = []
{
    auto nothing = Share::ShareOptions {};
    check(Share::Detail::invalidShare(nothing) == ShareResult::failed);
};

auto tMissingFile = test("Share/aMissingFileIsInvalid") = []
{
    auto missing = TemporaryFile {".mov"};
    check(Share::Detail::invalidShare(sharing({missing.path()}))
          == ShareResult::failed);
};

auto tOneMissingOfTwo = test("Share/oneMissingFileAmongOthersIsInvalid") = []
{
    auto present = WrittenFile {".mov"};
    auto missing = TemporaryFile {".mov"};
    check(Share::Detail::invalidShare(sharing({present.path(), missing.path()}))
          == ShareResult::failed);
};

auto tValidShares = test("Share/filesTextOrUrlAloneAreValid") = []
{
    auto present = WrittenFile {".mov"};
    check(!Share::Detail::invalidShare(sharing({present.path()})));

    auto text = Share::ShareOptions {};
    text.text = "Look at this";
    check(!Share::Detail::invalidShare(text));

    auto url = Share::ShareOptions {};
    url.url = "https://example.com";
    check(!Share::Detail::invalidShare(url));
};

auto tPhotoFileChecks = test("Share/photoFileMustExistAndBeMedia") = []
{
    using Share::Detail::invalidPhotoFile;

    auto video = WrittenFile {".mov"};
    auto image = WrittenFile {".png"};
    auto text = WrittenFile {".txt"};
    auto missing = TemporaryFile {".mov"};

    check(!invalidPhotoFile(video.path()));
    check(!invalidPhotoFile(image.path()));
    check(invalidPhotoFile(text.path()) == SaveToPhotosResult::failed);
    check(invalidPhotoFile(missing.path()) == SaveToPhotosResult::failed);
};

auto tShareIsLater = test("Share/shareAnswersOnceOnALaterTurn") = []
{
    auto answers = Answers<ShareResult> {};
    Share::shareAsync({}, answers.callback());

    check(answers.results.empty());
    check(answers.answeredOnce());
    check(answers.results[0] == shareAnswer());
};

auto tHeadlessShare = test("Share/headlessShareOfAValidFileShowsNothing") = []
{
    auto present = WrittenFile {".mov"};
    auto answers = Answers<ShareResult> {};
    Share::shareAsync(sharing({present.path()}), answers.callback());

    check(answers.answeredOnce());
    check(answers.results[0] == shareAnswer());
};

auto tShareFromWorker = test("Share/shareFromAWorkerAnswersOnTheMainThread") = []
{
    if (!Platform::hasThreads())
        return;

    auto answers = Answers<ShareResult> {};
    auto callback = answers.callback();

    Threads::Thread([callback] { Share::shareAsync({}, callback); }).join();

    check(answers.answeredOnce());
    check(answers.results[0] == shareAnswer());
};

auto tPhotosIsLater = test("Share/saveToPhotosAnswersOnceOnALaterTurn") = []
{
    auto text = WrittenFile {".txt"};
    auto answers = Answers<SaveToPhotosResult> {};
    Share::saveToPhotosAsync(text.path(), answers.callback());

    check(answers.results.empty());
    check(answers.answeredOnce());
    check(answers.results[0] == photosAnswer());
};

auto tHeadlessPhotos = test("Share/headlessSaveToPhotosAsksNothing") = []
{
    auto video = WrittenFile {".mov"};
    auto answers = Answers<SaveToPhotosResult> {};
    Share::saveToPhotosAsync(video.path(), answers.callback());

    check(answers.answeredOnce());
    check(answers.results[0] == photosAnswer());
};
} // namespace ShareTests
