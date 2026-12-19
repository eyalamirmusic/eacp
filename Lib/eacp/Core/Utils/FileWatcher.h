#pragma once

#include "Common.h"
#include "FilePath.h"

namespace eacp::Files
{
struct FileWatcherOptions
{
    Time::MS pollInterval {250};

    // How long polls must find nothing new before a burst is reported.
    Time::MS settle {150};

    bool recursive = true;

    // A matchesWildcard pattern. Empty watches every file.
    std::string pattern;
    bool includeHidden = false;

    Vector<FilePath> excludedDirectories;
};

// A path that does not exist yet is watched for appearing. The callback runs
// on the main thread once a burst has settled, and must not destroy the watcher.
class FileWatcher
{
public:
    using ChangedFunc = std::function<void(const Vector<FilePath>& changed)>;

    FileWatcher(const Vector<FilePath>& paths,
                const ChangedFunc& onChanged,
                const FileWatcherOptions& options = {});
    ~FileWatcher();

    FileWatcher(const FileWatcher&) = delete;
    FileWatcher& operator=(const FileWatcher&) = delete;
    FileWatcher(FileWatcher&&) = delete;
    FileWatcher& operator=(FileWatcher&&) = delete;

    const Vector<FilePath>& getPaths() const;

private:
    struct Impl;
    Pimpl<Impl> impl;
};
} // namespace eacp::Files
