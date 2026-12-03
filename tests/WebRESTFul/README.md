# WebRESTFul tests

Build and run with the project's optional test configuration:

```sh
cmake -S . -B /home/user/Devel/builds/libMantids30-server-review \
    -DMANTIDS30_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Debug \
    -DCMAKE_PREFIX_PATH=/home/user/Devel/ROOT -DCMAKE_INSTALL_PREFIX=/home/user/Devel/ROOT
cmake --build /home/user/Devel/builds/libMantids30-server-review \
    --target webrestful_test webrestful_configuration_test webrestful_regression_test -j 4
ctest --test-dir /home/user/Devel/builds/libMantids30-server-review -R '^webrestful_' --output-on-failure
```

Run one suite or filter its cases:

```sh
/home/user/Devel/builds/libMantids30-server-review/tests/WebRESTFul/webrestful_test integration
/home/user/Devel/builds/libMantids30-server-review/tests/WebRESTFul/webrestful_test integration keep_alive
```

The test executable reports each failing case and returns a failure when no cases
match. CTest registers nine independently runnable suites:

| Suite | Coverage |
| --- | --- |
| `routing` | Five HTTP verbs, enum/string dispatch, exact paths, invalid methods, replacement, full definitions, null callbacks/output, application response propagation |
| `security` | All combinations of header/cookie requirements, received credentials, scope subsets and admin status; case-sensitive scopes and configuration reset |
| `input` | JSON objects, arrays, scalars and null; encoded GET JSON, invalid queries, empty input reset, client metadata and JWT forwarding |
| `cors` | Defaults, fluent setters, replacement, deduplication, exact origins, wildcard, optional headers, max-age boundaries and endpoint overrides |
| `filters` | Regex matching, required/rejected scopes and roles, session rules, admin bypass limits, action ordering and termination, empty actions, configuration loading, aliases, atomic failure and document-root autoload |
| `sessions` | Identity/token snapshots, activity expiration without sleeps, variable CRUD and copy isolation, concurrent access and client metadata serialization |
| `integration` | Versioned HTTP routing, JSON request/response serialization, three fragmentation sizes, signed JWT validation, app/type/expiry/signature failures, scope checks, credential channels and precedence, keep-alive authentication isolation, custom cookies, origin checks, dynamic validators, preflight, response cookies/headers and early rejection |
| `websocket` | Default endpoint security, event callback dispatch, JSON translation toggle, invalid/missing events, URI lookup and empty connection registries |
| `timing` | Endpoint execution time, connection queue attribution, fractional milliseconds and access-log formats |

The separate `webrestful_configuration` test checks `%NAME%` substitution,
defaults, unknown variables, proxy settings, and REST builder integration with
resource paths, overlapped directories, origins, redirects, JWT and web logs.
It uses temporary files and an ephemeral loopback listener without accepting
connections.

The separate `webrestful_regression_test` registers 24 isolated CTest cases for
nullable output, API version overflow, absent handlers/logs/WebSocket registries,
virtual connections, document-root reset, connection-bound and concurrent events,
subscription limits, anonymous connections, memory templates, configured static
resources, JavaScript includes, circular and repeated includes, JSON escapes,
JFUNC arguments, successful file statuses, access-log identity, and the connection
limit callback. Callback and shutdown cases use ephemeral loopback listeners;
other cases use in-memory connections and temporary resources.
Revocation cases also cover dynamic authentication with and without a local JWT
validator. Shutdown checks cover both acceptor modes and verify that destruction
stops their listeners.

Run the same tests with AddressSanitizer and UndefinedBehaviorSanitizer:

```sh
cmake -S . -B /home/user/Devel/builds/libMantids30-server-sanitizers \
    -DMANTIDS30_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Debug \
    -DCMAKE_PREFIX_PATH=/home/user/Devel/ROOT -DCMAKE_INSTALL_PREFIX=/home/user/Devel/ROOT \
    '-DCMAKE_CXX_FLAGS=-fsanitize=address,undefined -fno-omit-frame-pointer -g1' \
    '-DCMAKE_EXE_LINKER_FLAGS=-fsanitize=address,undefined -no-pie' \
    '-DCMAKE_SHARED_LINKER_FLAGS=-fsanitize=address,undefined'
cmake --build /home/user/Devel/builds/libMantids30-server-sanitizers \
    --target webrestful_test webrestful_configuration_test webrestful_regression_test -j 4
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 \
    ctest --test-dir /home/user/Devel/builds/libMantids30-server-sanitizers \
    -R '^webrestful_' --output-on-failure
```

On hosts that preload a tracing library, append `:verify_asan_link_order=0` to
`ASAN_OPTIONS` so the sanitizer can run alongside that library.

Integration cases use the real Engine factory, ClientHandler, HTTP request parser,
and HTTP response parser over an in-memory Socket_Stream_Dummy. No listener ports,
external services, or uFastAuthD3 installation are required. The consumer patterns
reviewed were uFastAuthD3's LoginPortal, AdminPortal, AppSync and SessionAuthHandler:
versioned registration, cookie/header JWT access, scoped endpoints, JSON bodies,
and per-application token/origin validation.

WebSocket cases cover the endpoint layer; they do not establish network WebSocket
sessions or exercise frame transport and live subscription delivery. Session tests
exercise stored state rather than the persistent session login engine.

The original suites also cover two earlier fixes: matching
resource filters with no actions must not access an empty vector, and keep-alive
requests must reset JWT authentication and session metadata before validation.
