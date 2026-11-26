# Boost.JSON compatibility regression

This test exercises explicit conversions between standard-library and Boost
string views. Keys use substring views and embedded null bytes to verify that
lookups, setters, arrays, string lists, maps, parser input, and JWT claims retain
their exact lengths. It also checks role and scope insertion through JWT APIs.

```sh
cmake -S . -B build -DMANTIDS30_BUILD_TESTS=ON
cmake --build build --target json_compatibility_test -j 4
ctest --test-dir build -R '^json_compatibility$' --output-on-failure
```

For RHEL 8/9 with the EPEL package, add
`-DBoost_DIR=/usr/lib64/cmake/Boost-1.78.0` to the configure command.
The same source is tested against Boost 1.78 and the current local Boost version;
no conversion depends on implicit interoperability between their view types.

## Compiled regex template regression

`json_regex_template_test` covers numbered/named/duplicate-name groups, nested
containers, root values, all scalar defaults and conversions, numeric boundaries,
invalid definitions and conversion diagnostics, JSON captures and parse failures,
empty/unmatched captures, escaping and embedded NUL bytes,
copy/move independence, custom storage and concurrent use of one template.

```sh
cmake -S . -B /home/user/Devel/builds/libMantids30-regex-template \
    -DMANTIDS30_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PREFIX_PATH=/home/user/Devel/ROOT \
    -DCMAKE_INSTALL_PREFIX=/home/user/Devel/ROOT
cmake --build /home/user/Devel/builds/libMantids30-regex-template \
    --target json_regex_template_test -j 4
ctest --test-dir /home/user/Devel/builds/libMantids30-regex-template \
    -R '^json_regex_template$' --output-on-failure
/home/user/Devel/builds/libMantids30-regex-template/tests/JSON/json_regex_template_test --benchmark
```

The optional benchmark renders one million five-field documents with four
placeholders. It excludes regex matching and serialization and reports elapsed
time and throughput without enforcing a machine-dependent performance threshold.
