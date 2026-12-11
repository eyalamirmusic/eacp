#include "Common.h"
#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/StdPath.h>
#include <eacp/Core/Utils/TemporaryFile.h>
#include <filesystem>

using namespace nano;
using namespace eacp::Graphics;

namespace
{
std::filesystem::path writeTempFile(const std::filesystem::path& dir,
                                    const std::string& name,
                                    const std::string& contents)
{
    auto path = dir / name;
    eacp::Files::writeFile(eacp::FilePath {path}, contents);
    return path;
}

std::string fileURL(const std::filesystem::path& path)
{
    // Use forward slashes so the URL is well-formed on every platform. POSIX
    // abs paths already start with '/' (audiofile:///abs/...); Windows drive
    // paths (C:/...) get a leading slash too (audiofile:///C:/...).
    auto generic = path.generic_string();
    if (!generic.starts_with('/'))
        generic.insert(generic.begin(), '/');
    return "audiofile://" + generic;
}
} // namespace

auto tFileURLToPath = test("FileProvider/fileURLToPath") = []
{
    check(fileURLToPath("audiofile:///abs/path.wav") == "/abs/path.wav");
    check(fileURLToPath("audiofile:///a/b%20c.wav") == "/a/b c.wav");
    check(fileURLToPath("audiofile:///x.wav?q=1#frag") == "/x.wav");
    check(fileURLToPath("not-a-url").empty());
};

auto tPathFromURL = test("FileProvider/pathFromURL") = []
{
    // scheme://host/<path> -> resource key, ignoring any query + fragment.
    check(pathFromURL("app://local/index.html", "index.html") == "index.html");
    check(pathFromURL("app://local/assets/x.js", "index.html") == "assets/x.js");

    // Hash-routed SPA: WebKit hands the fragment to the custom-scheme handler,
    // so the key must drop it — without this the document 404s (NSURLError
    // -1008) and the page never loads.
    check(pathFromURL("app://local/index.html#/overlays/tamby-avatar", "index.html")
          == "index.html");
    check(pathFromURL("app://local/index.html?v=1#/route", "index.html")
          == "index.html");

    // Bare host / trailing slash fall back to the index file.
    check(pathFromURL("app://local/", "index.html") == "index.html");
    check(pathFromURL("app://local", "index.html") == "index.html");
};

auto tMimeCaseInsensitive = test("FileProvider/mimeForPathCaseInsensitive") = []
{
    check(mimeForPath("song.MP3") == "audio/mpeg");
    check(mimeForPath("a/b/clip.WAV") == "audio/wav");
    check(mimeForPath("art.PNG") == "image/png");
    check(mimeForPath("data.unknownext") == "application/octet-stream");
};

auto tServesWithinRoot = test("FileProvider/servesFileWithinRoot") = []
{
    const auto root = eacp::TemporaryFile {};
    const auto dir = eacp::toStdPath(root.path());
    auto path = writeTempFile(dir, "clip.wav", "0123456789");

    auto provider = fileStreamProvider({dir.string()});
    auto resource = provider(fileURL(path));

    check(resource.has_value());
    check(resource->size == 10);
    check(resource->mimeType == "audio/wav");

    auto buffer = eacp::Array<std::uint8_t, 4> {};
    check(resource->read(2, buffer) == 4);
    check(buffer[0] == '2' && buffer[3] == '5');
};

auto tRejectsOutsideRoot = test("FileProvider/rejectsFileOutsideRoot") = []
{
    const auto root = eacp::TemporaryFile {};
    const auto allowed = eacp::toStdPath(root.path() / "allowed");
    eacp::Files::createDirectories(eacp::FilePath {allowed});

    auto outside =
        writeTempFile(eacp::toStdPath(root.path()), "eacp-fsp-outside.wav", "x");

    auto provider = fileStreamProvider({allowed.string()});
    check(!provider(fileURL(outside)).has_value());
};

auto tMissingFileIsNotServed = test("FileProvider/missingFile") = []
{
    const auto root = eacp::TemporaryFile {};
    const auto dir = eacp::toStdPath(root.path());
    eacp::Files::createDirectories(root.path());

    auto provider = fileStreamProvider({dir.string()});
    check(!provider(fileURL(dir / "does-not-exist.wav")).has_value());
};
