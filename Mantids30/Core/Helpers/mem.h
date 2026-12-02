#pragma once

#include <cstring>
#include <limits>
#include <string>

namespace Mantids30::Core::Helpers {

#define MAX_SIZE_T std::numeric_limits<std::size_t>::max()

#define CHECK_UINT_OVERFLOW_SUM(a, b) (a + b < a || a + b < b)
#define CHECK_UINT_OVERFLOW_REM(a, b) (b > a)

#define KB_MULT (1024)
#define MB_MULT (KB_MULT * 1024)
#define GB_MULT (MB_MULT * 1024)
#define TB_MULT (GB_MULT * 1024ULL)


#ifdef HAVE_EXPLICIT_BZERO
#define SecBACopy(dst, src) \
    explicit_bzero(&dst, sizeof(dst)); \
    strncpy(dst, src, sizeof(dst) - 1)
#elif _WIN32
#define SecBACopy(dst, src) \
    ::Mantids30::Core::Helpers::Mem::secureZeroMemory(&dst, sizeof(dst)); \
    strncpy(dst, src, sizeof(dst) - 1)
#else
#define SecBACopy(dst, src) \
    memset(&dst, 0, sizeof(dst)); \
    strncpy(dst, src, sizeof(dst) - 1)
#endif

class Mem
{
public:
#ifdef _WIN32
    static void secureZeroMemory(void *data, size_t length);
#endif

    struct BinaryDataContainer
    {
        /**
         * Constructs a new BinaryDataContainer from existing data.
         *
         * @param data A pointer to the binary data.
         * @param len The length of the binary data in bytes.
         */
        BinaryDataContainer(const char *data, const size_t &len);

        /**
         * Constructs a new empty BinaryDataContainer with a specified capacity.
         *
         * @param len The capacity of the container in bytes.
         */
        BinaryDataContainer(const size_t &len);

        /**
         * @brief Copy the bytes and append position into independently owned storage.
         * @note Allocation failure leaves an empty container.
         */
        BinaryDataContainer(const BinaryDataContainer &other);

        /**
         * @brief Replace the contents with an independent copy, preserving self-assignment.
         * @return This container.
         * @note Allocation failure leaves this container unchanged.
         */
        BinaryDataContainer &operator=(const BinaryDataContainer &other);

        /**
         * Destroys the BinaryDataContainer and frees the memory used by its data.
         */
        ~BinaryDataContainer();

        /**
         * Converts the binary data to a string.
         *
         * @return The binary data as a string.
         */
        [[nodiscard]] std::string toString() const
        {
            // Empty containers have no allocated data pointer.
            return length ? std::string(static_cast<char *>(data), length) : std::string();
        }

        /**
         * Appends a byte to the binary data.
         *
         * @param c The byte to append.
         */
        void operator+=(const unsigned char &c);

        /**
         * A pointer to the binary data.
         */
        void *data;

        /**
         * The length of the binary data in bytes.
         */
        size_t length;

        /**
         * The current position in the binary data.
         */
        size_t cur;
    };

    static bool icharcmp(unsigned char c1, unsigned char c2);
    static int memcmp64(const void *s1, const void *s2, size_t numBytes);
    static int memicmp2(const void *s1, const void *s2, const size_t &numBytes, const bool &caseSensitive);
    static void *memcpy64(void *dest, const void *src, size_t numBytes);
    static void *memmove64(void *dest, const void *src, size_t numBytes);
};

} // namespace Mantids30::Core::Helpers
