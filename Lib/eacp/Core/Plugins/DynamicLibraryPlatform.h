#pragma once

#include "../Utils/FilePath.h"

namespace eacp::Plugins::Detail
{

// Null on failure.
void* loadImage(const FilePath& path);

// Call straight after a failed loadImage.
std::string lastLoadError();

long long currentProcessId();

// True too for a process this one may not open.
bool isProcessRunning(long long processId);

void unloadImage(void* handle);

// `handle` must be a live loadImage result.
void* findImageSymbol(void* handle, const std::string& name);
} // namespace eacp::Plugins::Detail
