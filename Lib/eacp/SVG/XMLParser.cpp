#include "XMLParser.h"

#include <eacp/Core/Utils/Strings.h>

#include <algorithm>

namespace eacp::SVG
{

struct XMLReader
{
    bool atEnd() const { return pos >= (int) src.size(); }
    char peek() const { return src[(size_t) pos]; }
    char advance() { return src[(size_t) pos++]; }

    void skipWhitespace()
    {
        while (!atEnd() && Strings::isAsciiSpace(peek()))
            advance();
    }

    bool match(std::string_view token)
    {
        if (src.substr((size_t) pos, token.size()) == token)
        {
            pos += (int) token.size();
            return true;
        }
        return false;
    }

    void skipDeclaration()
    {
        while (!atEnd() && !match("?>"))
            advance();
    }

    void skipComment()
    {
        while (!atEnd() && !match("-->"))
            advance();
    }

    void skipDoctype()
    {
        auto depth = 1;
        while (!atEnd() && depth > 0)
        {
            if (peek() == '<')
                ++depth;
            else if (peek() == '>')
                --depth;
            advance();
        }
    }

    std::string_view readUntil(char delimiter)
    {
        constexpr auto shortRun = (size_t) 8;

        const auto start = (size_t) pos;
        const auto shortRunEnd = std::min(start + shortRun, src.size());
        auto end = start;

        while (end < shortRunEnd && src[end] != delimiter)
            ++end;

        if (end == shortRunEnd)
            end = std::min(src.find(delimiter, end), src.size());

        pos = (int) end;
        return src.substr(start, end - start);
    }

    std::string readName()
    {
        std::string name;
        while (!atEnd() && !Strings::isAsciiSpace(peek()) && peek() != '>'
               && peek() != '/' && peek() != '=')
        {
            name += advance();
        }
        return name;
    }

    std::string readQuotedValue()
    {
        if (atEnd())
            return "";
        auto quote = advance();
        auto value = std::string {readUntil(quote)};
        if (!atEnd())
            advance();
        return value;
    }

    std::string stripNamespace(const std::string& name)
    {
        auto colon = name.find(':');
        if (colon != std::string::npos)
            return name.substr(colon + 1);
        return name;
    }

    std::optional<SVGElement> parseElement()
    {
        skipWhitespace();
        if (atEnd() || peek() != '<')
            return std::nullopt;

        advance(); // '<'

        if (match("?"))
        {
            skipDeclaration();
            return parseElement();
        }
        if (match("!--"))
        {
            skipComment();
            return parseElement();
        }
        if (match("!DOCTYPE") || match("!doctype"))
        {
            skipDoctype();
            return parseElement();
        }

        SVGElement element;
        element.tag = stripNamespace(readName());
        parseAttributes(element);

        skipWhitespace();
        if (match("/>"))
            return element;

        if (!atEnd() && peek() == '>')
            advance();

        parseChildren(element);
        return element;
    }

    void parseAttributes(SVGElement& element)
    {
        while (true)
        {
            skipWhitespace();
            if (atEnd() || peek() == '>' || peek() == '/')
                break;

            auto name = stripNamespace(readName());
            skipWhitespace();

            if (!atEnd() && peek() == '=')
            {
                advance();
                skipWhitespace();
                element.attributes[name] = readQuotedValue();
            }
        }
    }

    void parseChildren(SVGElement& element)
    {
        while (!atEnd())
        {
            skipWhitespace();
            if (atEnd())
                break;

            if (peek() == '<')
            {
                if (src.substr((size_t) pos, 2) == "</")
                {
                    skipClosingTag();
                    break;
                }
                if (src.substr((size_t) pos, 4) == "<!--")
                {
                    pos += 4;
                    skipComment();
                    continue;
                }
                auto child = parseElement();
                if (child)
                    element.children.add(std::move(*child));
            }
            else
            {
                element.textContent += readUntil('<');
            }
        }
    }

    void skipClosingTag()
    {
        readUntil('>');
        if (!atEnd())
            advance();
    }

    std::string_view src;
    int pos = 0;
};

std::optional<SVGElement> parseXML(std::string_view input)
{
    XMLReader reader {input};
    return reader.parseElement();
}

} // namespace eacp::SVG
