#pragma once

#include <eacp/Core/Utils/Containers.h>

#include <string>
#include <string_view>

namespace eacp::GPU::CpuCompute
{
// With a callee, a call of `parts`, or a construction from them when it is a type;
// without one, an operator expression, each part after the first starting with its
// operator.
struct NativeExpression
{
    std::string flat() const;
    std::string opening() const;
    std::string_view closing() const;

    // Whether a part has the identifier.
    bool names(std::string_view identifier) const;

    std::string callee;
    Vector<std::string> parts;
    bool isType = false;
};

// Lines of C++ at the indentation of the open brace, wrapped to the repository's
// style.
class NativeSourceBlock
{
public:
    static constexpr int maxColumns = 85;
    static constexpr int indentWidth = 4;

    explicit NativeSourceBlock(int indentationToUse)
        : indentation(indentationToUse)
    {
    }

    void add(std::string_view line);

    // A blank line before the next line, unless that opens or closes a block.
    void separate();

    void openBrace();
    void closeBrace(std::string_view after = {});

    // An else for the block just closed.
    void addElse();

    // Keeps the indentation the other block's lines have.
    void append(const NativeSourceBlock& other);

    // auto name = value;
    void declare(const std::string& name, const NativeExpression& value);

    // target = value;
    void assign(const std::string& target, const NativeExpression& value);

    // value;
    void addStatement(const NativeExpression& value);

    // The condition of an if entered when any lane of `mask`, set to `lanes`, is
    // on.
    void addMaskBranch(const std::string& mask, const std::string& lanes);

    // if (condition) statement
    void addGuarded(std::string_view condition, std::string_view statement);

    // Whether each part fits a line of its own when `value` is wrapped.
    bool canWrap(const NativeExpression& value) const;

    // That of the lines inside the next brace opened.
    int innerIndentation() const { return indentation + indentWidth; }

    bool isEmpty() const { return lines.empty(); }
    int size() const { return lines.size(); }
    bool fitsColumns() const;
    std::string text() const;

private:
    void addSeparator();
    void addAt(int column, std::string_view line);
    void addWrapped(const NativeExpression& value, int column);
    void addWrappedCall(const NativeExpression& call, int column);
    void addWrappedOperators(const NativeExpression& operators, int column);

    int indentation = 0;
    bool needsSeparator = false;
    Vector<std::string> lines;
};
} // namespace eacp::GPU::CpuCompute
