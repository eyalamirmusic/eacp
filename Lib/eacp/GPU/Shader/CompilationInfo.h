#pragma once

#include "ShaderSource.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace eacp::GPU
{
enum class CompilationMessageType : std::uint8_t
{
    Error,
    Warning,
    Info
};

std::string_view compilationMessageTypeName(CompilationMessageType type);

struct CompilationMessage
{
    bool hasPosition() const;

    // "error 7:16 (fragment): text", for a log or a failed check.
    std::string describe() const;

    CompilationMessageType type = CompilationMessageType::Error;
    std::string message;

    // 1-based; 0 where the compiler named none.
    int line = 0;
    int column = 0;

    // Columns marked from `column` (FXC's (12,5-9) is five); 0 otherwise.
    int length = 0;

    // Empty where the backend compiles the stages together (Metal).
    std::optional<ShaderStage> stage;
};

struct CompilationInfo
{
    bool hasErrors() const;
    bool hasWarnings() const;
    int countOf(CompilationMessageType type) const;

    CompilationInfo& add(CompilationMessageType type,
                         const std::string& text,
                         std::optional<ShaderStage> stage = {});
    CompilationInfo& append(const CompilationInfo& other);

    std::string describe() const;

    Vector<CompilationMessage> messages;
};

struct CompileLog
{
    std::string_view text;
    std::optional<ShaderStage> stage;
    bool failed = false;
};

// A log with no diagnostic line is one message of the whole text: an error
// where the compile failed, a warning otherwise.
CompilationInfo parseMetalLog(const CompileLog& log);
CompilationInfo parseDxcLog(const CompileLog& log);
CompilationInfo parseGlslangLog(const CompileLog& log);
CompilationInfo parseFxcLog(const CompileLog& log);
} // namespace eacp::GPU
