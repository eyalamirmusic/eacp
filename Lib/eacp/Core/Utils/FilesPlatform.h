#pragma once

#include "FilePath.h"

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <system_error>

namespace eacp::Detail
{

// ASCII from and to only.
std::string replaceSeparators(std::string_view text, char from, char to);

// Empty on platforms with no bundle.
std::string bundleResourcePath(const std::string& filename);

// Beyond a leading '.': the Windows hidden attribute, Finder's UF_HIDDEN flag.
bool hasHiddenAttribute(const std::filesystem::path& path);

// Absolute and lexically normal. Empty when path is empty or nothing is there.
FilePath systemTarget(const FilePath& path);

// Called only with a non-empty systemTarget.
bool openWithSystem(const FilePath& target);
bool revealInFileManager(const FilePath& target);

// False for an empty or unparsable URL, a failed launch, and on Android and
// the web.
bool openUrlWithSystem(const std::string& url);

// One rename: `to` is always either the old file or the new one. Empty on
// success.
std::error_code replaceFile(const std::filesystem::path& from,
                            const std::filesystem::path& to);

#if defined(_WIN32)
// A null module is the executable.
FilePath modulePath(void* module);

enum class ReplaceStep
{
    renameIgnoringReadOnly,
    renameHonouringReadOnly,
    move,
    stop
};

// error is a Win32 code, ERROR_SUCCESS for a step that worked.
ReplaceStep nextReplaceStep(ReplaceStep tried, unsigned long error);

using ReplaceAttempt = std::function<std::error_code(ReplaceStep)>;
std::error_code replaceFileUsing(const ReplaceAttempt& attempt);

std::error_code replaceFileWithPosixSemantics(const std::filesystem::path& from,
                                              const std::filesystem::path& to,
                                              bool ignoringReadOnly = true);
std::error_code replaceFileByMoving(const std::filesystem::path& from,
                                    const std::filesystem::path& to);
#endif

// Absolute, symlinks followed as far as they exist, lexically normal, no
// trailing separator. Empty when path is empty or cannot be resolved.
std::filesystem::path resolvedPath(const FilePath& path);

// Case-insensitive on Windows.
#if defined(_WIN32)
bool isSamePathElement(const std::filesystem::path& a,
                       const std::filesystem::path& b);
#else
inline bool isSamePathElement(const std::filesystem::path& a,
                              const std::filesystem::path& b)
{
    return a == b;
}
#endif

} // namespace eacp::Detail
