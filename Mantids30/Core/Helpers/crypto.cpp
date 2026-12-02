#include "crypto.h"
#include "encoders.h"
#include "random.h"
#include "defines.h"

#include <climits>
#include <cstring>
#include <openssl/aes.h>
#include <openssl/evp.h>
#include <openssl/ossl_typ.h>
#include <optional>
#include <sys/types.h>

#include "safeint.h"

using namespace Mantids30::Core::Helpers;

Crypto::Crypto() = default;

std::optional<std::string> Crypto::AES256EncryptB64(const unsigned char *input, const size_t &inputLen, const char *key, const size_t &keyLen)
{
    std::string out;
    bool ok = false;

    // OpenSSL accepts int lengths; keep allocation arithmetic within size_t as well.
    if (inputLen > static_cast<size_t>(INT_MAX) - 32 || keyLen > static_cast<size_t>(INT_MAX))
    {
        return std::nullopt;
    }

    // Create the random salt (128bit) and derived Key (256bit)...
    uint8_t salt[128 / 8], derivedKey[256 / 8];

    Mantids30::Core::Helpers::Random::createRandomSalt128(salt);

    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    int err;

    if (!ctx)
    {
        return std::nullopt;
    }

    // Derive the key...
    if (PKCS5_PBKDF2_HMAC(key, safe_cast_or<int>(keyLen, 0), salt, sizeof(salt), 100000, EVP_sha256(), sizeof(derivedKey), derivedKey) == 1)
    {
        // Initialize the encryption...
        if ((err = EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr)) == 1)
        {
            // Set the IV length before assigning the key and IV.
            if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, 16, nullptr) == 1 &&
                EVP_EncryptInit_ex(ctx, nullptr, nullptr, derivedKey, salt) == 1)
            {
                int len;
                size_t cipherOutLength = 32;
                uint8_t *cipherOutText = new uint8_t[(inputLen * 2) + 32];

                memcpy(cipherOutText, salt, 16);
                if (EVP_EncryptUpdate(ctx, cipherOutText + cipherOutLength, &len, input, inputLen) == 1 && len >= 0)
                {
                    cipherOutLength += len;
                    if (EVP_EncryptFinal_ex(ctx, cipherOutText + cipherOutLength, static_cast<int *>(&len)) == 1 && len >= 0)
                    {
                        cipherOutLength += len;
                        std::uint8_t gcmTag[16];

                        if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, 16, gcmTag))
                        {
                            memcpy(cipherOutText + 16, gcmTag, 16);
                            out = Mantids30::Core::Helpers::Encoders::encodeToBase64(cipherOutText, cipherOutLength);
                            ok = true;
                        }
                    }
                }
                delete[] cipherOutText;
            }
        }
    }
    EVP_CIPHER_CTX_free(ctx);

    if (!ok)
    {
        return std::nullopt;
    }

    return out;
}

std::optional<std::string> Crypto::AES256EncryptB64(std::string_view input, const char *key, const size_t &keyLen)
{
    return AES256EncryptB64(reinterpret_cast<const unsigned char *>(input.data()), input.size(), key, keyLen);
}

std::optional<std::string> Crypto::AES256EncryptB64(std::string_view input, const std::string &key)
{
    return AES256EncryptB64(reinterpret_cast<const unsigned char *>(input.data()), input.size(), key.c_str(), key.length());
}

std::shared_ptr<Mem::BinaryDataContainer> Crypto::AES256DecryptB64ToBin(std::string_view input, const char *key, const size_t &keyLen)
{
    bool ok = false;

    if (input.empty() || input.size() > static_cast<size_t>(INT_MAX) || keyLen > static_cast<size_t>(INT_MAX))
    {
        return nullptr;
    }
    std::shared_ptr<Mem::BinaryDataContainer> r = std::make_shared<Mem::BinaryDataContainer>(input.size());
    // Only successfully decrypted bytes contribute to the output length.
    r->length = 0;
    if (!r->data)
    {
        return nullptr;
    }

    std::shared_ptr<Mem::BinaryDataContainer> dec = Mantids30::Core::Helpers::Encoders::decodeFromBase64ToBin(input);

    if (dec->data && dec->length >= 32)
    {
        uint8_t salt[128 / 8], derivedKey[256 / 8], gcmTag[16];
        memcpy(salt, dec->data, 16);
        memcpy(gcmTag, (static_cast<unsigned char *>(dec->data)) + 16, 16);

        EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
        int err;

        if (!ctx)
        {
            return nullptr;
        }

        // Derive the key...
        if (PKCS5_PBKDF2_HMAC(key, safe_cast_or<int>(keyLen, 0), salt, sizeof(salt), 100000, EVP_sha256(), sizeof(derivedKey), derivedKey) == 1)
        {
            // Initialize decryption without assigning the IV until its length is configured.
            if ((err = EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr)) == 1)
            {
                if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, 16, nullptr) == 1 &&
                    EVP_DecryptInit_ex(ctx, nullptr, nullptr, derivedKey, salt) == 1)
                {
                    int len = -1;
                    if (EVP_DecryptUpdate(ctx, static_cast<unsigned char *>(r->data), &len, static_cast<unsigned char *>(dec->data) + 32, dec->length - 32) == 1 && len >= 0)
                    {
                        r->cur += len;

                        if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, 16, reinterpret_cast<void *>(gcmTag)))
                        {
                            if ((err = EVP_DecryptFinal_ex(ctx, static_cast<unsigned char *>(r->data) + r->cur, &len)) == 1 && len >= 0)
                            {
                                r->cur += len;

                                // OK...
                                ok = true;
                            }
                        }
                    }
                }
            }
        }
        EVP_CIPHER_CTX_free(ctx);
    }

    if (ok)
    {
        r->length = r->cur;
        return r;
    }
    return nullptr;
}

std::optional<std::string> Crypto::AES256DecryptB64(std::string_view input, const char *key, const size_t &keyLen)
{
    if (std::shared_ptr<Mem::BinaryDataContainer> i = AES256DecryptB64ToBin(input, key, keyLen))
    {
        return i->toString();
    }
    return std::nullopt;
}
std::optional<std::string> Crypto::AES256DecryptB64(std::string_view input, const std::string &key)
{
    if (std::shared_ptr<Mem::BinaryDataContainer> i = AES256DecryptB64ToBin(input, key.c_str(), key.length()))
    {
        return i->toString();
    }
    return std::nullopt;
}

std::string Crypto::AES256EncryptB64_v0ld(const unsigned char *input, size_t inputLen, const char *key, size_t keyLen, int ivLength, bool *ok)
{
    std::string out;
    SET_OK_BOOLEAN(ok, false);

    // The IV is backed by the fixed 16-byte salt stored in the existing format.
    if (ivLength <= 0 || ivLength > 16 || inputLen > static_cast<size_t>(INT_MAX) - 32 || keyLen > static_cast<size_t>(INT_MAX))
    {
        return out;
    }

    // Create the random salt (128bit) and derived Key (256bit)...
    uint8_t salt[128 / 8], derivedKey[256 / 8];

    Mantids30::Core::Helpers::Random::createRandomSalt128(salt);

    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    int err;

    if (!ctx)
    {
        return out;
    }

    // Derive the key...
    if (PKCS5_PBKDF2_HMAC(key, keyLen, salt, sizeof(salt), 100000, EVP_sha256(), sizeof(derivedKey), derivedKey) == 1)
    {
        // Initialize the encryption...
        if ((err = EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr)) == 1)
        {
            if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, ivLength, nullptr) == 1 &&
                EVP_EncryptInit_ex(ctx, nullptr, nullptr, derivedKey, salt) == 1)
            {
                int len;
                uint32_t cipherOutLength = 32;
                uint8_t *cipherOutText = new uint8_t[(inputLen * 2) + 32];

                memcpy(cipherOutText, salt, 16);
                if (EVP_EncryptUpdate(ctx, cipherOutText + cipherOutLength, &len, input, inputLen) == 1 && len >= 0)
                {
                    cipherOutLength += len;
                    if (EVP_EncryptFinal_ex(ctx, cipherOutText + cipherOutLength, &len) == 1 && len >= 0)
                    {
                        cipherOutLength += len;
                        std::uint8_t gcmTag[16];

                        if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, 16, gcmTag))
                        {
                            memcpy(cipherOutText + 16, gcmTag, 16);
                            out = Mantids30::Core::Helpers::Encoders::encodeToBase64(cipherOutText, cipherOutLength);
                            SET_OK_BOOLEAN(ok, true);
                        }
                    }
                }
                delete[] cipherOutText;
            }
        }
    }
    EVP_CIPHER_CTX_free(ctx);
    return out;
}

std::string Crypto::calcSHA1(std::string_view password)
{
    unsigned char buffer[EVP_MAX_MD_SIZE + 1];
    unsigned int digestLen = 0;
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    EVP_DigestInit_ex(ctx, EVP_sha1(), nullptr);
    EVP_DigestUpdate(ctx, reinterpret_cast<const unsigned char *>(password.data()), password.size());
    EVP_DigestFinal_ex(ctx, buffer, &digestLen);
    EVP_MD_CTX_free(ctx);
    return Encoders::toHex(buffer, digestLen);
}

std::string Crypto::calcSHA256(std::string_view password)
{
    unsigned char buffer[EVP_MAX_MD_SIZE + 1];
    unsigned int digestLen = 0;
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr);
    EVP_DigestUpdate(ctx, reinterpret_cast<const unsigned char *>(password.data()), password.size());
    EVP_DigestFinal_ex(ctx, buffer, &digestLen);
    EVP_MD_CTX_free(ctx);
    return Encoders::toHex(buffer, digestLen);
}

std::string Crypto::calcSHA512(std::string_view password)
{
    unsigned char buffer[EVP_MAX_MD_SIZE + 1];
    unsigned int digestLen = 0;
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    EVP_DigestInit_ex(ctx, EVP_sha512(), nullptr);
    EVP_DigestUpdate(ctx, reinterpret_cast<const unsigned char *>(password.data()), password.size());
    EVP_DigestFinal_ex(ctx, buffer, &digestLen);
    EVP_MD_CTX_free(ctx);
    return Encoders::toHex(buffer, digestLen);
}

std::string Crypto::calcSSHA256(std::string_view password, const unsigned char *ssalt)
{
    unsigned char buffer[EVP_MAX_MD_SIZE + 1];
    unsigned int digestLen = 0;
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr);
    EVP_DigestUpdate(ctx, reinterpret_cast<const unsigned char *>(password.data()), password.size());
    EVP_DigestUpdate(ctx, ssalt, 4);
    EVP_DigestFinal_ex(ctx, buffer, &digestLen);
    EVP_MD_CTX_free(ctx);
    return Encoders::toHex(buffer, digestLen);
}

std::string Crypto::calcSSHA512(std::string_view password, const unsigned char *ssalt)
{
    unsigned char buffer[EVP_MAX_MD_SIZE + 1];
    unsigned int digestLen = 0;
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    EVP_DigestInit_ex(ctx, EVP_sha512(), nullptr);
    EVP_DigestUpdate(ctx, reinterpret_cast<const unsigned char *>(password.data()), password.size());
    EVP_DigestUpdate(ctx, ssalt, 4);
    EVP_DigestFinal_ex(ctx, buffer, &digestLen);
    EVP_MD_CTX_free(ctx);
    return Encoders::toHex(buffer, digestLen);
}
