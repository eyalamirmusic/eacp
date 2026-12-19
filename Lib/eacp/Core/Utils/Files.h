#pragma once

#include "Common.h"
#include "File.h"
#include "FilePath.h"

namespace eacp::Files
{
std::string readFile(const FilePath& path);

// Creates parent directories first. Throws std::runtime_error when the file
// can't be opened or fully written.
void writeFile(const FilePath& path, Span<const std::uint8_t> bytes);
void writeFile(const FilePath& path, std::string_view text);

// A reader sees the whole old file or the whole new one, never a mix; symlinks
// are followed and permission bits kept. Throws std::runtime_error on failure.
void writeFileAtomically(const FilePath& path, Span<const std::uint8_t> bytes);
void writeFileAtomically(const FilePath& path, std::string_view text);

// True when the directory exists afterwards.
bool createDirectories(const FilePath& directory);

// True when nothing is left at path, including when nothing was there.
bool removeAll(const FilePath& path);

// Follow symlinks. False on any error.
bool exists(const FilePath& path);
bool isFile(const FilePath& path);
bool isDirectory(const FilePath& path);

// Follows symlinks. False when either is missing.
bool isSameFile(const FilePath& a, const FilePath& b);

// Neither need exist. False when either is empty or cannot be resolved.
bool isWithin(const FilePath& path, const FilePath& directory);

// Symlinks are not followed; Windows also removes "." and "..". Empty when path
// is empty or the working directory cannot be read.
FilePath absolute(const FilePath& path);

// Empty when path is empty or nothing is there.
FilePath canonical(const FilePath& path);

// Absolute even when nothing of path exists. Empty when path is empty or
// cannot be resolved.
FilePath weaklyCanonical(const FilePath& path);

// Always true on Windows.
bool setExecutable(const FilePath& path);

// The target as written in the link. Empty when path is not a symlink.
FilePath readSymlink(const FilePath& path);

// Replaces `to` and creates its parent directories. False when `from` is
// missing or is a directory.
bool copyFile(const FilePath& from, const FilePath& to);

// Copies `from` as `to`, not into it, removing an existing `to` first. Symlinks
// are copied as symlinks.
bool copyDirectory(const FilePath& from, const FilePath& to);

// Replaces `to` and creates its parent directories; copies and removes across
// filesystems.
bool moveFile(const FilePath& from, const FilePath& to);

// False when path is a directory or nothing is there.
bool removeFile(const FilePath& path);

// Creates the file and its parent directories when missing.
bool appendFile(const FilePath& path, Span<const std::uint8_t> bytes);
bool appendFile(const FilePath& path, std::string_view text);

// Never truncates; a write past the end leaves a gap that reads as zeros.
// Creates the file when missing.
bool writeFileAt(const FilePath& path,
                 std::uint64_t offset,
                 Span<const std::uint8_t> bytes);

// Strips " # @ , ; : < > * ^ | ? \ / and cuts to 128 characters, keeping a
// short extension.
std::string legalFileName(std::string_view name);

// path when free, else the first free "name(2).ext", "name(3).ext", ...; a
// name already ending in "(n)" counts on from n.
FilePath nonexistentSibling(const FilePath& path);

// directory / (prefix + suffix) when free, else prefix(2)suffix, ...
FilePath nonexistentChild(const FilePath& directory,
                          std::string_view prefix,
                          std::string_view suffix);

// Patterns separated by ';' or ',' ("*.wav; *.flac"), case ignored. An empty
// pattern matches everything.
bool matchesWildcard(std::string_view name, std::string_view pattern);

enum class EntryKind
{
    file,
    directory,
    symlink,
    other
};

// `kind` is the entry itself, so a symlink is a symlink; file() follows it.
struct DirectoryEntry
{
    FilePath path;
    EntryKind kind = EntryKind::other;

    // 0 for the directory's own children.
    int depth = 0;
    bool isHidden = false;

    File file() const;
};

struct TraversalError
{
    FilePath path;
    std::string message;
};

enum class Visit
{
    next,
    skipChildren,
    stop
};

// `follow` skips a directory it has already entered, so a cycle is a dead end.
enum class Symlinks
{
    skip,
    follow
};

using VisitingFunc = std::function<Visit(const DirectoryEntry&)>;
using TraversalErrorFunc = std::function<Visit(const TraversalError&)>;

struct DirectoryOptions
{
    bool recursive = false;
    bool includeHidden = false;
    Symlinks symlinks = Symlinks::skip;

    // A matchesWildcard pattern for files; directories are always visited.
    std::string pattern;

    // The default skips what could not be read; Visit::stop ends the traversal.
    TraversalErrorFunc onError = [](const TraversalError&) { return Visit::next; };
};

// Children in name order, a directory's contents right after it. False when
// `directory` itself could not be read, which reaches onError first.
bool forEachEntry(const FilePath& directory,
                  const DirectoryOptions& options,
                  const VisitingFunc& visitor);

Vector<DirectoryEntry> listDirectory(const FilePath& directory,
                                     const DirectoryOptions& options = {});

// A symlink to a regular file counts only under Symlinks::follow.
Vector<FilePath> listFiles(const FilePath& directory,
                           const DirectoryOptions& options = {});

// Returns once the launch is handed off, never throwing. False when path is
// empty or missing, and always on Android and the web.
bool openWithSystem(const FilePath& path);

// Results as openWithSystem's; always false on iOS.
bool revealInFileManager(const FilePath& path);

// The parent of path, or path itself when it is a root. Pure text.
FilePath revealFallbackDirectory(const FilePath& path);

// Empty if unresolvable.
FilePath executablePath();

// For the module holding this code: a plugin answers for itself. The bundle
// on Apple platforms, the executable or library file elsewhere.
FilePath applicationPath();

// The bundle of a binary at "<bundle>/Contents/MacOS/<name>", case ignored;
// empty for any other path. Pure text.
FilePath enclosingBundle(const FilePath& binary);

// Contents/Resources for a bundle, else the executable's directory. Empty if
// unresolvable.
FilePath resourcesDirectory();

// Empty when there is no such file.
std::string getBundleResourcePath(const std::string& filename);

std::string filenameFromPath(const std::string& path);
} // namespace eacp::Files
