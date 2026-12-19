#pragma once

#include <concepts>
#include <string>
#include <string_view>

namespace eacp
{
template <typename T>
concept FilesystemPathLike = requires(const T& path) {
    typename T::value_type;
    { path.native() };
    { path.generic_u8string() };
};

// A filesystem path carried as UTF-8 text with '/' separators. Pure text: the
// filesystem is reached through Files.h.
class FilePath
{
public:
    FilePath() = default;
    FilePath(std::string textToUse);
    FilePath(std::string_view textToUse);
    FilePath(const char* textToUse);

    // Takes a std::filesystem::path. Never throws: invalid UTF-16 becomes U+FFFD.
    template <FilesystemPathLike P>
    FilePath(const P& path)
    {
        const auto& native = path.native();

        if constexpr (sizeof(typename P::value_type) == sizeof(char))
            text.assign(native.begin(), native.end());
        else
            assignFromWide({native.data(), native.size()});
    }

    // Empty when the platform can't resolve them.
    static FilePath homeDirectory();
    static FilePath documentsDirectory();
    static FilePath downloadsDirectory();
    static FilePath musicDirectory();
    static FilePath moviesDirectory();
    static FilePath picturesDirectory();
    static FilePath desktopDirectory();
    static FilePath tempDirectory();

    // Empty when the working directory cannot be read.
    static FilePath currentDirectory();

    // Per-user roots: Application Support and Caches on Apple platforms,
    // Roaming and Local AppData on Windows, the XDG data and cache homes on Linux.
    static FilePath appDataDirectory();
    static FilePath cacheDirectory();

    // <root>/<Company>/<App> under those roots, named from the embedded AppInfo
    // unless given.
    static FilePath appSupportDirectory();
    static FilePath appCacheDirectory();
    static FilePath appSupportDirectory(std::string_view company,
                                        std::string_view app);
    static FilePath appCacheDirectory(std::string_view company,
                                      std::string_view app);

    // Shared by every user: /Library, ProgramData or /opt. Empty on Android.
    static FilePath commonAppDataDirectory();

    // /Applications, Program Files or /usr. Empty on Android.
    static FilePath applicationsDirectory();

    // Empty when the group is unknown, the id is empty, or the platform has no
    // app groups.
    static FilePath appGroupContainerDirectory(std::string_view groupID);

    // '\' becomes '/'.
    static FilePath fromWide(std::wstring_view wide);

    // Parses nativeString()'s form: on Windows '\' becomes '/'; elsewhere the
    // text is kept as-is.
    static FilePath fromNative(std::string_view nativeText);

    // UTF-8 with '/' separators on every platform.
    const std::string& str() const;
    const char* c_str() const;
    bool empty() const;

    // For display and other software: '\' separators on Windows, str()
    // elsewhere.
    std::string nativeString() const;

    // nativeString() as a wide string. Never throws: invalid UTF-8 becomes
    // U+FFFD.
    std::wstring wide() const;

    // ".png" for "dir/image.png"; empty for dotfiles and extension-less names.
    std::string extension() const;

    // Empty when there is no directory part.
    FilePath parentDirectory() const;

    std::string fileName() const;

    // "a.tar" for "dir/a.tar.gz". A dotfile keeps its whole name.
    std::string stem() const;

    // Case-insensitive, with or without the dot, or alternatives separated by
    // ';' ("wav; flac"). An empty argument asks whether there is no extension.
    bool hasExtension(std::string_view ext) const;

    // ext with or without its dot. An empty ext strips the extension.
    FilePath withExtension(std::string_view ext) const;

    FilePath sibling(std::string_view name) const;

    // "a/b.tar" with ".lock" is "a/b.tar.lock".
    FilePath withSuffix(std::string_view suffix) const;

    // Pure text.
    FilePath lexicallyNormal() const;

    // "../d" for "a/d" against "a/b". Pure text; empty when no relative path
    // joins them, such as two different roots.
    FilePath relativeTo(const FilePath& base) const;

    // Rooted at '/', or on Windows at a drive letter ("C:") or a UNC share.
    bool isAbsolute() const;

    // Plain text join: an absolute right-hand side is appended, never
    // substituted, so "a" / "/b" is "a//b".
    FilePath operator/(std::string_view part) const;

    template <std::same_as<FilePath> Other>
    FilePath operator/(const Other& part) const
    {
        return *this / std::string_view {part.str()};
    }

    bool operator==(const FilePath& other) const = default;

    std::string read() const;

private:
    void assignFromWide(std::wstring_view wide);

    std::string text;
};
} // namespace eacp
