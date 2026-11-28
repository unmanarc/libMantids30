# Programming Style for New Mantids30 Web Applications

Use these conventions when creating an application with libMantids30. They are
an application starter style, not a claim that every library module or consuming
project uses identical formatting. Follow an existing project's explicit rules
when extending it. Read [MANTIDSLANG-GUIDE.md](MANTIDSLANG-GUIDE.md) and
[BACKEND-GUIDE.md](BACKEND-GUIDE.md) for syntax and a complete service example.

## Architecture

Use C++17, Mantids30 configuration builders/lifecycle, Boost JSON, server-rendered
MantidsLang and a JSON API. Plain JavaScript is sufficient; local jQuery/Bootstrap
can be added when useful. UI libraries, routes, scopes, layouts, CSS classes and
browser helper functions belong to the new application and are not MantidsLang APIs.

Keep networking, TLS, RPC, queues and expressions on the library's existing
facilities. Choose direct REST callbacks for a single service. Introduce a
FastRPC gateway when separate domain services justify it, with explicit target
allowlists and server-selected namespaces.

## Working method

- Write source, comments, identifiers, UI text and documentation in English.
- Inspect installed headers and implementation before relying on a library API.
- During planning, prepare the actual snippets to insert during implementation.
- Use `git mv` for tracked moves within a repository.
- Use braces for every control-flow body, including single statements.
- Prefer fitting standard/Boost algorithms, predicates, classification and parsing utilities over manual loops; preserve protocol ASCII and locale semantics.
- Document functions with Doxygen and explain non-obvious internal behavior.
- Choose an external build directory and explicit dependency/install prefixes.
- Keep changes focused and report only checks actually performed.

## C++ naming and formatting

Use four spaces and no tabs. Put function/class/control-flow opening braces on
the next line; namespace braces stay on the namespace line, with unindented
contents. Use `Type *pointer` and `const Type &reference`. Set the application's
formatter configuration explicitly rather than assuming a library checkout
provides the consumer's formatting rules.

Types use `PascalCase`; operations, parameters, locals and members use
`lowerCamelCase`. Treat acronyms as words in new identifiers. Preserve library
spelling, including `_initvars`, `_config`, `_start`, `_shutdown` and
`setInifiniteWaitAtEnd`. Use meaningful names and units such as `timeoutMs`.
Constants/macros use `UPPER_SNAKE_CASE`. Keep published JSON fields, configuration
keys and RPC names stable once they form a contract.

Headers use `#pragma once`, declare contracts and include their dependencies.
Definitions belong in `.cpp`; source-only helpers belong in anonymous namespaces.
Group public operations, private helpers and state in that order. Prefer `const`,
`nullptr`, `override`, RAII and explicit ownership.

```cpp
/** @brief Hold a collection behind a mutex and expose independent snapshots. */
class ItemStore
{
public:
    /** @brief Copy the collection while holding its mutex. @return Independent snapshot. */
    boost::json::array getItems() const;

private:
    mutable std::mutex itemsMutex;
    boost::json::array items;
};

boost::json::array ItemStore::getItems() const
{
    std::lock_guard<std::mutex> lock(itemsMutex);
    return items;
}
```

Include `<boost/json.hpp>` and `<mutex>` for the snippet. Document declared
functions in headers and source-only helpers/lifecycle hooks beside definitions.
Use `@param`, `@return`, `@pre`, `@note` and `@tparam` where useful. Describe
ownership, borrowed lifetimes and lock requirements. Internal comments explain
why a decision matters, rather than restating assignments.

## Ownership and concurrency

Own the engine with `unique_ptr`; use `shared_ptr` only for actual shared
ownership. Callback `void *` state is borrowed and must outlive the registry and
all in-flight calls. Do not pass pointers to startup stack locals as lasting context.

Name mutexes after their protected state. Copy snapshots while locked; serialize,
log and perform network/slow OS operations after unlocking. Define lock order
when needed. Workers need wakeup, shutdown and join behavior.

When using `Core::Threads::Safe::Queue`, retain a producer's `unique_ptr` until
push succeeds, then release ownership. Adopt popped pointers immediately.
Borrowed references must not acquire another owner.

Specify whether mutations change runtime state, durable configuration or both.
Expose save/reload requirements clearly. Define collection limits, stable IDs,
pagination and restart behavior before expanding an in-memory demonstration.

## Dependency ownership

libMantids30 provides the web engine and local JWT builders. uFastAuthD3 provides
and installs the external `uFastAuthD3_APISync` client, its headers and remote JWT
builder. Link the installed pkg-config module explicitly when using remote
validation/publication; do not assume the web engine downloads validation keys.
See the [backend integration](BACKEND-GUIDE.md#optional-remote-jwt-validation-with-ufastauthd3-apisync).

## REST, authentication and validation

Register endpoint authentication and scopes explicitly. `JWT_COOKIE_AUTH` does
not register identity-provider applications, assign users or add CSRF checks.
For cookie writes, validate the current session-bound CSRF value before mutation.
Keep credentials and tokens out of browser storage, payload logs and public errors.

Validate JSON shapes, required fields, bounds, identifiers and filesystem paths
before domain operations. Do not let defaults silently accept malformed required
input. Prefer `std::from_chars` and suitable Boost utilities to handwritten parsers.
Preserve ASCII-only protocols; locale-sensitive `std::isalnum` is not an ASCII
allowlist. Convert characters to `unsigned char` for appropriate `<cctype>` use.

Use `APIReturn` for HTTP responses. Define domain-error mapping deliberately;
HTTP 200 need not mean a domain operation succeeded. Check actual authentication
status codes and final cache headers against the installed runtime, as described
in the [frontend contract](MANTIDSLANG-GUIDE.md#browserapi-contract).

Use structured Mantids30 logging with severity and useful request correlation.
Include operation, service and elapsed time where helpful, without secrets or
sensitive payloads.

## Templates and browser code

Keep pages in `webroot`, denied server-only fragments in `webroot/includes`, and
local static assets in a separately mapped asset tree. Use absolute asset URLs.
Compose application-owned headers/footers one level deep; preserve the renderer's
context/include limitations. Define page initialization explicitly rather than
assuming a particular global helper exists.

Escape server text with `print_htmlescaped`; use `textContent` or `.text()` for
browser data. Compare scopes exactly. Hiding controls supplements server-side
file and API authorization; it never replaces it. Protect editor URLs with
ordered allow/deny pairs before broad page rules.

For new JavaScript use strict mode, four spaces, same-line braces, semicolons,
double-quoted strings, `const` by default and `let` for reassignment. Use
`lowerCamelCase`, strict equality and documented functions. Preserve 64-bit IDs
as decimal strings rather than JavaScript numbers.

Create one shared request helper appropriate to the application's actual route
contract. It should serialize JSON, fetch current CSRF for writes, expose errors
and restore pending UI state. Bind events once; make data-loading functions
repeatable. Do not automatically retry non-idempotent writes.

## UI conventions

Choose and document the application's own design tokens, shell and navigation.
Reuse components within that app rather than duplicating request status, dialogs
or forms. Keep vendor files local if deployment must avoid CDN dependencies;
pin versions and retain licenses.

Use semantic headings/tables, associated labels, native form validation,
keyboard submission, visible focus and accessible names on icon-only controls.
Distinguish loading, failed, empty and filtered-empty states. Show useful request
feedback and disable repeated submission during writes. Test narrow layouts.

If polling is needed, prevent overlapping cycles, pause hidden tabs, back off
on errors and discard obsolete results. Distinguish response completion from
the freshness of the underlying measurements.

## Verification

Build the new app with explicit CMake prefix/install paths and an external build
directory. Validate snippets/configuration, then exercise the real executable
with temporary TLS keys and an isolated identity fixture. Add meaningful domain
checks where behavior warrants them.

Test anonymous/invalid sessions, ordinary users without scopes, readers, writers,
missing/stale CSRF, malformed input, direct editor access, disconnected services,
empty data, untrusted text and persistence across restart. Verify final HTTP
headers and rendered output rather than relying only on source-pattern checks.

An identity fixture does not verify deployed login, callback, refresh or logout.
Test those with the actual provider; review visual/responsive/keyboard behavior
in a browser. Do not introduce another application's test paths or fixtures as
though they were shipped by the library.

## Agent handoff contract

Report changed behavior, routes/data contracts, permission and persistence
choices, checks run and remaining limitations. Label illustrative methods/routes
that still need implementation. Distinguish syntax checks, real-service fixtures
and live browser/identity-provider verification.
