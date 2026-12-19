#pragma once

#include "PrecompiledNames.h"

#include <ResEmbed/ResEmbed.h>

#include <cstdint>
#include <string>
#include <string_view>

// See "Precompiled shaders" in GPU/README.md.
namespace eacp::GPU::Precompiled
{
// Bytes injected with setForTesting win over embedded ones. Empty on a miss.
ResEmbed::DataView find(std::string_view resourceName);

// Injected bytes stay alive until the process exits, cleared or not.
void setForTesting(std::string resourceName, Vector<std::uint8_t> bytes);

void clearForTesting();

// Bumped by every setForTesting and clearForTesting.
std::uint64_t configurationGeneration();

// Never true of a source with no name.
bool isDeclared(const ShaderSource& source);

// Injected blobs and declarations are not counted.
int embeddedCount();

// Injected blobs are not counted.
bool embedsDxil();

bool hasD3D12Blobs(const ShaderSource& source);

// Logs once per resource name for the life of the process.
void reportNotUsed(std::string_view resourceName,
                   std::string_view reason,
                   std::string_view instead);

void reportMiss(std::string_view resourceName, std::string_view reason);

// Logs once for a declared shader, nothing for an undeclared one.
void reportMissIfDeclared(const ShaderSource& source, std::string_view resourceName);

void reportVariantMissIfDeclared(const ShaderSource& source,
                                 std::string_view resourceName,
                                 const PipelineConstants& constants);
} // namespace eacp::GPU::Precompiled
