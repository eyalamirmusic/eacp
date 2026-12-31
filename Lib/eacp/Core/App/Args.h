#pragma once

#include "../Utils/Containers.h"
#include "../Utils/FilePath.h"
#include "../Utils/Strings.h"

#include <Miro/Reflection/ReflectEnum.h>

#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace eacp::Args
{
constexpr int badArguments = 2;

struct Result
{
    bool ok = false;
    bool help = false;
    std::string error;
};

namespace Detail
{
template <typename T>
struct TargetTraits
{
    static constexpr bool isVector = false;
    static constexpr bool isOptional = false;
    using Element = T;
};

template <typename T>
struct TargetTraits<std::optional<T>>
{
    static constexpr bool isVector = false;
    static constexpr bool isOptional = true;
    using Element = T;
};

template <typename T, typename Allocator>
struct TargetTraits<EA::Vector<T, Allocator>>
{
    static constexpr bool isVector = true;
    static constexpr bool isOptional = false;
    using Element = T;
};

template <typename T>
constexpr bool alwaysFalse = false;

template <typename T>
std::string joinedEnumNames()
{
    auto joined = std::string {};

    for (auto name: Miro::enumNames<T>())
    {
        if (!joined.empty())
            joined += ", ";

        joined += name;
    }

    return joined;
}

template <typename T>
std::optional<T> parseEnum(std::string_view text)
{
    if (auto exact = Miro::enumFromString<T>(text))
        return exact;

    for (auto name: Miro::enumNames<T>())
        if (Strings::equalsCaseInsensitive(name, text))
            return Miro::enumFromString<T>(name);

    return std::nullopt;
}

template <typename T>
std::optional<T> parseValue(std::string_view text)
{
    if constexpr (std::is_same_v<T, bool>)
        return Strings::tryParseBool(text);
    else if constexpr (std::is_enum_v<T>)
        return parseEnum<T>(text);
    else if constexpr (std::is_arithmetic_v<T>)
        return Strings::tryParse<T>(text);
    else if constexpr (std::is_same_v<T, std::string>)
        return std::string {text};
    else if constexpr (std::is_same_v<T, FilePath>)
        return FilePath {text};
    else
        static_assert(alwaysFalse<T>,
                      "Args handles integers, float, double, bool, enums, "
                      "std::string, FilePath and Vectors of those");
}

bool isWholeNumber(std::string_view text);

std::string formatFloating(double value);

template <typename T>
std::string expectation(std::string_view text)
{
    if constexpr (std::is_same_v<T, bool>)
        return "needs true or false";
    else if constexpr (std::is_enum_v<T>)
        return "must be one of " + joinedEnumNames<T>();
    else if constexpr (std::is_integral_v<T>)
    {
        if (isWholeNumber(text))
            return Strings::concat("must be from ",
                                   std::numeric_limits<T>::lowest(),
                                   " to ",
                                   std::numeric_limits<T>::max());

        return "needs a whole number";
    }
    else if constexpr (std::is_floating_point_v<T>)
        return "needs a number";
    else
        return "has an unusable value";
}

template <typename T>
std::string valueText(const T& value)
{
    if constexpr (std::is_same_v<T, bool>)
        return value ? "true" : "false";
    else if constexpr (std::is_enum_v<T>)
        return std::string {Miro::enumToString(value)};
    else if constexpr (std::is_floating_point_v<T>)
        return formatFloating(static_cast<double>(value));
    else if constexpr (std::is_arithmetic_v<T>)
        return Strings::toString(value);
    else if constexpr (std::is_same_v<T, FilePath>)
        return value.str();
    else
        return value;
}

template <typename T>
std::string defaultText(const T& value)
{
    if constexpr (TargetTraits<T>::isOptional)
        return {};
    else if constexpr (TargetTraits<T>::isVector)
    {
        auto joined = std::string {};

        for (const auto& element: value)
        {
            if (!joined.empty())
                joined += ", ";

            joined += valueText(element);
        }

        return joined;
    }
    else if constexpr (std::is_enum_v<T>)
        return valueText(value);
    else if constexpr (std::is_arithmetic_v<T>)
        return value == T {} ? std::string {} : valueText(value);
    else
        return valueText(value);
}

template <typename T>
std::string valueHint()
{
    if constexpr (std::is_same_v<T, bool>)
        return "<bool>";
    else if constexpr (std::is_enum_v<T>)
        return "<name>";
    else if constexpr (std::is_integral_v<T>)
        return "<n>";
    else if constexpr (std::is_floating_point_v<T>)
        return "<number>";
    else if constexpr (std::is_same_v<T, FilePath>)
        return "<path>";
    else
        return "<value>";
}

struct Option
{
    virtual ~Option() = default;

    // The error, or nullopt once `text` is stored.
    virtual std::optional<std::string> assign(std::string_view text,
                                              std::string_view subject) = 0;

    virtual void startNewSource() = 0;

    virtual std::string currentDefaultText() const = 0;
    virtual std::string hint() const = 0;
    virtual std::string choices() const = 0;
    virtual bool isRepeatable() const = 0;

    std::string name;
    std::string shortName;
    std::string description;
    std::string environmentVariable;
    bool takesValue = true;
    bool attached = false;
    std::string flagValue = "true";
    std::string hintOverride;
    std::optional<std::string> defaultOverride;
    bool required = false;
    bool given = false;
    std::optional<std::string> savedDefault;
};

struct OptionMatch
{
    Option* option = nullptr;
    std::string_view key;
    std::optional<std::string_view> inlineValue;
};

template <typename T>
struct TypedOption : Option
{
    using Value = typename TargetTraits<T>::Element;
    using Rule = std::function<std::optional<std::string>(const Value&)>;

    explicit TypedOption(T& targetToUse)
        : target(targetToUse)
    {
    }

    static constexpr bool checksBoundsWide =
        std::is_integral_v<Value> && !std::is_same_v<Value, bool>
        && !std::is_same_v<Value, char> && !std::is_same_v<Value, wchar_t>
        && !std::is_same_v<Value, char8_t> && !std::is_same_v<Value, char16_t>
        && !std::is_same_v<Value, char32_t>;

    std::optional<std::string> assign(std::string_view text,
                                      std::string_view subject) override
    {
        if constexpr (checksBoundsWide)
            if (auto problem = wideBoundsProblem(text))
                return describeProblem(subject, *problem, text);

        auto value = parseValue<Value>(text);

        if (!allowed.empty())
            value = pickAllowed(value, text);

        if (!value)
        {
            auto problem = allowed.empty() ? expectation<Value>(text)
                                           : "must be one of " + choices();
            return describeProblem(subject, problem, text);
        }

        if constexpr (!checksBoundsWide
                      && std::is_arithmetic_v<Value> && !std::is_same_v<Value, bool>)
            if (auto problem = boundsProblem(*value))
                return describeProblem(subject, *problem, text);

        for (const auto& rule: rules)
            if (auto problem = rule(*value))
                return describeProblem(subject, *problem, text);

        store(std::move(*value));
        given = true;
        return std::nullopt;
    }

    template <typename Number>
    std::optional<std::string> boundsProblem(Number value) const
    {
        if constexpr (checksBoundsWide)
        {
            if (minimum && std::cmp_less(value, *minimum))
                return "must be at least " + valueText(*minimum);

            if (maximum && std::cmp_greater(value, *maximum))
                return "must be at most " + valueText(*maximum);
        }
        else
        {
            if (minimum && value < *minimum)
                return "must be at least " + valueText(*minimum);

            if (maximum && value > *maximum)
                return "must be at most " + valueText(*maximum);
        }

        return std::nullopt;
    }

    std::optional<std::string> wideBoundsProblem(std::string_view text) const
    {
        if (auto wide = Strings::tryParse<long long>(text))
            return boundsProblem(*wide);

        if (auto wide = Strings::tryParse<unsigned long long>(text))
            return boundsProblem(*wide);

        return std::nullopt;
    }

    void startNewSource() override { appending = false; }

    std::string currentDefaultText() const override { return defaultText(target); }
    std::string hint() const override { return valueHint<Value>(); }

    std::string choices() const override
    {
        if (!allowed.empty())
        {
            auto joined = std::string {};

            for (const auto& choice: allowed)
            {
                if (!joined.empty())
                    joined += ", ";

                joined += valueText<Value>(choice);
            }

            return joined;
        }

        if constexpr (std::is_enum_v<Value>)
            return joinedEnumNames<Value>();
        else
            return {};
    }

    std::optional<Value> pickAllowed(const std::optional<Value>& parsed,
                                     std::string_view text) const
    {
        if constexpr (std::is_enum_v<Value>)
        {
            if (parsed && allowed.contains(*parsed))
                return parsed;
        }
        else if constexpr (std::is_same_v<Value, std::string>)
        {
            for (const auto& choice: allowed)
                if (Strings::equalsCaseInsensitive(choice, text))
                    return choice;
        }

        return std::nullopt;
    }

    bool isRepeatable() const override { return TargetTraits<T>::isVector; }

    static std::string describeProblem(std::string_view subject,
                                       std::string_view problem,
                                       std::string_view text)
    {
        return Strings::concat(subject, " ", problem, ", not '", text, "'");
    }

    void store(Value value)
    {
        if constexpr (TargetTraits<T>::isVector)
        {
            if (!appending)
                target.clear();

            appending = true;

            if (!unique || !target.contains(value))
                target.add(std::move(value));
        }
        else
            target = std::move(value);
    }

    T& target;
    Vector<Rule> rules;
    Vector<Value> allowed;
    std::optional<Value> minimum;
    std::optional<Value> maximum;
    bool unique = false;
    bool appending = false;
};
} // namespace Detail

// Refers into the parser: use it in the same statement.
template <typename T>
class OptionBuilder
{
public:
    using Value = typename Detail::TargetTraits<T>::Element;

    explicit OptionBuilder(Detail::TypedOption<T>& optionToUse)
        : option(optionToUse)
    {
    }

    // `rule` returns nullopt to accept, or a phrase such as "must be even".
    OptionBuilder check(std::function<std::optional<std::string>(const Value&)> rule)
    {
        option.rules.add(std::move(rule));
        return *this;
    }

    OptionBuilder atLeast(Value minimum)
        requires(std::is_arithmetic_v<Value> && !std::is_same_v<Value, bool>)
    {
        option.minimum = minimum;
        return *this;
    }

    OptionBuilder atMost(Value maximum)
        requires(std::is_arithmetic_v<Value> && !std::is_same_v<Value, bool>)
    {
        option.maximum = maximum;
        return *this;
    }

    OptionBuilder required()
    {
        option.required = true;
        return *this;
    }

    OptionBuilder unique()
        requires(Detail::TargetTraits<T>::isVector)
    {
        option.unique = true;
        return *this;
    }

    // The flag stores false when present.
    OptionBuilder negated()
        requires(std::is_same_v<T, bool>)
    {
        option.flagValue = "false";
        return *this;
    }

    // The command line overrides the variable's value.
    OptionBuilder fromEnv(std::string name)
    {
        option.environmentVariable = std::move(name);
        return *this;
    }

    // Matched in any case.
    OptionBuilder choices(Vector<Value> allowed)
        requires(std::is_enum_v<Value> || std::is_same_v<Value, std::string>)
    {
        option.allowed = std::move(allowed);
        return *this;
    }

    // A single-dash name also takes its value attached: "-Idir" or "-I dir".
    // One declared with a final '=', such as "-std=", takes only "-std=c17".
    OptionBuilder attached()
    {
        option.attached = true;
        return *this;
    }

    // The help's placeholder, such as "<file>".
    OptionBuilder hint(std::string_view text)
    {
        option.hintOverride = std::string {text};
        return *this;
    }

    // The help's "[default: ...]" in place of the bound value.
    OptionBuilder defaultText(std::string_view text)
    {
        option.defaultOverride = std::string {text};
        return *this;
    }

private:
    Detail::TypedOption<T>& option;
};

// `target`'s value when parse() first runs is the default the help shows.
class Parser
{
public:
    explicit Parser(std::string nameToUse, std::string descriptionToUse = {});

    Parser(const Parser&) = delete;
    Parser& operator=(const Parser&) = delete;

    // T is an integer, float, double, bool, a Miro-reflected enum, std::string,
    // FilePath, or a Vector or std::optional of one of those.
    template <typename T>
    OptionBuilder<T>
        option(std::string_view name, T& target, std::string_view description)
    {
        return option(name, {}, target, description);
    }

    template <typename T>
    OptionBuilder<T> option(std::string_view name,
                            std::string_view shortName,
                            T& target,
                            std::string_view description)
    {
        auto& added = options.createDerived<Detail::TypedOption<T>>(target);
        describe(added, name, shortName, description);
        return OptionBuilder<T> {added};
    }

    OptionBuilder<bool>
        flag(std::string_view name, bool& target, std::string_view description);
    OptionBuilder<bool> flag(std::string_view name,
                             std::string_view shortName,
                             bool& target,
                             std::string_view description);

    // In declaration order; a Vector takes the rest, so declare it last.
    template <typename T>
    OptionBuilder<T> positional(T& target,
                                std::string_view name,
                                std::string_view description = {})
    {
        auto& added = positionals.createDerived<Detail::TypedOption<T>>(target);
        describe(added, name, {}, description);
        return OptionBuilder<T> {added};
    }

    void epilogue(std::string text);

    // The command line Apps::setCommandLineArgs or runConsole stored.
    Result parse();

    // `args` without the program name.
    Result parse(const Vector<std::string>& args);

    Result parse(int argc, const char* const* argv);

    std::string helpText() const;

    // nullopt when the program should go on; otherwise prints and returns the
    // exit code.
    std::optional<int> exitCodeFor(const Result& result) const;

    // Prints "<name>: <error>" to stderr and returns badArguments.
    int fail(std::string_view error) const;

private:
    void describe(Detail::Option& option,
                  std::string_view name,
                  std::string_view shortName,
                  std::string_view description);

    void saveDefaults();
    std::optional<std::string> applyEnvironment();
    Detail::Option* findOption(std::string_view name) const;
    Detail::OptionMatch findAttachedOption(std::string_view arg) const;
    Detail::OptionMatch matchOption(std::string_view arg) const;
    bool isOptionArgument(std::string_view text) const;

    std::string usageLine() const;
    std::string defaultTextOf(const Detail::Option& option) const;
    std::string defaultShownFor(const Detail::Option& option) const;
    std::string hintOf(const Detail::Option& option) const;
    std::string nameWithHint(const Detail::Option& option) const;
    std::string shortNameWithHint(const Detail::Option& option) const;
    std::optional<std::string> missingRequired() const;

    std::string name;
    std::string description;
    std::string epilogueText;
    OwnedVector<Detail::Option> options;
    OwnedVector<Detail::Option> positionals;
    bool defaultsSaved = false;
};
} // namespace eacp::Args
