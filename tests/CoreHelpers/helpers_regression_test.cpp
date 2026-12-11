/** @file @brief Regression coverage for helper conversions, arithmetic and binary data. */
#include <Mantids30/Core/Helpers/crypto.h>
#include <Mantids30/Core/Helpers/encoders.h>
#include <Mantids30/Core/Helpers/file.h>
#include <Mantids30/Core/Helpers/os.h>
#include <Mantids30/Core/Helpers/random.h>
#include <Mantids30/Core/Helpers/safeint.h>
#include <Mantids30/Core/Helpers/stdlist.h>
#include <Mantids30/Core/Helpers/strconv.h>
#include <Mantids30/Core/Helpers/totp.h>

#include <array>
#include <algorithm>
#include <chrono>
#include <climits>
#include <locale>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <iostream>
#include <limits>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <stdexcept>

#ifndef _WIN32
#include <sys/utsname.h>
#endif

/** @brief Exercise helper headers from another translation unit. */
bool verifyHelperHeaders();

using namespace Mantids30::Core::Helpers;

namespace CoreHelpersTests::Regressions
{

/** @brief Fail in all build configurations with the failing contract. */
static void require(bool condition, const char *message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

/** @brief Require the documented exception type for invalid arithmetic or input. */
template<typename Exception, typename Function>
static void requireThrows(Function function, const char *message)
{
    try
    {
        function();
    }
    catch (const Exception &)
    {
        return;
    }
    throw std::runtime_error(message);
}

/** @brief Check complete bytes in standard padded and unpadded Base32 vectors. */
static void testBase32()
{
    const std::array<std::pair<const char *, const char *>, 7> vectors{{
        {"", ""}, {"MY======", "f"}, {"MZXQ====", "fo"}, {"MZXW6===", "foo"},
        {"MZXW6YQ=", "foob"}, {"MZXW6YTB", "fooba"}, {"MZXW6YTBOI======", "foobar"}}};
    for (const auto &vector : vectors)
    {
        require(Encoders::decodeFromBase32(vector.first) == vector.second, "Base32 padded vector mismatch");
        const std::string encoded(vector.first);
        require(Encoders::decodeFromBase32(encoded.substr(0, encoded.find('='))) == vector.second, "Base32 unpadded vector mismatch");
    }
    require(Encoders::decodeFromBase32("M!").empty(), "Invalid Base32 character accepted");
}

/** @brief Verify all byte values survive URL and Base64 conversions. */
static void testEncoders()
{
    std::string bytes;
    for (unsigned int i = 0; i < 256; ++i)
    {
        bytes += static_cast<char>(i);
    }
    require(Encoders::toURL(std::string("\x80\xFF", 2)) == "%80%FF", "URL high nibble corrupted");
    for (const auto type : {Encoders::Type::STRICT_ENCODING, Encoders::Type::QUOTEPRINT_ENCODING})
    {
        require(Encoders::fromURL(Encoders::toURL(bytes, type)) == bytes, "URL byte round trip failed");
    }
    require(Encoders::fromURL("%4G%1%") == "%4G%1%", "Malformed URL escapes changed");
    for (const bool url : {false, true})
    {
        for (const std::string &value : {std::string(), std::string("f"), std::string("fo"), bytes})
        {
            const auto encoded = Encoders::encodeToBase64(value, url);
            require(Encoders::decodeFromBase64(encoded, url) == value, "Base64 string round trip failed");
            const auto decoded = Encoders::decodeFromBase64ToBin(encoded, url);
            require(decoded && decoded->length == value.size() && decoded->toString() == value, "Base64 binary round trip failed");
        }
    }
    const auto invalid = Encoders::decodeFromBase64ToBin("A", true);
    require(invalid && invalid->length == 0, "Invalid Base64URL returned allocated bytes as output");
    const auto malformed = Encoders::decodeFromBase64ToBin("!!!!");
    require(malformed && malformed->length == 0, "Malformed Base64 returned allocated bytes as output");
    require(Encoders::decodeFromBase64Obf(Encoders::encodeToBase64Obf(bytes)) == bytes, "Obfuscated Base64 round trip failed");
}

/** @brief Preserve fractional sizes and reject missing numbers and out-of-range results. */
static void testSizes()
{
    require(StringConversions::getSizeFromString(" 1.5 KB ") == 1536, "Fractional KB truncated before multiplication");
    require(StringConversions::getSizeFromString(".5M") == 524288, "Fractional MB truncated before multiplication");
    require(StringConversions::getSizeFromString("0") == size_t(0), "Zero bytes must be a valid result");
    require(StringConversions::getSizeFromString("0.5b") == 0, "Fractional bytes must truncate at the end");
    require(StringConversions::getSizeFromString("2GB") == size_t(2147483648ULL), "Integer size conversion changed");
    for (const std::string &value : std::initializer_list<std::string>{"", "KB", ".", "1.2.3m", "-1", "1unknown", std::string("1\0junk", 6)})
    {
        require(!StringConversions::getSizeFromString(value), "Malformed size must return nullopt");
    }
    require(!StringConversions::getSizeFromString("18446744073709551616"), "Oversized byte count must return nullopt");
    require(!StringConversions::getSizeFromString("18446744073709551615T"), "Oversized unit multiplication must return nullopt");
}

/** @brief Check unsigned overflow and division at signed and unsigned boundaries. */
static void testArithmetic()
{
    // size_t and uint32_t are aliases on Win32 but differ on many 64-bit hosts.
    static_assert(safe_cast_or<uint32_t>(size_t{42}, 0) == 42);
    static_assert(safe_cast_or<unsigned int>(std::numeric_limits<unsigned int>::max(), 0U) == std::numeric_limits<unsigned int>::max());
    static_assert(safe_cast_or<int>(std::numeric_limits<int>::min(), 0) == std::numeric_limits<int>::min());
    static_assert(safe_cast_or<uint32_t>(-1, 7) == 7);
    static_assert(safe_cast_or<uint8_t>(256U, 7) == 7);
    require(safe_add(-1.0, -2.0) == -3.0, "Valid negative floating addition rejected");
    require(safe_sub(0.0, 1.0) == -1.0, "Valid negative floating subtraction rejected");
    require(safe_mul(-2.0, 3.0) == -6.0, "Valid negative floating multiplication rejected");
    require(safe_mul(2.0, -3.0) == -6.0, "Valid negative floating multiplication rejected");
    require(safe_div(std::numeric_limits<double>::min(), -1.0) == -std::numeric_limits<double>::min(), "Valid floating division rejected");
    const auto maximum = std::numeric_limits<unsigned int>::max();
    requireThrows<std::overflow_error>([maximum]() { safe_add(maximum, 1U); }, "Unsigned addition overflow accepted");
    require(safe_add(maximum, 0U) == maximum, "Valid unsigned boundary addition rejected");
    require(safe_div(0U, maximum) == 0U, "Valid unsigned division rejected");
    requireThrows<std::overflow_error>([]() { safe_div(std::numeric_limits<int>::min(), -1); }, "Signed division overflow accepted");
    requireThrows<std::invalid_argument>([]() { safe_div(1, 0); }, "Division by zero accepted");
    requireThrows<std::underflow_error>([]() { safe_sub(0U, 1U); }, "Unsigned subtraction underflow accepted");
    requireThrows<std::overflow_error>([maximum]() { safe_mul(maximum, 2U); }, "Unsigned multiplication overflow accepted");
}

/** @brief Check AES results include exactly the plaintext and report failure consistently. */
static void testCrypto()
{
    Crypto instance;
    // Fixed format fixture produced independently with Python hashlib and AESGCM.
    const auto fixture = Crypto::AES256DecryptB64("AAECAwQFBgcICQoLDA0ODz+nRVZF1eUzTOpaSMmFVNffZfEmqVx2bodAlYJ0xZ4=", "compatibility-key");
    require(fixture && *fixture == std::string("fixture\0payload", 15), "AES stored format fixture mismatch");
    const std::string key("key\0with binary", 15);
    for (const auto &value : {std::string(), std::string("hello"), std::string("a\0b\xFF", 4), std::string(4096, 'x')})
    {
        const auto encrypted = Crypto::AES256EncryptB64(value, key);
        require(encrypted.has_value(), "AES encryption failed");
        const auto decrypted = Crypto::AES256DecryptB64(*encrypted, key);
        require(decrypted && *decrypted == value, "AES plaintext round trip failed");
        const auto binary = Crypto::AES256DecryptB64ToBin(*encrypted, key.data(), key.size());
        require(binary && binary->length == value.size() && binary->cur == value.size() && binary->toString() == value, "AES binary output length mismatch");
        require(!Crypto::AES256DecryptB64(*encrypted, "wrong key"), "AES wrong key returned a result");
        auto altered = Encoders::decodeFromBase64(*encrypted);
        altered[16] ^= 1;
        require(!Crypto::AES256DecryptB64(Encoders::encodeToBase64(altered), key), "AES invalid tag returned a result");
    }
    for (const std::string &input : {"", "!!!!", "Zg=="})
    {
        require(!Crypto::AES256DecryptB64(input, key), "Invalid AES input returned a result");
    }
    bool ok = false;
    const auto legacy = Crypto::AES256EncryptB64_v0ld(reinterpret_cast<const unsigned char *>("legacy"), 6, key.data(), key.size(), 16, &ok);
    require(ok && Crypto::AES256DecryptB64(legacy, key) == "legacy", "Legacy AES 16-byte IV round trip failed");
    require(Crypto::calcSHA256("abc") == "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD", "SHA256 vector changed");
}

/** @brief Compare relative TOTP positions with a separately calculated moving counter. */
static void testTotp()
{
    const std::string base32 = "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ";
    const std::string secret = "12345678901234567890";
    for (const unsigned int interval : {0U, 3600U})
    {
        const unsigned int step = interval == 0 ? 30 : interval;
        for (const int position : {-1, 0, 1})
        {
            const auto before = std::time(nullptr);
            const auto actual = OTP::TOTP::generateTOTP(base32, position, interval, 8);
            const auto after = std::time(nullptr);
            bool matched = false;
            for (auto now = before; now <= after; ++now)
            {
                const uint64_t counter = static_cast<uint64_t>(static_cast<int64_t>(now) / step + position);
                std::array<unsigned char, 8> input{};
                for (size_t i = 0; i < input.size(); ++i)
                {
                    input[i] = static_cast<unsigned char>(counter >> (56 - 8 * i));
                }
                unsigned char hash[20];
                require(HMAC(EVP_sha1(), secret.data(), static_cast<int>(secret.size()), input.data(), input.size(), hash, nullptr) != nullptr, "Reference HMAC failed");
                const auto offset = hash[19] & 15;
                const uint32_t code = ((uint32_t(hash[offset]) & 127) << 24) | (uint32_t(hash[offset + 1]) << 16) |
                    (uint32_t(hash[offset + 2]) << 8) | hash[offset + 3];
                auto expected = std::to_string(code % 100000000);
                expected.insert(0, 8 - expected.size(), '0');
                matched = matched || actual == expected;
            }
            require(matched, "TOTP relative position or default interval mismatch");
        }
    }
    require(!OTP::TOTP::verifyToken(base32, "000000", -1), "Negative aperture accepted");
    require(!OTP::TOTP::verifyToken(base32, "000000", std::numeric_limits<int>::min()), "Minimum aperture overflowed");
}

/** @brief Verify ordinary file contents and failures that occur during close. */
static void testFiles()
{
    const auto path = std::filesystem::temp_directory_path() / ("mantids-helpers-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    struct Cleanup
    {
        std::filesystem::path path;
        /** @brief Remove temporary data even when an expectation fails. */
        ~Cleanup()
        {
            std::error_code error;
            std::filesystem::remove(path, error);
        }
    } cleanup{path};
    const std::string content("a\0b\n", 4);
    require(File::writeStringToFile(path.string(), content), "File write failed");
    bool ok = false;
    require(File::loadFileIntoString(path.string(), &ok) == content && ok, "File read changed content");
#ifdef __linux__
    require(!File::writeStringToFile("/dev/full", "content"), "Failed file flush reported success");
#endif
}

/** @brief Check owning binary buffers can be copied, assigned and destroyed independently. */
static void testMemory()
{
    Mem::BinaryDataContainer source("abc", 3);
    source += 'x';
    Mem::BinaryDataContainer copy(source);
    require(copy.data != source.data && copy.toString() == "xbc" && copy.cur == 1, "Binary buffer copy shares ownership or loses position");
    Mem::BinaryDataContainer assigned(10);
    assigned = source;
    require(assigned.data != source.data && assigned.toString() == "xbc" && assigned.cur == 1, "Binary buffer assignment shares ownership");
    copy += 'z';
    require(copy.toString() == "xzc" && source.toString() == "xbc" && assigned.toString() == "xbc", "Binary buffer copies share bytes");
    source = source;
    require(source.toString() == "xbc" && source.cur == 1, "Binary buffer self-assignment changed content");
    Mem::BinaryDataContainer empty(0);
    Mem::BinaryDataContainer emptyCopy(empty);
    assigned = empty;
    require(empty.toString().empty() && emptyCopy.toString().empty() && assigned.toString().empty() && assigned.cur == 0, "Empty binary buffer copy failed");
}

/** @brief Validate lookup instantiation, inline linkage and public constants. */
static void testContainers()
{
    require(verifyHelperHeaders(), "Helper header lookup or conversion failed");
    require(listToString({"a", "b"}) == "a\nb\n", "List formatting changed");
}

/** @brief Check random sizes, alphabets and a deterministic namespace UUID vector. */
static void testRandom()
{
    const auto emptyText = Random::createRandomString(0);
    const auto emptyHex = Random::createRandomHexString(0);
    require(emptyText && emptyText->empty() && emptyHex && emptyHex->empty(), "Empty random string must be a valid result");
    const auto text = Random::createRandomString(64);
    require(text && text->size() == 64 && std::all_of(text->begin(), text->end(), [](char c) {
        return std::isalnum(c, std::locale::classic());
    }), "Random string alphabet or length changed");
    const auto hex = Random::createRandomHexString(64);
    require(hex && hex->size() == 128 && std::all_of(hex->begin(), hex->end(), [](char c) {
        return std::isxdigit(c, std::locale::classic());
    }), "Random hex alphabet or length changed");
    require(!Random::createRandomHexString(std::numeric_limits<size_t>::max() / 2 + 1), "Random hex length wrapped");
    require(!Random::createRandomString(static_cast<size_t>(INT_MAX) + 1), "Random byte count narrowed");
    require(Random::createUUIDv5("6ba7b810-9dad-11d1-80b4-00c04fd430c8", "www.widgets.com") == "21f7f8de-8051-5b89-8680-0195ef798b6a", "UUID v5 vector mismatch");
#ifndef OPENSSL_NO_DEPRECATED_3_0
    struct RestoreRandomMethod
    {
        const RAND_METHOD *previous = RAND_get_rand_method();
        /** @brief Restore the process RNG after injecting a failure. */
        ~RestoreRandomMethod()
        {
            RAND_set_rand_method(previous);
        }
    } restore;
    require(restore.previous != nullptr, "Missing process RNG method");
    RAND_METHOD failed = *restore.previous;
    failed.bytes = [](unsigned char *, int) { return 0; };
    require(RAND_set_rand_method(&failed) == 1, "Cannot install failing RNG fixture");
    require(!Random::createRandomString(16) && !Random::createRandomHexString(16), "RNG failure must return nullopt");
    require(Random::createRandomString(0) == std::string() && Random::createRandomHexString(0) == std::string(), "Empty results must not require RNG output");
#endif
}

/** @brief Compare reported architecture with the native host query. */
static void testOS()
{
    const auto info = OS::getLocalSystemInfo();
    require(!info.hostname.empty() && info.threadCount > 0 && info.memorySize > 0, "Missing system information");
#ifndef _WIN32
    struct utsname native{};
    require(uname(&native) == 0, "Cannot query host architecture");
    std::string machine(native.machine);
    std::transform(machine.begin(), machine.end(), machine.begin(), [](char c) {
        return std::toupper(c, std::locale::classic());
    });
    require(info.processorArchitectureName == machine, "Kernel version mistaken for host architecture");
    require(info.operatingSystemVersion.find(native.release) != std::string::npos, "Kernel release truncated");
#endif
}

} // namespace CoreHelpersTests::Regressions

/** @brief Run one independent regression group for useful CTest diagnostics. */
int main(int argc, char **argv)
{
    using namespace CoreHelpersTests::Regressions;
    try
    {
        require(argc == 2, "Expected regression group");
        const std::string group(argv[1]);
        if (group == "base32")
        {
            testBase32();
        }
        else if (group == "encoders")
        {
            testEncoders();
        }
        else if (group == "sizes")
        {
            testSizes();
        }
        else if (group == "arithmetic")
        {
            testArithmetic();
        }
        else if (group == "crypto")
        {
            testCrypto();
        }
        else if (group == "totp")
        {
            testTotp();
        }
        else if (group == "files")
        {
            testFiles();
        }
        else if (group == "memory")
        {
            testMemory();
        }
        else if (group == "containers")
        {
            testContainers();
        }
        else if (group == "random")
        {
            testRandom();
        }
        else if (group == "os")
        {
            testOS();
        }
        else
        {
            throw std::runtime_error("Unknown regression group");
        }
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
