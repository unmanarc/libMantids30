#include "regex_template.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <locale>
#include <stdexcept>
#include <system_error>
#include <utility>

using namespace Mantids30::DataFormat::JSON;

RegexTemplate::RegexTemplate(std::string_view document)
{
    const std::string normalized = normalize(document);
    m_base = boost::json::parse({normalized.data(), normalized.size()});
    compile(m_base, m_plan);
}

boost::json::value RegexTemplate::render(const IndexedVariables &variables, boost::json::storage_ptr storage) const
{
    return renderVariables(variables, storage);
}

boost::json::value RegexTemplate::render(const NamedVariables &variables, boost::json::storage_ptr storage) const
{
    return renderVariables(variables, storage);
}

template<class Key>
boost::json::value RegexTemplate::renderVariables(
    const std::map<Key, std::shared_ptr<Core::Memory::Abstract::Var>> &variables,
    boost::json::storage_ptr storage) const
{
    boost::json::value result(m_base, storage);
    apply(m_plan, result, [&](const Node &node, boost::json::value &value)
    {
        auto variable = variables.end();
        if constexpr (std::is_same_v<Key, int>)
        {
            // Numeric maps cannot supply values for named selectors.
            if (node.groupName.empty())
            {
                variable = variables.find(node.groupIndex);
            }
        }
        else
        {
            variable = variables.find(node.groupName.empty() ? std::to_string(node.groupIndex) : node.groupName);
        }
        if (variable != variables.end() && variable->second)
        {
            replace(value, node.type, *variable->second);
        }
    });
    return result;
}

void RegexTemplate::replace(boost::json::value &value, Type type, Core::Memory::Abstract::Var &variable)
{
    const auto scalar = variable.toJSON();
    if (scalar.is_string())
    {
        const auto &text = scalar.as_string();
        replace(value, type, std::string_view(text.data(), text.size()));
    }
    else if (scalar.is_number() || scalar.is_bool())
    {
        // Use JSON numeric spelling rather than toString(), which can round
        // doubles. Strings above must remain unquoted and preserve all bytes.
        const auto text = boost::json::serialize(scalar);
        replace(value, type, std::string_view(text));
    }
}

bool RegexTemplate::parsePlaceholder(std::string_view text, Node &node)
{
    const auto marker = text.find(")<$");
    if (text.empty() || text.front() != '(' || marker == std::string_view::npos)
    {
        return false;
    }
    if (text.back() != '>' || marker + 3 >= text.size() - 1)
    {
        throw std::invalid_argument("Invalid regex JSON placeholder");
    }

    const auto type = text.substr(1, marker - 1);
    if (type == "string")
    {
        node.type = Type::String;
    }
    else if (type == "integer")
    {
        node.type = Type::Integer;
    }
    else if (type == "unsigned")
    {
        node.type = Type::Unsigned;
    }
    else if (type == "number")
    {
        node.type = Type::Number;
    }
    else if (type == "boolean")
    {
        node.type = Type::Boolean;
    }
    else if (type == "null")
    {
        node.type = Type::Null;
    }
    else
    {
        throw std::invalid_argument("Unknown regex JSON placeholder type: " + std::string(type));
    }

    const auto group = text.substr(marker + 3, text.size() - marker - 4);
    // Classic-locale classification keeps group syntax ASCII regardless of
    // the process locale. from_chars also rejects overflowing group indices.
    const auto &locale = std::locale::classic();
    if (std::isdigit(group.front(), locale))
    {
        const auto parsed = std::from_chars(group.data(), group.data() + group.size(), node.groupIndex);
        if (parsed.ec != std::errc{} || parsed.ptr != group.data() + group.size())
        {
            throw std::invalid_argument("Invalid regex JSON capture index");
        }
    }
    else
    {
        if (!(std::isalpha(group.front(), locale) || group.front() == '_') ||
            !std::all_of(group.begin(), group.end(), [&](char character)
            {
                return std::isalnum(character, locale) || character == '_';
            }))
        {
            throw std::invalid_argument("Invalid regex JSON capture name");
        }
        node.groupName.assign(group.data(), group.size());
    }
    node.placeholder = true;
    return true;
}

std::string RegexTemplate::normalize(std::string_view document)
{
    std::string normalized;
    normalized.reserve(document.size());
    bool quoted = false;
    bool escaped = false;
    for (size_t index = 0; index < document.size(); ++index)
    {
        const char character = document[index];
        if (quoted)
        {
            normalized.push_back(character);
            if (escaped)
            {
                escaped = false;
            }
            else if (character == '\\')
            {
                escaped = true;
            }
            else if (character == '"')
            {
                quoted = false;
            }
        }
        else if (character == '"')
        {
            normalized.push_back(character);
            quoted = true;
        }
        else if (character == '(')
        {
            const auto end = document.find('>', index);
            if (end == std::string_view::npos)
            {
                throw std::invalid_argument("Unterminated regex JSON placeholder");
            }
            const auto token = document.substr(index, end - index + 1);
            Node validated;
            if (!parsePlaceholder(token, validated))
            {
                throw std::invalid_argument("Invalid unquoted regex JSON placeholder");
            }
            // Serialize only at compile time, so unexpected quote/backslash
            // characters cannot introduce additional JSON structure.
            normalized += boost::json::serialize(boost::json::string(token.data(), token.size()));
            index = end;
        }
        else
        {
            normalized.push_back(character);
        }
    }
    return normalized;
}

bool RegexTemplate::compile(boost::json::value &value, Node &node)
{
    if (value.is_string())
    {
        const auto &text = value.as_string();
        if (!parsePlaceholder({text.data(), text.size()}, node))
        {
            return false;
        }
        switch (node.type)
        {
            case Type::String: value = ""; break;
            case Type::Integer: value = int64_t(0); break;
            case Type::Unsigned: value = uint64_t(0); break;
            case Type::Number: value = 0.0; break;
            case Type::Boolean: value = false; break;
            case Type::Null: value = nullptr; break;
        }
        ++m_placeholderCount;
        return true;
    }
    node.object = value.is_object();
    if (!node.object && !value.is_array())
    {
        return false;
    }

    const size_t size = node.object ? value.as_object().size() : value.as_array().size();
    for (size_t index = 0; index < size; ++index)
    {
        auto &slot = node.object ? (value.as_object().begin() + index)->value() : value.as_array()[index];
        Node child;
        child.index = index;
        if (compile(slot, child))
        {
            node.children.push_back(std::move(child));
        }
    }
    return !node.children.empty();
}

void RegexTemplate::replace(boost::json::value &value, Type type, std::string_view capture)
{
    if (type == Type::String)
    {
        value.as_string().assign(capture.data() ? capture.data() : "", capture.size());
        return;
    }
    if (type == Type::Boolean)
    {
        if (capture == "true" || capture == "1")
        {
            value = true;
        }
        return;
    }
    if (type == Type::Null || capture.empty())
    {
        return;
    }

    // Parse directly from the captured range: no substring allocations, locale
    // changes or exception-based conversion in the rendering path.
    const char *const end = capture.data() + capture.size();
    switch (type)
    {
        case Type::Integer:
        {
            int64_t number = 0;
            const auto parsed = std::from_chars(capture.data(), end, number);
            if (parsed.ec == std::errc{} && parsed.ptr == end)
            {
                value = number;
            }
            break;
        }
        case Type::Unsigned:
        {
            uint64_t number = 0;
            const auto parsed = std::from_chars(capture.data(), end, number);
            if (parsed.ec == std::errc{} && parsed.ptr == end)
            {
                value = number;
            }
            break;
        }
        case Type::Number:
        {
            double number = 0;
            const auto parsed = std::from_chars(capture.data(), end, number, std::chars_format::general);
            if (parsed.ec == std::errc{} && parsed.ptr == end && std::isfinite(number))
            {
                value = number;
            }
            break;
        }
        default:
        {
            break;
        }
    }
}
