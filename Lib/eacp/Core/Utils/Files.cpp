#include "Files.h"
#include "FilesPlatform.h"
#include "StdPath.h"
#include "Strings.h"

#include "../Platform/Platform.h"
#include "../Plugins/ModuleInfo.h"

#include <algorithm>
#include <atomic>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace eacp::Files
{
namespace
{
std::filesystem::path resolveForWriting(const std::filesystem::path& path)
{
    auto ec = std::error_code {};
    auto resolved = std::filesystem::canonical(path, ec);

    return ec ? path : resolved;
}

std::filesystem::path temporaryBeside(const std::filesystem::path& target)
{
    static auto counter = std::atomic<unsigned> {0};

    for (auto attempt = 0; attempt < 64; ++attempt)
    {
        auto candidate = target;
        candidate += ".eacp-tmp-" + std::to_string(counter.fetch_add(1));

        auto ec = std::error_code {};

        if (!std::filesystem::exists(candidate, ec))
            return candidate;
    }

    throw std::runtime_error("no free temporary name beside '" + target.string()
                             + "'");
}
} // namespace

std::string readFile(const FilePath& path)
{
    const auto stdPath = toStdPath(path);

    auto stream = std::ifstream(stdPath, std::ios::binary);

    if (!stream.is_open())
        return {};

    auto contents = std::string {};
    auto sizeError = std::error_code {};

    if (const auto size = std::filesystem::file_size(stdPath, sizeError); !sizeError)
    {
        contents.resize(static_cast<std::size_t>(size));
        stream.read(contents.data(), static_cast<std::streamsize>(contents.size()));

        contents.resize(static_cast<std::size_t>(stream.gcount()));
    }

    if (stream && stream.peek() != std::char_traits<char>::eof())
    {
        auto rest = std::ostringstream {};
        rest << stream.rdbuf();
        contents += rest.str();
    }

    return contents;
}

void writeFile(const FilePath& path, Span<const std::uint8_t> bytes)
{
    auto fsPath = toStdPath(path);

    if (fsPath.has_parent_path())
        std::filesystem::create_directories(fsPath.parent_path());

    auto stream = std::ofstream(fsPath, std::ios::binary | std::ios::trunc);
    if (!stream)
        throw std::runtime_error("cannot open '" + path.str() + "' for writing");

    stream.write(reinterpret_cast<const char*>(bytes.data()),
                 static_cast<std::streamsize>(bytes.size()));

    if (!stream)
        throw std::runtime_error("cannot write '" + path.str() + "'");
}

void writeFile(const FilePath& path, std::string_view text)
{
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(text.data());
    writeFile(path, Span<const std::uint8_t> {bytes, text.size()});
}

void writeFileAtomically(const FilePath& path, Span<const std::uint8_t> bytes)
{
    auto fsPath = toStdPath(path);

    if (fsPath.has_parent_path())
        std::filesystem::create_directories(fsPath.parent_path());

    auto target = resolveForWriting(fsPath);
    auto temporary = temporaryBeside(target);

    auto abandon = [&](const std::string& what)
    {
        auto ec = std::error_code {};
        std::filesystem::remove(temporary, ec);

        return std::runtime_error(what + " '" + path.str() + "'");
    };

    {
        auto stream = std::ofstream(temporary, std::ios::binary | std::ios::trunc);

        if (!stream)
            throw abandon("cannot open a temporary file beside");

        stream.write(reinterpret_cast<const char*>(bytes.data()),
                     static_cast<std::streamsize>(bytes.size()));

        stream.close();

        if (!stream)
            throw abandon("cannot write");
    }

    auto ec = std::error_code {};

    if (auto existing = std::filesystem::status(target, ec); !ec)
        std::filesystem::permissions(temporary, existing.permissions(), ec);

    if (Detail::replaceFile(temporary, target))
        throw abandon("cannot replace");
}

void writeFileAtomically(const FilePath& path, std::string_view text)
{
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(text.data());
    writeFileAtomically(path, Span<const std::uint8_t> {bytes, text.size()});
}

bool createDirectories(const FilePath& directory)
{
    auto error = std::error_code {};
    std::filesystem::create_directories(toStdPath(directory), error);
    return !error;
}

bool removeAll(const FilePath& path)
{
    auto error = std::error_code {};
    std::filesystem::remove_all(toStdPath(path), error);
    return !error;
}

bool exists(const FilePath& path)
{
    auto ec = std::error_code {};
    return std::filesystem::exists(toStdPath(path), ec);
}

bool isFile(const FilePath& path)
{
    auto ec = std::error_code {};
    return std::filesystem::is_regular_file(toStdPath(path), ec);
}

bool isDirectory(const FilePath& path)
{
    auto ec = std::error_code {};
    return std::filesystem::is_directory(toStdPath(path), ec);
}

namespace
{
bool somethingAt(const std::filesystem::path& path)
{
    auto ec = std::error_code {};
    return std::filesystem::exists(std::filesystem::symlink_status(path, ec));
}

bool createParentOf(const std::filesystem::path& path)
{
    if (!path.has_parent_path())
        return true;

    auto ec = std::error_code {};
    std::filesystem::create_directories(path.parent_path(), ec);
    return !ec;
}

bool isSameEntry(const std::filesystem::path& a, const std::filesystem::path& b)
{
    auto ec = std::error_code {};
    return std::filesystem::equivalent(a, b, ec) && !ec;
}

bool copyEntry(const std::filesystem::path& from, const std::filesystem::path& to)
{
    auto ec = std::error_code {};
    const auto status = std::filesystem::symlink_status(from, ec);

    if (ec)
        return false;

    if (std::filesystem::is_symlink(status))
        std::filesystem::copy_symlink(from, to, ec);
    else if (std::filesystem::is_directory(status))
        std::filesystem::copy(from,
                              to,
                              std::filesystem::copy_options::recursive
                                  | std::filesystem::copy_options::copy_symlinks,
                              ec);
    else
        std::filesystem::copy_file(
            from, to, std::filesystem::copy_options::overwrite_existing, ec);

    return !ec;
}

bool isTargetInTheWay(const std::error_code& ec)
{
    if (ec == std::errc::file_exists || ec == std::errc::directory_not_empty
        || ec == std::errc::is_a_directory)
        return true;

    if constexpr (Platform::isWindows())
        return ec == std::errc::permission_denied;
    else
        return false;
}

bool writeBytes(std::ostream& stream, Span<const std::uint8_t> bytes)
{
    stream.write(reinterpret_cast<const char*>(bytes.data()),
                 static_cast<std::streamsize>(bytes.size()));
    stream.flush();

    return static_cast<bool>(stream);
}
} // namespace

bool copyFile(const FilePath& from, const FilePath& to)
{
    const auto source = toStdPath(from);
    const auto target = toStdPath(to);

    if (!isFile(from) || !createParentOf(target))
        return false;

    if (isSameEntry(source, target))
        return true;

    auto ec = std::error_code {};
    std::filesystem::copy_file(
        source, target, std::filesystem::copy_options::overwrite_existing, ec);

    return !ec;
}

bool copyDirectory(const FilePath& from, const FilePath& to)
{
    const auto source = toStdPath(from);
    const auto target = toStdPath(to);

    const auto overlaps = isWithin(to, from) || isWithin(from, to);

    if (!isDirectory(from) || overlaps)
        return false;

    if (!removeAll(to) || !createParentOf(target))
        return false;

    auto ec = std::error_code {};
    std::filesystem::copy(source,
                          target,
                          std::filesystem::copy_options::recursive
                              | std::filesystem::copy_options::copy_symlinks,
                          ec);

    return !ec;
}

bool moveFile(const FilePath& from, const FilePath& to)
{
    const auto source = toStdPath(from);
    const auto target = toStdPath(to);

    if (!somethingAt(source))
        return false;

    if (from == to)
        return true;

    const auto sameEntry = isSameEntry(source, target);

    if (!sameEntry && isWithin(from, to))
        return false;

    auto statusError = std::error_code {};
    const auto sourceIsDirectory = std::filesystem::is_directory(
        std::filesystem::symlink_status(source, statusError));

    if (sourceIsDirectory && !sameEntry && isWithin(to, from))
        return false;

    if (!createParentOf(target))
        return false;

    auto ec = std::error_code {};
    std::filesystem::rename(source, target, ec);

    if (!ec)
        return true;

    if (isTargetInTheWay(ec) && somethingAt(target) && !sameEntry)
    {
        if (!removeAll(to))
            return false;

        ec.clear();
        std::filesystem::rename(source, target, ec);

        if (!ec)
            return true;
    }

    if (ec != std::errc::cross_device_link)
        return false;

    if (!removeAll(to) || !copyEntry(source, target))
    {
        removeAll(to);
        return false;
    }

    return removeAll(from);
}

bool isSameFile(const FilePath& a, const FilePath& b)
{
    auto ec = std::error_code {};
    return std::filesystem::equivalent(toStdPath(a), toStdPath(b), ec) && !ec;
}

bool isWithin(const FilePath& path, const FilePath& directory)
{
    const auto inner = Detail::resolvedPath(path);
    const auto outer = Detail::resolvedPath(directory);

    if (inner.empty() || outer.empty())
        return false;

    auto element = inner.begin();

    for (const auto& name: outer)
    {
        if (element == inner.end() || !Detail::isSamePathElement(*element, name))
            return false;

        ++element;
    }

    return true;
}

bool setExecutable(const FilePath& path)
{
    if constexpr (Platform::isWindows())
    {
        return true;
    }
    else
    {
        constexpr auto executeForEveryone = std::filesystem::perms::owner_exec
                                            | std::filesystem::perms::group_exec
                                            | std::filesystem::perms::others_exec;
        auto ec = std::error_code {};
        std::filesystem::permissions(toStdPath(path),
                                     executeForEveryone,
                                     std::filesystem::perm_options::add,
                                     ec);
        return !ec;
    }
}

FilePath absolute(const FilePath& path)
{
    if (path.empty())
        return {};

    auto ec = std::error_code {};
    auto result = std::filesystem::absolute(toStdPath(path), ec);

    if (ec)
        return {};

    return FilePath {result};
}

FilePath canonical(const FilePath& path)
{
    if (path.empty())
        return {};

    auto ec = std::error_code {};
    auto result = std::filesystem::canonical(toStdPath(path), ec);

    if (ec)
        return {};

    return FilePath {result};
}

FilePath weaklyCanonical(const FilePath& path)
{
    auto absolutePath = absolute(path);

    if (absolutePath.empty())
        return {};

    auto ec = std::error_code {};
    auto result = std::filesystem::weakly_canonical(toStdPath(absolutePath), ec);

    if (ec)
        return {};

    return FilePath {result};
}

FilePath readSymlink(const FilePath& path)
{
    auto ec = std::error_code {};
    auto target = std::filesystem::read_symlink(toStdPath(path), ec);

    if (ec)
        return {};

    return FilePath {target};
}

bool removeFile(const FilePath& path)
{
    const auto fsPath = toStdPath(path);
    auto ec = std::error_code {};
    const auto status = std::filesystem::symlink_status(fsPath, ec);

    if (ec || !std::filesystem::exists(status)
        || std::filesystem::is_directory(status))
        return false;

    return std::filesystem::remove(fsPath, ec) && !ec;
}

bool appendFile(const FilePath& path, Span<const std::uint8_t> bytes)
{
    const auto fsPath = toStdPath(path);

    if (!createParentOf(fsPath))
        return false;

    auto stream = std::ofstream(fsPath, std::ios::binary | std::ios::app);
    return stream && writeBytes(stream, bytes);
}

bool appendFile(const FilePath& path, std::string_view text)
{
    return appendFile(path,
                      Span {reinterpret_cast<const std::uint8_t*>(text.data()),
                            (int) text.size()});
}

bool writeFileAt(const FilePath& path,
                 std::uint64_t offset,
                 Span<const std::uint8_t> bytes)
{
    const auto fsPath = toStdPath(path);

    if (!createParentOf(fsPath))
        return false;

    if (!somethingAt(fsPath) && !std::ofstream(fsPath, std::ios::binary))
        return false;

    auto stream =
        std::fstream(fsPath, std::ios::binary | std::ios::in | std::ios::out);

    if (!stream)
        return false;

    stream.seekp(static_cast<std::streamoff>(offset));
    return stream && writeBytes(stream, bytes);
}

namespace
{
std::vector<std::size_t> codePointStarts(std::string_view text)
{
    auto starts = std::vector<std::size_t> {};

    for (auto index = std::size_t {0}; index < text.size(); ++index)
        if (index == 0 || !Strings::isUtf8Continuation(text[index]))
            starts.push_back(index);

    return starts;
}

bool isIllegalInFileName(char character)
{
    return std::string_view {"\"#@,;:<>*^|?\\/"}.find(character)
           != std::string_view::npos;
}
} // namespace

std::string legalFileName(std::string_view name)
{
    constexpr auto maxLength = std::size_t {128};
    constexpr auto maxKeptExtensionLength = std::size_t {11};

    auto legal = std::string {};

    for (auto character: name)
        if (!isIllegalInFileName(character))
            legal += character;

    const auto starts = codePointStarts(legal);
    const auto length = starts.size();

    if (length <= maxLength)
        return legal;

    const auto byteOf = [&](std::size_t character)
    { return character < length ? starts[character] : legal.size(); };

    const auto dotByte = legal.find_last_of('.');

    if (dotByte != std::string::npos)
    {
        const auto dot = static_cast<std::size_t>(
            std::lower_bound(starts.begin(), starts.end(), dotByte)
            - starts.begin());
        const auto extensionLength = length - dot;

        if (dot > 0 && extensionLength <= maxKeptExtensionLength)
            return legal.substr(0, byteOf(maxLength - extensionLength))
                   + legal.substr(dotByte);
    }

    return legal.substr(0, byteOf(maxLength));
}

namespace
{
bool isAllDigits(std::string_view text)
{
    return std::all_of(text.begin(), text.end(), Strings::isAsciiDigit);
}
} // namespace

FilePath nonexistentChild(const FilePath& directory,
                          std::string_view prefix,
                          std::string_view suffix)
{
    auto candidate = directory / (std::string {prefix} + std::string {suffix});

    if (!somethingAt(toStdPath(candidate)))
        return candidate;

    auto base = std::string {prefix};
    auto number = 1;

    if (Strings::trim(base).ends_with(')'))
    {
        const auto open = base.find_last_of('(');
        const auto close = base.find_last_of(')');

        if (open != std::string::npos && open > 0 && close > open
            && isAllDigits(
                std::string_view {base}.substr(open + 1, close - open - 1)))
        {
            number = Strings::parseIntOr(
                std::string_view {base}.substr(open + 1, close - open - 1));
            base.erase(open);
        }
    }

    do
    {
        auto name =
            base + "(" + std::to_string(++number) + ")" + std::string {suffix};
        candidate = directory / name;
    } while (somethingAt(toStdPath(candidate)));

    return candidate;
}

FilePath nonexistentSibling(const FilePath& path)
{
    if (!somethingAt(toStdPath(path)))
        return path;

    return nonexistentChild(path.parentDirectory(), path.stem(), path.extension());
}

namespace
{
std::vector<std::string> splitWildcards(std::string_view pattern)
{
    auto wildcards = std::vector<std::string> {};

    while (!pattern.empty())
    {
        const auto separator = pattern.find_first_of(";,");

        if (auto wildcard = Strings::trim(pattern.substr(0, separator));
            !wildcard.empty())
            wildcards.push_back(Strings::toLower(wildcard));

        if (separator == std::string_view::npos)
            break;

        pattern.remove_prefix(separator + 1);
    }

    return wildcards;
}

std::vector<std::string_view> wildcardCharacters(std::string_view text)
{
    auto characters = std::vector<std::string_view> {};
    const auto starts = codePointStarts(text);

    for (auto index = std::size_t {0}; index < starts.size(); ++index)
    {
        const auto end = index + 1 < starts.size() ? starts[index + 1] : text.size();
        characters.push_back(text.substr(starts[index], end - starts[index]));
    }

    return characters;
}

bool matchesOneWildcard(std::string_view lowerName, std::string_view wildcard)
{
    const auto name = wildcardCharacters(lowerName);
    const auto pattern = wildcardCharacters(wildcard);

    auto n = std::size_t {0};
    auto p = std::size_t {0};
    auto starAt = std::string_view::npos;
    auto resumeAt = std::size_t {0};

    while (n < name.size())
    {
        if (p < pattern.size() && pattern[p] == "*")
        {
            starAt = p++;
            resumeAt = n;
        }
        else if (p < pattern.size() && (pattern[p] == "?" || pattern[p] == name[n]))
        {
            ++p;
            ++n;
        }
        else if (starAt != std::string_view::npos)
        {
            p = starAt + 1;
            n = ++resumeAt;
        }
        else
        {
            return false;
        }
    }

    while (p < pattern.size() && pattern[p] == "*")
        ++p;

    return p == pattern.size();
}

bool matchesAnyWildcard(std::string_view name,
                        const std::vector<std::string>& wildcards)
{
    if (wildcards.empty())
        return true;

    const auto lowerName = Strings::toLower(name);

    return std::any_of(wildcards.begin(),
                       wildcards.end(),
                       [&](const std::string& wildcard)
                       { return matchesOneWildcard(lowerName, wildcard); });
}
} // namespace

bool matchesWildcard(std::string_view name, std::string_view pattern)
{
    return matchesAnyWildcard(name, splitWildcards(pattern));
}

FilePath applicationPath()
{
    auto module = Plugins::getProductModulePath();

    if (module.empty())
        return {};

    if constexpr (Platform::isIOS())
        return module.parentDirectory();

    if constexpr (Platform::isMac())
        if (auto bundle = enclosingBundle(module); !bundle.empty())
            return bundle;

    return module;
}

FilePath enclosingBundle(const FilePath& binary)
{
    constexpr auto bundleTail = std::string_view {"/Contents/MacOS"};

    const auto parent = binary.parentDirectory();
    const auto& text = parent.str();

    if (text.size() <= bundleTail.size()
        || !Strings::equalsCaseInsensitive(
            std::string_view {text}.substr(text.size() - bundleTail.size()),
            bundleTail))
        return {};

    return parent.parentDirectory().parentDirectory();
}

namespace
{
std::filesystem::path withoutTrailingSeparator(std::filesystem::path path)
{
    path = path.lexically_normal();

    if (!path.has_filename() && path.has_relative_path())
        return path.parent_path();

    return path;
}
} // namespace

bool openWithSystem(const FilePath& path)
{
    try
    {
        auto target = Detail::systemTarget(path);
        return !target.empty() && Detail::openWithSystem(target);
    }
    catch (...)
    {
        return false;
    }
}

bool revealInFileManager(const FilePath& path)
{
    try
    {
        auto target = Detail::systemTarget(path);
        return !target.empty() && Detail::revealInFileManager(target);
    }
    catch (...)
    {
        return false;
    }
}

FilePath revealFallbackDirectory(const FilePath& path)
{
    auto item = withoutTrailingSeparator(toStdPath(path));
    auto parent = item.parent_path();

    return FilePath {parent.empty() ? item : parent};
}

namespace
{
EntryKind kindOf(const std::filesystem::file_status& status)
{
    if (std::filesystem::is_symlink(status))
        return EntryKind::symlink;

    if (std::filesystem::is_directory(status))
        return EntryKind::directory;

    if (std::filesystem::is_regular_file(status))
        return EntryKind::file;

    return EntryKind::other;
}

bool isHiddenName(const std::filesystem::path& path)
{
    const auto name = path.filename().generic_u8string();
    return !name.empty() && name.front() == u8'.';
}

class DirectoryWalker
{
public:
    DirectoryWalker(const DirectoryOptions& optionsToUse,
                    const VisitingFunc& visitorToUse)
        : options(optionsToUse)
        , visitor(visitorToUse)
        , wildcards(splitWildcards(optionsToUse.pattern))
    {
    }

    bool walk(const std::filesystem::path& root)
    {
        auto ec = std::error_code {};
        auto iterator = std::filesystem::directory_iterator(root, ec);

        if (ec)
        {
            report(root, "cannot list", ec);
            return false;
        }

        if (options.symlinks == Symlinks::follow)
            rememberEntered(root);

        walkChildren(std::move(iterator), root, 0);
        return true;
    }

private:
    Visit walkChildren(std::filesystem::directory_iterator iterator,
                       const std::filesystem::path& directory,
                       int depth)
    {
        auto [children, listing] =
            collectChildren(std::move(iterator), directory, depth);

        if (listing == Visit::stop)
            return Visit::stop;

        for (const auto& child: children)
        {
            if (!passesPattern(child))
                continue;

            const auto verdict = visitor(child);

            if (verdict == Visit::stop)
                return Visit::stop;

            if (verdict == Visit::next && options.recursive
                && descend(child, depth + 1) == Visit::stop)
                return Visit::stop;
        }

        return Visit::next;
    }

    struct Children
    {
        std::vector<DirectoryEntry> entries;
        Visit listing = Visit::next;
    };

    Children collectChildren(std::filesystem::directory_iterator iterator,
                             const std::filesystem::path& directory,
                             int depth)
    {
        auto children = Children {};
        auto ec = std::error_code {};

        for (; iterator != std::filesystem::directory_iterator {} && !ec;
             iterator.increment(ec))
        {
            if (auto entry = describe(*iterator, depth, children.listing))
                children.entries.push_back(std::move(*entry));

            if (children.listing == Visit::stop)
                return children;
        }

        if (ec && report(directory, "cannot list", ec) == Visit::stop)
            children.listing = Visit::stop;

        std::sort(children.entries.begin(),
                  children.entries.end(),
                  [](const DirectoryEntry& a, const DirectoryEntry& b)
                  { return a.path.str() < b.path.str(); });

        return children;
    }

    std::optional<DirectoryEntry> describe(
        const std::filesystem::directory_entry& item, int depth, Visit& listing)
    {
        auto ec = std::error_code {};
        const auto status = item.symlink_status(ec);

        if (ec)
        {
            listing = report(item.path(), "cannot stat", ec);
            return std::nullopt;
        }

        auto entry = DirectoryEntry {};
        entry.path = FilePath {item.path()};
        entry.kind = kindOf(status);
        entry.depth = depth;
        entry.isHidden =
            isHiddenName(item.path()) || Detail::hasHiddenAttribute(item.path());

        if (entry.isHidden && !options.includeHidden)
            return std::nullopt;

        return entry;
    }

    Visit descend(const DirectoryEntry& entry, int depth)
    {
        const auto path = toStdPath(entry.path);

        if (!leadsToDirectory(entry, path))
            return Visit::next;

        if (options.symlinks == Symlinks::follow && !rememberEntered(path))
            return Visit::next;

        auto ec = std::error_code {};
        auto iterator = std::filesystem::directory_iterator(path, ec);

        if (ec)
            return report(path, "cannot list", ec);

        return walkChildren(std::move(iterator), path, depth);
    }

    bool leadsToDirectory(const DirectoryEntry& entry,
                          const std::filesystem::path& path) const
    {
        if (entry.kind == EntryKind::directory)
            return true;

        if (entry.kind != EntryKind::symlink || options.symlinks != Symlinks::follow)
            return false;

        auto ec = std::error_code {};
        return std::filesystem::is_directory(path, ec);
    }

    bool passesPattern(const DirectoryEntry& entry) const
    {
        if (wildcards.empty() || leadsToDirectory(entry, toStdPath(entry.path)))
            return true;

        return matchesAnyWildcard(entry.path.fileName(), wildcards);
    }

    // False when this directory has been entered before on this walk.
    bool rememberEntered(const std::filesystem::path& directory)
    {
        auto ec = std::error_code {};
        auto canonical = std::filesystem::canonical(directory, ec);

        if (ec)
            return true;

        return entered.insert(std::move(canonical)).second;
    }

    Visit report(const std::filesystem::path& path,
                 std::string_view operation,
                 const std::error_code& ec)
    {
        auto error = TraversalError {};
        error.path = FilePath {path};
        error.message = std::string {operation} + ": " + ec.message();

        return options.onError(error);
    }

    const DirectoryOptions& options;
    const VisitingFunc& visitor;
    std::vector<std::string> wildcards;
    std::set<std::filesystem::path> entered;
};
} // namespace

File DirectoryEntry::file() const
{
    return File {path};
}

bool forEachEntry(const FilePath& directory,
                  const DirectoryOptions& options,
                  const VisitingFunc& visitor)
{
    return DirectoryWalker {options, visitor}.walk(toStdPath(directory));
}

Vector<DirectoryEntry> listDirectory(const FilePath& directory,
                                     const DirectoryOptions& options)
{
    auto entries = Vector<DirectoryEntry> {};

    forEachEntry(directory,
                 options,
                 [&](const DirectoryEntry& entry)
                 {
                     entries.add(entry);
                     return Visit::next;
                 });

    return entries;
}

Vector<FilePath> listFiles(const FilePath& directory,
                           const DirectoryOptions& options)
{
    auto files = Vector<FilePath> {};

    const auto isFile = [&](const DirectoryEntry& entry)
    {
        if (entry.kind == EntryKind::file)
            return true;

        if (entry.kind != EntryKind::symlink || options.symlinks != Symlinks::follow)
            return false;

        return entry.file().isRegularFile();
    };

    forEachEntry(directory,
                 options,
                 [&](const DirectoryEntry& entry)
                 {
                     if (isFile(entry))
                         files.add(entry.path);

                     return Visit::next;
                 });

    return files;
}

std::string getBundleResourcePath(const std::string& filename)
{
    if (auto fromBundle = Detail::bundleResourcePath(filename); !fromBundle.empty())
        return fromBundle;

    const auto directory = resourcesDirectory();

    if (directory.empty())
        return {};

    const auto beside = directory / filename;
    auto ec = std::error_code {};

    if (std::filesystem::exists(toStdPath(beside), ec))
        return beside.str();

    return {};
}

std::string filenameFromPath(const std::string& path)
{
    return FilePath {path}.fileName();
}
} // namespace eacp::Files

namespace eacp::Detail
{
FilePath systemTarget(const FilePath& path)
{
    if (path.empty())
        return {};

    auto ec = std::error_code {};
    auto absolute = std::filesystem::absolute(toStdPath(path), ec);

    if (ec || !std::filesystem::exists(absolute, ec))
        return {};

    return FilePath {Files::withoutTrailingSeparator(absolute)};
}

std::filesystem::path resolvedPath(const FilePath& path)
{
    if (path.empty())
        return {};

    auto ec = std::error_code {};
    auto absolute = std::filesystem::absolute(toStdPath(path), ec);

    if (ec)
        return {};

    auto resolved = std::filesystem::weakly_canonical(absolute, ec);

    if (ec)
        return {};

    return Files::withoutTrailingSeparator(resolved);
}
} // namespace eacp::Detail
