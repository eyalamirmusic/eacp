#include "NativeSourceText.h"

#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Strings.h>

#include <algorithm>

namespace eacp::GPU::CpuCompute
{
namespace
{
bool fitsAt(int column, std::string_view text)
{
    return column + static_cast<int>(text.size()) <= NativeSourceBlock::maxColumns;
}

bool hasWord(std::string_view text, std::string_view word)
{
    auto isBoundary = [&](std::size_t at)
    { return at >= text.size() || !Strings::isAsciiAlphanumeric(text[at]); };

    for (auto at = text.find(word); at != std::string_view::npos;
         at = text.find(word, at + 1))
        if ((at == 0 || isBoundary(at - 1)) && isBoundary(at + word.size()))
            return true;

    return false;
}
} // namespace

std::string NativeExpression::flat() const
{
    if (callee.empty())
        return Strings::join(parts, " ");

    return Strings::format(
        "{}{}{}", opening(), Strings::join(parts, ", "), closing());
}

std::string NativeExpression::opening() const
{
    return callee + (isType ? " {" : "(");
}

std::string_view NativeExpression::closing() const
{
    return isType ? "}" : ")";
}

bool NativeExpression::names(std::string_view identifier) const
{
    return std::ranges::any_of(
        parts, [&](const std::string& part) { return hasWord(part, identifier); });
}

void NativeSourceBlock::add(std::string_view line)
{
    addAt(indentation, line);
}

void NativeSourceBlock::separate()
{
    needsSeparator = !lines.empty() && !lines.back().ends_with('{');
}

void NativeSourceBlock::openBrace()
{
    needsSeparator = false;
    add("{");
    indentation += indentWidth;
}

void NativeSourceBlock::closeBrace(std::string_view after)
{
    needsSeparator = false;
    indentation -= indentWidth;
    add("}" + std::string {after});
    separate();
}

void NativeSourceBlock::addElse()
{
    needsSeparator = false;
    add("else");
}

void NativeSourceBlock::append(const NativeSourceBlock& other)
{
    if (other.isEmpty())
        return;

    addSeparator();

    for (const auto& line: other.lines)
        lines.add(line);
}

void NativeSourceBlock::declare(const std::string& name,
                                const NativeExpression& value)
{
    assign("auto " + name, value);
}

void NativeSourceBlock::assign(const std::string& target,
                               const NativeExpression& value)
{
    auto line = Strings::format("{} = {};", target, value.flat());

    if (fitsAt(indentation, line))
    {
        add(line);
        return;
    }

    add(Strings::format("{} =", target));
    addWrapped(value, indentation + indentWidth);
}

void NativeSourceBlock::addMaskBranch(const std::string& mask,
                                      const std::string& lanes)
{
    auto opening = Strings::format("if (auto {} = {};", mask, lanes);
    auto condition = Strings::format("{}.any())", mask);
    auto line = Strings::format("{} {}", opening, condition);

    if (fitsAt(indentation, line))
    {
        add(line);
        return;
    }

    add(opening);
    addAt(indentation + indentWidth, condition);
}

void NativeSourceBlock::addGuarded(std::string_view condition,
                                   std::string_view statement)
{
    add(Strings::format("if ({})", condition));
    addAt(indentation + indentWidth, statement);
}

void NativeSourceBlock::addStatement(const NativeExpression& value)
{
    addWrapped(value, indentation);
}

bool NativeSourceBlock::canWrap(const NativeExpression& value) const
{
    constexpr auto closing = std::string_view {"};"};

    return std::ranges::all_of(value.parts,
                               [&](const std::string& part)
                               {
                                   return fitsAt(indentation + 2 * indentWidth,
                                                 Strings::concat(part, closing));
                               });
}

bool NativeSourceBlock::fitsColumns() const
{
    return std::ranges::all_of(
        lines, [](const std::string& line) { return fitsAt(0, line); });
}

std::string NativeSourceBlock::text() const
{
    return Strings::join(lines, "\n") + "\n";
}

void NativeSourceBlock::addSeparator()
{
    if (needsSeparator)
        lines.add(std::string {});

    needsSeparator = false;
}

void NativeSourceBlock::addAt(int column, std::string_view line)
{
    addSeparator();
    lines.add(std::string(static_cast<std::size_t>(column), ' ').append(line));
}

void NativeSourceBlock::addWrapped(const NativeExpression& value, int column)
{
    auto line = value.flat() + ";";

    if (fitsAt(column, line))
        addAt(column, line);
    else if (value.callee.empty())
        addWrappedOperators(value, column);
    else
        addWrappedCall(value, column);
}

void NativeSourceBlock::addWrappedCall(const NativeExpression& call, int column)
{
    auto opening = call.opening();
    auto closing = Strings::format("{};", call.closing());
    auto allArguments = Strings::join(call.parts, ", ") + closing;

    if (fitsAt(column + indentWidth, allArguments))
    {
        addAt(column, opening);
        addAt(column + indentWidth, allArguments);
        return;
    }

    auto alignedColumn = column + static_cast<int>(opening.size());
    auto fitsAligned = [&](const std::string& argument)
    { return fitsAt(alignedColumn, argument + closing); };

    auto isAligned = std::ranges::all_of(call.parts, fitsAligned);
    auto argumentColumn = isAligned ? alignedColumn : column + indentWidth;

    if (!isAligned)
        addAt(column, opening);

    for (auto which = 0; which < call.parts.size(); ++which)
    {
        auto isLast = which == call.parts.size() - 1;
        auto argument =
            Strings::format("{}{}", call.parts[which], isLast ? closing : ",");

        if (isAligned && which == 0)
            addAt(column, opening + argument);
        else
            addAt(argumentColumn, argument);
    }
}

void NativeSourceBlock::addWrappedOperators(const NativeExpression& operators,
                                            int column)
{
    auto line = std::string {};

    for (const auto& part: operators.parts)
    {
        if (line.empty())
        {
            line = part;
        }
        else if (fitsAt(column, Strings::format("{} {};", line, part)))
        {
            line = Strings::format("{} {}", line, part);
        }
        else
        {
            addAt(column, line);
            line = part;
        }
    }

    addAt(column, line + ";");
}
} // namespace eacp::GPU::CpuCompute
