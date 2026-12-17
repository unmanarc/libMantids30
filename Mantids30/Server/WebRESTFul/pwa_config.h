#pragma once

#include <Mantids30/Protocol/HTTP/httpv1_server.h>
#include <map>
#include <string>
#include <vector>

namespace Mantids30::Server::WebRESTFul {

/** @brief Manifest and generated resource settings for an installable web application. */
class PWAConfig
{
public:
    /** @brief Public image resource advertised in the web app manifest. */
    struct Icon
    {
        std::string src;
        std::string sizes;
        std::string type = "image/png";
        std::string purpose = "any";
    };

    std::string name; ///< Required application name.
    std::string shortName; ///< Defaults to name when empty.
    std::string description;
    std::string startURL = "/";
    std::string scope = "/"; ///< Origin-relative directory ending in '/'.
    std::string display = "standalone";
    std::string themeColor = "#ffffff";
    std::string backgroundColor = "#ffffff";
    std::string manifestPath = "/manifest.webmanifest";
    std::string serviceWorkerPath = "/service-worker.js";
    std::string registrationScriptPath = "/pwa-register.js";
    std::vector<Icon> icons = {{"/icons/icon-192.png", "192x192"}, {"/icons/icon-512.png", "512x512"}};

    /**
     * @brief Validate local paths, scope, display mode and required icon declarations.
     * @param error Optional destination for an English diagnostic, cleared on success.
     * @return false for invalid settings; referenced image files are not checked.
     */
    [[nodiscard]] bool validate(std::string *error = nullptr) const;

    /**
     * @brief Generate the manifest, worker and registration script as owned memory resources.
     * @return Static entries keyed by public path, including MIME types and worker scope header.
     * @note Validate the settings before registering the returned entries with the server.
     */
    [[nodiscard]] std::map<std::string, Mantids30::Protocol::HTTP::HTTPv1_Server::StaticContentElement> createStaticContentElements() const;
};

} // namespace Mantids30::Server::WebRESTFul
