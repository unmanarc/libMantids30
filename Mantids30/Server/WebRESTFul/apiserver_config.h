#pragma once

#include "api_restful_endpoints.h"
#include "api_websocket_endpoints.h"
#include "session.h"
#include "request_match_expression.h"
#include "pwa_config.h"
#include <Mantids30/DataFormat/JWT/jwt.h>
#include <Mantids30/Runtime/Logs/applog.h>
#include <Mantids30/Runtime/Logs/rpclog.h>
#include <Mantids30/Runtime/Logs/weblog.h>
#include <Mantids30/Protocol/HTTP/httpv1_base.h>
#include <Mantids30/Protocol/HTTP/rsp_status.h>

#include "resourcesfilter.h"
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace Mantids30::Server::WebRESTFul {

class APIServerConfig
{
public:
    using ClientDetails = Mantids30::Server::WebRESTFul::Sessions::ClientDetails;
    using RequestContext = Mantids30::Server::WebRESTFul::RESTful::RequestContext;
    using APIReturn = Mantids30::Protocol::HTTP::APIReturn;

    APIServerConfig() = default;
    ~APIServerConfig();

    /**
     * @brief Enable generated PWA resources; call before accepting client requests.
     * @param settings Manifest, icon and resource settings copied after validation.
     * @param error Optional diagnostic destination, cleared on success.
     * @return false for invalid settings, preserving the previous PWA configuration.
     * @note Link the manifest and registration script from the application's HTML.
     */
    bool setAsPWA(const PWAConfig &settings, std::string *error = nullptr);

    /** @brief Disable generated PWA routes before accepting requests; existing browser registrations remain. */
    void disablePWA();

    /** @brief Return the active PWA settings, or nullptr when PWA support is disabled. */
    [[nodiscard]] const PWAConfig *getPWAConfig() const;

    using DynamicInitialChecks = Mantids30::Protocol::HTTP::Status::Code (*)(Mantids30::Protocol::HTTP::HTTPv1_Base::Request *request, Mantids30::Protocol::HTTP::HTTPv1_Base::Response *response);
    DynamicInitialChecks dynamicInitialChecks = nullptr;

    /**
     * @brief Callback function type for dynamic validation of access tokens.
     * This function is used when the application needs to validate an access token
     * based on the provided API key. It allows for different validation logic for
     * different applications or scenarios.
     *
     * @param token The access token to validate.
     * @param apikey The API key associated with the request.
     * @param accessToken A reference to the parsed JWT token, if valid.
     * @return true if the token is valid for the given API key, false otherwise.
     */
    using DynamicTokenValidatorFunction = bool (*)(const std::string &token, std::string_view apikey, Mantids30::DataFormat::JWT::Token *accessToken);

    /**
     * @brief The dynamic validator callback function.
     * Set this to a custom validation function to handle dynamic token validation.
     */
    DynamicTokenValidatorFunction dynamicTokenValidator = nullptr;

    /**
     * @brief Callback function type for dynamic validation of the origin header.
     * This function allows applications to validate the origin header of incoming requests
     * based on the provided API key. It is useful for ensuring requests that come from different trusted
     * sources and different applications.
     *
     * @param origin The origin header value from the request.
     * @param apikey The API key associated with the request.
     * @return true if the origin is valid for the given API key, false otherwise.
     */
    using DynamicOriginValidatorFunction = bool (*)(const std::string &origin, const std::string &apikey, const std::set<std::string> &permittedAPIOrigins);

    /**
     * @brief The dynamic origin validator callback function.
     * Set this to a custom validation function to handle dynamic origin validation.
     */
    DynamicOriginValidatorFunction dynamicOriginValidator = nullptr;

    /**
     * @brief dynamicLoginCallbackOriginValidator
     * Set this to a custom validation function to handle the callback function (eg. login callback).
     */
    DynamicOriginValidatorFunction dynamicLoginCallbackOriginValidator = nullptr;

    // JWT Validator and signer...
    std::shared_ptr<Mantids30::DataFormat::JWT> jwtValidator;
    std::shared_ptr<Mantids30::DataFormat::JWT> jwtSigner;

    std::shared_ptr<Mantids30::Runtime::Logs::AppLog> appLog = nullptr;
    std::shared_ptr<Mantids30::Runtime::Logs::RPCLog> rpcLog = nullptr;
    std::shared_ptr<Mantids30::Runtime::Logs::WebLog> webLog = nullptr;

    /**
     * @brief redirections HTTP 307 Redirections (Temporary Redirect), by example, you can use some path for URL shortening here.
     */
    std::map<std::string, std::string> redirections;

    /**
     * @brief Sets the shared pointer resource filter for the web session.
     *
     * Configures a filter for regular files that can be matched with the current
     * session and additional conditions. This allows for more fine-grained control
     * over which resources can be accessed during a session.
     *
     */
    std::shared_ptr<Mantids30::Server::WebRESTFul::ResourcesFilter> resourceFilter;


    bool debugResourceFilter = false;

    /**
     * @brief List of allowed origins for login requests.
     *
     * This set contains the origins that are permitted to initiate login requests. It is used to
     * ensure that only requests coming from specified trusted origins are processed for login,
     * enhancing security by preventing unauthorized cross-origin requests.
     */
    std::set<std::string> permittedLoginOrigins;

    /**
     * @brief loginCallbackAPIEndpointName The method name used for JWT Token absorption from the IAM.
     */
    std::string loginCallbackAPIEndpointName = "callback";

    Mantids30::Server::WebRESTFul::WebSocket::Config webSockets;

    /**
     * @brief useJSTokenCookie for RESTful server, JS Token cookie means that the JS will receive the JWT token that can be used for Header authentication via Cookie
     */
    bool useJSTokenCookie = false;

    /**
     * @brief allowFloatingClients Allow clients to change their IP Address...
     */
    bool allowFloatingClients = false;

    /**
     * @brief allowImpersonation if true, allow impersonations from admin's
     */
    bool allowImpersonation = false;

    /**
     * @brief allowImpersonationBetweenDifferentDomains
     */
    bool allowImpersonationBetweenDifferentDomains = false;

    /**
     * @brief autoloadResourcesFilter The resource filter will be overwritten by the resources.conf if present if this variable is on.
     */
    bool autoloadResourcesFilter = true;

    /**
     * @brief Sets the flag for formatted JSON output.
     *
     * Enables or disables formatted (pretty-printed) JSON output based on the provided value.
     */
    bool useFormattedJSONOutput = true;

    /**
     * @brief APIURLs path's where the API will be available
     */
    std::set<std::string> APIURLs = {"/api"};

    /**
     * @brief appName The application name (eg. IAM) identificator.
     */
    std::string appName;

    /**
     * @brief softwareName Software name for our API server
     */
    std::string softwareName;

    /**
     * @brief Sets the redirect path for 404 (Not Found) errors.
     *
     * Specifies the URL path to which users will be redirected when a 404 error occurs.
     */
    std::string redirectPathOn404 = "/";

    /**
     * @brief defaultLoginRedirect URL for login redirection called by /auth/login_redirect
     */
    std::string defaultLoginRedirect;

    /**
     * @brief List of allowed origins for API requests.
     *
     * This set contains the origins that are permitted to initiate API requests. It is used to
     * ensure that only requests coming from specified trusted origins are processed for API requests,
     * enhancing security by preventing unauthorized cross-origin requests.
     */
    std::set<std::string> permittedAPIOrigins;

    /**
     * @brief Sets the redirect path for failed login attempts.
     *
     * Specifies the URL path to which users will be redirected when a login attempt fails.
     *
     */
    std::string redirectLocationOnLoginFailed = "/";

    /**
     * @brief Sets the web server name for the HTTP header.
     *
     * Updates the server name that will be included in the HTTP response headers.
     */
    std::string webServerName;

    /**
     * @brief softwareVersion Set Software Version (to display in the API)
     */
    std::string softwareVersion;

    /**
     * @brief Sets the version number of the web server software. (to display in the API)
     *
     * This function sets the version number of the web server software. The version number is represented by three
     * integers: the major version, the minor version, and the subminor version. The subText parameter allows for a string
     * to be appended to the end of the version number, which can be used to provide additional information about the
     * version, such as a release code or build number.
     *
     * @param major The major version number.
     * @param minor The minor version number.
     * @param subminor The subminor version number.
     * @param subText A string to append to the end of the version number.
     *
     * @return void.
     */
    void setSoftwareVersion(const uint32_t major, const uint32_t minor, const uint32_t subminor, const std::string &subText);

    /**
     * @brief softwareDescription Set the software description (to be sent in the API)
     */
    std::string softwareDescription;

    /**
     * @brief Typedef for mapping paths to dynamic request handlers.
     *
     * Defines a type alias `DynamicRequestHandler` for the function pointer used to handle
     * dynamic HTTP requests. This alias can be used within a `std::map` to map
     * `std::string` keys (representing paths) to the corresponding handler functions.
     *
     * Each handler function takes the following parameters:
     * - `internalPath` (const std::string&): The internal path that matches the dynamic content path.
     * - `request` (HTTPv1_Base::Request*): Pointer to the HTTP request object.
     * - `response` (HTTPv1_Base::Response*): Pointer to the HTTP response object.
     * - `obj` (const std::shared_ptr<void>&): Optional user-defined object passed to the handler.
     * - `sessionInfo` (const Mantids30::Server::WebRESTFul::Sessions::SessionInfo*): Authentication context containing user session data.
     *
     * The handler returns a value of type `Mantids30::Protocol::HTTP::Status::Code` representing the
     * response status code.
     */
    using DynamicRequestHandler = Mantids30::Protocol::HTTP::Status::Code (*)(const std::string &internalPath,
                                                                    Mantids30::Protocol::HTTP::HTTPv1_Base::Request *request,
                                                                    Mantids30::Protocol::HTTP::HTTPv1_Base::Response *response,
                                                                    const std::shared_ptr<void> &obj,
                                                                    const Mantids30::Server::WebRESTFul::Sessions::SessionInfo *sessionInfo);

    struct DynamicRequestHandlerDef
    {
        DynamicRequestHandler handler = nullptr;
        std::shared_ptr<void> obj = nullptr;
        std::shared_ptr<RequestMatchExpression> matchExpression;
    };

    /**
     * @brief Dynamic routes in insertion order, including repeated paths.
     * The first matching path and optional expression handles the request.
     * Register routes with emplace_back(path, DynamicRequestHandlerDef{...}).
     */
    std::vector<std::pair<std::string, DynamicRequestHandlerDef>> dynamicRequestHandlersByRoute;

    /**
     * @brief Sets the document root path for serving web resources.
     *
     * This function sets the path to the document root directory, from which static web
     * resources will be served. It validates the provided path for read access and
     * optionally loads a resources filter configuration if configured to do so.
     * An empty value clears the configured document root.
     *
     * @param value A string representing the path to the document root directory.
     *
     * @return `true` if the path is successfully set and valid, `false` if the path
     * does not have read access.
     */
    bool setDocumentRootPath(const std::string &value);
    using StaticContentElement = Mantids30::Protocol::HTTP::HTTPv1_Server::StaticContentElement;

    /**
     * @brief Add or replace an owned memory resource before accepting requests.
     * @param path Public resource path.
     * @param content Bytes copied into shared storage.
     * @param contentType Optional MIME override; an empty value uses extension detection.
     * @param httpHeaders Optional response headers, subject to the regular resource filters.
     */
    void addStaticContentElement(const std::string &path, const std::string &content, const std::string &contentType = "",
                                 const std::map<std::string, std::string> &httpHeaders = {});
    /** @brief Return a snapshot of the configured memory resources and their response metadata. */
    std::map<std::string, StaticContentElement> getStaticContentElements();

    /**
     * @brief Adds an overlapped directory mapping for internal paths to filesystem paths.
     *
     * This function allows the application to define a mapping between an internal path
     * and a filesystem path. When a request is made to an internal path that matches one
     * of these mappings, the server will serve content from the corresponding filesystem path.
     *
     * @param internalPath The internal path used for routing (e.g., "/static").
     * @param fsPath The filesystem path to serve content from (e.g., "/var/www/static").
     *
     * @return true if the mapping was successfully added, false otherwise.
     */
    bool addOverlappedDirectory(std::string internalPath, std::string fsPath);
    /**
     * @brief Get the list of overlapped directories.
     *
     * Returns a const reference to the list of overlapped directory mappings.
     *
     * @return const std::list<std::pair<std::string, std::string>>& The list of overlapped directories.
     */
    [[nodiscard]] const std::list<std::pair<std::string, std::string>> &getOverlappedDirectories() const;

    [[nodiscard]] std::string getDocumentRootPath() const;
    [[nodiscard]] bool isDocumentRootPathAccesible() const;

private:
    /** @brief Remove PWA resources and settings while m_internalContentMutex is held. */
    void clearPWAStaticContent();

    std::optional<PWAConfig> m_pwaConfig; ///< Validated startup settings; disabled by default.

    /**
     * @brief Sets the document root path for serving files.
     *
     * Specifies the root directory path from which static files will be served.
     * This path is used as the base directory for handling incoming requests that
     * are mapped to file resources.
     */
    std::string m_documentRootPath;

    /**
     * @brief Map of overlapped directories for internal paths to filesystem paths.
     *
     * This map stores the mapping between internal paths (used for routing within the application)
     * and filesystem paths (where the actual files are stored). It allows serving static content
     * from specific filesystem locations under designated internal paths, enabling flexible content
     * delivery and directory structure management.
     */
    std::list<std::pair<std::string, std::string>> m_overlappedDirectories;

    std::map<std::string, StaticContentElement> m_staticContentElements;
    std::mutex m_internalContentMutex;
};

} // namespace Mantids30::Server::WebRESTFul
