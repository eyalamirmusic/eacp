#pragma once

#include "FileWatcher.h"

namespace eacp::Files
{
inline constexpr auto sourceFilePattern =
    "*.cpp;*.cc;*.cxx;*.c;*.h;*.hpp;*.hh;*.inl;*.ipp;*.mm;*.m";

// The callback runs on the main thread once a burst has settled, and must not
// destroy the watcher.
class SourceWatcher
{
public:
    struct Options
    {
        FilePath directory;
        std::string pattern = sourceFilePattern;
        FileWatcherOptions watcher;

        // When not empty, exactly these are watched instead of the directory.
        Vector<FilePath> files;
    };

    SourceWatcher(const Options& options, const FileWatcher::ChangedFunc& onChanged);
    SourceWatcher(const FilePath& directory,
                  const FileWatcher::ChangedFunc& onChanged);

    const FilePath& getDirectory() const;

    const Vector<FilePath>& getWatchedPaths() const;

private:
    FilePath directory;
    FileWatcher watcher;
};
} // namespace eacp::Files
