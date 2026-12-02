#include "strconv.h"

#include <cmath>
#include <cstdlib>
#include <limits>
#include <boost/algorithm/string/case_conv.hpp>
#include <boost/algorithm/string/trim.hpp>
using namespace Mantids30;

std::optional<size_t> Mantids30::Core::Helpers::StringConversions::getSizeFromString(const std::string &szString)
{
    // Convert to lowercase for case-insensitive comparison
    std::string sizeStr = boost::to_lower_copy(szString);

    // Remove whitespace
    boost::trim(sizeStr);

    if (sizeStr.empty())
    {
        return std::nullopt;
    }

    // Extract the numeric part
    size_t pos = 0;
    while (pos < sizeStr.length() && (std::isdigit(static_cast<unsigned char>(sizeStr[pos])) || sizeStr[pos] == '.'))
    {
        pos++;
    }

    std::string numberPart = sizeStr.substr(0, pos);
    std::string unitPart = sizeStr.substr(pos);

    // Remove any whitespace from unit part
    boost::trim(unitPart);

    // Convert to double
    char *endPtr;
    long double fileSize = strtold(numberPart.c_str(), &endPtr);

    if (endPtr == numberPart.c_str() || endPtr != numberPart.c_str() + numberPart.size())
    {
        return std::nullopt;
    }

    // Apply unit multiplier
    long double multiplier = 1;
    if (unitPart == "b" || unitPart.empty())
    {
        multiplier = 1;
    }
    else if (unitPart == "kb" || unitPart == "k")
    {
        multiplier = 1024;
    }
    else if (unitPart == "mb" || unitPart == "m")
    {
        multiplier = 1024 * 1024;
    }
    else if (unitPart == "gb" || unitPart == "g")
    {
        multiplier = 1024 * 1024 * 1024;
    }
    else if (unitPart == "tb" || unitPart == "t")
    {
        multiplier = static_cast<long double>(1024) * static_cast<long double>(1024) * static_cast<long double>(1024) * static_cast<long double>(1024);
    }
    else
    {
        return std::nullopt;
    }

    // Check for negative number
    if (fileSize < 0)
    {
        return std::nullopt;
    }

    // Preserve fractional units until conversion, using an exclusive size_t bound.
    // Unlike a rounded size_t maximum, this power of two is exact on all targets.
    const long double bytes = fileSize * multiplier;
    if (!std::isfinite(bytes) || bytes >= std::ldexp(1.0L, std::numeric_limits<size_t>::digits))
    {
        return std::nullopt;
    }
    return static_cast<size_t>(bytes);
}
