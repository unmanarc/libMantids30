#pragma once

#include <cstdint>
#include <string>

namespace Mantids30::Protocol::HTTP {
/**
     * @enum Method
     *
     * @brief Enumeration for different RESTful method modes.
     */
enum class Method : std::uint8_t
{
    _GET = 0,
    _POST = 1,
    _PUT = 2,
    _DELETE = 3, ///< DELETE verb; avoids the Windows DELETE access-right macro.
    _PATCH = 4,
    UNKNOWN = 99
};

/** @brief Convert an endpoint method to its HTTP verb. */
static std::string MethodToString(Method mode)
{
    switch (mode)
    {
    case Method::_GET:
        return "GET";
    case Method::_POST:
        return "POST";
    case Method::_PUT:
        return "PUT";
    case Method::_DELETE:
        return "DELETE";
    case Method::_PATCH:
        return "PATCH";
    default:
        return "POST";
    }
}

/** @brief Parse a supported HTTP verb, returning UNKNOWN for other values. */
static Method stringToMethod(const std::string &str)
{
    if (str == "GET")
    {
        return Method::_GET;
    }
    else if (str == "PUT")
    {
        return Method::_PUT;
    }
    else if (str == "DELETE")
    {
        return Method::_DELETE;
    }
    else if (str == "PATCH")
    {
        return Method::_PATCH;
    }
    else if (str == "POST")
    {
        return Method::_POST;
    }
    else
    {
        return Method::UNKNOWN; // default: UNKNOWN
    }
}
} // namespace Mantids30::Protocol::HTTP
