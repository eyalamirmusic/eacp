#include "Common.h"

namespace XMLParserTests
{
using namespace nano;

constexpr auto longestRun = 70;

std::string runOf(int length, std::string_view pattern)
{
    auto text = std::string {};

    for (auto index = 0; index < length; ++index)
        text += pattern[(std::size_t) index % pattern.size()];

    return text;
}

auto tQuotedValueLengths =
    test("XMLParser/a quoted value of any length runs to its own quote") = []
{
    for (auto length = 0; length <= longestRun; ++length)
    {
        const auto single = runOf(length, "M1 2>'</a>/=\xC3\xA9");
        const auto twice = runOf(length, "L3,4\"><b c=\"/>");

        const auto root = documentFrom("<a d=\"" + single + "\" e='" + twice
                                       + "' f=\"last\"><b/></a>");

        check(root.tag == "a");
        check(root.attributes.size() == 3);
        check(root.attr("d") == single);
        check(root.attr("e") == twice);
        check(root.attr("f") == "last");
        check(root.children.size() == 1);
    }
};

auto tUnterminatedValue =
    test("XMLParser/an unterminated value takes the rest of the input") = []
{
    for (auto length = 0; length <= longestRun; ++length)
    {
        const auto value = runOf(length, "M1 2>'</a>");

        for (auto quote: {"\"", "\xFF"})
        {
            const auto root = documentFrom("<a d=" + (quote + value));

            check(root.tag == "a");
            check(root.attributes.size() == 1);
            check(root.attr("d", "missing") == value);
            check(root.children.empty());
            check(root.textContent.empty());
        }
    }
};

auto tValueMissingAtEnd =
    test("XMLParser/a value missing at the end of the input is empty") = []
{
    const auto root = documentFrom("<a d=");

    check(root.attributes.size() == 1);
    check(root.attr("d", "missing").empty());
};

auto tTextLengths = test("XMLParser/text of any length runs to the next tag") = []
{
    for (auto length = 0; length <= longestRun; ++length)
    {
        const auto text = runOf(length, "x > \"y' \xD7\xA9/");
        const auto more = runOf(length, "tail=");

        const auto root =
            documentFrom("<a>" + text + "<b>" + more + "</b>" + more + "</a>");

        check(root.textContent == text + more);
        check(root.children.size() == 1);
        check(root.children[0].tag == "b");
        check(root.children[0].textContent == more);
    }
};

auto tUnterminatedText =
    test("XMLParser/unterminated text takes the rest of the input") = []
{
    for (auto length = 0; length <= longestRun; ++length)
    {
        const auto text = runOf(length, "x > \"y'");
        const auto root = documentFrom("<a><b/>" + text);

        check(root.children.size() == 1);
        check(root.textContent == text);
    }
};

auto tClosingTagLengths =
    test("XMLParser/a closing tag of any length ends at its bracket") = []
{
    for (auto length = 0; length <= longestRun; ++length)
    {
        const auto name = runOf(length, "group \"<");
        const auto closed =
            documentFrom("<a><g>in</" + name + ">out<c/></a>ignored");

        check(closed.children.size() == 2);
        check(closed.children[0].textContent == "in");
        check(closed.children[1].tag == "c");
        check(closed.textContent == "out");

        const auto unterminated = documentFrom("<a><g>in</" + name);

        check(unterminated.children.size() == 1);
        check(unterminated.children[0].textContent == "in");
        check(unterminated.textContent.empty());
    }
};
} // namespace XMLParserTests
