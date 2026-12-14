#include "FileDropNames.h"

namespace eacp::Graphics
{
namespace
{
std::string singleComponent(std::string_view suggestedName)
{
    auto name = Strings::trim(suggestedName);

    for (auto& character: name)
        if (character == '/' || character == ':' || character == '\0')
            character = '-';

    // "." and ".." name directories, and a leading dot would hide the file.
    while (!name.empty() && name.front() == '.')
        name.erase(0, 1);

    return name.empty() ? std::string {"Dropped File"} : name;
}

bool isTaken(std::string_view name, const Vector<std::string>& taken)
{
    for (const auto& other: taken)
        if (Strings::equalsCaseInsensitive(name, other))
            return true;

    return false;
}
} // namespace

std::string fileDropFileName(std::string_view suggestedName,
                             std::string_view extension,
                             const Vector<std::string>& taken)
{
    auto name = singleComponent(suggestedName);

    if (!extension.empty())
    {
        const auto dotted = "." + std::string {extension};

        if (!Strings::endsWithCaseInsensitive(name, dotted))
            name += dotted;
    }

    if (!isTaken(name, taken))
        return name;

    const auto dot = name.rfind('.');
    const auto stem = dot == std::string::npos ? name : name.substr(0, dot);
    const auto suffix = dot == std::string::npos ? std::string {} : name.substr(dot);

    for (auto number = 2;; ++number)
    {
        auto candidate = stem + " " + std::to_string(number) + suffix;

        if (!isTaken(candidate, taken))
            return candidate;
    }
}
} // namespace eacp::Graphics
