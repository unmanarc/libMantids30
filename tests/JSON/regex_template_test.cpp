#include <Mantids30/DataFormat/JSON/regex_template.h>
#include <Mantids30/Core/Memory/a_double.h>
#include <Mantids30/Core/Memory/a_string.h>

#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using Mantids30::DataFormat::JSON::RegexTemplate;
namespace Abstract = Mantids30::Core::Memory::Abstract;

/** @brief Fail a regression check with its diagnostic. */
static void require(bool condition, const char *message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

/** @brief Exercise compiled branches, literals, defaults and named captures. */
static void checkStructure()
{
    const RegexTemplate document(R"({
        "literal": {"untouched": [1, true, null, "prefix (string)<$1>"]},
        "test": (string)<$1>,
        "nested": ["static", {"var2": (integer)<$count>, "again": "(string)<$1>"}],
        "whole": (string)<$0>,
        "missing": (string)<$100>,
        "unknown": (string)<$unknown>,
        "optional": (integer)<$optional>,
        "(string)<$1>": "literal key"
    })");
    require(document.placeholderCount() == 7, "Incorrect number of placeholders");
    const auto expectedBase = boost::json::parse(R"({
        "literal": {"untouched": [1, true, null, "prefix (string)<$1>"]},
        "test": "", "nested": ["static", {"var2": 0, "again": ""}],
        "whole": "", "missing": "", "unknown": "", "optional": 0,
        "(string)<$1>": "literal key"
    })");
    require(document.base() == expectedBase, "Incorrect base JSON defaults");

    const boost::regex expression(R"((\w+) (?<count>\d+)(?: (?<optional>\d+))?)");
    const std::string input = "hello 42";
    boost::smatch matches;
    require(boost::regex_match(input, matches, expression), "Structure fixture did not match");
    const auto result = document.render(matches);
    const auto &object = result.as_object();
    require(object.at("test") == "hello", "Numbered capture failed");
    require(object.at("whole").as_string() == boost::json::string_view(input.data(), input.size()),
            "Whole-match capture failed");
    require(object.at("nested").as_array()[1].as_object().at("var2").as_int64() == 42,
            "Nested named integer capture failed");
    require(object.at("nested").as_array()[1].as_object().at("again") == "hello",
            "Repeated quoted placeholder failed");
    require(object.at("literal") == expectedBase.as_object().at("literal"), "Literal branch changed");
    require(object.at("(string)<$1>") == "literal key", "Placeholder-like key changed");
    require(object.at("missing") == "" && object.at("unknown") == "" && object.at("optional") == 0,
            "Missing or unmatched capture lost its default");
    require(document.base() == expectedBase, "Rendering mutated the base document");

    boost::smatch empty;
    require(document.render(empty) == expectedBase, "Singular results did not return defaults");
    const std::string failedInput = "!";
    require(!boost::regex_match(failedInput, empty, expression), "Failure fixture matched");
    require(document.render(empty) == expectedBase, "Failed match did not return defaults");

    // A copied/moved plan must never retain addresses into the original base.
    RegexTemplate copied = document;
    RegexTemplate moved = std::move(copied);
    require(moved.render(matches) == result, "Copied/moved template lost its bindings");
    auto independent = document.render(matches);
    independent.as_object()["test"] = "modified";
    require(document.render(matches) == result, "Results share mutable JSON values");
}

/** @brief Convert a single raw capture through all supported scalar types. */
static boost::json::value convert(const std::string &input)
{
    static const RegexTemplate document(R"([
        (string)<$1>, (integer)<$1>, (unsigned)<$1>,
        (number)<$1>, (boolean)<$1>, (null)<$1>
    ])");
    static const boost::regex expression("([\\s\\S]*)");
    boost::smatch matches;
    require(boost::regex_match(input, matches, expression), "Conversion fixture did not match");
    return document.render(matches);
}

/** @brief Check strict conversion, range boundaries and default JSON kinds. */
static void checkConversions()
{
    const auto defaults = convert("").as_array();
    require(defaults[0].as_string().empty(), "String default mismatch");
    require(defaults[1].is_int64() && defaults[1].as_int64() == 0, "Integer default kind mismatch");
    require(defaults[2].is_uint64() && defaults[2].as_uint64() == 0, "Unsigned default kind mismatch");
    require(defaults[3].is_double() && defaults[3].as_double() == 0.0, "Number default kind mismatch");
    require(defaults[4].is_bool() && !defaults[4].as_bool() && defaults[5].is_null(),
            "Boolean or null default mismatch");
    require(convert("-9223372036854775808").as_array()[1].as_int64() == INT64_MIN,
            "Minimum signed capture rejected");
    require(convert("9223372036854775807").as_array()[1].as_int64() == INT64_MAX,
            "Maximum signed capture rejected");
    require(convert("18446744073709551615").as_array()[2].as_uint64() == UINT64_MAX,
            "Maximum unsigned capture rejected");
    require(convert("-1").as_array()[2].as_uint64() == 0, "Negative unsigned capture accepted");
    require(convert("9223372036854775808").as_array()[1].as_int64() == 0, "Signed overflow accepted");
    require(convert("-9223372036854775809").as_array()[1].as_int64() == 0, "Signed underflow accepted");
    require(convert("18446744073709551616").as_array()[2].as_uint64() == 0, "Unsigned overflow accepted");
    require(convert("-1.25e2").as_array()[3].as_double() == -125.0, "Exponent conversion failed");
    for (const std::string input : {"12x", " 12", "12 ", "+12", "nan", "inf", "1e9999", "1e-9999"})
    {
        const auto result = convert(input).as_array();
        require(result[1].as_int64() == 0 && result[2].as_uint64() == 0 && result[3].as_double() == 0,
                "Invalid numeric capture accepted");
    }
    for (const std::string input : {"true", "1"})
    {
        require(convert(input).as_array()[4].as_bool(), "True capture rejected");
    }
    for (const std::string input : {"false", "0", "TRUE", "yes", "2"})
    {
        require(!convert(input).as_array()[4].as_bool(), "False/default capture mismatch");
    }
}

/** @brief Exercise root placeholders, escaping, named alternatives and storage. */
static void checkInputs()
{
    const RegexTemplate root("(string)<$1>");
    const boost::regex any("([\\s\\S]*)");
    const std::string input("quote\" slash\\ newline\n nul\0 tail", 32);
    boost::smatch matches;
    require(boost::regex_match(input, matches, any), "Binary input did not match");
    const auto result = root.render(matches);
    require(result.as_string() == boost::json::string(input.data(), input.size()), "Captured bytes changed");
    require(boost::json::parse(boost::json::serialize(result)) == result, "Captured string corrupted JSON");

    const RegexTemplate escaped(R"({"quote\"\\": "literal \\\" (string)<$1>", "value": (string)<$1>})");
    require(escaped.render(matches).as_object().at("value") == result, "Escaped literal broke scanning");
    const RegexTemplate constant(R"({"x": [1, "two", null]})");
    require(constant.placeholderCount() == 0 && constant.render(matches) == constant.base(),
            "Constant template changed");

    const RegexTemplate named("(string)<$item>");
    const boost::regex alternatives("(?<item>cat)|(?<item>dog)");
    boost::cmatch pointerMatches;
    require(boost::regex_match("dog", pointerMatches, alternatives), "Named alternative did not match");
    require(named.render(pointerMatches) == "dog", "Duplicate named capture selected an unmatched group");
    boost::match_results<std::string::iterator> mutableMatches;
    std::string mutableInput = "mutable";
    require(boost::regex_match(mutableInput.begin(), mutableInput.end(), mutableMatches, any),
            "Mutable input did not match");
    require(root.render(mutableMatches) == "mutable", "Mutable iterator capture failed");

    const auto storage = boost::json::make_shared_resource<boost::json::monotonic_resource>();
    const auto custom = root.render(matches, storage);
    require(custom == result && custom.storage() == storage, "Custom result storage was ignored");
}

/** @brief Fill numeric map selectors while preserving structure and missing defaults. */
static void checkIndexedVariables()
{
    const RegexTemplate document(R"({
        "whole": (string)<$0>, "nested": [(integer)<$1>, "(string)<$0>"],
        "missing": (unsigned)<$2>, "pointer": (string)<$3>,
        "null": (string)<$4>, "named": (string)<$name>,
        "literal": "prefix (string)<$0>", "(string)<$0>": "literal key"
    })");
    const RegexTemplate::IndexedVariables variables = {
        {0, MAKE_VAR(STRING, "hello")},
        {1, Abstract::Var::makeAbstract(Abstract::Var::Type::INT64, "-42")},
        {3, nullptr}, {4, MAKE_NULL_VAR}, {-1, MAKE_VAR(STRING, "unused")}
    };
    const auto result = document.render(variables);
    require(result == boost::json::parse(R"({
        "whole": "hello", "nested": [-42, "hello"], "missing": 0,
        "pointer": "", "null": "", "named": "",
        "literal": "prefix (string)<$0>", "(string)<$0>": "literal key"
    })"), "Indexed variables changed replacements, defaults or literals");
    require(document.render(RegexTemplate::IndexedVariables{}) == document.base(),
            "Empty indexed map did not preserve defaults");
    auto independent = document.render(variables);
    independent.as_object().at("nested").as_array()[0] = 100;
    require(document.render(variables) == result, "Map results share mutable JSON values");
    require(variables.at(1)->toString() == "-42", "Rendering changed an abstract variable");

    const auto storage = boost::json::make_shared_resource<boost::json::monotonic_resource>();
    const auto custom = document.render(variables, storage);
    require(custom == result && custom.storage() == storage, "Indexed map ignored result storage");
    const RegexTemplate root("(integer)<$1>");
    require(root.render(variables).as_int64() == -42, "Indexed root placeholder failed");
}

/** @brief Exercise named map conversions, binary strings, null values and precision. */
static void checkNamedVariables()
{
    const RegexTemplate document(R"({
        "text": (string)<$text>, "signed": (integer)<$signed>,
        "unsigned": (unsigned)<$unsigned>, "number": (number)<$number>,
        "boolean": (boolean)<$boolean>, "null": (null)<$text>,
        "numeric": (string)<$01>, "repeated": ["(string)<$text>"],
        "invalid": (integer)<$text>, "missing": (string)<$missing>,
        "pointer": (string)<$pointer>, "nullable": (string)<$nullable>,
        "array": (string)<$array>, "void": (string)<$void>
    })");
    const std::string text = std::string("quote\" slash\\ newline\n nul\0 tail", 32);
    const double number = std::nextafter(1.0, 2.0);
    const auto nullable = MAKE_VAR(STRING, "hidden");
    nullable->setIsNull(true);
    const RegexTemplate::NamedVariables variables = {
        {"text", MAKE_VAR(STRING, text)},
        {"signed", Abstract::Var::makeAbstract(Abstract::Var::Type::INT64, "-9223372036854775808")},
        {"unsigned", Abstract::Var::makeAbstract(Abstract::Var::Type::UINT64, "18446744073709551615")},
        {"number", MAKE_VAR(DOUBLE, number)},
        {"boolean", Abstract::Var::makeAbstract(Abstract::Var::Type::BOOL, "true")},
        {"1", MAKE_VAR(STRING, "numeric key")}, {"pointer", nullptr},
        {"nullable", nullable}, {"void", MAKE_NULL_VAR},
        {"array", Abstract::Var::makeAbstract(Abstract::Var::Type::STRINGLIST)}
    };
    const auto result = document.render(variables);
    const auto &object = result.as_object();
    require(object.at("text").as_string() == boost::json::string(text.data(), text.size()) &&
            object.at("repeated").as_array()[0] == object.at("text"), "Named map corrupted string bytes");
    require(object.at("signed").as_int64() == INT64_MIN && object.at("unsigned").as_uint64() == UINT64_MAX,
            "Named map lost integer boundaries");
    require(object.at("number").as_double() == number, "Abstract double lost precision");
    require(object.at("boolean").as_bool() && object.at("null").is_null(), "Named map scalar types failed");
    require(object.at("numeric") == "numeric key", "String map did not resolve canonical numeric key");
    require(object.at("invalid").as_int64() == 0 && object.at("missing") == "" &&
            object.at("pointer") == "" && object.at("nullable") == "" &&
            object.at("array") == "" && object.at("void") == "", "Named map lost defaults");
    require(document.render(RegexTemplate::NamedVariables{}) == document.base(),
            "Empty named map did not preserve defaults");
    require(boost::json::parse(boost::json::serialize(result)) == result, "Map string corrupted JSON");

    // String variables must follow exactly the same conversion rules as captures.
    const RegexTemplate conversions(R"([
        (string)<$value>, (integer)<$value>, (unsigned)<$value>,
        (number)<$value>, (boolean)<$value>, (null)<$value>
    ])");
    for (const std::string input : {"", "12", "-1.25e2", "true", "false", "0", "1", "12x",
                                    " 12", "+12", "nan", "inf", "18446744073709551616"})
    {
        require(conversions.render(RegexTemplate::NamedVariables{{"value", MAKE_VAR(STRING, input)}}) == convert(input),
                "Map and regex conversions disagree");
    }
    const RegexTemplate root("(number)<$number>");
    const auto storage = boost::json::make_shared_resource<boost::json::monotonic_resource>();
    const auto custom = root.render(variables, storage);
    require(custom.as_double() == number && custom.storage() == storage, "Named root or custom storage failed");
}

/** @brief Reject malformed templates during compilation rather than rendering. */
static void checkInvalidTemplates()
{
    for (const std::string text : {
        "(string)<$>", "(unknown)<$1>", "(integer)<$-1>", "(string)<$1bad>",
        "(string)<$9999999999999999999999999>", "(string)<$bad-name>",
        "(string)<$1", "(string)$1>", "{\"x\": (string)<$1> trailing}",
        "[1,]", "{\"x\":\"unterminated}", "\"(string)<$>\"",
        R"({"valid": (string)<$1>, "invalid": "(unknown)<$1>"})"
    })
    {
        const RegexTemplate invalid(text);
        require(!invalid.error().empty(), "Malformed template did not record an error");
        require(invalid.base().is_null() && invalid.placeholderCount() == 0,
                "Invalid template retained a partial plan");
        RegexTemplate::Errors errors;
        require(invalid.render(RegexTemplate::NamedVariables{}, {}, &errors).is_null() && errors.size() == 1,
                "Invalid template did not render safely with a diagnostic");
    }
}

/** @brief Parse JSON captures and report failures without exceptions or shared state. */
static void checkJSONCaptures()
{
    const RegexTemplate document(R"({"value": (json)<$value>, "copy": "(json)<$value>"})");
    require(document.error().empty() && document.placeholderCount() == 2,
            "JSON placeholders did not compile");
    const boost::regex expression("(?<value>[\\s\\S]*)");
    const auto storage = boost::json::make_shared_resource<boost::json::monotonic_resource>();
    RegexTemplate::Errors errors;
    for (const std::string input : {
        R"({"nested":[1,true,null,{"x":"text"}]})", "[1,2]", R"("escaped\ntext")",
        "42", "-1.5e2", "true", "false", "null", "  [1]  "
    })
    {
        boost::smatch matches;
        require(boost::regex_match(input, matches, expression), "JSON fixture did not match");
        const auto expected = boost::json::parse(input);
        const auto result = document.render(matches, storage, &errors);
        require(errors.empty() && result.as_object().at("value") == expected &&
                result.as_object().at("copy") == expected, "Valid JSON capture failed");
        require(result.as_object().at("value").storage() == storage, "JSON capture ignored storage");
        const RegexTemplate::NamedVariables named = {{"value", MAKE_VAR(STRING, input)}};
        require(document.render(named, {}, &errors) == result && errors.empty(),
                "Named variable JSON parsing disagrees with captures");
        const RegexTemplate root("(json)<$1>");
        const RegexTemplate::IndexedVariables indexed = {{1, MAKE_VAR(STRING, input)}};
        require(root.render(indexed, {}, &errors) == expected && errors.empty(),
                "Indexed variable JSON parsing failed");
    }
    for (const std::string &input : std::vector<std::string>{"", "{", "[1,]", "null trailing", "nan", std::string("null\0", 5)})
    {
        boost::smatch matches;
        require(boost::regex_match(input, matches, expression), "Invalid JSON fixture did not match");
        require(document.render(matches, {}, &errors) == document.base() && errors.size() == 2,
                "Invalid JSON did not preserve defaults and report each failure");
        require(errors.front().find("$value") != std::string::npos, "Diagnostic omitted selector");
        require(document.render(RegexTemplate::NamedVariables{{"value", MAKE_VAR(STRING, input)}}, {}, &errors)
                    == document.base() && errors.size() == 2, "Invalid map JSON was not reported");
    }
    require(document.render(RegexTemplate::NamedVariables{}, {}, &errors) == document.base() && errors.empty(),
            "Missing input emitted a warning or retained previous errors");
    const RegexTemplate conversions("[(integer)<$v>, (unsigned)<$v>, (number)<$v>, (boolean)<$v>]");
    const auto ignored = conversions.render(RegexTemplate::NamedVariables{{"v", MAKE_VAR(STRING, "bad")}}, {}, &errors);
    require(ignored == conversions.base() && errors.size() == 4, "Scalar conversion errors were not reported");
    require(document.error().empty(), "Rendering mutated compilation status");
}

/** @brief Share one immutable template between concurrent rendering threads. */
static void checkConcurrency()
{
    const RegexTemplate document(R"({"value": (integer)<$value>, "json": (json)<$value>})");
    const boost::regex expression("(?<value>[0-9]+)");
    std::vector<std::thread> workers;
    std::vector<int> successful(4, 0);
    for (size_t index = 0; index < successful.size(); ++index)
    {
        workers.emplace_back([&, index]()
        {
            const std::string input = std::to_string(index + 1);
            boost::smatch matches;
            if (!boost::regex_match(input, matches, expression))
            {
                return;
            }
            RegexTemplate::Errors errors;
            for (size_t iteration = 0; iteration < 1000; ++iteration)
            {
                const auto result = document.render(matches, {}, &errors);
                if (!errors.empty() || result.as_object().at("value").as_int64() != static_cast<int64_t>(index + 1) ||
                    result.as_object().at("json") != result.as_object().at("value"))
                {
                    return;
                }
            }
            successful[index] = 1;
        });
    }
    for (auto &worker : workers)
    {
        worker.join();
    }
    for (const int result : successful)
    {
        require(result == 1, "Concurrent rendering changed a value");
    }
}

/** @brief Measure filling separately from regex matching and JSON serialization. */
static void benchmark()
{
    const RegexTemplate document(R"({
        "user": (string)<$user>, "count": (integer)<$2>,
        "nested": [{"active": (boolean)<$3>}, (number)<$4>],
        "literal": {"source": "benchmark", "version": 1}
    })");
    const boost::regex expression(R"((?<user>\w+) (\d+) (true|false) ([\d.]+))");
    const std::string input = "alice 42 true 12.5";
    boost::smatch matches;
    require(boost::regex_match(input, matches, expression), "Benchmark fixture did not match");
    constexpr size_t iterations = 1000000;
    uint64_t checksum = 0;
    const auto start = std::chrono::steady_clock::now();
    for (size_t index = 0; index < iterations; ++index)
    {
        const auto result = document.render(matches);
        checksum += static_cast<uint64_t>(result.as_object().at("count").as_int64());
    }
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    require(checksum == iterations * 42, "Benchmark checksum mismatch");
    std::cout << iterations << " renders in " << seconds << " s; "
              << iterations / seconds * 60 / 1000000 << " million renders/minute\n";
}

/** @brief Run regressions and an optional, non-gating throughput measurement. */
int main(int argc, char **argv)
{
    try
    {
        checkStructure();
        checkConversions();
        checkInputs();
        checkIndexedVariables();
        checkNamedVariables();
        checkInvalidTemplates();
        checkJSONCaptures();
        checkConcurrency();
        std::cout << "JSON regex template checks passed\n";
        if (argc == 2 && std::string_view(argv[1]) == "--benchmark")
        {
            benchmark();
        }
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
