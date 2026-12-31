#pragma once

#include <eacp/Core/Core.h>

#include <ResEmbed/ResEmbed.h>

// The module built from WasmJobProgram-Web.cpp.
inline eacp::Processes::WasmModule compileWasmJobProgram()
{
    auto bytes = ResEmbed::get("WasmJobProgram.wasm", "WasmJobProgram");
    return eacp::Processes::WasmModule {{bytes.data(), bytes.size()}};
}
