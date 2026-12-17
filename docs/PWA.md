# Progressive web apps with WebRESTFul

WebRESTFul can generate a web app manifest, a service worker and a registration
script. PWA support is disabled by default. Configure it before starting the
engine's acceptors.

## Configure in C++

```cpp
#include <Mantids30/Server/WebRESTFul/engine.h>
#include <Mantids30/Server/WebRESTFul/pwa_config.h>

using namespace Mantids30::Server::WebRESTFul;

/** @brief Enable PWA metadata before starting the web server. */
bool configurePWA(Engine &engine, std::string &error)
{
    PWAConfig pwa;
    pwa.name = "Example application";
    pwa.shortName = "Example";
    pwa.description = "Example web application";
    pwa.themeColor = "#123456";
    pwa.backgroundColor = "#ffffff";
    pwa.icons = {{"/icons/icon-192.png", "192x192"},
                 {"/icons/icon-512.png", "512x512"}};
    return engine.config.setAsPWA(pwa, &error);
}
```

`setAsPWA` returns `false` with an optional diagnostic for invalid settings and
preserves the previous configuration. Successful calls generate the three
resources once and register them through the in-memory static content mechanism,
including their MIME types and response headers. They replace entries at the
configured paths. `getPWAConfig()` returns the active settings or `nullptr`.
`disablePWA()` removes the generated resources; it does not unregister
service workers already installed in browsers. These methods configure startup
state and must not run concurrently with requests.

When the service starts through `startInBackground()`, the application logger
emits an `INFO` message in the `PWA` module if PWA is enabled. It includes the
name, effective short name, display mode, start URL, scope, generated resource
paths and icon count. This applies to both direct configuration and the builder,
using the logger assigned to `engine.config.appLog` at startup.

## Configure through the builder

Place a `PWA` block inside the same general web configuration subtree passed to
`Builder::createRESTfulEngine`, alongside `ResourcesPath`, `API` and `Threads`:

```text
WebService
{
    ; Existing listeners, logs and other web settings go here.
    PWA
    {
        Enabled true
        Name "Example application"
        ShortName "Example"
        Description "Example web application"
        StartURL "/"
        Scope "/"
        Display "standalone"
        ThemeColor "#123456"
        BackgroundColor "#ffffff"
        ManifestPath "/manifest.webmanifest"
        ServiceWorkerPath "/service-worker.js"
        RegistrationScriptPath "/pwa-register.js"
        Icons
        {
            Small
            {
                Src "/icons/icon-192.png"
                Sizes "192x192"
                Type "image/png"
                Purpose "any"
            }
            Large
            {
                Src "/icons/icon-512.png"
                Sizes "512x512"
                Type "image/png"
                Purpose "any"
            }
        }
    }
}
```

Every option supports the builder's configuration variable substitution.
`Enabled` defaults to `false`; `Name` defaults to the builder's service name.
An empty `ShortName` uses `Name`. Other defaults match the block above, except
that `Description` is empty and `ThemeColor` is `#ffffff`. Omitting `Icons` uses
the two PNG paths shown above. Entries inside `Icons` can have any names; each
requires `Src` and `Sizes`, with `Type` defaulting to `image/png` and `Purpose`
defaulting to `any`. An invalid enabled configuration makes the builder return
`nullptr` and log a diagnostic.

## Connect the HTML and supply icons

Add these elements to the `<head>` of each application entry page, including
pages rendered through MantidsLang or HTMLIEngine:

```html
<link rel="manifest" href="/manifest.webmanifest">
<meta name="theme-color" content="#123456">
<script src="/pwa-register.js" defer></script>
```

The server does not rewrite HTML. Use the configured paths in these tags if
you change the defaults. Supply actual public icon images at the declared
paths, including 192x192 and 512x512 declarations. PWA configuration validates
the declarations but does not generate or inspect the image files. Ensure
your resource filters permit access to the icons and your Content Security
Policy permits the manifest, registration script, images and worker.

Installation requires HTTPS, with local development exceptions such as
`localhost`. Browser installation support and prompts vary. See
[MDN's installability guide](https://developer.mozilla.org/en-US/docs/Web/Progressive_web_apps/Guides/Making_PWAs_installable).

## Routes, scope and network behavior

The default resource paths are `/manifest.webmanifest`, `/service-worker.js` and
`/pwa-register.js`. They use the regular static content resolver, HTTP method
handling, content ETags and `Cache-Control` revalidation. There is no separate
PWA request handler. Memory resources work without a filesystem document root.

Application checks, redirections, API routes and dynamic routes retain their
normal precedence. Resource filters apply to PWA files as they do to other
static content, and can restrict access or override response headers. Permit
public access to the generated resources and icons for installation.

Paths are origin-relative and use ASCII letters, digits, `/`, `_`, `~`, `.`,
and `-`. Traversal segments, repeated slashes and encoded paths are rejected.
The three generated resource paths must be distinct file paths. `Scope` must
end in `/`, and `StartURL` must be within it; only `StartURL` may include a
query or fragment. `Display` accepts `standalone`, `minimal-ui` or `fullscreen`.
The manifest uses `Scope` as its stable application `id`.

For a subdirectory deployment, set `Scope` to `/app/` and `StartURL` to
`/app/` or a page beneath it, and adjust the HTML resource paths as needed.
`Service-Worker-Allowed` explicitly permits the configured scope even when
the worker script lives in another directory.

The generated service worker activates and claims clients without intercepting
fetches or using Cache Storage. The application retains its normal network
behavior, including authenticated API responses. This supplies installation
metadata and worker registration; offline pages, offline data and push
notifications require application-specific implementation.
