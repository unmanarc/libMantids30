# Mantids30 DataFormat JSON

Mantids30 DataFormat JSON is a C++ library that provides helper functions for parsing, accessing and serializing JSON data on top of Boost.JSON. It also provides a `StreamableJSON` streamable object for streaming JSON payloads.

## Features
- JSON parsing and serialization helpers (`parse`, `toString`, `Reader`)
- Safe object member accessors with default values (`ASSTRING`, `ASINT`, `ASBOOL`, ...)
- Direct value accessors for an already-resolved value (`ASSTRING_D`, `ASINT_D`, ...)
- Array index accessors (`ARRAY_ASSTRING`, `ARRAY_ASINT`, ...)
- jsoncpp-style JSON path resolution (`Path`)
- Conversion helpers between JSON and C++ containers (`toMap`, `toStringList`, `fromSet`, ...)
- `StreamableJSON` streamable object for writing JSON values to streams
- Compiled `RegexTemplate` documents with typed numbered and named captures

## Dependencies
- Boost C++ Libraries (boost.json, boost.regex)

## Usage

Include the JSON header in your project and use the provided namespaces `Mantids30::DataFormat::JSON` and `Mantids30::Core::Helpers`.

```cpp
#include "json.h"

using namespace Mantids30::DataFormat::JSON;
```

### Parsing a JSON document

To parse a JSON document, use the `parse` function or the `Reader` class.

```cpp
std::string document = R"({"name": "example", "value": 42, "tags": ["a", "b"]})";
boost::json::value root;
bool ok = parse(document, root);

// Or using the Reader class:
Reader reader;
ok = reader.parse(document, root);
std::string errors = reader.getFormattedErrorMessages();
```

### Accessing values

Use the safe accessors to read object members with a fallback default value.

```cpp
std::string name = ASSTRING(root, "name", "unknown");
int value = ASINT(root, "value", 0);
std::string firstTag = ARRAY_ASSTRING(root, "tags", 0, "");
```

Direct accessors operate on a value that is already the target element (no key lookup):

```cpp
const boost::json::value *tags = root.if_contains("tags");
std::string firstTag = ASSTRING_D(*tags, "");
```

### Resolving a JSON path

The `Path` class resolves jsoncpp-style path expressions such as `.name`, `["name"]` or `[0]`.

```cpp
Path path("$.tags[0]");
const boost::json::value *tag = path.resolve(root);
```

### Converting to C++ containers

```cpp
std::list<std::string> tags = toStringList(root, "tags");
std::map<std::string, std::string> flat = toMap(root);
```

### Using StreamableJSON

`StreamableJSON` implements `Mantids30::Core::Memory::Streams::StreamableObject` so JSON payloads can be streamed like any other streamable object.

```cpp
#include "streamable_json.h"

Mantids30::DataFormat::JSON::StreamableJSON json;
json.setValue(R"({"message": "hello"})");
boost::json::value *value = json.processValue();
```

### Compiling regex JSON templates

Compile a `RegexTemplate` once and reuse it for successive Boost.Regex matches:

```cpp
#include <Mantids30/DataFormat/JSON/regex_template.h>

using Mantids30::DataFormat::JSON::RegexTemplate;

const RegexTemplate document(
    R"({"test": (string)<$1>, "var2": (integer)<$count>})");
const boost::regex expression(R"((\w+) (?<count>\d+))");
const std::string input = "hello 42";
boost::smatch matches;
if (boost::regex_match(input, matches, expression))
{
    boost::json::value result = document.render(matches);
    // {"test":"hello","var2":42}
}
// document.base() is {"test":"","var2":0}.
```

Unquoted `(type)<$group>` values extend JSON syntax. The quoted equivalent,
`"(integer)<$count>"`, is supported for templates stored in ordinary JSON files.
Placeholders can occupy the root value, object values or array elements. Object
keys and strings that do not start with a placeholder marker remain literal;
interpolation within a longer string is not supported. A string beginning with
`(type)<$` is reserved for placeholders. Group selectors are nonnegative indices
(`$0` is the entire match) or ASCII names matching `[A-Za-z_][A-Za-z0-9_]*`.

| Type | Default | Capture conversion |
| --- | --- | --- |
| `string` | `""` | Exact captured bytes; Boost.JSON handles escaping when serialized |
| `integer` | `0` (int64) | Signed decimal integer |
| `unsigned` | `0` (uint64) | Unsigned decimal integer |
| `number` | `0.0` (double) | Finite decimal/scientific number |
| `boolean` | `false` | `true`/`1` or `false`/`0`, case sensitive |
| `null` | `null` | Always null |
| `json` | `null` | Parse the text as any complete JSON value, including objects and arrays |

Missing/unmatched groups and invalid or out-of-range conversions retain their
defaults. Numeric conversion consumes the complete capture, accepts no leading
`+` or whitespace, and is independent of the process locale. Integer conversion
uses `std::from_chars`; floating-point conversion uses the shared `DOUBLE` parser,
which also supports GCC 8 on RHEL 8. Invalid
placeholder definitions or template JSON syntax are recorded in `document.error()`
without throwing; invalid templates render as `null`. Captured JSON syntax errors
also retain the default without throwing. Optional per-call diagnostics identify
failed conversions and remain independent between concurrent callers:

```cpp
RegexTemplate::Errors warnings;
auto result = document.render(matches, {}, &warnings);
// Log document.error() or the entries in warnings as appropriate.
```

Diagnostics are cleared on each call, include any compilation error, and omit
missing or unmatched inputs. All invalid scalar conversions are reported too.

Rendering performs one deep copy and walks only the precompiled branches, using
container indices instead of key or JSON path searches. Shared branch prefixes
are visited once. Captures are read directly from contiguous input without
temporary strings. Named captures use Boost.Regex lookup, including its selection
of the matched alternative for duplicate names. Rendering parses JSON text only
for `json` placeholders; it does not perform regex matching.

`render()` accepts `boost::smatch`, `boost::cmatch` and matches over mutable
`std::string` iterators. The matched input must remain alive and unchanged during
the call. Each result owns its values. A template may be shared between threads;
each caller supplies its own match results. An optional second argument selects
the result's Boost.JSON storage resource; concurrent callers must use a
thread-safe resource or separate resources. There is no shared mutable cache.

### Indented serialization and configuration collections

`toStyledString(value)` preserves insertion order, uses three-space indentation,
keeps empty containers compact and appends a newline. `toString(value)` remains
compact.

Include `<Mantids30/DataFormat/JSON/config_directory.h>` for
`readConfigDirectory(path)` and `writeConfigDirectory(path, definitions)`.
Collections contain one JSON object per immediate regular `.json` file, read in
filename order. A missing directory is empty; malformed documents and nonregular
JSON entries are rejected. Publication creates private files (0600), escapes
identity labels, preserves unrelated entries and atomically replaces the entire
collection. The writer requires Linux and, for existing directories,
`renameat2(RENAME_EXCHANGE)` support. Other platforms report operation-not-supported
rather than using a non-atomic fallback. Callers must synchronize concurrent
reads and writes when they require a coherent snapshot. Atomic publication does
not imply power-loss durability; cleanup after publication is best effort.
