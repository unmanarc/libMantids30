#include "pwa_config.h"

#include <boost/algorithm/string/predicate.hpp>
#include <boost/json.hpp>
#include <algorithm>
#include <regex>
#include <set>

using namespace Mantids30::Server::WebRESTFul;

namespace Mantids30::Server::WebRESTFul::Detail::PWA
{
/** @brief Accept unambiguous origin-relative paths without traversal or URL delimiters. */
static bool isLocalPath(const std::string &path)
{
    static const std::regex allowed(R"(^/[A-Za-z0-9/_~.\-]*$)");
    static const std::regex traversal(R"((^|/)\.{1,2}(/|$))");
    return std::regex_match(path, allowed) && path.find("//") == std::string::npos && !std::regex_search(path, traversal);
}

/** @brief Serialize a string as a JavaScript literal without interpolating script syntax. */
static std::string jsString(const std::string &value)
{
    return boost::json::serialize(boost::json::value(value));
}
} // namespace Mantids30::Server::WebRESTFul::Detail::PWA

bool PWAConfig::validate(std::string *error) const
{
    using namespace Detail::PWA;
    const auto fail = [error](const char *message)
    {
        if (error)
        {
            *error = message;
        }
        return false;
    };
    if (error)
    {
        error->clear();
    }
    if (name.empty())
    {
        return fail("PWA.Name must not be empty");
    }
    if (!isLocalPath(scope) || scope.back() != '/')
    {
        return fail("PWA.Scope must be a local directory path ending in '/'");
    }
    // A query or fragment is allowed on the launch URL, but never in routing paths.
    const std::string startPath = startURL.substr(0, startURL.find_first_of("?#"));
    if (!isLocalPath(startPath) || !boost::starts_with(startPath, scope))
    {
        return fail("PWA.StartURL must be a local URL within PWA.Scope");
    }
    const std::set<std::string> resourcePaths{manifestPath, serviceWorkerPath, registrationScriptPath};
    if (resourcePaths.size() != 3 || !std::all_of(resourcePaths.begin(), resourcePaths.end(), [](const std::string &path)
        { return isLocalPath(path) && path.back() != '/'; }))
    {
        return fail("PWA resource paths must be distinct local file paths");
    }
    const std::set<std::string> displays{"standalone", "minimal-ui", "fullscreen"};
    if (displays.count(display) == 0)
    {
        return fail("PWA.Display must be standalone, minimal-ui or fullscreen");
    }
    bool has192 = false;
    bool has512 = false;
    for (const auto &icon : icons)
    {
        if (!isLocalPath(icon.src) || icon.src.back() == '/' || resourcePaths.count(icon.src) != 0 || icon.type.empty() || icon.purpose.empty())
        {
            return fail("PWA icons must reference local image paths with a type and purpose");
        }
        has192 = has192 || icon.sizes == "192x192";
        has512 = has512 || icon.sizes == "512x512";
    }
    if (!has192 || !has512)
    {
        return fail("PWA.Icons must declare 192x192 and 512x512 images");
    }
    return true;
}

std::map<std::string, Mantids30::Protocol::HTTP::HTTPv1_Server::StaticContentElement> PWAConfig::createStaticContentElements() const
{
    using namespace Detail::PWA;
    using StaticContentElement = Mantids30::Protocol::HTTP::HTTPv1_Server::StaticContentElement;

    boost::json::array manifestIcons;
    for (const auto &icon : icons)
    {
        manifestIcons.emplace_back(boost::json::object{{"src", icon.src}, {"sizes", icon.sizes}, {"type", icon.type}, {"purpose", icon.purpose}});
    }
    StaticContentElement manifest;
    manifest.setData(boost::json::serialize(boost::json::object{
        {"id", scope}, {"name", name}, {"short_name", shortName.empty() ? name : shortName},
        {"description", description}, {"start_url", startURL}, {"scope", scope}, {"display", display},
        {"theme_color", themeColor}, {"background_color", backgroundColor}, {"icons", manifestIcons}}));
    manifest.contentType = "application/manifest+json";

    // No Cache Storage: authenticated pages and API responses retain normal network behavior.
    StaticContentElement worker;
    worker.setData(R"(self.addEventListener('install', (event) => {
    event.waitUntil(self.skipWaiting());
});
self.addEventListener('activate', (event) => {
    event.waitUntil(self.clients.claim());
});
)");
    worker.contentType = "application/javascript";
    worker.httpHeaders["Service-Worker-Allowed"] = scope;

    StaticContentElement registration;
    registration.setData(R"(if ('serviceWorker' in navigator && window.isSecureContext) {
    navigator.serviceWorker.register()" + jsString(serviceWorkerPath) + R"(, {
        scope: )" + jsString(scope) + R"(,
        updateViaCache: 'none'
    }).catch((error) => {
        console.error('PWA registration failed', error);
    });
}
)");
    registration.contentType = "application/javascript";

    return {{manifestPath, std::move(manifest)}, {serviceWorkerPath, std::move(worker)}, {registrationScriptPath, std::move(registration)}};
}
