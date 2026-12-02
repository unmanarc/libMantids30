#include "Mantids30/Core/Memory/streamable_file.h"
#include "mantidslang.h"

#include <Mantids30/Core/Helpers/encoders.h>
#include <Mantids30/DataFormat/JSON/json.h>
#include <Mantids30/Core/Memory/streamable_null.h>
#include <Mantids30/Scripting/JSONExprEval/jsoneval.h>
#include <boost/algorithm/string/predicate.hpp>
#include <boost/algorithm/string/replace.hpp>
#include <boost/algorithm/string/trim.hpp>
#include <fcntl.h>
#include <memory>

using namespace Mantids30;
using namespace Mantids30::Scripting;

std::optional<boost::json::value> MantidsLang::evaluateParameter(const std::string &expression,
                                                               const boost::json::value &currentJsonContext,
                                                               size_t functionDepth) const
{
    const std::string parameter = trimCopy(expression);
    if (parameter.empty())
    {
        return std::nullopt;
    }

    if (parameter.front() == '$')
    {
        const auto *value = Mantids30::DataFormat::JSON::Path(parameter).resolve(currentJsonContext);
        return value != nullptr ? *value : boost::json::value{};
    }

    if (parameter.front() == '&')
    {
        const size_t bracketStart = parameter.find('[');
        if (functionDepth >= 64 || bracketStart == std::string::npos ||
            findClosingBracket(parameter, bracketStart) != parameter.size() - 1)
        {
            return std::nullopt;
        }

        // Blocks share the root registry so registration can happen before streaming.
        const MantidsLang *owner = this;
        while (owner->parent != nullptr)
        {
            owner = owner->parent;
        }
        const auto name = trimCopy(parameter.substr(1, bracketStart - 1));
        const auto function = owner->internalFunctions.find(name);
        if (name.empty() || function == owner->internalFunctions.end() || !function->second)
        {
            return std::nullopt;
        }

        auto input = evaluateParameter(parameter.substr(bracketStart + 1, parameter.size() - bracketStart - 2),
                                       currentJsonContext, functionDepth + 1);
        if (!input)
        {
            return std::nullopt;
        }
        return function->second(owner->internalFunctionContext, *input);
    }

    // Parse literals with Boost.JSON rather than coercing strings or numeric types.
    boost::system::error_code error;
    auto value = boost::json::parse(parameter, error);
    return error ? std::nullopt : std::optional<boost::json::value>(std::move(value));
}

bool MantidsLang::checkConditionalOnJSON(const std::string &conditional, const boost::json::value &currentJsonContext, const Token &token, size_t depth)
{
    size_t bracketStart = conditional.find('[');
    size_t bracketEnd = conditional.rfind(']');

    if (bracketStart == std::string::npos || bracketEnd == std::string::npos || bracketEnd <= bracketStart)
    {
        return true; // Invalid syntax, skip
    }

    std::string evaluationExpression = conditional.substr(bracketStart + 1, bracketEnd - bracketStart - 1);

    Mantids30::Scripting::JSONExprEval::JSONEval eval(evaluationExpression);
    if (eval.evaluate(currentJsonContext))
    {
        token.subTag->processTokens(currentJsonContext, depth + 1);
        if (!token.subTag->writeStatus.succeed)
        {
            writeStatus += -1;
            return false;
        }
    }
    return true;
}

bool MantidsLang::iterateJSON(const std::string &foreachParam, const boost::json::value &currentJsonContext, const Token &token, size_t depth)
{
    // Parse "[json_path as varname]"
    size_t bracketStart = foreachParam.find('[');
    size_t bracketEnd = foreachParam.rfind(']');

    if (bracketStart == std::string::npos || bracketEnd == std::string::npos || bracketEnd <= bracketStart)
    {
        return true; // Invalid syntax, skip
    }

    std::string inner = foreachParam.substr(bracketStart + 1, bracketEnd - bracketStart - 1);

    // Parse "json_path as varname"
    size_t asPos = inner.find(" as ");
    if (asPos == std::string::npos)
    {
        return true; // Invalid syntax, skip
    }

    std::string jsonPathStr = inner.substr(0, asPos);
    std::string varName = inner.substr(asPos + 4);

    // Trim whitespace
    boost::trim(jsonPathStr);
    boost::trim(varName);

    if (!boost::starts_with(jsonPathStr,"$"))
    {
        // jsonPathStr should be in format: $json.path
        return true;
    }
    jsonPathStr = jsonPathStr.substr(1);


    // Resolve JSON path
    Mantids30::DataFormat::JSON::Path path(jsonPathStr);
    const boost::json::value *collectionPtr = path.resolve(currentJsonContext);

    if (collectionPtr == nullptr || collectionPtr->is_null())
    {
        // Path not found, skip iteration
        return true;
    }

    const boost::json::value &collection = *collectionPtr;

    // Create a copy of the JSON context for each iteration
    boost::json::value newJsonContext;

    if (collection.is_array())
    {
        // Iterate over array elements
        for (size_t idx = 0; idx < collection.as_array().size(); ++idx)
        {
            newJsonContext = currentJsonContext; // Reset context for each iteration
            if (!newJsonContext.is_object())
            {
                newJsonContext = boost::json::object{};
            }
            newJsonContext.as_object()[varName] = collection.as_array()[idx];

            token.subTag->processTokens(newJsonContext, depth + 1);
            if (!token.subTag->writeStatus.succeed)
            {
                writeStatus += -1;
                return false;
            }
        }
    }
    else if (collection.is_object())
    {
        // Iterate over object members (key-value pairs)
        for (const auto &kv : collection.as_object())
        {
            newJsonContext = currentJsonContext; // Reset context for each iteration
            boost::json::value iteratorObj = boost::json::object{};
            iteratorObj.as_object()["key"] = kv.key();
            iteratorObj.as_object()["value"] = kv.value();
            if (!newJsonContext.is_object())
            {
                newJsonContext = boost::json::object{};
            }
            newJsonContext.as_object()[varName] = iteratorObj;

            token.subTag->processTokens(newJsonContext, depth + 1);
            if (!token.subTag->writeStatus.succeed)
            {
                writeStatus += -1;
                return false;
            }
        }
    }

    return true;
}

bool MantidsLang::printJSON(const std::string &action, const boost::json::value &value)
{
    if (action == "print_json")
    {
        // Output raw JSON representation
        if (!output->writeString(Mantids30::DataFormat::JSON::toString(value)))
        {
            writeStatus += -1;
            return false;
        }
    }
    else if (action == "print_htmlescaped" && !value.is_null())
    {
        // If leaf node (string/int/float/bool) -> HTML escape the value
        // Otherwise -> HTML escape the entire JSON representation
        if (value.is_string())
        {
            if (!output->writeString(Mantids30::Core::Helpers::Encoders::htmlEscape(Mantids30::DataFormat::JSON::ASSTRING_D(value, ""))))
            {
                writeStatus += -1;
                return false;
            }
        }
        else if (value.is_int64() || value.is_int64() || value.is_uint64() || value.is_uint64())
        {
            if (!output->writeString(Mantids30::DataFormat::JSON::ASSTRING_D(value, "")))
            {
                writeStatus += -1;
                return false;
            }
        }
        else if (value.is_double())
        {
            if (!output->writeString(std::to_string(Mantids30::DataFormat::JSON::ASDOUBLE_D(value, 0.0))))
            {
                writeStatus += -1;
                return false;
            }
        }
        else if (value.is_bool())
        {
            if (!output->writeString(Mantids30::DataFormat::JSON::ASBOOL_D(value, false) ? "true" : "false"))
            {
                writeStatus += -1;
                return false;
            }
        }
        else
        {
            // Complex type (array/object) -> toJSON then HTML escape
            if (!output->writeString(Mantids30::Core::Helpers::Encoders::htmlEscape(Mantids30::DataFormat::JSON::toString(value))))
            {
                writeStatus += -1;
                return false;
            }
        }
    }
    else if (action == "print_raw" && !value.is_null())
    {
        // Output raw string representation of the value
        if (!output->writeString(Mantids30::DataFormat::JSON::ASSTRING_D(value, "")))
        {
            writeStatus += -1;
            return false;
        }
    }
    return true;
}

void MantidsLang::processTokens(const boost::json::value &currentJsonContext, size_t depth)
{
    //const std::string indent(depth * 4, ' ');

    for (auto &token : tokens)
    {
        if (!writeStatus.succeed)
        {
            return;
        }

        if (token.type == Token::Type::SUBTAG && token.subTag)
        {
            // SUBTAG - recursively process (testing mode):
            //output->strPrintf("%s[%p-SUBTAG: %s]\n", indent.c_str(), static_cast<void *>(this), token.tagName.c_str());
            if (token.subTag->selfClosing)
            {
                // Parse tagName: "action:[path]"
                size_t bracketPos = token.tagName.find('[');
                if (bracketPos == std::string::npos)
                {
                    // Next Token
                    continue;
                }

                // Eg. {{#print_json[$session.user]!}}
                // Then: action = print_json
                // and parameter: session.user
                std::string action = token.tagName.substr(0, bracketPos);
                size_t endBracket = findClosingBracket(token.tagName, bracketPos);
                if (endBracket != token.tagName.size() - 1)
                {
                    // Next Token
                    continue;
                }

                std::string parameter = token.tagName.substr(bracketPos + 1, endBracket - bracketPos - 1);
                boost::trim(parameter);

                if (action == "print_json" || action == "print_htmlescaped" || action == "print_raw")
                {
                    auto value = evaluateParameter(parameter, currentJsonContext);
                    if (!value)
                    {
                        continue;
                    }
                    if (!printJSON(action, *value))
                    {
                        return;
                    }
                }
                else if (action == "include_raw" || action == "render")
                {
                    std::shared_ptr<Mantids30::Core::Memory::Streams::StreamableFile> file = std::make_shared<Mantids30::Core::Memory::Streams::StreamableFile>();

                    std::string path =  defaultPath + parameter;

                    if (file->open(path.c_str(), O_RDONLY, 0)==-1)
                    {
                        // TODO: report..
                        continue;
                    }

                    if (action == "include_raw")
                    {
                        if (!file->streamTo(output))
                        {
                            writeStatus += -1;
                            return;
                        }
                    }
                    else if (action == "render")
                    {
                        MantidsLang parser(file, jsonContext, nullptr, apiCallback);
                        parser.setDefaultPath(defaultPath);
                        // Rendered files retain the caller's native functions and borrowed context.
                        const MantidsLang *owner = this;
                        while (owner->parent != nullptr)
                        {
                            owner = owner->parent;
                        }
                        parser.internalFunctions = owner->internalFunctions;
                        parser.internalFunctionContext = owner->internalFunctionContext;
                        if (!parser.streamTo(output))
                        {
                            writeStatus += -1;
                            return;
                        }
                    }
                }
            }
            else
            {
                // Obtain action (first word before space or tab)
                size_t spacePos = token.tagName.find_first_of(" \t");
                std::string actionStr = (spacePos != std::string::npos) ? token.tagName.substr(0, spacePos) : token.tagName;
                if (actionStr == "foreach")
                {
                    /*
                     *  Usage syntax:
                       {{#foreach [session.scopes as scope]}}
                           {{#print_raw[scope]!}}
                       {{/foreach}}
                    */
                    if (!iterateJSON(token.tagName, currentJsonContext, token, depth))
                    {
                        return;
                    }
                }

                /*
                     *  Usage syntax:
                       {{#if [session.user != "admin"]}}
                           {{#print_raw[session.user]!}}
                       {{/if}}
                    */

                if (actionStr == "if")
                {
                    //Scripts_JSONExprEval
                    if (!checkConditionalOnJSON(token.tagName, currentJsonContext, token, depth))
                    {
                        return;
                    }
                }
            }
        }
        else
        {
            // DATA - write buffer to output
            if (!token.buffer.empty())
            {
                if (!output->writeFullStream(token.buffer.data(), token.buffer.size()))
                {
                    writeStatus += -1;
                    return;
                }
            }
        }
    }
}
