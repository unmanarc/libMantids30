#include <Mantids30/Core/Memory/streamable_string.h>
#include <Mantids30/Scripting/MantidsLang/mantidslang.h>

#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

using Mantids30::Core::Memory::Streams::StreamableObject;
using Mantids30::Core::Memory::Streams::StreamableString;
using Mantids30::Scripting::MantidsLang;

/** @brief Fail a regression check with its diagnostic. */
static void require(bool condition, const char *message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

/** @brief Deliver one byte at a time to split quotes, escapes and tag delimiters. */
class ChunkedSource : public StreamableString
{
public:
    /** @brief Stream each byte separately without signaling EOF. */
    bool streamTo(StreamableObject *out) override
    {
        for (const char &ch : getValue())
        {
            if (!out->writeFullStream(&ch, 1))
            {
                return false;
            }
        }
        return true;
    }
};

/** @brief Track typed callback inputs and verify the borrowed context pointer. */
struct FunctionState
{
    boost::json::array inputs;
};

/** @brief Record an input through the supplied pointer and return it unchanged. */
static boost::json::value echo(void *ptr, const boost::json::value &input)
{
    require(ptr != nullptr, "Callback context was lost");
    static_cast<FunctionState *>(ptr)->inputs.push_back(input);
    return input;
}

/** @brief Render with a native echo function and optional byte-sized source chunks. */
static std::string render(const std::string &text, FunctionState &state,
                          const boost::json::value &context = boost::json::object{}, bool chunked = false)
{
    std::shared_ptr<StreamableString> source = chunked ? std::make_shared<ChunkedSource>()
                                                      : std::make_shared<StreamableString>();
    source->setValue(text);
    MantidsLang parser(source, std::make_shared<boost::json::value>(context));
    parser.internalFunctions["echo"] = echo;
    parser.internalFunctions["empty"] = nullptr;
    parser.internalFunctions["wrap"] = [](void *, const boost::json::value &input)
    {
        return boost::json::object{{"value", input}};
    };
    parser.internalFunctionContext = &state;
    parser.setDefaultPath(MANTIDSLANG_TEST_SOURCE_DIR);
    StreamableString output;
    require(parser.streamTo(&output), "Template streaming failed");
    return output.getValue();
}

/** @brief Preserve every JSON input type and treat quoted dollar signs as literal text. */
static void checkLiterals()
{
    for (const std::string literal : {
        R"("my data")", R"("$computerip")", "42", "-7", "18446744073709551615",
        "1.25", "true", "false", "null", "[]", "{}",
        R"([1,"two",false,null,{"nested":[]}])",
        R"({"nested":{"value":1},"text":"a ] !}} {{#print_raw[$secret]!}} \\\" '"})"
    })
    {
        FunctionState state;
        const auto expected = boost::json::parse(literal);
        const std::string text = "before{{#print_json[&echo[" + literal + "]]!}}after";
        const auto output = render(text, state, boost::json::object{}, true);
        require(state.inputs.size() == 1 && state.inputs.front() == expected,
                "Literal argument lost its JSON type or contents");
        require(output == "before" + boost::json::serialize(expected) + "after",
                "JSON literal output or surrounding text was corrupted");
        require(render("{{#print_json[" + literal + "]!}}", state) == boost::json::serialize(expected),
                "Direct JSON literal output failed");
    }
}

/** @brief Resolve paths in the active loop context and preserve all output modes. */
static void checkContextsAndOutput()
{
    const auto context = boost::json::parse(R"({
        "computerip":"192.0.2.1", "descriptions":{"192.0.2.1":"Office <PC>"},
        "computers":[{"ip":"192.0.2.1"},{"ip":"192.0.2.2"}],
        "payload":{"count":3,"enabled":true}
    })");
    FunctionState state;
    require(render("{{#print_htmlescaped[&echo[$descriptions[$computerip]]]!}}", state, context)
                == "Office &lt;PC&gt;", "Function output bypassed HTML escaping");
    require(render("{{#print_raw[&echo[$computerip]]!}}", state, context) == "192.0.2.1",
            "Variable argument failed in raw output");
    require(render("{{#print_json[&echo[$payload]]!}}", state, context)
                == R"({"count":3,"enabled":true})", "Object argument was coerced");
    require(render("{{#print_json[&echo[$missing]]!}}", state, context) == "null",
            "Missing paths did not pass JSON null to the function");
    require(render("{{#print_json[&echo[$]]!}}", state, context) == boost::json::serialize(context),
            "Root context argument failed");
    require(render("{{#foreach [$computers as computer]}}"
                   "{{#if [IS_EQUAL($computer.ip,\"192.0.2.2\")]}}"
                   "{{#print_raw[&echo[$computer.ip]]!}}"
                   "{{/if}}{{/foreach}}", state, context, true) == "192.0.2.2",
            "Nested blocks lost the function registry or local context");
    require(render("{{#print_json[&wrap[&echo[\"my data\"]]]!}}", state)
                == R"({"value":"my data"})", "Nested function return value failed");
    require(render("{{#render[/internal_functions_fixture.html]!}}", state, context)
                == "192.0.2.1\n", "Rendered file lost the function registry or context pointer");
}

/** @brief Reject invalid calls without invoking callbacks or consuming subsequent tags. */
static void checkInvalidCalls()
{
    FunctionState unknownAction;
    require(render("{{#print_unknown[&echo[1]]!}}", unknownAction).empty() && unknownAction.inputs.empty(),
            "An unknown output command invoked a function");

    for (const std::string expression : {
        "&unknown[1]", "&empty[1]", "&[1]", "&echo[]", "&echo[bare]",
        "&echo[1,2]", "&echo[[1,]]", "&echo[1]junk", "&echo[1][2]",
        "&echo[&unknown[1]]", "&echo", "&echo[1", "&echo[true]]"
    })
    {
        FunctionState state;
        const auto output = render("a{{#print_json[" + expression + "]!}}b"
                                   "{{#print_raw[&echo[\"ok\"]]!}}", state);
        require(output == "abok", expression.c_str());
        require(state.inputs.size() == 1 && state.inputs.front() == "ok",
                "Invalid input invoked a function");
    }

    std::string expression = "1";
    for (size_t depth = 0; depth < 64; ++depth)
    {
        expression = "&echo[" + expression + "]";
    }
    FunctionState valid;
    require(render("{{#print_json[" + expression + "]!}}", valid) == "1" && valid.inputs.size() == 64,
            "Valid function nesting was rejected");
    FunctionState excessive;
    require(render("{{#print_json[&echo[" + expression + "]]!}}", excessive).empty() && excessive.inputs.empty(),
            "Excessive function nesting invoked callbacks");
}

/** @brief Permit literal-only templates without an explicitly supplied JSON context. */
static void checkDefaultContext()
{
    auto source = std::make_shared<StreamableString>();
    source->setValue("{{#print_json[&echo[null]]!}}");
    MantidsLang parser(source);
    parser.internalFunctions["echo"] = [](void *ptr, const boost::json::value &input)
    {
        require(ptr == nullptr, "Default native context must be null");
        return input;
    };
    StreamableString output;
    require(parser.streamTo(&output) && output.getValue() == "null", "Default JSON context failed");
}

/** @brief Run native-function parsing, context and rendering regressions. */
int main()
{
    try
    {
        checkLiterals();
        checkContextsAndOutput();
        checkInvalidCalls();
        checkDefaultContext();
        std::cout << "MantidsLang internal function checks passed\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
