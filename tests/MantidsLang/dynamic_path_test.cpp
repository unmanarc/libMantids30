#include <Mantids30/Core/Memory/streamable_string.h>
#include <Mantids30/DataFormat/JSON/json_path.h>
#include <Mantids30/Scripting/MantidsLang/mantidslang.h>

#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

using Mantids30::Core::Memory::Streams::StreamableString;
using Mantids30::DataFormat::JSON::Path;
using Mantids30::Scripting::MantidsLang;

/** @brief Fail a regression check with its diagnostic. */
static void require(bool condition, const char *message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

/** @brief Supply literal IP keys, nested collections and typed selectors. */
static boost::json::value makeContext()
{
    return boost::json::parse(R"({
        "computerdescription": {"192.0.2.1": "Office <PC>", "192.0.2.2": "Server"},
        "computerip": "192.0.2.1",
        "computer": {"ip": "192.0.2.2"},
        "computers": [{"ip": "192.0.2.1"}, {"ip": "192.0.2.2"}],
        "byip": {"192.0.2.1": {"name": "Office", "items": ["one", "two"]}},
        "selection": "primary", "addresses": {"primary": "192.0.2.1"},
        "identity": {"primary": "primary"}, "unknownip": "192.0.2.99",
        "index": 1, "stringIndex": "1", "negative": -1, "fraction": 1.5,
        "huge": 18446744073709551615, "boolean": true, "nullable": null,
        "empty": "", "special": "a.b[0]\"'", "nulKey": "a\u0000b",
        "literalKeys": {"": "empty", "a.b[0]\"'": "literal", "a\u0000b": "binary"}
    })");
}

/** @brief Resolve dynamic keys literally while retaining existing path syntax. */
static void checkPaths(const boost::json::value &context)
{
    const auto check = [&](const std::string &expression, const boost::json::value &expected)
    {
        const auto *result = Path(expression).resolve(context);
        require(result != nullptr && *result == expected, expression.c_str());
    };
    check("$computerdescription[$computerip]", "Office <PC>");
    check("computerdescription[$computer.ip]", "Server");
    check("$computerdescription[$addresses[$selection]]", "Office <PC>");
    check("$computerdescription[$addresses['primary']]", "Office <PC>");
    check("$byip[$computerip].items[$index]", "two");
    check("$computerdescription[$computers[$index].ip]", "Server");
    check("$computerdescription[ $computerip \t]", "Office <PC>");
    check("$literalKeys[$special]", "literal");
    check("$literalKeys[$empty]", "empty");
    check("$literalKeys[$nulKey]", "binary");
    check("$computerdescription[\"192.0.2.1\"]", "Office <PC>");
    check("$computerdescription['192.0.2.2']", "Server");
    check("$computers[ 1 ].ip", "192.0.2.2");
    check("$byip[$computerip]['items'][0]", "one");
    check("$", context);
    check(".", context);
    check("", context);

    auto unsignedContext = context;
    unsignedContext.as_object()["index"] = uint64_t(0);
    const auto *first = Path("$computers[$index].ip").resolve(unsignedContext);
    require(first != nullptr && *first == "192.0.2.1", "Unsigned selector failed");
    const auto *rootArray = Path("$[0].ip").resolve(context.as_object().at("computers"));
    require(rootArray != nullptr && *rootArray == "192.0.2.1", "Root array path failed");
}

/** @brief Reject missing keys, incompatible selector types and malformed paths. */
static void checkInvalidPaths(const boost::json::value &context)
{
    for (const std::string expression : {
        "$computerdescription[$absent]", "$computerdescription[$unknownip]",
        "$computerdescription[$nullable]",
        "$computerdescription[$boolean]", "$computerdescription[$computer]",
        "$computerdescription[$computers]", "$computerdescription[$index]",
        "$computers[$stringIndex]", "$computers[$negative]", "$computers[$fraction]",
        "$computers[$huge]", "$computerdescription[$computerip",
        "$computerdescription[$addresses[$selection]", "$computerdescription[]",
        "$computerdescription[$computerip]]", "$computerdescription[$computerip]junk",
        "$computerdescription[$computerip extra]", "$computerdescription[$computerip.]",
        "$computerdescription[$computerip][", "$computers[-1]", "$computers[2]"
    })
    {
        require(Path(expression).resolve(context) == nullptr, expression.c_str());
    }

    // Each selector remains valid, so only the nesting limit can reject it.
    std::string expression = "$selection";
    for (size_t depth = 0; depth < 64; ++depth)
    {
        expression = "$identity[" + expression + "]";
    }
    const auto *result = Path(expression).resolve(context);
    require(result != nullptr && *result == "primary", "Valid selector depth rejected");
    require(Path("$identity[" + expression + "]").resolve(context) == nullptr,
            "Selector depth limit failed");
}

/** @brief Render a complete template through the public streaming interface. */
static std::string render(const std::string &text, const boost::json::value &context)
{
    auto source = std::make_shared<StreamableString>();
    source->setValue(text);
    MantidsLang parser(source, std::make_shared<boost::json::value>(context));
    StreamableString output;
    require(parser.streamTo(&output), "Template streaming failed");
    return output.getValue();
}

/** @brief Verify output commands, conditions and per-iteration selector contexts. */
static void checkTemplates(const boost::json::value &context)
{
    require(render("{{#print_htmlescaped[$computerdescription[$computerip]]!}}", context)
                == "Office &lt;PC&gt;", "Dynamic output lost HTML escaping");
    require(render("{{#print_raw[$computerdescription[$computer.ip]]!}}", context)
                == "Server", "Nested selector path failed in raw output");
    require(render("{{#print_json[$byip[$computerip].items]!}}", context)
                == "[\"one\",\"two\"]", "Dynamic JSON output failed");
    require(render("{{#foreach [$computers as computer]}}"
                   "{{#print_raw[$computerdescription[$computer.ip]]!}};"
                   "{{/foreach}}", context) == "Office <PC>;Server;",
            "Selectors did not use each iteration's context");
    require(render("{{#foreach [$byip[$computerip].items as item]}}"
                   "{{#print_raw[$item]!}};{{/foreach}}", context) == "one;two;",
            "Dynamic collection selection failed");
    require(render("{{#if [IS_EQUAL($computerdescription[$computer.ip],\"Server\")]}}"
                   "matched{{/if}}", context) == "matched", "Dynamic condition failed");
    require(render("{{#if [IS_EQUAL($computerdescription[$computerip],\"Server\")]}}"
                   "unexpected{{/if}}", context).empty(), "False dynamic condition rendered");
    require(render("a{{#print_raw[$computerdescription[$absent]]!}}b"
                   "{{#print_htmlescaped[$computerdescription[$boolean]]!}}c"
                   "{{#print_json[$computerdescription[$absent]]!}}", context) == "abcnull",
            "Missing selectors changed output fallbacks");
}

/** @brief Run path resolution and MantidsLang integration regressions. */
int main()
{
    try
    {
        const auto context = makeContext();
        checkPaths(context);
        checkInvalidPaths(context);
        checkTemplates(context);
        std::cout << "MantidsLang dynamic path checks passed\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
