#pragma once

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <ctime>
#include <Mantids30/DataFormat/JSON/json.h>
#include <mutex>
#include <queue>
#include <set>
#include <shared_mutex>
#include <string>
#include <thread>
#include <unordered_map>

namespace Mantids30::DataFormat {

/**
 * @brief Class for creating and verifying JSON Web Tokens (JWT)
 *
 */
class JWT
{
public:
    /**
     * @brief Enumeration for supported algorithms
     *
     */
    enum class Algorithm : uint8_t
    {
        HS256, /**< HMAC with SHA-256 */
        HS384, /**< HMAC with SHA-384 */
        HS512, /**< HMAC with SHA-512 */
        RS256, /**< RSA with SHA-256 */
        RS384, /**< RSA with SHA-384 */
        RS512, /**< RSA with SHA-512 */
        ES256, /**< ECDSA with P-256 and SHA-256 */
        ES384, /**< ECDSA with P-384 and SHA-384 */
        ES512  /**< ECDSA with P-521 and SHA-512 */
    };

    /**
     * @brief Struct that contains information about a JWT algorithm.
     *
     * This struct is used to hold the details of a JWT algorithm, including
     * its name, OpenSSL NID, and whether it uses HMAC, RSA or ECDSA signatures.
     */
    struct AlgorithmDetails
    {
        /**
         * @brief Construct a new AlgorithmDetails object from an algorithm enum.
         *
         * @param algorithm The algorithm enum value to construct from.
         */
        AlgorithmDetails(Algorithm algorithm);

        /**
         * @brief Construct a new AlgorithmDetails object from an algorithm name.
         *
         * @param algorithm The name of the algorithm to construct from.
         */
        AlgorithmDetails(const char *algorithm);

        int nid;               ///< The OpenSSL NID of the algorithm.
        bool isUsingHMAC;       ///< True for HMAC algorithms.
        bool usingRSA;          ///< True for RSA algorithms.
        bool usingEC = false;  ///< True for ECDSA algorithms.
        int curveNid = 0;       ///< Required EC curve NID, or zero for other algorithms.
        uint16_t keySize = 0;   ///< Default RSA size or required EC size in bits.
        char algorithmStr[16]; ///< The name of the algorithm, as a null-terminated string.
        Algorithm algorithm;   ///< The algorithm enum value.
    };

    class Token
    {
    public:
        Token() = default;

        Token(const std::string &payload);

        void setIssuer(const std::string &issuer);

        void setSubject(const std::string &subject);

        void setDomain(const std::string &domain);

        void setAudience(const std::string &audience);

        void setExpirationTime(std::time_t exp);

        void setNotBefore(std::time_t nbf);

        void setIssuedAt(std::time_t iat);

        void setJwtId(const std::string &jti);

        void setClaim(std::string_view name, std::string_view value)
        {
            setClaim(name, boost::json::value(boost::json::string_view(value.data(), value.size())));
        }

        void setClaim(std::string_view name, const char * value)
        {
            setClaim( name, boost::json::value{value} );
        }

        void setClaim(std::string_view name, const boost::json::value &value);

        [[nodiscard]] std::string exportPayload() const;

        /** @brief Decode an object payload, resetting prior claims and verification state. */
        bool decodePayload(const std::string &payload);

        // Getter functions for standard claims
        [[nodiscard]] std::string_view getIssuer() const;

        [[nodiscard]] std::string_view getImpersonator() const;

        [[nodiscard]] std::string_view getSubject() const;

        [[nodiscard]] std::string_view getDomain() const;

        [[nodiscard]] std::string_view getAudience() const;

        [[nodiscard]] std::time_t getExpirationTime() const;

        [[nodiscard]] std::time_t getNotBefore() const;

        [[nodiscard]] std::time_t getIssuedAt() const;

        [[nodiscard]] std::string_view getJwtId() const;

        [[nodiscard]] std::set<std::string> getAllScopes();

        [[nodiscard]] boost::json::value getAllScopesAsJSON();

        /** @brief Append a scope, replacing a missing or non-array scopes claim. */
        void addScope(std::string_view scopeId);

        [[nodiscard]] bool hasScope(std::string_view scopeId) const;

        [[nodiscard]] std::set<std::string> getAllRoles();

        [[nodiscard]] boost::json::value getAllRolesAsJSON();

        /** @brief Append a role, replacing a missing or non-array roles claim. */
        void addRole(std::string_view roleId);

        [[nodiscard]] bool hasRole(std::string_view roleId) const;

        [[nodiscard]] std::map<std::string, boost::json::value> getAllClaims();

        [[nodiscard]] boost::json::value getAllClaimsAsJSON();

        [[nodiscard]] bool isAdmin() const;

        // Getter function for custom claims
        [[nodiscard]] boost::json::value getClaim(std::string_view name) const;

        // Function to check if claim exist...
        [[nodiscard]] bool hasClaim(std::string_view name) const;

        // Function to validate if the token is still valid and verified...
        [[nodiscard]] bool isValid() const;

        // Internal function to set the verified status...
        void setSignatureVerified(bool newVerified);

        [[nodiscard]] boost::json::value *getClaimsPTR();

        /**
         * @brief isRevoked Return true if the signature was revoked, false otherwise
         * @return
         */
        [[nodiscard]] bool isRevoked() const;

        /**
         * @brief setRevoked Set true if the signature was revoked
         * @param newRevoked
         */
        void setRevoked(bool newRevoked);

    private:
        boost::json::value m_claims = boost::json::object{};
        bool m_signatureVerified = false;
        bool m_revoked = false;
    };

    class Cache
    {
    public:
        Cache() = default;

        /** @brief Copy a consistent snapshot of the source cache. */
        Cache(const Cache &other)
        {
            std::shared_lock<std::shared_mutex> lockOther(other.m_cachedTokensMutex);

            // Copy data
            m_cacheMaxByteCount = other.m_cacheMaxByteCount;
            m_cacheCurrentByteCount = other.m_cacheCurrentByteCount;
            m_enabled = other.m_enabled;
            m_tokenCache = other.m_tokenCache;
            m_cacheQueue = other.m_cacheQueue;
        }

        /** @brief Assign a consistent snapshot without deadlocking opposite assignments. */
        Cache &operator=(const Cache &other)
        {
            if (this != &other)
            {
                std::unique_lock<std::shared_mutex> lockThis(m_cachedTokensMutex, std::defer_lock);
                std::shared_lock<std::shared_mutex> lockOther(other.m_cachedTokensMutex, std::defer_lock);
                std::lock(lockThis, lockOther);

                // Copy data
                m_cacheMaxByteCount = other.m_cacheMaxByteCount;
                m_cacheCurrentByteCount = other.m_cacheCurrentByteCount;
                m_enabled = other.m_enabled;
                m_tokenCache = other.m_tokenCache;
                m_cacheQueue = other.m_cacheQueue;
            }
            return *this;
        }

        // Cache functions:
        [[nodiscard]] bool checkToken(const std::string &payload);
        /** @brief Cache an entry once, evicting older entries to respect the byte limit. */
        void add(const std::string &payload);
        void evictCache();

        void setCacheMaxByteCount(std::size_t maxByteCount);
        [[nodiscard]] std::size_t getCacheMaxByteCount();
        /** @brief Remove all entries and reset byte accounting. */
        void clear();

        [[nodiscard]] bool isEnabled();
        /** @brief Enable caching, or disable it and reset all cached state. */
        void setEnabled(bool newEnabled);

    private:
        std::size_t m_cacheMaxByteCount = 0;
        std::size_t m_cacheCurrentByteCount = 0;
        bool m_enabled = false;
        std::unordered_map<std::string, bool> m_tokenCache;
        std::queue<std::string> m_cacheQueue;
        mutable std::shared_mutex m_cachedTokensMutex;
    };

    class Revocation
    {
    public:
        Revocation();
        ~Revocation();

        /** @brief Copy entries and interval while starting an independent collector. */
        Revocation(const Revocation &other)
            : Revocation()
        {
            *this = other;
        }

        /** @brief Copy synchronized data without copying the collector lifecycle. */
        Revocation &operator=(const Revocation &other)
        {
            if (this != &other)
            {
                // The collector also holds its interval mutex while pruning entries.
                std::scoped_lock lock(m_revokedTokensMutex, other.m_revokedTokensMutex,
                                      m_garbageCollectorMutex, other.m_garbageCollectorMutex);

                // Copy the data
                m_expirationSignatures = other.m_expirationSignatures;
                m_revokedTokens = other.m_revokedTokens;
                m_garbageCollectorInterval = other.m_garbageCollectorInterval;
                m_garbageCollectorCondition.notify_one();
            }
            return *this;
        }

        // Revokation functions...
        /** @brief Revoke a signature until the latest expiration supplied for it. */
        void addToRevocationList(const std::string &signature, std::time_t expirationTime);
        [[nodiscard]] bool isSignatureRevoked(const std::string &signature);
        void removeExpiredTokensFromRevocationList();
        /** @brief Remove all revoked signatures and their expiration records. */
        void clear();

        /** @brief Read the collector interval under its mutex. */
        [[nodiscard]] std::chrono::seconds garbageCollectorInterval() const;
        /** @brief Update the interval and wake the collector to apply it. */
        void setGarbageCollectorInterval(const std::chrono::seconds &newGarbageCollectorInterval);

    private:
        /** @brief Periodically prune expired signatures until destruction. */
        void garbageCollector();

        std::multimap<std::time_t, std::string> m_expirationSignatures;
        std::set<std::string> m_revokedTokens;
        mutable std::shared_mutex m_revokedTokensMutex;

        std::thread m_garbageCollectorThread;
        std::atomic_bool m_stopGarbageCollector{false};
        std::condition_variable m_garbageCollectorCondition;
        mutable std::mutex m_garbageCollectorMutex;
        std::chrono::seconds m_garbageCollectorInterval{std::chrono::seconds(10)};
    };

    /**
     * @brief Struct for holding the result and signature of createSignature()
     *
     */
    struct RAWSignature
    {
        RAWSignature() = default;
        /** @brief Copy the owned digest instead of sharing its allocation. */
        RAWSignature(const RAWSignature &other)
            : m_result(other.m_result), m_digestSize(other.m_digestSize)
        {
            if (other.m_digest)
            {
                m_digest = new unsigned char[m_digestSize];
                std::copy_n(other.m_digest, m_digestSize, m_digest);
            }
        }

        /** @brief Replace the digest with an independent copy, including self-assignment. */
        RAWSignature &operator=(const RAWSignature &other)
        {
            if (this != &other)
            {
                RAWSignature copy(other);
                std::swap(m_result, copy.m_result);
                std::swap(m_digest, copy.m_digest);
                std::swap(m_digestSize, copy.m_digestSize);
            }
            return *this;
        }

        /** @brief Release the owned digest. */
        ~RAWSignature()
        {
            delete[] m_digest;
            m_digest = nullptr;
            m_digestSize = 0;
        }

        /**
         * @brief Possible results of HMAC, RSA or ECDSA signature generation
         *
         */
        enum class Result : int8_t
        {
            SUCCESS = 0,                    /**< Signature created successfully */
            EMPTY_KEY = -10,                /**< The key used to sign is empty */
            ERROR_CREATING_SIGNATURE = -1,  /**< Error creating the signature */
            ERROR_CREATING_RSA_OBJECT = -2, /**< Error creating the RSA object */
            ERROR_READING_KEY = -3,         /**< Error reading the key */
            ERROR_UNKNOWN = -4
        };

        Result m_result = Result::ERROR_UNKNOWN; /**< Result */
        unsigned char *m_digest = nullptr;       /**< RAW Signature created by createSignature() */
        unsigned int m_digestSize = 0;           /**< RAW Signature size created by createSignature() */
    };

    /**
     * @brief Constructor for JWT object
     *
     * @param algorithm Algorithm to use for JWT
     */
    JWT(const Algorithm &algorithm = Algorithm::HS256)
        : m_algorithm(algorithm)
    {}

    /**
     * @brief Generate a PEM key pair for this object's RSA or ECDSA algorithm.
     * @param privateKey Receives an unencrypted private key on success.
     * @param publicKey Receives a SubjectPublicKeyInfo public key on success.
     * @param keySize Bits; zero selects RSA 4096 or the algorithm's required EC size
     *        (ES256: 256, ES384: 384, ES512: 521). RSA requires at least 2048 bits.
     * @return False for HMAC, invalid sizes or OpenSSL failure; outputs remain unchanged.
     */
    bool generateKeyPair(std::string &privateKey, std::string &publicKey, uint16_t keySize = 0) const;

    /**
     * @brief Check if a given algorithm is supported
     *
     * @param algorithm Algorithm to check
     * @return true if algorithm is supported
     * @return false if algorithm is not supported
     */
    static bool isAlgorithmSupported(std::string_view algorithm);

    /**
     * @brief Create a JWT token from a JSON payload
     *
     * @param payload JSON payload to sign
     * @return std::string JWT token
     */
    std::string sign(const boost::json::value &payload);

    /**
     * @brief signFromToken Sign from a constructed token
     * @param token input token
     * @param updateDefaultTimeValues the constructed token will be updated on the IAT, NBF and EXP claims...
     * @return JWT signed string (including the header, token and signature)
     */
    std::string signFromToken(Token &token, bool updateDefaultTimeValues = true);

    /**
     * @brief Bitmask enumeration for possible failure reasons reported by verify()
     *
     * This is a bitmask: a single flag per reason. Multiple flags can be combined
     * with '|' (for example EXPIRED | REVOKED) so that every failing condition is
     * reported at once, mirroring what Token::isValid() checks.
     */
    enum class VerifyError : uint16_t
    {
        NONE                = 0,      /**< No error, verification succeeded */
        MALFORMED           = 1u << 0, /**< Missing or misordered '.' separators */
        BASE64_INVALID      = 1u << 1, /**< A part decoded to an empty string */
        HEADER_JSON_INVALID = 1u << 2, /**< Header is not valid JSON */
        ALG_NOT_SUPPORTED   = 1u << 3, /**< 'alg' is missing or unsupported */
        SIGNATURE_MISMATCH  = 1u << 4, /**< HMAC/RSA/ECDSA signature did not verify */
        REVOKED             = 1u << 5, /**< Signature is on the revocation list */
        EXPIRED             = 1u << 6, /**< 'exp' claim is in the past */
        NOT_YET_VALID       = 1u << 7, /**< 'nbf' claim is in the future */
        CALLBACK_REJECTED   = 1u << 8, /**< verificationCallback returned false */
        UNKNOWN             = 1u << 15 /**< Generic / unexpected failure */
    };

    /**
     * @brief Combine two VerifyError bitmasks.
     */
    [[nodiscard]] friend VerifyError operator|(VerifyError lhs, VerifyError rhs)
    {
        return static_cast<VerifyError>(static_cast<uint16_t>(lhs) | static_cast<uint16_t>(rhs));
    }

    /**
     * @brief Accumulate a VerifyError bitmask (in place).
     */
    friend VerifyError &operator|=(VerifyError &lhs, VerifyError rhs)
    {
        lhs = lhs | rhs;
        return lhs;
    }

    /**
     * @brief Verify the signature of a JWT token
     *
     * @param fullSignedToken JWT token String to verify
     * @param tokenPayloadOutput Optional parameter where the token will be decoded to
     *        (previous output state is reset before verification).
     * @param errors Optional pointer to a VerifyError that receives the failure
     *               reasons (bitmask, NONE on success). If nullptr, no error is
     *               reported (fully backward compatible with the 1/2-arg form).
     * @return true if signature is valid
     * @return false if signature is invalid
     */
    bool verify(std::string_view fullSignedToken, Token *tokenPayloadOutput = nullptr, VerifyError *errors = nullptr);

    /**
     * @brief Converts a VerifyError (single flag or bitmask) to a readable string.
     *
     * @param errors The error flag(s) to convert.
     * @return std::string A human-readable description. A single flag yields its
     *         name; multiple flags are comma-joined.
     */
    static std::string verifyErrorToString(VerifyError errors);

    /**
     * @brief Decode the string into a JWT token without verifying it.
     *
     * @param fullSignedToken JWT token String to decode
     * @param tokenPayloadOutput Mandatory parameter where the token will be decoded to
     * @return true if an object payload was decoded; its signature remains unverified.
     * @return false if the token is malformed, its payload is invalid or output is null.
     */
    static bool decodeNoVerify(std::string_view fullSignedToken, Token *tokenPayloadOutput);

    /**
     * @brief verifyAndDecodeTokenPayload Return an object with the verified token (or empty token if not verified)
     * @param fullSignedToken
     * @return verified token (or empty object)
     */
    Token verifyAndDecodeTokenPayload(const std::string_view fullSignedToken);

    /**
     * @brief Set the shared secret for HMAC algorithms
     *
     * @param newSharedSecret Shared secret to set
     */
    void setSharedSecret(const std::string &newSharedSecret);

    /**
     * @brief Set the public key for RSA or ECDSA algorithms
     *
     * @param newPublicSecret Public key to set
     */
    void setPublicSecret(const std::string &newPublicSecret);

    /**
     * @brief Set the private key for RSA or ECDSA algorithms
     *
     * @param newPrivateSecret Private key to set
     */
    void setPrivateSecret(const std::string &newPrivateSecret);

    /**
     * @brief Sets the maximum default expiration time for new tokens items in seconds
     *
     * @param newMaxExpirationTimeInSeconds The new maximum expiration time in seconds
     */
    void setDefaultMaxExpirationTimeInSeconds(std::time_t newMaxExpirationTimeInSeconds);

    /**
     * @brief Sets the maximum default time before a new token item will be become invalid
     *
     * @param newMaxTimeBeforeInSeconds The new maximum time before a cached item should be refreshed in seconds
     */
    void setDefaultMaxTimeBeforeInSeconds(std::time_t newMaxTimeBeforeInSeconds);

    /**
     * @brief Returns the maximum default expiration time for new tokens items in seconds
     *
     * @return The maximum expiration time in seconds
     */
    std::time_t defaultExpirationTimeInSeconds() const;

    /**
     * @brief Returns the maximum default time before a token item will be become invalid
     *
     * @return The maximum time before a cached item should be refreshed in seconds
     */
    std::time_t defaultMaxTimeBeforeInSeconds() const;

    bool (*verificationCallback)(std::string_view fullSignedToken) = nullptr;
    Cache m_cache;
    Revocation m_revocation;

private:
    /**
     * @brief Check if a given algorithm is an HMAC algorithm
     *
     * @param algorithm Algorithm to check
     * @return true if algorithm is an HMAC algorithm
     * @return false if algorithm is not an HMAC algorithm
     */
    bool isHMACAlgorithm(std::string_view algorithm);

    /**
     * @brief Check if a given algorithm is an RSA algorithm
     *
     * @param algorithm Algorithm to check
     * @return true if algorithm is an RSA algorithm
     * @return false if algorithm is not an RSA algorithm
     */
    bool isRSAAlgorithm(std::string_view algorithm);
    /**
     * @brief Creates a header string.
     *
     * @return std::string The generated header string.
     */
    std::string createHeader();

    /**
     * @brief Creates a signature using the specified algorithm.
     *
     * @param data The input data to be signed.
     * @return RAWSignature A RAWSignature object containing the generated signature.
     */
    std::shared_ptr<RAWSignature> createSignature(const std::string &data);

    /**
     * @brief Generates an HMAC signature using the specified hash algorithm.
     *
     * @param hashType The integer representation of the hash algorithm to use.
     * @param data The input data to be signed.
     * @return Owned signature and operation status.
     */
    std::shared_ptr<RAWSignature> createHMACSignature(int hashType, const std::string &data);

    /**
     * @brief Generates an RSA or JWS ECDSA signature using the specified hash algorithm.
     *
     * @param hashType The integer representation of the hash algorithm to use.
     * @param data The input data to be signed.
     * @return Owned signature and operation status.
     */
    std::shared_ptr<RAWSignature> createAsymmetricSignature(int hashType, const std::string &data);

    /**
     * @brief Validates an RSA or JWS ECDSA signature using the specified hash algorithm.
     *
     * @param hashType The integer representation of the hash algorithm to use.
     * @param data The input data that was signed.
     * @param signature A pointer to the signature buffer to be validated.
     * @param signatureLength The length of the signature buffer.
     * @return int 0 if the signature is valid, -1 otherwise.
     */
    int validateAsymmetricSignature(int hashType, const std::string &data, const char *signature, unsigned int signatureLength);

    /**
     * @brief Returns the integer representation of the currently used hash algorithm.
     *
     * @return int The integer representation of the hash algorithm.
     */
    int getHashTypeNumber();

    /**
     * @brief The cryptographic algorithm used for signature generation.
     *
     */
    Algorithm m_algorithm;

    /**
     * @brief The shared secret used for cryptographic operations.
     *
     */
    std::string m_sharedSecret;

    /**
     * @brief The public secret used for cryptographic operations.
     *
     */
    std::string m_publicSecret;

    /**
     * @brief The private secret used for cryptographic operations.
     *
     */
    std::string m_privateSecret;

    /**
     * @brief Max age of the token
     */
    std::time_t m_defaultExpirationTimeInSeconds = 300;

    /**
     * @brief Max Time In Seconds in the past for non-synchronized servers/clients validating the token
     */
    std::time_t m_defaultMaxTimeBeforeInSeconds = 60;
};

} // namespace Mantids30::DataFormat
