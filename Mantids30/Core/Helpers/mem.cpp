#include "mem.h"
#include <boost/algorithm/string/predicate.hpp>
#include <cstdlib>
#include <locale>
#include <string_view>
#include <cstring>
#include <stdexcept>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#endif

using namespace std;
using namespace Mantids30::Core::Helpers;

#ifdef _WIN32
void Mem::secureZeroMemory(void *data, size_t length)
{
    SecureZeroMemory(data, length);
}
#endif

Mem::BinaryDataContainer::BinaryDataContainer(const char *_data, const size_t &len)
{
    if (len)
    {
        this->data = malloc(len);
    }
    else
    {
        this->data = nullptr;
    }

    if (this->data)
    {
        this->length = len;
        memcpy(this->data, _data, len);
    }
    else
    {
        this->length = 0;
    }

    cur = 0;
}

Mem::BinaryDataContainer::BinaryDataContainer(const size_t &len)
{
    if (len)
    {
        data = malloc(len);
    }
    else
    {
        data = nullptr;
    }

    if (data)
    {
        this->length = len;
        memset(data, 0, len);
    }
    else
    {
        this->length = 0;
    }

    cur = 0;
}

Mem::BinaryDataContainer::BinaryDataContainer(const BinaryDataContainer &other)
    : BinaryDataContainer(static_cast<const char *>(other.data), other.length)
{
    // Match the existing constructors: allocation failure leaves an empty container.
    cur = data ? other.cur : 0;
}

Mem::BinaryDataContainer &Mem::BinaryDataContainer::operator=(const BinaryDataContainer &other)
{
    if (this != &other)
    {
        // Copy before replacing owned storage so allocation failure preserves this object.
        BinaryDataContainer copy(other);
        if (other.length && !copy.data)
        {
            return *this;
        }
        std::swap(data, copy.data);
        std::swap(length, copy.length);
        std::swap(cur, copy.cur);
    }
    return *this;
}

Mem::BinaryDataContainer::~BinaryDataContainer()
{
    if (data)
    {
        free(data);
    }
    data = nullptr;
    length = 0;
    cur = 0;
}

void Mem::BinaryDataContainer::operator+=(const unsigned char &c)
{
    if (cur >= length)
    {
        throw runtime_error("Attempt to append to a full BinaryDataContainer");
    }
    unsigned char *data_c = reinterpret_cast<unsigned char *>(data);
    data_c[cur++] = c;
}

bool Mem::icharcmp(unsigned char c1, unsigned char c2)
{
    return std::tolower(static_cast<char>(c1), std::locale::classic()) ==
           std::tolower(static_cast<char>(c2), std::locale::classic());
}

int Mem::memcmp64(const void *s1, const void *s2, size_t numBytes)
{
    return numBytes ? std::memcmp(s1, s2, numBytes) : 0;
}

int Mem::memicmp2(const void *s1, const void *s2, const size_t &numBytes, const bool &caseSensitive)
{
    if (!numBytes)
    {
        return 0;
    }
    if (caseSensitive)
    {
        return memcmp64(s1, s2, numBytes);
    }
    // Preserve ASCII folding, embedded NULs, and bytes outside ASCII regardless of the global locale.
    return boost::iequals(std::string_view(static_cast<const char *>(s1), numBytes),
                          std::string_view(static_cast<const char *>(s2), numBytes),
                          std::locale::classic()) ? 0 : -1;
}

void *Mem::memcpy64(void *dest, const void *src, size_t numBytes)
{
    return numBytes ? std::memcpy(dest, src, numBytes) : dest;
}

void *Mem::memmove64(void *dest, const void *src, size_t numBytes)
{
    return numBytes ? std::memmove(dest, src, numBytes) : dest;
}
