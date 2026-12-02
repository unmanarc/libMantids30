#include "common_date.h"

#include <boost/date_time/posix_time/posix_time.hpp>
#include <cstring>
#include <iomanip>
#include <locale>
#include <sstream>
using namespace Mantids30::Protocol;

using namespace Mantids30;
using namespace boost::posix_time;

Mantids30::Protocol::HTTP::Date::Date()
{
    setCurrentTime();
}

Mantids30::Protocol::HTTP::Date::Date(const time_t &unixTime)
{
    setUnixTime(unixTime);
}

time_t Mantids30::Protocol::HTTP::Date::getUnixTime() const
{
    return m_unixTime;
}

void Mantids30::Protocol::HTTP::Date::setUnixTime(const time_t &value)
{
    m_unixTime = value;
}

std::string Mantids30::Protocol::HTTP::Date::toString() const
{
    struct tm timeinfo;

    // Win32/Linux Compatible (not using localtime_r):
    ptime t = from_time_t(m_unixTime);
    timeinfo = to_tm(t);

    // HTTP weekday and month names are English regardless of the process locale.
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << std::put_time(&timeinfo, "%a, %d %b %Y %H:%M:%S GMT");
    return output.str();
}

bool Mantids30::Protocol::HTTP::Date::fromString(const std::string &fTime)
{
    m_unixTime = 0;
    std::tm t = {};
    std::istringstream ss(fTime);
    ss.imbue(std::locale::classic());
    ss >> std::get_time(&t, "%a, %d %b %Y %H:%M:%S GMT");
    if (ss.fail())
    {
        return false;
    }
    // Convert as UTC; mktime would apply the machine's local timezone.
#ifdef _WIN32
    m_unixTime = _mkgmtime(&t);
#else
    m_unixTime = timegm(&t);
#endif
    return true;
}

void Mantids30::Protocol::HTTP::Date::setCurrentTime()
{
    m_unixTime = time(nullptr);
}

void Mantids30::Protocol::HTTP::Date::incTime(const uint32_t &seconds)
{
    m_unixTime += seconds;
}
