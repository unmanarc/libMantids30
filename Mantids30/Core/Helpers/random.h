#pragma once

#include <optional>
#include <random>
#include <string>

namespace Mantids30::Core::Helpers {

class Random
{
public:
    /**
     * @brief createRandomString Create a Secure Random String (letters and numbers)
     * @param length output lenght
     * @return random string with letters (mayus/minus) and numbers
     * @note Returns std::nullopt for an unsupported length or RNG failure; zero length
     *       returns an engaged optional containing an empty string.
     */
    [[nodiscard]] static std::optional<std::string> createRandomString(std::string::size_type length);
    /**
     * @brief createRandomHexString Create a Random String (hexadecimal characters only)
     * @param length Number of input bytes; each produces two hexadecimal characters.
     * @return random string in hex
     * @note Returns std::nullopt for an unsupported length or RNG failure; zero length
     *       returns an engaged optional containing an empty string.
     */
    [[nodiscard]] static std::optional<std::string> createRandomHexString(std::string::size_type length);

    /**
     * @brief createRandomSalt32 Create a random number of 32bit into salt
     * @param salt output variable.
     */
    static void createRandomSalt32(unsigned char *salt);

    /**
     * @brief createRandomSalt128 Create a random number of 128bit into salt
     * @param salt output variable.
     */
    static void createRandomSalt128(unsigned char *salt);
    /**
     * @brief createUUIDv4 Generate a random UUID v4 (RFC 4122) as a 36-character string
     * @return UUID string in format "xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx"
     */
    static std::string createUUIDv4();

    /**
     * @brief createUUIDv5 Generate a name-based UUID v5 (RFC 4122) as a 36-character string
     * @param namespaceUUID The namespace UUID (e.g. DNS, URL, OID, X500 namespace)
     * @param name The name to generate UUID from
     * @return UUID string in format "xxxxxxxx-xxxx-5xxx-yxxx-xxxxxxxxxxxx"
     */
    static std::string createUUIDv5(const std::string &namespaceUUID, const std::string &name);

    /**
     * @brief safe_random_shuffle Suffle a vector
     * @param first vector begin()
     * @param last vector end()
     * @param hash Hash function
     */
    template<class RandomAccessIterator>
    static void safe_random_shuffle(RandomAccessIterator first, RandomAccessIterator last, std::size_t hash)
    {
        std::minstd_rand0 gen(hash);
        typename std::iterator_traits<RandomAccessIterator>::difference_type i, n;
        n = (last - first);

        if (n <= 1)
        {
            // No need to shuffle if there are 0 or 1 elements
            return;
        }

        for (i = n - 1; i > 0; --i)
        {
            std::uniform_int_distribution<typename std::iterator_traits<RandomAccessIterator>::difference_type> dis(0, i);
            typename std::iterator_traits<RandomAccessIterator>::difference_type j = dis(gen);

            // Use std::advance to properly handle the iterators
            RandomAccessIterator it_i = first;
            std::advance(it_i, i);

            RandomAccessIterator it_j = first;
            std::advance(it_j, j);

            std::swap(*it_i, *it_j);
        }
    }
};

} // namespace Mantids30::Core::Helpers
