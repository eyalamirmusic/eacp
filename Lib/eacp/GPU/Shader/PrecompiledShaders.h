#pragma once

#include "PrecompiledNames.h"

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
namespace eacp::GPU::Precompiled
{
// Bytes injected with setForTesting win over embedded ones. Empty on a miss.
ResEmbed::DataView find(std::string_view resourceName);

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

// Whether the app embeds any DXIL blob under resourceCategory: a build whose
// shader sets compiled DXIL, which a ray-query program's hardware form needs
// on D3D12 where DXC is not loaded. Injected ones are not counted.
bool embedsDxil();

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
