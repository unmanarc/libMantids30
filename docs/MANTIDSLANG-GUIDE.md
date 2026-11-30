# MantidsLang Guide for New Web Applications

Use this guide to build server-rendered HTML interfaces with libMantids30 3.0.0.
Read [BACKEND-GUIDE.md](BACKEND-GUIDE.md) for a complete service and
[WEBAPP-PROGRAMMING-STYLE.md](WEBAPP-PROGRAMMING-STYLE.md) for application conventions.
Names such as `example_web`, `stats` and `control` are example application choices,
not built-in library routes or required scope names.

## Architecture

The WebRESTFul engine serves files, applies resource rules, renders MantidsLang
and dispatches registered REST endpoints. Templates compose the HTML shell and
permission-dependent controls. Browser JavaScript fetches application data as JSON.
A new app can use plain browser APIs or local jQuery/Bootstrap assets; those UI
libraries are optional and are not supplied automatically by MantidsLang.

```text
example_web/
├── src/
├── etc/example_web/webserver.conf
└── var/www/example_web/
    ├── global/assets/            # Local JS, CSS, images and vendor licenses
    └── webroot/
        ├── resources.conf
        ├── index.html
        ├── includes/layout/
        └── mods/items/
```

Set `ResourcesPath` to `webroot` and map `/assets` to `global/assets` using
`OverlappedDirectories`. Use absolute browser URLs so nested pages work.
Keep npm metadata, tooling and `node_modules` outside served directories.
If using npm for vendor copies, pin dependencies and retain their licenses.

## Implementation references

Paths below are relative to the libMantids30 repository root:

- `Mantids30/Scripting/MantidsLang/`: tokenizer and renderer.
- `Mantids30/Scripting/JSONExprEval/`: expression parsing and evaluation.
- `Mantids30/Server/WebRESTFul/apiserver_clienthandler_filehandling.cpp`: template context.
- `Mantids30/Server/WebRESTFul/resourcesfilter.cpp`: resource rules.

Check installed binaries as well as source when upgrading; source comments can
contain obsolete syntax examples.

## Language grammar

Self-closing commands end in `!`:

```html
{{#print_htmlescaped[$session.user]!}}
{{#render[/includes/layout/inc.header.html]!}}
```

Blocks require whitespace between the command and its bracketed argument and a
matching closing command:

```html
{{#foreach [$session.scopes as scope]}}
    {{#if [IS_EQUAL($scope,"control")]}}
        <button type="button">Save</button>
    {{/if}}
{{/foreach}}
```

Use those exact forms: self-closing action names touch `[`, whereas block names
are separated from `[` by whitespace. JSON paths start with `$`. Include paths
are literal filenames and do **not** start with `$`.

The tokenizer scans `{{ ... }}` while respecting quoted strings and JSON object
braces. Output arguments support JSON paths, JSON literals and registered native
function calls. Assignments, template-defined functions, template inheritance
and `else` tags are not supported.
Invalid tags/missing values can produce empty output without a browser error;
inspect the rendered HTTP response when debugging.

### Output and includes

| Command | Behavior |
| --- | --- |
| `{{#print_htmlescaped[$path]!}}` | Escapes text for HTML; complex values become escaped JSON |
| `{{#print_raw[$path]!}}` | Converts the value to a string without HTML escaping |
| `{{#print_json[$path]!}}` | Writes raw JSON without HTML escaping |
| `{{#include_raw[/path/file.html]!}}` | Copies file bytes without interpreting tags |
| `{{#render[/path/file.html]!}}` | Opens the file and interprets its tags |

Use `print_htmlescaped` for identity and other untrusted HTML text. Raw JSON is
not safe inside HTML, including `<pre>` or `<script>`, when values can contain
HTML delimiters. HTML escaping is also not JavaScript-string or URL validation.
Keep untrusted data out of inline JavaScript; use `textContent` or jQuery `.text()`.

`render` concatenates the configured document root and the literal path. Direct
HTTP denial of `/includes` does not prevent server-side rendering. Never derive
an include filename from request data.

**Current include limitations:** `render` creates another parser with the shared
root JSON context, not a copy of a `foreach` iteration's local context. It also
does not propagate the document-root setting to that parser. Keep layout
includes one level deep, invoked from the page itself; do not rely on nested
includes or passing loop variables into a partial. Missing include files are
silently skipped. These are implementation limitations, not a parameterized
component system.

### JSON context

| Path | Value |
| --- | --- |
| `$session.isActive` | Whether the request has an active session |
| `$session.user`, `$session.domain` | Authenticated identity |
| `$session.roles`, `$session.scopes` | Arrays of role and scope IDs |
| `$session.isImpersonation`, `$session.halfID` | Impersonation flag and session half-ID |
| `$session.impersonator` | Impersonating user, when applicable |
| `$client.tlsCN`, `$client.ip`, `$client.userAgent` | Request client metadata |
| `$server.unixTime` | Current Unix time in seconds |
| `$script.fullpath`, `$script.relativePath` | Requested page paths |
| `$request.get`, `$request.post` | HTTP variable maps supplied by the engine |
| `$software.version`, `$software.name`, `$software.description` | Engine software metadata |

Authenticated fields need not exist on anonymous requests. The backend can
extend session information, but arbitrary collections are not automatically
added to this context: fetch application data over REST. Set software
name/description explicitly if a new app displays them; setting a version alone
does not populate every metadata field.

### Dynamic JSON keys and indices

Use another context value inside brackets to select an object member:

```json
{
  "computerdescription": {"192.0.2.1": "Office PC", "192.0.2.2": "Server"},
  "computerip": "192.0.2.1"
}
```

```html
{{#print_htmlescaped[$computerdescription[$computerip]]!}}
```

This prints `Office PC`. The selector is resolved against the current JSON
context. Its string value is used as a literal object key, so dots in an IP
address do not become path separators. Nested selector paths such as
`$computerdescription[$computer.ip]` work as well.

The same syntax works in output commands, `foreach` collection paths and
condition operands. Inside a loop, selectors can refer to the loop variable:

```html
{{#foreach [$computers as computer]}}
    {{#print_htmlescaped[$computerdescription[$computer.ip]]!}}
{{/foreach}}
```

Selectors can themselves contain dynamic access, as in
`$computerdescription[$addresses[$selection]]`. Further access can follow a
selection: `$details[$computerip].name`. A nonnegative JSON integer selects an
array element, for example `$computers[$index].ip`; strings are object keys and
are not converted to array indices. Missing values, incompatible types,
out-of-range indices, malformed paths and selector nesting beyond 64 levels
resolve as missing. Output commands retain their usual behavior: `print_raw`
and `print_htmlescaped` print nothing for missing values; `print_json` prints
`null`.

### Internal functions

Register native callbacks on the parser before calling `streamTo()`:

```cpp
using json = boost::json::value;
using Mantids30::Scripting::MantidsLang;

/** @brief Return the typed input unchanged. */
json echo(void *ptr, const json &input)
{
    (void)ptr;
    return input;
}

// Inside the application's rendering function:
MantidsLang parser(source, jsonContext);
parser.internalFunctions["echo"] = echo;
parser.internalFunctionContext = applicationContext;
parser.streamTo(output);
```

`internalFunctions` is a `std::map<std::string, InternalFunction_t>`, where
`InternalFunction_t` is `std::function<json(void *, const json &)>`.
`internalFunctionContext` defaults to `nullptr` and is passed to every callback.
It is borrowed: keep the pointed-to data alive until rendering finishes.
Callbacks can also capture their own per-function state in a lambda.

Call a registered function with `&name[argument]` inside an output command:

```html
{{#print_htmlescaped[&echo[$computerip]]!}}
{{#print_json[&echo["my data"]]!}}
{{#print_json[&echo[{"enabled":true,"items":[1,2]}]]!}}
{{#print_json[&echo[$computerdescription[$computerip]]]!}}
```

A `$` argument resolves against the current language context, including loop
variables and dynamic selectors. The callback receives the actual JSON value,
not a serialized string. Missing paths supply JSON `null`. Other arguments are
parsed as JSON literals: strings, numbers, booleans, null, arrays or objects.
Use double quotes for string literals; `"$computerip"` remains literal text.
Variables inside a JSON literal are not interpolated.

The return value follows the selected output command's usual conversion and
escaping rules. Nested calls such as `&outer[&inner[$payload]]` are supported up
to 64 calls. Within a complete tag, empty arguments, invalid JSON, malformed
calls, unknown names and empty callbacks skip that output command without
invoking the affected call. Incomplete tags can remain literal template text.
Callback exceptions propagate to the caller.

Nested blocks and `render` files retain the registry and callback context.
Rendered files still use the root JSON context as described above. These calls
are output expressions; they are not JSONExprEval condition operands or
`foreach` collection expressions. Output commands also accept JSON literals
directly, for example `{{#print_json[{"enabled":true}]!}}`.

### Iteration

```html
<ul>
{{#foreach [$session.scopes as scope]}}
    <li>{{#print_htmlescaped[$scope]!}}</li>
{{/foreach}}
</ul>
```

Arrays bind each element to `$scope` in a copied iteration context. Objects bind
an object with `key` and `value` members instead. Missing/null collections and
scalars produce no iterations. Nested blocks inherit the current iteration
context; separately rendered files have the limitation above.

### Conditions and JSONExprEval

Atomic expressions have **no spaces outside quoted string contents**:

```html
{{#if [IS_EQUAL($session.user,"admin")]}}
    <p>Administrator account</p>
{{/if}}
```

| Operator | Meaning |
| --- | --- |
| `IS_EQUAL(a,b)` | At least one resolved value from each operand compares equal |
| `CONTAINS(a,b)` | Substring comparison |
| `STARTS_WITH(a,b)`, `ENDS_WITH(a,b)` | Prefix/suffix comparison |
| `REGEX_MATCH(a,b)` | Full regular-expression match |
| `IS_NULL(a)` | Operand resolves to an empty scalar-value set |

`!IS_EQUAL(...)` negates the comparison; `iIS_EQUAL(...)` ignores case. Combined
prefixes are ordered `!iIS_EQUAL(...)`. Operands are `$paths`, double-quoted
strings and unsigned digit-only integer literals. Bare `true`, `false`, `null`,
negative numbers and floating-point literals are not supported operands.
Boolean path values resolve to the strings `"true"`/`"false"`, so use:

```html
{{#if [IS_EQUAL($session.isActive,"true")]}}
    <p>Signed in</p>
{{/if}}
```

Comparisons operate on scalar strings/sets, not JavaScript's typed comparisons.
Array operands expand into scalar sets. `IS_NULL` is consequently not a general
JSON null/type test: empty arrays and objects can also resolve to an empty set.
Quoted strings have limited parsing; do not depend on JSON-style escaped quotes.

Logical operators require spaces **around** `&&` and `||`. Group mixed operators
with parentheses; there is no implicit AND/OR precedence:

```html
{{#if [IS_EQUAL($scope,"stats") || IS_EQUAL($scope,"control")]}}
    <span>Application scope</span>
{{/if}}
```

Use the established loop with `IS_EQUAL($scope,"control")` for write controls.
Do not use `CONTAINS` to test scope identity. Hiding markup is only a UI decision;
file policy and API authorization must enforce permissions independently.

Avoid these forms:

```text
IS_EQUAL($scope, "control")     # Space after comma is rejected.
IS_EQUAL($session.isActive,true) # Bare boolean literal is rejected.
$session.isActive               # Bare path is not an atomic expression.
$scope == "control"            # Infix comparison is unsupported.
IS_EQUAL($a,1)&&IS_EQUAL($b,2)   # Logical operators require surrounding spaces.
```

## Resource policy

`resources.conf` is an ordered JSON array. A rule must match both URI and
requirements. `requiredScopes`/`requiredRoles` require all listed IDs. Failed
requirements skip the rule: an allow rule alone does not deny users lacking its
scopes. Follow a restricted allow with a matching deny before broader allows.

`ACCEPT`, `DENY` and `REDIRECT` are terminal. `PROCESS_AS`, `ADD_HEADERS` and
`REPLACE_HEADERS` are not. `PROCESS_AS` selects `MANTIDSLANG`, `HTMLIENGINE` or
`RAW`; it does not authorize by itself. No matching filter defaults to acceptance
in the library, so retain an explicit final deny.

Example pair to insert **before** a broader HTML allow:

```json
[
  {
    "uriRegexs": ["^/mods/items/edit\\.html$"],
    "requireSession": true,
    "requiredScopes": ["stats", "control"],
    "actions": [
      {"type": "PROCESS_AS", "mode": "MANTIDSLANG"},
      {"type": "ACCEPT"}
    ]
  },
  {
    "uriRegexs": ["^/mods/items/edit\\.html$"],
    "requireSession": true,
    "actions": [{"type": "DENY"}]
  }
]
```


This is a rule excerpt, not a full policy. A complete policy should deny direct
access to includes and policy files, allow explicitly scoped pages, deny other
authenticated requests for those pages, allow intended static assets, redirect
anonymous requests to the configured login flow, then deny everything else.
See the backend guide for a complete example.

Library `isAdmin` handling can bypass required-scope/role checks without removing
session requirements. Test with ordinary users as well as platform administrators.

Dynamic-cache detection runs inside MantidsLang processing. Tagged HTML requests
no-cache/no-store/must-revalidate and clears ETag/Last-Modified. External files
served as RAW are not interpreted merely because they contain tag delimiters.
Keep dynamic tags in template files and static assets free of template syntax.

## Compose pages

Create layout fragments owned by the new application. For example, a header can
open the document and main region, and a footer can close them and load scripts:

```html
{{#render[/includes/layout/header.html]!}}
<h1>Items</h1>
<p id="item-count" role="status">Loading…</p>
<script src="/assets/js/items.js" defer></script>
{{#render[/includes/layout/footer.html]!}}
```

Create those files explicitly; their names and DOM elements are not library APIs.
Keep includes one level deep because of the renderer limitations above. Bind
listeners once and make the page's loading function repeatable. Prefer local
external scripts for shared or substantial behavior.

## Browser/API contract

Register application routes explicitly in `RESTful::Endpoints`, then assign the
registry to `engine->endpointsHandler[1]` for `/api/v1`. The backend guide creates
`session`, `items.list` and `items.add`; these are examples, not built-in routes.
Use JSON request bodies and validate each method's shape on the server.

For cookie-authenticated writes, obtain the current CSRF value from the session
endpoint and send `X-CSRF-Token`. The example backend compares it with the JWT ID.
When using uFastAuthD3, load its proxied `/auth/assets/js/auth.js` for platform
refresh/logout behavior. Do not duplicate token storage or retain stale CSRF values.
The identity provider and its proxy routes must be configured separately.

For jQuery GET requests, avoid `cache: false`: it appends a `_` query parameter
that conflicts with the engine's JSON-style GET arguments. Set server cache
policy and use JSON POST bodies for parameterized application calls instead.

In the verified 3.0.0 runtime, missing/invalid cookie authentication returns 403,
missing endpoint scopes returns 401, and disallowed API origins returns 401.
Application callbacks choose their own validation/domain error codes. An HTTP
200 can still carry a domain error if an application designs that contract.

**Cache compatibility:** `APIReturn.httpExtraHeaders["Cache-Control"] = "no-store"`
expresses the callback's policy, but the HTTP writer can replace it from its
cache-control object. A runtime check observed `must-revalidate,no-cache,private`
on a session API while tagged HTML retained `no-store`. Verify final headers
for the installed library; browser cache options do not change server policy.

## New-page checklist

1. Define routes, request/result types, scopes and persistence behavior.
2. Implement server validation and endpoint permission requirements.
3. Create templates and application-owned layout fragments.
4. Add ordered resource allow/deny rules, including direct editor protection.
5. Render untrusted text with escaping or DOM text nodes.
6. Verify anonymous, reader and writer access, CSRF, invalid input and empty data.
7. Test real login/callback/refresh/logout separately from isolated fixtures.

## External identity synchronization dependency

APISync is supplied and installed by uFastAuthD3 as `uFastAuthD3_APISync`,
independently of libMantids30. Use `<uFastAuthD3/APISync/apisync.h>` and namespace
`uFastAuthD3::APISync`. Remote JWT validation uses the external
`uFastAuthD3::ConfigBuilder::DataFormat_JWT::Builder`, not the local-key Mantids30
builder. See the [optional backend integration](BACKEND-GUIDE.md#optional-remote-jwt-validation-with-ufastauthd3-apisync)
for linking, configuration and startup code. Browser auth helpers, server-side
synchronization and local JWT validation are separate responsibilities.
