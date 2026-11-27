# Building a Mantids30 Web Backend from Scratch

This tutorial creates a small HTTPS webapp using C++17, Mantids30,
uFastAuthD3, APISync, cookie JWT and MantidsLang.
Read [MANTIDSLANG-GUIDE.md](MANTIDSLANG-GUIDE.md) and follow
[WEBAPP-PROGRAMMING-STYLE.md](WEBAPP-PROGRAMMING-STYLE.md).

The complete bootstrap example uses **direct REST endpoints** and an in-memory
item collection. It intentionally has no database or separate worker service.
Items disappear on restart; choose storage, collection limits, stable IDs and
pagination before expanding it. Section 8 explains an optional FastRPC gateway architecture.

The C++ API matches the installed Mantids30 3.0.0 headers. Authentication hosts,
ports, credentials and certificates are deployment inputs, not automatically
created by the example. A successful compile does not validate a login deployment.

## 1. Define the contract first

Use application ID `EXAMPLE_WEB`, scopes `stats` and `control`, and roles
`EXAMPLE_READER` (stats) and `EXAMPLE_ADMIN` (stats + control).

| Route | Permission | Request | Successful result |
| --- | --- | --- | --- |
| `GET /api/v1/session` | Cookie JWT | No arguments | User, current CSRF value, remaining lifetime, version |
| `POST /api/v1/items.list` | Cookie JWT + stats | `{}` | Array of `{"title":"..."}` |
| `POST /api/v1/items.add` | Cookie JWT + control + CSRF | `{"title":"First item"}` | Created item |

Titles contain 1–200 bytes; the minimal contract permits whitespace-only titles.
Malformed JSON shape/title returns HTTP 400, bad CSRF returns 403. Cookie/scopes
are validated by the endpoint registry before the callback. Reads and successful
writes request `Cache-Control: no-store` through `APIReturn`; see the runtime
compatibility note below. A POST read endpoint uses a JSON-body convention; HTTP method alone does not determine whether a call mutates.

## 2. Create the project tree

```text
example_web/
├── CMakeLists.txt
├── src/main.cpp
├── etc/example_web/
│   ├── webserver.conf
│   ├── ca.crt                   # Trusted uFastAuthD3 CA, supplied separately
│   ├── server.crt               # HTTPS listener certificate
│   └── server.key
└── var/www/example_web/
    ├── global/assets/           # Add local UI assets as the frontend grows
    └── webroot/
        ├── resources.conf
        └── index.html
```

Start with the single translation unit below so all lifecycle and ownership
requirements are visible. When expanding, split it into `globals.h`, `main.cpp`,
`webserverimpl.{h,cpp}` and domain classes, using the responsibilities shown here.
Keep callbacks small; move domain validation, persistence and state into their owners.

### `CMakeLists.txt`

```cmake
cmake_minimum_required(VERSION 3.16)
project(example_web VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
include(GNUInstallDirs)
find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
find_package(Boost 1.75 REQUIRED COMPONENTS regex thread json)
add_executable(example_web src/main.cpp)
target_link_libraries(example_web PRIVATE Threads::Threads Boost::regex Boost::thread Boost::json)
foreach(component IN ITEMS
    Mantids30_Runtime_Service
    Mantids30_Runtime_Logs
    Mantids30_Core_Memory
    Mantids30_Core_Threads
    Mantids30_Core_Helpers
    Mantids30_Network_Sockets
    Mantids30_DataFormat_JSON
    Mantids30_Server_WebRESTFul
    Mantids30_ConfigBuilder_Server_WebRESTFul
    Mantids30_ConfigBuilder_Runtime_Logs
    Mantids30_Client_APISync)
    pkg_check_modules(${component} REQUIRED IMPORTED_TARGET ${component})
    target_link_libraries(example_web PRIVATE PkgConfig::${component})
endforeach()
install(TARGETS example_web RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY etc/example_web DESTINATION ${CMAKE_INSTALL_SYSCONFDIR}
    FILE_PERMISSIONS OWNER_READ OWNER_WRITE)
install(DIRECTORY var/www/example_web DESTINATION var/www)
```

The example's asset installation is relative to the prefix (`<prefix>/var/www`).
`CMAKE_INSTALL_PREFIX` does not relocate absolute install destinations. Keep
application destinations relative to the prefix and use `DESTDIR` for staging.

### `src/main.cpp`

```cpp
/** @file @brief Minimal authenticated Mantids30 web application. */
#include <Mantids30/Client/APISync/apisync.h>
#include <Mantids30/ConfigBuilder/Runtime_Logs/config_builder.h>
#include <Mantids30/ConfigBuilder/Server_WebRESTFul/config_builder.h>
#include <Mantids30/Network/Sockets/socket_tls.h>
#include <Mantids30/Runtime/Service/application.h>
#include <Mantids30/Runtime/Service/program_config.h>
#include <boost/algorithm/string/predicate.hpp>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>

using namespace Mantids30;
using namespace Server::WebRESTFul;
using namespace Protocol::HTTP;

namespace Example::WEB {
/** @brief Own service resources and the in-memory example collection. */
struct Globals
{
    inline static boost::property_tree::ptree config;
    inline static std::shared_ptr<Runtime::Logs::AppLog> appLog;
    inline static std::shared_ptr<Runtime::Logs::RPCLog> rpcLog;
    inline static std::unique_ptr<Engine> webServer;
    inline static std::mutex itemsMutex;
    inline static boost::json::array items;
};
} // namespace Example::WEB

using namespace Example::WEB;

namespace {
/**
 * @brief Return session metadata without allowing response caching.
 * @param request Cookie-authenticated request.
 * @return User, current CSRF value and remaining session lifetime.
 */
APIReturn sessionInfo(void *, const RESTful::RequestContext &request, Sessions::ClientDetails &)
{
    APIReturn result(boost::json::object{{"user", request.jwtToken->getSubject()},
                                       {"csrfToken", request.jwtToken->getJwtId()},
                                       {"maxAge", request.jwtToken->getExpirationTime() - time(nullptr)},
                                       {"version", "0.1.0"}});
    result.httpExtraHeaders["Cache-Control"] = "no-store";
    return result;
}

/**
 * @brief Copy the collection while holding its mutex.
 * @return An array of items; no mutable reference escapes the lock.
 */
APIReturn readItems(void *, const RESTful::RequestContext &, Sessions::ClientDetails &)
{
    boost::json::array snapshot;
    {
        std::lock_guard<std::mutex> lock(Globals::itemsMutex);
        snapshot = Globals::items;
    }
    APIReturn result(snapshot);
    result.httpExtraHeaders["Cache-Control"] = "no-store";
    return result;
}

/**
 * @brief Validate CSRF and append a bounded, nonempty title to the collection.
 * @param request Cookie-authenticated JSON request with a title member.
 * @return The appended item or HTTP 400/403 for invalid input or CSRF.
 * @note Items exist only in memory and disappear on restart.
 */
APIReturn addItem(void *, const RESTful::RequestContext &request, Sessions::ClientDetails &)
{
    if (request.jwtToken->getJwtId().empty()
        || request.clientRequest->headers.getOptionValueStringByName("X-CSRF-Token") != request.jwtToken->getJwtId())
    {
        return {Status::Code::S_403_FORBIDDEN, "invalid_csrf_token", "Refresh the session and try again"};
    }
    if (!request.inputJSON->is_object())
    {
        return {Status::Code::S_400_BAD_REQUEST, "invalid_request", "Expected a JSON object"};
    }
    const auto *title = request.inputJSON->as_object().if_contains("title");
    if (!title || !title->is_string() || title->as_string().empty() || title->as_string().size() > 200)
    {
        return {Status::Code::S_400_BAD_REQUEST, "invalid_title", "Title must contain 1 to 200 bytes"};
    }
    boost::json::object item{{"title", *title}};
    {
        std::lock_guard<std::mutex> lock(Globals::itemsMutex);
        Globals::items.push_back(item);
    }
    APIReturn result(item);
    result.httpExtraHeaders["Cache-Control"] = "no-store";
    return result;
}

/** @brief Connect startup, configuration and shutdown to Mantids30. */
class Main : public Runtime::Service::Application
{
public:
    /** @brief Register service arguments and enable the service lifetime wait. */
    void _initvars(int, char *[], Runtime::Service::Arguments::GlobalArguments *arguments) override
    {
        arguments->setInifiniteWaitAtEnd(true);
        arguments->softwareDescription = "Example Mantids30 web application";
        arguments->setVersion(0, 1, 0, "development");
        arguments->addCommandLineOption("Service", 'c', "config-dir", "Configuration directory", "/etc/example_web", Core::Memory::Abstract::Var::Type::STRING);
    }

    /** @brief Load secure INFO configuration before resolving relative paths. */
    bool _config(int, char *[], Runtime::Service::Arguments::GlobalArguments *arguments) override
    {
        Network::Sockets::Socket_TLS::prepareTLS();
        const auto configDirectory = std::filesystem::absolute(arguments->getCommandLineOptionValue("config-dir")->toString());
        const auto initialLog = ConfigBuilder::Runtime_Logs::Builder::createInitLog();
        const auto config = Runtime::Service::Config::Loader::loadSecureApplicationConfig(initialLog.get(), configDirectory.string(), "webserver.conf");
        if (!config)
        {
            return false;
        }
        Globals::config = *config;
        Globals::appLog = ConfigBuilder::Runtime_Logs::Builder::createAppLog(*config);
        Globals::rpcLog = ConfigBuilder::Runtime_Logs::Builder::createRPCLog(*config);
        std::filesystem::current_path(configDirectory);
        return true;
    }

    /** @brief Configure JWT, publish scopes and start the HTTPS listener. */
    int _start(int, char *[], Runtime::Service::Arguments::GlobalArguments *arguments) override
    {
        // Startup failures must release the application's service lifetime wait.
        arguments->setInifiniteWaitAtEnd(false);
        const char *apiKeyEnvironment = std::getenv("EXAMPLE_API_KEY");
        const std::string apiKey = apiKeyEnvironment ? apiKeyEnvironment : Globals::config.get<std::string>("Authentication.APIKey", "");
        const std::string appName = Globals::config.get<std::string>("Authentication.AppName", "EXAMPLE_WEB");
        const auto webConfig = Globals::config.get_child_optional("WebService");
        if (apiKey.empty() || boost::starts_with(apiKey, "REPLACEME") || appName.empty() || !webConfig || !webConfig->get_child_optional("APISync"))
        {
            Globals::appLog->log0(__func__, Runtime::Logs::CRITICAL, "Configure application credentials and WebService.APISync");
            return EXIT_FAILURE;
        }
        const std::map<std::string, std::string> variables{{"APIKEY", apiKey}, {"APP", appName}};
        Globals::webServer.reset(ConfigBuilder::Server_WebRESTFul::Builder::createRESTfulEngine(
            *webConfig, Globals::appLog, Globals::rpcLog, appName, "/var/www/example_web/webroot",
            ConfigBuilder::Server_WebRESTFul::REST_ENGINE_MANDATORY_SSL, variables));
        if (!Globals::webServer)
        {
            return EXIT_FAILURE;
        }
        Client::APISync::APISyncParameters syncParameters;
        syncParameters.loadFromInfoTree(webConfig->get_child("APISync"));
        const auto syncResult = Client::APISync::updateAccessControlContext(
            Globals::appLog.get(), &syncParameters, appName, apiKey,
            boost::json::parse(R"([{"id":"stats","description":"Read items"},{"id":"control","description":"Create items"}])"),
            boost::json::parse(R"([{"id":"EXAMPLE_READER","description":"Reader","scopes":["stats"]},{"id":"EXAMPLE_ADMIN","description":"Administrator","scopes":["stats","control"]}])"),
            boost::json::parse(R"([{"id":"LOGIN","description":"Example login","parentActivity":null}])"));
        if (!syncResult.is_object())
        {
            Globals::appLog->log0(__func__, Runtime::Logs::CRITICAL, "Access control synchronization failed");
            return EXIT_FAILURE;
        }
        auto endpoints = std::make_shared<RESTful::Endpoints>();
        endpoints->addEndpoint(Method::GET, "session", Security::JWT_COOKIE_AUTH, {}, nullptr, &sessionInfo);
        endpoints->addEndpoint(Method::POST, "items.list", Security::JWT_COOKIE_AUTH, {"stats"}, nullptr, &readItems);
        endpoints->addEndpoint(Method::POST, "items.add", Security::JWT_COOKIE_AUTH, {"control"}, nullptr, &addItem);
        Globals::webServer->config.appName = appName;
        Globals::webServer->config.setSoftwareVersion(0, 1, 0, "development");
        Globals::webServer->endpointsHandler[1] = endpoints;
        Globals::webServer->startInBackground();
        arguments->setInifiniteWaitAtEnd(true);
        return EXIT_SUCCESS;
    }

    /** @brief Destroy the engine while its loggers and callback state still exist. */
    void _shutdown() override
    {
        Globals::webServer.reset();
    }
};
} // namespace

/** @brief Run the application lifecycle and return its exit status. */
int main(int argc, char *argv[])
{
    Main application;
    return Runtime::Service::StartApplication(argc, argv, &application);
}
```

The service lifecycle is:

1. `_initvars` registers `--config-dir` and service lifetime settings.
2. `_config` prepares TLS, loads secure INFO configuration, initializes loggers
   and changes working directory so relative certificate paths resolve predictably.
3. `_start` requires credentials, constructs the engine/JWT configuration, publishes
   access control, attaches API version 1 and starts the listener in the background.
4. Startup failure disables the infinite wait and returns failure.
5. `_shutdown` destroys the engine while loggers/callback state remain alive.

`createRESTfulEngine` returns a raw owning pointer, immediately adopted by
`unique_ptr`. Callback context pointers passed to `addEndpoint` are borrowed;
this sample uses `nullptr`. The collection is copied while locked so response
serialization does not hold its mutex. Real applications must also define
bounded storage and orderly worker shutdown.

**Runtime compatibility:** the installed HTTP writer overrides the API callback's
`Cache-Control` extra header. The session response was observed as
`must-revalidate,no-cache,private`; dynamic MantidsLang HTML retained `no-store`.
Keep the callback's intended policy, but verify the final headers and address
the library response layer before relying on API `no-store`. In this runtime,
invalid/missing cookie authentication returns 403 and missing endpoint scopes
returns 401. See the [frontend API contract](MANTIDSLANG-GUIDE.md#browserapi-contract).

## 3. Configure HTTPS, JWT and identity proxies

Save this as `etc/example_web/webserver.conf` in **Boost INFO** format:

```text
Logs
{
    Debug false
    ShowDate true
    ShowColors true
}
Authentication
{
    AppName "EXAMPLE_WEB"
    APIKey "REPLACEME_APPLICATION_KEY"
}
WebService
{
    Listener_TLS
    {
        Protocol TLS
        ListenAddr "127.0.0.1"
        ListenPort 33200
        UseIPv6 false
        TLS
        {
            CertFile "server.crt"
            KeyFile "server.key"
        }
    }
    Logs
    {
        Dir "/opt/mantids/var/log/example_web"
        CreateDir true
        File "web.log"
    }
    ResourcesPath "/opt/mantids/var/www/example_web/webroot"
    OverlappedDirectories
    {
        /assets
        {
            Path "/opt/mantids/var/www/example_web/global/assets"
        }
    }
    APISync
    {
        APISyncHost "login.localhost"
        APISyncPort 7081
        UseTLS true
        ; Current compatibility: also specify the CA path on the parent block.
        PrivateCAPath "ca.crt"
        TLS
        {
            CheckTLSPeer true
            UsePrivateCA true
            PrivateCAPath "ca.crt"
        }
    }
    JWT
    {
        UseAPISync true
    }
    API
    {
        Origins "https://localhost:33200"
    }
    Threads
    {
        UseThreadPool false
        MaxConcurrentClients 128
    }
    Proxies
    {
        "/auth"
        {
            UseTLS true
            RemoteHost "login.localhost"
            RemotePort 7080
            TLS
            {
                CheckTLSPeer true
                UsePrivateCA true
                PrivateCAPath "ca.crt"
            }
            ExtraHeaders
            {
                "x-api-key" "%APIKEY%"
            }
        }
        "/login"
        {
            UseTLS true
            RemoteHost "login.localhost"
            RemotePort 8443
            TLS
            {
                CheckTLSPeer true
                UsePrivateCA true
                PrivateCAPath "ca.crt"
            }
            ExtraHeaders
            {
                "x-api-key" "%APIKEY%"
            }
            TransformCookiePath true
        }
    }
    Login
    {
        Origins "https://login.localhost:8443"
        RedirectURL "https://login.localhost:8443/?app=EXAMPLE_WEB&loggedIn=false"
    }
}
```

The listener/log/resource paths are a local-prefix example. Adjust them for the
actual source/install location. The main program changes directory to the config
directory; relative files resolve there. The builder substitutes `%APIKEY%` in
server-side proxy headers; do not put that key in browser assets.

In uFastAuthD3:

1. Create `EXAMPLE_WEB` and supply its key using `EXAMPLE_API_KEY` or the config file.
2. Allow application origin `https://localhost:33200`, redirect `https://localhost:33200/`
   and callback `https://localhost:33200/api/v1/callback`.
3. Supply the trusted identity-service CA as `ca.crt`; verify the configured hostnames
   match its certificates. The HTTPS listener certificate is a separate certificate.
4. Start the service so APISync publishes scopes/roles/LOGIN activity, then assign
   `EXAMPLE_READER` or `EXAMPLE_ADMIN` to the intended users.
5. Verify portal login, callback, cookie refresh and logout in the browser.

`JWT_COOKIE_AUTH` selects authentication for an endpoint. It does not register
an application, issue credentials, assign roles or provide CSRF protection by
itself. Keep API origins, login origins and portal registration consistent.

## 4. Add the resource policy

Save as `var/www/example_web/webroot/resources.conf`:

```json
[
  {
    "uriRegexs": ["^/resources\\.conf$", "^/includes(/.*)?$"],
    "actions": [{"type": "DENY"}]
  },
  {
    "uriRegexs": ["^/$", "^/index\\.html$"],
    "requireSession": true,
    "requiredScopes": ["stats"],
    "actions": [
      {"type": "PROCESS_AS", "mode": "MANTIDSLANG"},
      {"type": "ACCEPT"}
    ]
  },
  {
    "uriRegexs": ["^/$", "^/index\\.html$"],
    "requireSession": true,
    "actions": [{"type": "DENY"}]
  },
  {
    "uriRegexs": ["^/assets/.*$"],
    "requireSession": true,
    "actions": [{"type": "ACCEPT"}]
  },
  {
    "uriRegexs": ["^/login(/.*)?$"],
    "actions": [{"type": "ACCEPT"}]
  },
  {
    "uriRegexs": ["^/.*$"],
    "disallowSession": true,
    "actions": [{"type": "REDIRECT", "location": "/auth/retokenize/"}]
  },
  {
    "uriRegexs": ["^/.*$"],
    "actions": [{"type": "DENY"}]
  }
]
```

File rules protect pages/assets. API security is registered separately in C++.
Configured dynamic/proxy routes are handled by the engine before regular-file
processing; a file policy is not a substitute for upstream proxy authorization.
Add explicit editor allow/deny pairs before broad page rules as the app grows.

## 5. Add a minimal browser page

Save as `var/www/example_web/webroot/index.html`. This self-contained bootstrap
page uses browser APIs and the platform's auth helper. As the interface grows, compose application-owned layout fragments as described
in the frontend guide.

```html
<!doctype html>
<html lang="en">
<head>
    <meta charset="utf-8">
    <meta name="viewport" content="width=device-width, initial-scale=1">
    <title>Example items</title>
    <script src="/auth/assets/js/auth.js"></script>
</head>
<body>
    <h1>Items for {{#print_htmlescaped[$session.user]!}}</h1>
    <button type="button" id="refresh-items">Refresh</button>
    <button type="button" onclick="logout()">Sign out</button>
    <p id="status" role="status" aria-live="polite">Loading…</p>
    <ul id="items"></ul>
    {{#foreach [$session.scopes as scope]}}{{#if [IS_EQUAL($scope,"control")]}}
    <form id="item-form">
        <label for="item-title">Title</label>
        <input id="item-title" name="title" required maxlength="200">
        <button type="submit">Add item</button>
    </form>
    {{/if}}{{/foreach}}
    <script>
    "use strict";
    const status = document.getElementById("status");

    /** @brief Decode a successful JSON response or expose its public error. */
    async function readResponse(response) {
        const result = await response.json();
        if (!response.ok) {
            throw new Error(result.message || "Request failed");
        }
        return result;
    }

    /** @brief Reload item text without interpreting titles as HTML. */
    async function loadItems() {
        status.textContent = "Loading…";
        const response = await fetch("/api/v1/items.list", {
            method: "POST",
            credentials: "same-origin",
            headers: {"Content-Type": "application/json"},
            body: "{}"
        });
        const items = await readResponse(response);
        const list = document.getElementById("items");
        list.replaceChildren();
        for (const item of items) {
            const row = document.createElement("li");
            row.textContent = item.title;
            list.appendChild(row);
        }
        status.textContent = items.length ? `${items.length} items` : "No items yet";
    }

    /** @brief Refresh the list and display transport failures. */
    async function refreshItems() {
        try {
            await loadItems();
        } catch (error) {
            status.textContent = error.message;
        }
    }

    document.getElementById("refresh-items").addEventListener("click", refreshItems);
    const form = document.getElementById("item-form");
    if (form) {
        form.addEventListener("submit", async event => {
            event.preventDefault();
            const button = form.querySelector("button[type=submit]");
            button.disabled = true;
            try {
                // Always obtain the CSRF value for the current platform cookie.
                const session = await readResponse(await fetch("/api/v1/session", {
                    credentials: "same-origin", cache: "no-store"
                }));
                await readResponse(await fetch("/api/v1/items.add", {
                    method: "POST",
                    credentials: "same-origin",
                    headers: {"Content-Type": "application/json", "X-CSRF-Token": session.csrfToken},
                    body: JSON.stringify({title: document.getElementById("item-title").value})
                }));
                form.reset();
                await loadItems();
            } catch (error) {
                status.textContent = error.message;
            } finally {
                button.disabled = false;
            }
        });
    }
    refreshItems();
    </script>
</body>
</html>
```

HTML `maxlength` counts browser string units; the backend byte limit remains
canonical for UTF-8. The browser check does not replace server validation. A token
refresh between fetching the session and submitting a write can still cause a
safe CSRF rejection; show the error and let the user retry rather than replaying
writes automatically.

## 6. Build and run

Requires CMake 3.16+, C++17 compiler, pkg-config, Boost 1.75+ JSON/regex/thread and
installed libMantids30 (including its OpenSSL/runtime dependencies). Replace `/opt/mantids` and `/path/to/builds/example_web` with your installation
prefix and external build directory. From the new project's root:

```bash
export PKG_CONFIG_PATH="/opt/mantids/share/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
cmake -S . -B /path/to/builds/example_web \
    -DCMAKE_PREFIX_PATH=/opt/mantids \
    -DCMAKE_INSTALL_PREFIX=/opt/mantids \
    -DCMAKE_BUILD_TYPE=Debug -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
cmake --build /path/to/builds/example_web -j 4
```

For a source-tree run, change `ResourcesPath` and the `/assets` mapping in the
example config to absolute paths inside the new checkout. For a prefix install,
the supplied paths match the CMake destinations. Review installation first:

```bash
DESTDIR=/tmp/example-web-stage cmake --install /path/to/builds/example_web
```

For local development only, create a listener certificate from the project root:

```bash
openssl req -x509 -newkey rsa:2048 -nodes \
    -keyout etc/example_web/server.key -out etc/example_web/server.crt \
    -days 7 -subj /CN=localhost -addext subjectAltName=DNS:localhost,IP:127.0.0.1
chmod 600 etc/example_web/webserver.conf etc/example_web/server.key
```

Supply the separate uFastAuthD3 CA file and actual application key before running.
Trust the local listener certificate for browser testing. Do not replace the
upstream CA with the listener certificate or disable upstream TLS verification.

```bash
# Set EXAMPLE_API_KEY in the environment using the application's real key.
LD_LIBRARY_PATH="/opt/mantids/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
    /path/to/builds/example_web/example_web --config-dir "$PWD/etc/example_web"
```

Open `https://localhost:33200/`. The anonymous page request redirects through
`/auth/retokenize/`. After real login, the callback establishes the cookie session.
For an actual installation, provision secrets/certificates deliberately rather
than overwriting existing configuration with sample files.

## 7. Verify the contract

Use an APISync fixture and test JWTs only inside an isolated test environment,
with an application-specific integration harness. Do not replace deployed
identity validation with a fixture. Check:

| Scenario | Expected behavior |
| --- | --- |
| Missing/expired/wrong-application cookie | API rejects; anonymous page redirects |
| Ordinary authenticated user without stats | Page/list denied |
| Stats-only user | List succeeds; create form absent; direct create denied |
| Stats + control user, valid current CSRF | Create succeeds and next list includes title |
| Missing/wrong/stale CSRF | HTTP 403, collection unchanged |
| Non-object body, missing/non-string/oversized title | HTTP 400, collection unchanged |
| HTML/script-like title | Displayed as text in the browser |
| Process restart | Collection becomes empty, as documented |
| Identity portal deployment | Login/callback/refresh/logout work with real uFastAuthD3 |

Capture actual HTTP statuses and rendered output, not just JS source patterns.
Build the fixture for `EXAMPLE_WEB` and the direct routes. It should launch the
real executable with temporary configuration, TLS keys and isolated ports,
then stop the process and remove temporary files even on failure.

## 8. Optional FastRPC gateway

Use a gateway when domain work belongs to separate services. Design explicit
HTTP read/write endpoints, a target allowlist and fixed server-side RPC namespace
prefixes. Names such as `remote.stats`, `remote.control`, `stats.` and `control.`
are application conventions; the library does not create them automatically.

Register methods with `FastRPC1::addMethod`. A callback has this signature:

```cpp
/** @brief Return an example collection through an internal read method. */
boost::json::value statItems(const std::shared_ptr<void> &,
                            const std::string &,
                            const boost::json::value &,
                            const std::shared_ptr<void> &,
                            const std::string &)
{
    return boost::json::array{boost::json::object{{"title", "Example item"}}};
}
```

For a registry owned by the application:

```cpp
rpc.addMethod("stats.Items", {&statItems, nullptr});
```

Use `runLocalRPCMethod` for local dispatch or `runRemoteRPCMethod` for connected
services. Create and authenticate TLS connections before `processConnection`.
Define credential exchange and service identity mapping as part of the application
protocol: FastRPC does not automatically supply browser-user authorization.
Keep callback context alive until the registry and in-flight calls are finished.

A gateway must validate target, bare method name and payload shape, derive its
read/write namespace from the authenticated endpoint, and check CSRF before
mutations. Never accept an arbitrary complete RPC method or unrestricted target
from the browser. Define how transport failures and domain errors map to HTTP.
If separate services are unnecessary, use the direct REST example above.

## 9. Expand into a maintainable app

Move domain state into classes, define persistence/error/ID contracts, add bounded
collections and meaningful tests, and build application-owned layout and transport
helpers. Keep secrets in configuration/environment and validate filesystem paths
before persistence. See the
[agent style contract](WEBAPP-PROGRAMMING-STYLE.md#agent-handoff-contract).

## Example validation scope

The CMake/C++ bootstrap was compiled and linked against Mantids30 3.0.0.
An isolated HTTPS/APISync fixture checked startup, cookie authentication, scopes,
CSRF, malformed input, item creation/listing, reader/writer rendering, expression
restrictions and resource policy. This does not validate a new deployment's
identity portal, certificates or visual browser behavior. Repeat those checks
for each new application and installed library version.
