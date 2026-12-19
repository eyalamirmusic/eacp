#pragma once

#include "../Utils/Common.h"
#include "../Utils/FilePath.h"

namespace eacp::Plugins
{
// Each answers for the image holding this eacp copy, not for the process.
FilePath getCurrentModulePath();

// For EACP_CLAIM_COPY. On Windows it is the image's HMODULE.
const void* getCurrentModuleAddress();

// Distinct between eacp copies in one process, stable while the module lives.
std::string getModuleIdentitySuffix();

// In a dynamic library the executable has not claimed (ClaimCopy.h); valid
// from the first static initialiser on.
bool isDynamicLibrary();

// The executable, or this copy's own image when it is a guest.
FilePath getProductModulePath();

#ifdef _WIN32
// The HINSTANCE for CreateWindowExW/RegisterClassExW.
void* getCurrentModuleHandle();

// The HINSTANCE of getProductModulePath()'s image, where the app icon lives.
void* getProductModuleHandle();

// root + this module's identity suffix.
std::wstring getUniqueWindowClassName(const wchar_t* root);
#endif
} // namespace eacp::Plugins
