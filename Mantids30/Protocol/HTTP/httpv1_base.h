#pragma once

#ifdef _WIN32
// Winsock provides the address constants and must precede Windows dependencies.
#include <ws2tcpip.h>
#else
#include <netinet/in.h>
#endif

#include <Mantids30/Core/Memory/parser.h>
#include <Mantids30/DataFormat/JSON/streamable_json.h>
#include <Mantids30/Core/Memory/streamable_string.h>
#include <Mantids30/Core/Memory/vars.h>
#include <Mantids30/Protocol/MIME/mime_sub_header.h>

#include <cstdio>
#include <memory>
#include <string>

#include "common_content.h"
#include "hdr_cachecontrol.h"
#include "hdr_etag.h"
#include "hdr_sec_hsts.h"
#include "hdr_sec_xframeopts.h"
#include "hdr_sec_xssprotection.h"
#include "req_requestline.h"
#include "rsp_cookies.h"
#include "rsp_status.h"
#include "streamdecoder_url.h"

#define HTTP_PRODUCT_VERSION_MAJOR 0
#define HTTP_PRODUCT_VERSION_MINOR 7

namespace Mantids30::Protocol::HTTP {

enum class Source : uint8_t
{
    POST,
    GET
};

class HTTPv1_Base : public Mantids30::Core::Memory::Streams::Parser
{
public:
    /**
     * @brief A struct representing security settings for the web server.
     *
     * This struct is used to store various security settings for the web server, including X-Frame-Options, XSS protection,
     * and HSTS (HTTP Strict Transport Security). These settings help protect against various security threats, such as
     * clickjacking and cross-site scripting attacks.
     */
    struct Security
    {
        Mantids30::Protocol::HTTP::Headers::Security::XFrameOptions XFrameOptions; ///< The X-Frame-Options setting.
        Mantids30::Protocol::HTTP::Headers::Security::XSSProtection XSSProtection; ///< The XSS protection setting.
        Mantids30::Protocol::HTTP::Headers::Security::HSTS HSTS;                   ///< The HSTS (HTTP Strict Transport Security) setting.
        bool disableNoSniffContentType = false;         ///< Whether or not to disable the no-sniff content type header.
    };

    /**
     * @brief A struct representing basic authentication settings.
     *
     * This struct is used to store basic authentication settings, which include a username and password. These settings can
     * be used to authenticate users before granting them access to certain resources.
     */
    struct BasicAuth
    {
        /**
         * @brief Sets the username and password for basic authentication.
         *
         * This function sets the username and password for basic authentication. It also sets the bEnabled flag to true,
         * indicating that basic authentication is now enabled.
         *
         * @param username The username to use for authentication.
         * @param password The password to use for authentication.
         */
        void setAuthentication(const std::string &username, const std::string &password)
        {
            isEnabled = true;
            this->username = username;
            this->password = password;
        }

        std::string username;   ///< The username to use for basic authentication.
        std::string password;   ///< The password to use for basic authentication.
        bool isEnabled = false; ///< Whether basic authentication is enabled or not.
    };
    struct Request
    {
        // HTTP Quick Access Functions:
        /**
         * @brief getVars Get Vars
         * @param source
         * @return
         */
        std::shared_ptr<Mantids30::Core::Memory::Abstract::Vars> getVarsBySource(const Source &source)
        {
            switch (source)
            {
            case Source::POST:
                return content.postVars();
            case Source::GET:
                return requestLine.urlVars();
            }
            return nullptr;
        }
        std::shared_ptr<Mantids30::Protocol::MIME::MIME_HeaderOption> getCookies() const
        {
            std::shared_ptr<Mantids30::Protocol::MIME::MIME_HeaderOption> i = headers.getOptionByName("Cookie");
            if (!i)
            {
                // Return empty object when no data is available.
                return std::make_shared<Mantids30::Protocol::MIME::MIME_HeaderOption>();
            }
            return i;
        }

        /**
         * @brief getJSONContent Get the JSON Content if any...
         * @return object to the unparsed json streamer if JSON was requested (or set as request)
         */
        std::shared_ptr<Mantids30::DataFormat::JSON::StreamableJSON> getJSONStreamerContent()
        {
            if (requestLine.getHTTPMethod() == "GET")
            {
                // Get method uses the URL parameters (as a big json)
                std::shared_ptr<Mantids30::DataFormat::JSON::StreamableJSON> jsonParameters = std::make_shared<Mantids30::DataFormat::JSON::StreamableJSON>();

                Mantids30::Core::Memory::Streams::StreamableString urlData;
                urlData.setValue(requestLine.getRequestGETVarsRawString());

                Mantids30::Protocol::HTTP::Decoders::URL urlDecoder;
                urlDecoder.transform(&urlData, jsonParameters.get());

                jsonParameters->writeEOF();

                if (jsonParameters->writeStatus.succeed)
                {
                    return jsonParameters;
                }
            }
            else
            {
                // Other methods use the body content.
                if (content.getContainerType() == Mantids30::Protocol::HTTP::Content::ContainerType::JSON)
                {
                    return content.getJSONVars();
                }
            }

            return nullptr;
        }

        std::multimap<std::string, std::string> getAllCookies() const
        {
            std::shared_ptr<Mantids30::Protocol::MIME::MIME_HeaderOption> cookiesSubVars = headers.getOptionByName("Cookie");
            if (!cookiesSubVars)
            {
                return {};
            }
            return cookiesSubVars->getAllSubVars();
        }

        /**
         * @brief Retrieves the bearer token from the Authorization header.
         *
         * This function extracts the bearer token from the "Authorization" header, assuming the
         * format "Bearer <token>". It ensures no exceptions are thrown during parsing, returning
         * an empty string if the parsing fails or the format is incorrect.
         *
         * @return The extracted bearer token as a string, or an empty string if the Authorization
         * header is missing, incorrectly formatted, or any parsing error occurs.
         */
        std::string getAuthorizationBearer() const
        {
            std::string authorization = getHeaderOption("Authorization");
            if (!authorization.empty())
            {
                std::istringstream iss(authorization);
                std::string keyword, headerBearerToken;

                // Parse expected format "Bearer <token>"
                iss >> keyword >> headerBearerToken;

                if (keyword == "Bearer" && !headerBearerToken.empty())
                {
                    return headerBearerToken;
                }
            }
            return ""; // Return empty if format is invalid or parsing fails
        }

        std::string getOrigin() const { return getHeaderOption("Origin"); }

        std::string getReferer() const { return getHeaderOption("Referer"); }

        /**
         * @brief getCookie Get Cookie
         * @param sCookieName
         * @return
         */
        std::string getCookie(const std::string &sCookieName) const
        {
            std::shared_ptr<Mantids30::Protocol::MIME::MIME_HeaderOption> cookiesSubVars = headers.getOptionByName("Cookie");
            if (!cookiesSubVars)
            {
                return "";
            }
            // TODO: mayus
            return cookiesSubVars->getSubVar(sCookieName);
        }
        /**
         * @brief getContentType Get Content Type
         * @return
         */
        std::string getContentType() const { return headers.getOptionRawStringByName("Content-Type"); }
        /**
         * @brief getURI Get URI
         * @return
         */
        std::string getURI() const { return requestLine.getURI(); }
        /**
         * @brief getHeaderOption Get Client Header Option boost::json::value By Option Name.
         * @param optionName Option Name
         * @return Option boost::json::value
         */
        std::string getHeaderOption(const std::string &optionName) const { return headers.getOptionRawStringByName(optionName); }

        struct NetworkClientInfo
        {
            void setClientInformation(const std::string &ipAddress, const bool &secure, const std::string &tlsCommonName)
            {
                this->tlsCommonName = tlsCommonName;
                strncpy(REMOTE_ADDR, ipAddress.c_str(), sizeof(REMOTE_ADDR));
                isSecure = secure;
            }

            boost::json::object toJSON()
            {
                boost::json::object tlsObj;
                tlsObj["commonName"] = tlsCommonName;
                boost::json::object sessionInfo;
                sessionInfo["remoteAddress"] = std::string(REMOTE_ADDR);
                sessionInfo["isSecureConnection"] = isSecure;
                sessionInfo["tls"] = tlsObj;
                return sessionInfo;
            }
            void fromJSON(const boost::json::value &sessionInfo)
            {
                const boost::json::value &remoteAddress = Mantids30::DataFormat::JSON::MEMBER_OR_NULL(sessionInfo, "remoteAddress");
                snprintf(REMOTE_ADDR, sizeof(REMOTE_ADDR), "%s", std::string(Mantids30::DataFormat::JSON::ASSTRING_D(remoteAddress, "")).c_str());
                const boost::json::value &isSecureConnection = Mantids30::DataFormat::JSON::MEMBER_OR_NULL(sessionInfo, "isSecureConnection");
                isSecure = Mantids30::DataFormat::JSON::ASBOOL_D(isSecureConnection, false);
                const boost::json::value &tls = Mantids30::DataFormat::JSON::MEMBER_OR_NULL(sessionInfo, "tls");
                if (sessionInfo.is_object() && tls.is_object())
                {
                    tlsCommonName = Mantids30::DataFormat::JSON::ASSTRING(tls, "commonName", "");
                }
                else
                {
                    tlsCommonName.clear();
                }
            }

            char REMOTE_ADDR[INET6_ADDRSTRLEN] = "";
            bool isSecure = false;
            std::string tlsCommonName;
        };

        NetworkClientInfo networkClientInfo;

        /**
         * @brief clientRequest - URL Request (Request type, URL, GET Vars, and HTTP version)
         */
        Mantids30::Protocol::HTTP::Request::RequestLine requestLine;
        /**
         * @brief content - Content Data.
         */
        Mantids30::Protocol::HTTP::Content content;
        /**
         * @brief headers - Options Values.
         */
        Mantids30::Protocol::MIME::MIME_Sub_Header headers;
        /**
         * @brief basicAuth Authentication Information
         */
        BasicAuth basicAuth;
        /**
         * @brief userAgent HTTP Client User Agent ID
         */
        std::string userAgent;
        /**
         * @brief virtualHost Requested Virtual Host
         */
        std::string virtualHost;
        /**
         * @brief virtualPort Requested Virtual Port
         */
        uint16_t virtualPort = 80;
        /**
         * @brief ifNoneMatch ETag for conditional requests (If-None-Match header)
         */
        Mantids30::Protocol::HTTP::Headers::ETag ifNoneMatch;
    };
    struct Response
    {
        /**
         * @brief setServerTokens Set Server Header
         * @param serverTokens Server Header Product Name and Version (eg. MyLLS/5.0)
         */
        void setServerName(const std::string &sServerName) { headers.replace("Server", sServerName); }

        /**
         * @brief setResponseContentType Set Response Content Type
         * @param contentType Content Type (eg. application/json, text/html)
         * @param bNoSniff tell the browser do not sniff/guess the content type
         */
        void setContentType(const std::string &contentType, bool bNoSniff = true)
        {
            this->contentType = contentType;
            security.disableNoSniffContentType = bNoSniff;
        }

        /**
         * @brief Set the container used for transmitting data.
         * @param dataStream The stream used, or nullptr to use the default empty streamer.
         */
        void setContentDataStreamer(const std::shared_ptr<Mantids30::Core::Memory::Streams::StreamableObject> &dataStream, bool preserveHeaders = false)
        {
            if (!dataStream && !preserveHeaders)
            {
                // Set default original headers (lost previous ones):
                headers.remove("Last-Modified");
                etag.clear();
                cacheControl = Mantids30::Protocol::HTTP::Headers::CacheControl();
                setContentType("", false);
            }
            content.setStreamableObject(dataStream);
        }
        /**
         * @brief addCookieClearSecure Set Response Secure Cookie (Secure,httpOnly,SameSite) as delete cookie
         * @param cookieName
         * @return
         */
        void addCookieClearSecure(const std::string &cookieName, const std::string &path) { cookies.addClearSecureCookie(cookieName, path); }
        /**
         * @brief addCookieClearSecure Set Response Secure Cookie (Secure,httpOnly,SameSite) as delete cookie
         * @param cookieName
         * @return
         */
        void addCookieClearSecure(const std::string &cookieName) { cookies.addClearSecureCookie(cookieName); }
        /**
         * @brief setSecureCookie Set Response Secure Cookie (Secure,httpOnly,SameSite)
         * @param cookieName
         * @param cookieValue
         * @param uMaxAge
         * @return
         */
        void setSecureCookie(const std::string &cookieName, const std::string &cookieValue, const uint32_t &uMaxAge, const std::string &path)
        {
            Mantids30::Protocol::HTTP::Headers::Cookie val;
            val.setExpirationFromNow(uMaxAge);
            val.path = path;
            val.value = cookieValue;
            val.secure = true;
            val.httpOnly = true;
            val.maxAge = uMaxAge;
            val.sameSitePolicy = Mantids30::Protocol::HTTP::Headers::Cookie::SameSitePolicy::STRICT_MODE;
            setCookie(cookieName, val);
        }

        /**
         * @brief setSecureCookie Set Response Secure Cookie (Secure,httpOnly,SameSite)
         * @param cookieName
         * @param cookieValue
         * @param uMaxAge
         * @return
         */
        void setSecureCookie(const std::string &cookieName, const std::string &cookieValue, const uint32_t &uMaxAge) { setSecureCookie(cookieName, cookieValue, uMaxAge, ""); }
        /**
         * @brief setInsecureCookie Set HTTP Simple Cookie (don't use, very insecure)
         * @param cookieName name of the cookie variable
         * @param cookieValue value of the cookie.
         * @return false if already exist
         */
        void setInsecureCookie(const std::string &sCookieName, const std::string &sCookieValue)
        {
            Mantids30::Protocol::HTTP::Headers::Cookie val;
            val.value = sCookieValue;
            setCookie(sCookieName, val);
        }
        /**
         * @brief setCookie Set HTTP Cookie with full options
         * @param cookieName name of the cookie variable
         * @param cookieValue value of the cookie.
         */
        void setCookie(const std::string &sCookieName, const Mantids30::Protocol::HTTP::Headers::Cookie &sCookieValue)
        {
            // Remove cookie
            cookies.removeCookie(sCookieName);
            cookies.addCookieVal(sCookieName, sCookieValue);
        }
        /**
         * @brief setRedirectLocation Redirect site to another URL
         * @param location URL string
         */
        Mantids30::Protocol::HTTP::Status::Code setRedirectLocation(const std::string &location, bool temporary = true)
        {
            headers.replace("Location", location);

            // Remove previous data streamer:
            setContentDataStreamer(nullptr);

            if (temporary)
            {
                return Mantids30::Protocol::HTTP::Status::Code::S_307_TEMPORARY_REDIRECT;
            }
            else
            {
                return Mantids30::Protocol::HTTP::Status::Code::S_308_PERMANENT_REDIRECT;
            }
        }

        /**
         * @brief code Response - Server code response. (HTTP Version, Response code, message)
         */
        Mantids30::Protocol::HTTP::Status status;
        /**
         * @brief content - Content Data.
         */
        Mantids30::Protocol::HTTP::Content content;
        /**
         * @brief headers - Options Values.
         */
        Mantids30::Protocol::MIME::MIME_Sub_Header headers;
        /**
         * @brief security Response Security
         */
        Security security;
        /**
         * @brief cookies Set-Cookies cookies...
         */
        Mantids30::Protocol::HTTP::Response::Cookies_ServerSide cookies;
        /**
         * @brief cacheControl Cache Control
         */
        Mantids30::Protocol::HTTP::Headers::CacheControl cacheControl;
        /**
         * @brief etag Entity Tag for cache validation
         */
        Mantids30::Protocol::HTTP::Headers::ETag etag;
        /**
         * @brief sWWWAuthenticateRealm WWW-Authenticate Realm String (if not empty, authentication is requested to the client)
         */
        std::string sWWWAuthenticateRealm;
        /**
         * @brief contentType Response Content Type
         */
        std::string contentType;

        /**
         * @brief immutableHeaders Prevent current headers to be filled/replaced with the Response options/object. (eg. server name, security, cache-control, etc)
         */
        bool immutableHeaders = false;

        /**
         * @brief includeDate Include the Date header in HTTP requests or responses
         *
         * When true, adds a 'Date' and 'Last-Modified' header containing server timestamps.
         * Useful for server logging, cache management, and debugging.
         */
        bool includeDate = true;
    };

    HTTPv1_Base(bool clientMode, const std::shared_ptr<Mantids30::Core::Memory::Streams::StreamableObject> &sobject);
    ~HTTPv1_Base() override = default;

    Request clientRequest;
    Response serverResponse;

protected:
    bool initProtocol() override;
    void endProtocol() override;

    virtual void *getThis() = 0;
    bool changeToNextParser() override = 0;

private:
    void setInternalProductVersion(std::string_view prodName, std::string_view extraInfo, const uint32_t &versionMajor = HTTP_PRODUCT_VERSION_MAJOR,
                                   const uint32_t &versionMinor = HTTP_PRODUCT_VERSION_MINOR);
};

} // namespace Mantids30::Protocol::HTTP
