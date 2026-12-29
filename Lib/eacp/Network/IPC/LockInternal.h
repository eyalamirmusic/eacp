#pragma once

#include "Lock.h"

namespace eacp::IPC::detail
{

// An fd on POSIX, a HANDLE on Windows.
using NativeFile = std::intptr_t;
inline constexpr NativeFile invalidFile = -1;

// Creates the file when absent. Child processes do not inherit the handle.
NativeFile lockFileOpen(const FilePath& path);

// As lockFileOpen, but read-only, and a file it creates is not private to this
// user.
NativeFile lockFileOpenShareable(const FilePath& path, IfMissing ifMissing);

// False when a conflicting holder has the lock. The file must not be locked
// through this handle already.
bool lockFileTryLock(NativeFile file, LockMode mode);

void lockFileUnlock(NativeFile file) noexcept;
void lockFileClose(NativeFile file) noexcept;

} // namespace eacp::IPC::detail
