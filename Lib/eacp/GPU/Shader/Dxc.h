#pragma once

#include <eacp/Core/Utils/Common.h>
#include <eacp/Core/Utils/FilePath.h>

// D3D12 only; elsewhere the options are kept and change nothing. See
// "Compiling with DXC at run time" in GPU/README.md.
namespace eacp::GPU::Dxc
{
struct Options
{
    bool enabled = false;

    // The directory holding dxcompiler.dll. Called once, on the thread that
    // compiles the first shader, and may block. An empty path or a throw keeps
    // shaders on FXC; the throw's message becomes Status::error.
    std::function<FilePath()> locateLibrary = [] { return FilePath {}; };

    // Passed to every compile after -E <entry> -T <profile> -Ges.
    Vector<std::string> arguments {"-O1"};
};

enum class State
{
    disabled,
    notLoaded,
    loading,
    loaded,
    failed,
    unsupported
};

struct Status
{
    State state = State::disabled;

    // "major.minor.commits (hash)"; empty until loaded.
    std::string version;

    FilePath directory;
    std::string error;

    // In this process, under any options.
    int compiledStages = 0;
};

// Takes effect for the next ShaderLibrary built, and drops the loaded compiler.
void setOptions(Options options);
Options getOptions();
bool isEnabled();

// Loads the compiler now rather than at the first compile.
Status load();

Status status();

std::string_view stateName(State state);
} // namespace eacp::GPU::Dxc
