#pragma once

#include "PrecompiledNames.h"

#include <eacp/Core/Utils/FilePath.h>

#include <ResEmbed/ResEmbed.h>

#include <cstdint>
#include <string>
#include <string_view>

// The runtime half of ahead-of-time shader compilation: a ShaderLibrary looks
// for the native binary a build compiled from the very source it was handed,
// embedded under resourceCategory as <keyFor(source)><suffix>
// (PrecompiledNames.h), and loads that instead of compiling the text. A shader
// the build never declared compiles from source, silently. A declared one that
// misses, or a binary that will not load, falls back to the source compile
// with a log line.
//
// The on-disk cache (setDiskCache) is the same lookup made at run time: what a
// library compiled from source is written under the name it would have been
// embedded under, and a later launch finds it there, so a kernel the app built
// at run time - a JIT's - is not compiled again.
namespace eacp::GPU::Precompiled
{
// Bytes injected with setForTesting win over embedded ones, and embedded ones
// over the disk cache's. Empty on a miss.
ResEmbed::DataView find(std::string_view resourceName);

// Turns on the on-disk cache of compiled shaders, in `directory`, which is
// created when the first binary is stored; an empty path turns it off, and it
// starts off. Vulkan stores each stage's SPIR-V and D3D12 each stage's DXBC
// or DXIL; Metal stores nothing, since its driver keeps a cache of its own of
// what it compiled from source. A binary is named by the hash of the source
// text alone, as an embedded one is: pick a directory per app version, and a
// new one when a compiler option such as FXC's optimization level changes.
// Set it before the first library is built: a library already in the
// device's ShaderLibraryCache is handed back as it is.
void setDiskCache(const FilePath& directory);

FilePath diskCache();

// Writes a binary a library compiled under `resourceName` in the disk cache,
// atomically; does nothing when the cache is off, and logs once and carries
// on when the write fails.
void storeCompiled(std::string_view resourceName, Span<const std::uint8_t> bytes);

// Injected bytes stay alive until the process exits, cleared or not, so a
// library built from them never outlives what it was built from.
void setForTesting(std::string resourceName, Vector<std::uint8_t> bytes);

// Drops every injected resource.
void clearForTesting();

// Bumped by every setForTesting and clearForTesting, so a library cached under
// one configuration (ShaderLibraryCache.h) is not handed out under another.
std::uint64_t configurationGeneration();

// Whether the build compiled some variant of this shader class ahead of time:
// its declaration (declarationName) is embedded or injected. Never true of a
// source with no name, which no shader set can have visited.
bool isDeclared(const ShaderSource& source);

// How many blobs the app embeds under resourceCategory; injected ones and
// declarations are not counted.
int embeddedCount();

// Whether every stage of `source` is embedded as DXBC or as DXIL: a D3D12
// library that will load a blob rather than compile.
bool hasD3D12Blobs(const ShaderSource& source);

// One log line per resource name for the life of the process: the resource,
// why it was not used, and what is done instead.
void reportNotUsed(std::string_view resourceName,
                   std::string_view reason,
                   std::string_view instead);

// reportNotUsed, compiling from source instead: a blob that would not load.
void reportMiss(std::string_view resourceName, std::string_view reason);

// For a library that did not find `resourceName` for `source` and compiles it
// from source: logs once for a shader the build declared - its blob stale, or a
// variant no set visited - and nothing for one it never declared.
void reportMissIfDeclared(const ShaderSource& source, std::string_view resourceName);

// The same for a D3D12 override variant (variantKeyFor) the library compiles
// because no shader set listed its values, naming the EACP_OVERRIDE_<id>
// defines, so the log says which set to add.
void reportVariantMissIfDeclared(const ShaderSource& source,
                                 std::string_view resourceName,
                                 const PipelineConstants& constants);
} // namespace eacp::GPU::Precompiled
