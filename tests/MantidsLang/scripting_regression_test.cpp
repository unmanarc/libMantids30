#include <Mantids30/Core/Memory/streamable_string.h>
#include <Mantids30/Scripting/JSONExprEval/jsoneval.h>
#include <Mantids30/Scripting/MantidsLang/mantidslang.h>

#include <algorithm>
#include <iostream>
#include <string>

using Mantids30::Core::Memory::Streams::StreamableObject;
using Mantids30::Core::Memory::Streams::StreamableString;
using Mantids30::Scripting::JSONExprEval::AtomicExpression;
using Mantids30::Scripting::JSONExprEval::AtomicExpressionSide;
using Mantids30::Scripting::JSONExprEval::JSONEval;
using Mantids30::Scripting::MantidsLang;

static size_t failures = 0;

/** @brief Record a failed check while allowing the remaining regressions to run. */
static void check(bool condition, const std::string &message)
{
    if (!condition)
    {
        ++failures;
        std::cerr << message << '\n';
    }
}

/** @brief Verify that recompilation discards operand caches and comparison prefixes. */
static void checkRecompilation()
{
    auto texts = std::make_shared<std::vector<std::string>>(std::initializer_list<std::string>{"Alpha", "alpha", "beta"});
    AtomicExpression expression(texts);
    const auto context = boost::json::parse(R"({"first":"alpha","second":"beta"})");
    check(expression.compile("!IS_EQUAL(1,2)") && expression.evaluate(context), "Initial negated expression failed");
    check(expression.compile("IS_EQUAL(1,2)") && !expression.evaluate(context), "Recompilation retained negation");
    expression = AtomicExpression(texts);
    check(expression.compile("iIS_EQUAL(_STATIC_0,_STATIC_1)") && expression.evaluate(context), "Initial ignore-case expression failed");
    check(expression.compile("IS_EQUAL(_STATIC_0,_STATIC_1)") && !expression.evaluate(context), "Recompilation retained ignore-case mode");
    expression = AtomicExpression(texts);
    check(expression.compile("IS_EQUAL($first,_STATIC_1)") && expression.evaluate(context), "Initial JSON path failed");
    check(expression.compile("IS_EQUAL($second,_STATIC_2)") && expression.evaluate(context), "Recompilation retained a previous JSON path");
    expression = AtomicExpression(texts);
    check(expression.compile("REGEX_MATCH($first,_STATIC_1)") && expression.evaluate(context), "Initial regex failed");
    check(expression.compile("REGEX_MATCH($first,_STATIC_2)") && !expression.evaluate(context), "Recompilation retained a previous regex");
    check(!expression.compile("invalid") && !expression.evaluate(context), "Failed compilation retained executable state");

    check(expression.compile("IS_EQUAL($first,_STATIC_1)") && expression.evaluate(context), "Initial static table failed");
    auto replacement = std::make_shared<std::vector<std::string>>(*texts);
    (*replacement)[1] = "beta";
    expression.setStaticTexts(replacement);
    check(!expression.evaluate(context), "Replacing static texts did not update the operands");
    check(expression.compile("IS_EQUAL($second,_STATIC_1)") && expression.evaluate(context), "Recompilation ignored replacement static texts");
    replacement->clear();
    check(!expression.evaluate(context), "An erased shared literal table was still used");
}

/** @brief Keep full regex operands and subjects, including embedded null bytes. */
static void checkRegexRanges()
{
    auto texts = std::make_shared<std::vector<std::string>>();
    texts->push_back(std::string("a\0b", 3));
    texts->push_back("a");
    texts->push_back("a.b");
    AtomicExpression expression(texts);
    check(expression.compile("REGEX_MATCH(_STATIC_0,_STATIC_1)") && !expression.evaluate({}),
          "Regex matching discarded bytes after a null in the subject");
    check(expression.compile("REGEX_MATCH(_STATIC_0,_STATIC_2)") && expression.evaluate({}),
          "Regex dot did not match an embedded null byte");

    AtomicExpressionSide side(texts);
    side.setRawExpression("_STATIC_0");
    check(side.determineExpressionType(), "Binary regex operand was rejected");
    side.resolveValueSet({}, true, false);
    check(side.getCompiledRegex() && side.getCompiledRegex()->str() == texts->front(),
          "Regex compilation discarded bytes after a null in the pattern");
    side.setRawExpression("_STATIC_1");
    check(side.determineExpressionType(), "Replacement regex operand was rejected");
    side.resolveValueSet({}, true, true);
    check(side.getCompiledRegex() && side.getCompiledRegex()->str() == "a"
              && (side.getCompiledRegex()->flags() & boost::regex::icase),
          "Regex operand retained its previous pattern or flags");
    side.resolveValueSet({}, true, false);
    check(side.getCompiledRegex() && !(side.getCompiledRegex()->flags() & boost::regex::icase),
          "Regex operand ignored a changed case mode");
    (*texts)[1] = "b";
    side.resolveValueSet({}, true, false);
    check(side.getCompiledRegex() && side.getCompiledRegex()->str() == "b", "Regex cache ignored changed shared literal text");
    auto explicitRegex = std::make_shared<boost::regex>("override");
    side.setCompiledRegex(explicitRegex);
    side.resolveValueSet({}, true, false);
    check(side.getCompiledRegex() == explicitRegex, "An explicitly supplied regex was replaced");
    side.setCompiledRegex(nullptr);
    side.resolveValueSet({}, true, false);
    check(side.getCompiledRegex() && side.getCompiledRegex()->str() == "b", "Clearing the regex override did not restore the operand pattern");
}

/** @brief Reject overflowing static indices and malformed grouping suffixes. */
static void checkInvalidExpressions()
{
    auto texts = std::make_shared<std::vector<std::string>>(1, "value");
    AtomicExpression expression(texts);
    for (const std::string index : {"4294967296", "18446744073709551616", "99999999999999999999999999999999"})
    {
        check(!expression.compile("IS_EQUAL(_STATIC_" + index + ",_STATIC_0)"), "Overflowing static index accepted: " + index);
    }
    for (const std::string suffix : {"junk", "0", "_", "!"})
    {
        JSONEval eval("(IS_EQUAL(1,1))" + suffix);
        check(!eval.isCompiled(), "Malformed sub-expression suffix accepted: " + suffix);
    }
    JSONEval eval("!(IS_EQUAL(1,2)) && (IS_EQUAL(3,3) || IS_EQUAL(4,5))");
    check(eval.isCompiled() && eval.evaluate({}), "Valid nested grouping changed behavior");
    check(!eval.parseExpression("IS_EQUAL(1,1) &&") && !eval.evaluate({}), "Invalid reparse retained an executable expression");
    check(eval.parseExpression("IS_EQUAL(1,1)") && eval.evaluate({}), "Valid reparse failed after an error");
    JSONEval invalidRegex(R"(REGEX_MATCH("value","["))");
    bool result = true;
    std::string error;
    check(!invalidRegex.evaluate({}, result, &error) && !result && !error.empty(), "Invalid regex lost its error result");
}

/** @brief Preserve comparison, scalar-set, negation and logical short-circuit behavior. */
static void checkOperators()
{
    const auto context = boost::json::parse(R"({"text":"AlphaBeta","values":[null,{},"beta",true,42],"empty":[],"object":{},"null":null})");
    const std::vector<std::pair<std::string, bool>> cases = {
        {R"(CONTAINS($text,"Beta"))", true},
        {R"(CONTAINS($text,"beta"))", false},
        {R"(iCONTAINS($text,"beta"))", true},
        {R"(STARTS_WITH($text,"Alpha"))", true},
        {R"(iSTARTS_WITH($text,"alpha"))", true},
        {R"(ENDS_WITH($text,"Beta"))", true},
        {R"(!iENDS_WITH($text,"beta"))", false},
        {R"(IS_EQUAL($values,42))", true},
        {R"(IS_EQUAL($values,"true"))", true},
        {R"(IS_NULL($missing))", true},
        {R"(IS_NULL($null))", true},
        {R"(IS_NULL($empty))", true},
        {R"(IS_NULL($object))", true},
        {R"(IS_NULL($text))", false},
        {R"expr(REGEX_MATCH($text,"Alpha(Beta)"))expr", true},
        {R"expr(iREGEX_MATCH($text,"alpha(beta)"))expr", true},
        {R"(IS_EQUAL(1,1) || REGEX_MATCH($text,"["))", true},
        {R"(IS_EQUAL(1,2) && REGEX_MATCH($text,"["))", false}
    };
    for (const auto &entry : cases)
    {
        JSONEval eval(entry.first);
        bool result = !entry.second;
        std::string error;
        check(eval.isCompiled() && eval.evaluate(context, result, &error) && error.empty() && result == entry.second,
              "Comparison behavior changed: " + entry.first);
    }
}

/** @brief Fail output after an optional partial write without changing its status. */
class FailingOutput : public StreamableObject
{
public:
    size_t remaining = 0;

    /** @brief Accept a bounded prefix, then report a normal stream failure. */
    std::optional<size_t> writeImpl(const void *, const size_t &count) override
    {
        if (count == 0)
        {
            return 0;
        }
        if (remaining != 0)
        {
            const size_t written = std::min(remaining, count);
            remaining -= written;
            return written;
        }
        return std::nullopt;
    }
};

/** @brief Collect output in small chunks to exercise successful partial writes. */
class PartialOutput : public StreamableString
{
public:
    /** @brief Accept at most two bytes from each write request. */
    std::optional<size_t> writeImpl(const void *buf, const size_t &count) override
    {
        return StreamableString::writeImpl(buf, std::min(count, size_t(2)));
    }
};

/** @brief Report a source read failure through the existing streaming interface. */
class FailingSource : public StreamableString
{
public:
    /** @brief Report that no source bytes could be streamed. */
    bool streamTo(StreamableObject *) override
    {
        return false;
    }
};

/** @brief Propagate failures from every renderer branch and stop subsequent callbacks. */
static void checkOutputFailures()
{
    for (const std::string text : {
        "plain", "{{#print_raw[\"value\"]!}}",
        "{{#if [IS_EQUAL(1,1)]}}plain{{/if}}",
        "{{#foreach [$items as item]}}plain{{/foreach}}",
        "{{#foreach [$members as item]}}plain{{/foreach}}",
        "{{#if [IS_EQUAL(1,1)]}}{{#foreach [$items as item]}}plain{{/foreach}}{{/if}}",
        "{{#include_raw[/internal_functions_fixture.html]!}}",
        "{{#render[/internal_functions_fixture.html]!}}"
    })
    {
        auto source = std::make_shared<StreamableString>();
        source->setValue(text + "{{#print_raw[&observe[1]]!}}");
        auto context = std::make_shared<boost::json::value>(boost::json::parse(R"({"items":[1,2],"members":{"first":1,"second":2},"computerip":"value"})"));
        MantidsLang parser(source, context);
        parser.setDefaultPath(MANTIDSLANG_TEST_SOURCE_DIR);
        size_t calls = 0;
        parser.internalFunctions["observe"] = [&calls](void *, const boost::json::value &input)
        {
            ++calls;
            return input;
        };
        parser.internalFunctions["echo"] = parser.internalFunctions["observe"];
        FailingOutput output;
        output.remaining = 1;
        check(!parser.streamTo(&output) && !parser.writeStatus.succeed, "Output failure was not propagated: " + text);
        // Rendered fixtures invoke echo before writing; observe must never run afterward.
        check(calls == (text == "{{#render[/internal_functions_fixture.html]!}}" ? 1 : 0),
              "Rendering continued after output failure: " + text);
    }
}

/** @brief Inherit the configured file base through nested blocks and rendered files. */
static void checkNestedFiles()
{
    auto source = std::make_shared<StreamableString>();
    source->setValue("{{#if [IS_EQUAL(1,1)]}}{{#render[/scripting_nested_fixture.html]!}}{{/if}}");
    auto context = std::make_shared<boost::json::value>(boost::json::object{{"computerip", "value"}});
    MantidsLang parser(source, context);
    parser.setDefaultPath(MANTIDSLANG_TEST_SOURCE_DIR);
    parser.internalFunctions["echo"] = [](void *, const boost::json::value &input)
    {
        return input;
    };
    PartialOutput output;
    check(parser.streamTo(&output) && output.getValue() == "value\n\n", "Nested rendering lost the configured file base");
}

/** @brief Preserve successful loops, root include contexts and missing-file fallbacks. */
static void checkSuccessfulStreaming()
{
    auto source = std::make_shared<StreamableString>();
    source->setValue("before{{#foreach [$items as computerip]}}"
                     "{{#print_raw[$computerip]!}}:{{#render[/internal_functions_fixture.html]!}}"
                     "{{/foreach}}{{#include_raw[/missing_scripting_fixture.html]!}}after");
    auto context = std::make_shared<boost::json::value>(boost::json::parse(R"({"items":["one","two"],"computerip":"root"})"));
    MantidsLang parser(source, context);
    parser.setDefaultPath(MANTIDSLANG_TEST_SOURCE_DIR);
    parser.internalFunctions["echo"] = [](void *, const boost::json::value &input)
    {
        return input;
    };
    PartialOutput output;
    check(parser.streamTo(&output) && parser.writeStatus.succeed && output.getValue() == "beforeone:root\ntwo:root\nafter",
          "Successful streaming changed loop, include context or missing-file behavior");

    MantidsLang missingSource(nullptr);
    check(!missingSource.streamTo(&output) && !missingSource.writeStatus.succeed, "Missing source was not reported");
    MantidsLang missingOutput(source);
    check(!missingOutput.streamTo(nullptr) && !missingOutput.writeStatus.succeed, "Missing output was not reported");
    MantidsLang failedSource(std::make_shared<FailingSource>());
    check(!failedSource.streamTo(&output) && !failedSource.writeStatus.succeed, "Source failure did not set the parser status");
}

/** @brief Distinguish the initial empty DATA token from actual template content. */
static void checkEmptyTemplates()
{
    for (const std::string text : {"", "plain", "{{#print_json[null]!}}", "{{#if [IS_EQUAL(1,2)]}}{{/if}}"})
    {
        auto source = std::make_shared<StreamableString>();
        source->setValue(text);
        MantidsLang parser(source);
        check(parser.isEmpty(), "A new parser already reported template content");
        StreamableString output;
        check(parser.streamTo(&output), "Empty-template check failed to render");
        check(parser.isEmpty() == text.empty(), "Template emptiness ignored token contents: " + text);
    }
}

/** @brief Run scripting regressions through existing public interfaces. */
int main()
{
    checkRecompilation();
    checkRegexRanges();
    checkInvalidExpressions();
    checkOperators();
    checkOutputFailures();
    checkNestedFiles();
    checkSuccessfulStreaming();
    checkEmptyTemplates();
    return failures == 0 ? 0 : 1;
}
