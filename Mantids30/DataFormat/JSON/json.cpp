#include "json.h"

#include <boost/json.hpp>

using namespace Mantids30::DataFormat::JSON;

namespace Mantids30::DataFormat::JSON::Detail::StyledSerialization
{
/**
 * @brief Append the legacy indented JSON representation recursively to a string.
 * @param output Destination string to append formatted JSON to.
 * @param value Value to serialize.
 * @param depth Current object/array nesting level used for indentation.
 */
static void appendStyled(std::string &output, const boost::json::value &value, unsigned depth)
{
    const auto indent = [&](unsigned level) { output.append(static_cast<std::string::size_type>(level) * 3, ' '); };
    const auto *object = value.if_object();
    if (object && !object->empty())
    {
        output += "{\n";
        bool first = true;
        for (const auto &member : *object)
        {
            if (!first)
            {
                output += ",\n";
            }
            first = false;
            indent(depth + 1);
            output += boost::json::serialize(boost::json::value(member.key()));
            output += " : ";
            appendStyled(output, member.value(), depth + 1);
        }
        output += '\n';
        indent(depth);
        output += '}';
    }
    else if (value.is_array() && !value.as_array().empty())
    {
        output += "[\n";
        bool first = true;
        for (const auto &element : value.as_array())
        {
            if (!first)
            {
                output += ",\n";
            }
            first = false;
            indent(depth + 1);
            appendStyled(output, element, depth + 1);
        }
        output += '\n';
        indent(depth);
        output += ']';
    }
    else
    {
        output += Mantids30::DataFormat::JSON::toString(value);
    }
}

} // namespace Mantids30::DataFormat::JSON::Detail::StyledSerialization

using namespace Mantids30::DataFormat::JSON::Detail::StyledSerialization;

std::string Mantids30::DataFormat::JSON::toStyledString(const boost::json::value &value)
{
    std::string output;
    appendStyled(output, value, 0);
    output += '\n';
    return output;
}

std::string Mantids30::DataFormat::JSON::toString(const boost::json::value &value)
{
    return boost::json::serialize(value);
}

bool Mantids30::DataFormat::JSON::parse(std::string_view document, boost::json::value &root, std::string *parseErrors)
{
    try
    {
        // Accept the first JSON value even when the input contains trailing data.
        boost::json::parser parser;
        parser.write_some({document.data(), document.size()});
        root = parser.release();

        if (parseErrors)
        {
            parseErrors->clear();
        }

        return true;
    }
    catch (const std::exception &e)
    {
        if (parseErrors)
        {
            *parseErrors = e.what();
        }

        return false;
    }
}

bool Mantids30::DataFormat::JSON::Reader::parse(std::string_view document, boost::json::value &root)
{
    // Call the free function (namespace scope) explicitly. An unqualified
    // parse() here resolves to this member, which would recurse infinitely.
    std::string err;
    if (Mantids30::DataFormat::JSON::parse(document, root, &err))
    {
        m_errors.clear();
        return true;
    }
    m_errors = err.empty() ? std::string("JSON parse error") : err;
    return false;
}

std::string Mantids30::DataFormat::JSON::Reader::getFormattedErrorMessages()
{
    return m_errors;
}

std::list<std::string> Mantids30::DataFormat::JSON::toStringList(const boost::json::value &value, std::string_view sub)
{
    std::list<std::string> r;

    const boost::json::value &arr = sub.empty() ? value : MEMBER_OR_NULL(value, sub);

    if (arr.is_array())
    {
        for (const boost::json::value &el : arr.as_array())
        {
            if (el.is_string())
            {
                r.emplace_back(el.as_string().data(), el.as_string().size());
            }
        }
    }
    return r;
}

std::set<std::string> Mantids30::DataFormat::JSON::toStringSet(const boost::json::value &value, std::string_view sub)
{
    std::set<std::string> r;

    const boost::json::value &arr = sub.empty() ? value : MEMBER_OR_NULL(value, sub);

    if (arr.is_array())
    {
        for (const boost::json::value &el : arr.as_array())
        {
            if (el.is_string())
            {
                r.insert(std::string(el.as_string().data(), el.as_string().size()));
            }
        }
    }

    return r;
}

std::set<uint32_t> Mantids30::DataFormat::JSON::toUInt32Set(const boost::json::value &value, std::string_view sub)
{
    std::set<uint32_t> r;

    const boost::json::value &arr = sub.empty() ? value : MEMBER_OR_NULL(value, sub);

    if (arr.is_array())
    {
        for (const boost::json::value &el : arr.as_array())
        {
            const auto value = ASINTEGER_OR_DEFAULT<uint64_t>(el, std::numeric_limits<uint64_t>::max());
            if (value <= std::numeric_limits<uint32_t>::max())
            {
                r.insert(static_cast<uint32_t>(value));
            }
        }
    }

    return r;
}

boost::json::value Mantids30::DataFormat::JSON::fromSet(const std::set<std::string> &t)
{
    boost::json::array x;
    for (const std::string &i : t)
    {
        x.emplace_back(i);
    }
    return x;
}

boost::json::value Mantids30::DataFormat::JSON::fromSet(const std::set<uint32_t> &t)
{
    boost::json::array x;
    for (const uint32_t &i : t)
    {
        x.emplace_back(i);
    }
    return x;
}

boost::json::value Mantids30::DataFormat::JSON::fromList(const std::list<std::string> &t)
{
    boost::json::array x;
    for (const std::string &i : t)
    {
        x.emplace_back(i);
    }
    return x;
}

std::map<std::string, std::string> Mantids30::DataFormat::JSON::toMap(const boost::json::value &jValue)
{
    std::map<std::string, std::string> r;
    if (jValue.is_object())
    {
        for (const auto &kv : jValue.as_object())
        {
            if (kv.value().is_string())
            {
                r[std::string(kv.key().data(), kv.key().size())] = std::string(kv.value().as_string().data(), kv.value().as_string().size());
            }
        }
    }
    return r;
}

boost::json::value Mantids30::DataFormat::JSON::parse(const char *json)
{
    boost::json::value r;
    if (json != nullptr)
    {
        try
        {
            r = boost::json::parse(json);
        }
        catch (const std::exception &)
        {
            r = boost::json::value{};
        }
    }
    return r;
}
