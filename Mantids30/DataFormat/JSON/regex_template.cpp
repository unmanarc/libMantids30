#include "regex_template.h"

#include <Mantids30/Core/Memory/a_double.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <locale>
#include <system_error>
#include <utility>

using namespace Mantids30::DataFormat::JSON;

RegexTemplate::RegexTemplate(std::string_view document)
{
    const std::string normalized = normalize(document);
    if (!m_error.empty())
    {
        return;
    }
    boost::system::error_code ec;
    m_base = boost::json::parse({normalized.data(), normalized.size()}, ec);
    if (ec)
    {
        m_error = "Invalid regex JSON template: " + ec.message();
    }
    else
    {
        compile(m_base, m_plan);
    }
    if (!m_error.empty())
    {
        // Discard partially compiled branches so invalid templates render safely.
        m_base = nullptr;
        m_plan = Node{};
        m_placeholderCount = 0;
    }
}

boost::json::value RegexTemplate::render(const IndexedVariables &variables, boost::json::storage_ptr storage, Errors *errors) const
{
    return renderVariables(variables, storage, errors);
}

boost::json::value RegexTemplate::render(const NamedVariables &variables, boost::json::storage_ptr storage, Errors *errors) const
{
    return renderVariables(variables, storage, errors);
}

template<class Key>
boost::json::value RegexTemplate::renderVariables(const std::map<Key, std::shared_ptr<Core::Memory::Abstract::Var>> &variables, boost::json::storage_ptr storage, Errors *errors) const
{
    prepareErrors(errors);
    boost::json::value result(m_base, std::move(storage));
    apply(m_plan,
          result,
          [&](const Node &node, boost::json::value &value)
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
                  if (!replace(value, node.type, *variable->second))
                  {
                      reportError(errors, node);
                  }
              }
          });
    return result;
}

bool RegexTemplate::replace(boost::json::value &value, Type type, Core::Memory::Abstract::Var &variable)
{
    const auto scalar = variable.toJSON();
    if (scalar.is_string())
    {
        const auto &text = scalar.as_string();
        return replace(value, type, std::string_view(text.data(), text.size()));
    }
    else if (scalar.is_number() || scalar.is_bool())
    {
        // Use JSON numeric spelling rather than toString(), which can round
        // doubles. Strings above must remain unquoted and preserve all bytes.
        const auto text = boost::json::serialize(scalar);
        return replace(value, type, std::string_view(text));
    }
    return true;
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
        m_error = "Invalid regex JSON placeholder";
        return false;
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
    else if (type == "json")
    {
        node.type = Type::Json;
    }
    else if (type == "null")
    {
        node.type = Type::Null;
    }
    else
    {
        m_error = "Unknown regex JSON placeholder type: " + std::string(type);
        return false;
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
            m_error = "Invalid regex JSON capture index";
            return false;
        }
    }
    else
    {
        if (!(std::isalpha(group.front(), locale) || group.front() == '_')
            || !std::all_of(group.begin(), group.end(), [&](char character) { return std::isalnum(character, locale) || character == '_'; }))
        {
            m_error = "Invalid regex JSON capture name";
            return false;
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
                m_error = "Unterminated regex JSON placeholder";
                return {};
            }
            const auto token = document.substr(index, end - index + 1);
            Node validated;
            if (!parsePlaceholder(token, validated))
            {
                if (m_error.empty())
                {
                    m_error = "Invalid unquoted regex JSON placeholder";
                }
                return {};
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
        case Type::String:
            value = "";
            break;
        case Type::Integer:
            value = int64_t(0);
            break;
        case Type::Unsigned:
            value = uint64_t(0);
            break;
        case Type::Number:
            value = 0.0;
            break;
        case Type::Boolean:
            value = false;
            break;
        case Type::Json:
        case Type::Null:
            value = nullptr;
            break;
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

bool RegexTemplate::replace(boost::json::value &value, Type type, std::string_view capture)
{
    if (type == Type::String)
    {
        value.as_string().assign(capture.data() ? capture.data() : "", capture.size());
        return true;
    }
    if (type == Type::Json)
    {
        // Use the non-throwing syntax-error overload and the destination resource.
        boost::system::error_code ec;
        auto parsed = boost::json::parse({capture.data() ? capture.data() : "", capture.size()}, ec, value.storage());
        if (ec)
        {
            return false;
        }
        value = std::move(parsed);
        return true;
    }
    if (type == Type::Boolean)
    {
        if (capture == "true" || capture == "1" || capture == "false" || capture == "0")
        {
            value = capture == "true" || capture == "1";
            return true;
        }
        return false;
    }
    if (type == Type::Null)
    {
        return true;
    }
    if (capture.empty())
    {
        return false;
    }

    // Integer conversions parse the captured range directly; floating-point
    // conversion below uses the shared parser for older standard libraries.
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
            return true;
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
            return true;
        }
        break;
    }
    case Type::Number:
    {
        // Reuse the locale-independent parser that supports GCC 8 on RHEL 8.
        Core::Memory::Abstract::DOUBLE number;
        if (number.fromString(capture) && std::isfinite(number.getValue()))
        {
            value = number.getValue();
            return true;
        }
        break;
    }
    default:
    {
        break;
    }
    }
    return false;
}

void RegexTemplate::prepareErrors(Errors *errors) const
{
    if (errors)
    {
        errors->clear();
        if (!m_error.empty())
        {
            errors->push_back(m_error);
        }
    }
}

void RegexTemplate::reportError(Errors *errors, const Node &node)
{
    if (errors)
    {
        errors->push_back("Invalid capture conversion for $" + (node.groupName.empty() ? std::to_string(node.groupIndex) : node.groupName));
    }
}
