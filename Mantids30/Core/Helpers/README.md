# Resource monitoring

`Mantids30::Core::Helpers::ResourceMonitor` samples the current process and its
host on Linux and Windows 7 or newer. Link against `Mantids30_Core_Helpers`.

```cpp
#include <Mantids30/Core/Helpers/resource_monitor.h>
#include <chrono>
#include <iostream>
#include <thread>

Mantids30::Core::Helpers::ResourceMonitor monitor;
auto baseline = monitor.sample();
std::this_thread::sleep_for(std::chrono::milliseconds(250));
auto stats = monitor.sample();

if (stats.processCpuPercent)
{
    std::cout << "Process CPU: " << *stats.processCpuPercent << "%\n";
}
if (stats.processMemoryPercent)
{
    std::cout << "Process RAM: " << *stats.processMemoryPercent << "% of host RAM\n";
}
```

The monitor does not sleep or start workers. Reuse one instance for successive
samples; `reset()` discards its CPU history. Concurrent calls on an instance are
serialized. Snapshots use independent OS queries, so they are approximate rather
than atomic. A failed query leaves only the affected fields unavailable
(`std::nullopt`); it does not turn a missing measurement into zero. CPU percentages
are unavailable on the first sample, after reset, or after a missing/regressing
counter or processor-count change. Intervals of at least 100 ms are recommended.

CPU percentages range from 0 to 100 and use the entire host capacity: one fully
busy thread on an eight-CPU host is approximately 12.5%. Process memory percentage
is RSS (Windows working set) divided by total host physical RAM. System memory
usage excludes available memory, including reclaimable caches. CPU and memory
totals describe the host as exposed by the OS, without applying cgroup quotas,
process affinity, or job-object limits.

| Measurement | Linux | Windows |
| --- | --- | --- |
| Process CPU time and usage | `getrusage(RUSAGE_SELF)` | `GetProcessTimes` |
| System CPU usage | `/proc/stat`, excluding idle and I/O wait | `GetSystemTimes`, excluding idle |
| Physical memory | `/proc/meminfo` (`MemTotal`, `MemAvailable`) | `GlobalMemoryStatusEx` |
| Resident and peak memory | `/proc/self/status`, `getrusage` | `GetProcessMemoryInfo` |
| Virtual address space | `VmSize` | Unavailable |
| Private committed bytes | Unavailable | `PrivateUsage`; distinct from virtual address space |
| Process I/O bytes | `rchar`, `wchar` from `/proc/self/io` | `GetProcessIoCounters` |
| Process storage I/O bytes | `read_bytes`, `write_bytes` | Unavailable |
| Thread count | `/proc/self/status` | Toolhelp process snapshot |
| Open resource count | File descriptors, excluding the monitor's enumeration descriptor | All process handles |
| System/process uptime | `/proc/uptime`, process start ticks | `GetTickCount64`, process creation time |

I/O counters are cumulative, include cached operations, and follow native OS
semantics. Windows transfer counts can include device and network I/O; Linux
`rchar`/`wchar` count bytes handled by read/write-like calls. Linux storage writes
are reported before subtracting cancelled writes. These counters are not directly
comparable across operating systems. Windows process uptime uses wall-clock
timestamps and can change when the system clock is adjusted.

Linux requires procfs; `MemAvailable` requires Linux 3.14 or newer. Missing procfs
fields remain unavailable. On Windows hosts with multiple processor groups,
`systemCpuPercent` remains unavailable because `GetSystemTimes` only accounts for
one group. Process CPU percentage still uses all active host processors.

Native API references: [Linux procfs](https://docs.kernel.org/filesystems/proc.html),
[Windows system CPU accounting](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-getsystemtimes),
[Windows process memory](https://learn.microsoft.com/en-us/windows/win32/api/psapi/ns-psapi-process_memory_counters_ex).

Build with `MANTIDS30_BUILD_TESTS=ON` and run
`ctest --test-dir <build-directory> -R core_helpers_resource_monitor --output-on-failure`
to exercise CPU load, touched memory, threads, open files, I/O, sampling history,
concurrent calls, and locale-independent Linux parsing.

## Blocking commands with standard input (POSIX)

`AppExec::execWithInput(path, arguments, input)` executes without a shell and
returns `ExecutionResult`. Arguments contain the complete argv, including argv[0];
an empty vector uses the executable path. Names without a slash use PATH lookup.
Standard input accepts exact binary bytes through a private temporary file,
avoiding pipe deadlocks and SIGPIPE if the child closes input early. Standard
output, standard error and the environment are inherited. The call blocks until
the direct child terminates. Check both `status == AppExec::Status::SUCCESS` and
`exitCode == 0`; signal termination is represented as 128 plus the signal number.
The result's output string is empty. Embedded NULs in paths or arguments are
rejected. This API is unavailable on Windows.

## Typed configuration values

`PropertyTree::get<T>` substitutes `%NAME%` using a string-to-string variable map
before converting the result with Boost.PropertyTree's translators. Strings,
integers, booleans and floating-point values use the same interface:

```cpp
#include <Mantids30/Core/Helpers/propertytree.h>

boost::property_tree::ptree config;
config.put("ListenPort", "%PORT%");
const std::map<std::string, std::string> vars{{"PORT", "8080"}};
const auto port = Mantids30::Core::Helpers::PropertyTree::get<uint16_t>(config, "ListenPort", 80, vars);
```

The overload with a default returns that default for missing or invalid values.
The overload without a default throws `ptree_bad_path` or `ptree_bad_data` instead.
String defaults also undergo substitution. An empty path reads the current node.
Variables are case-sensitive and applied once each in map order; unknown names
remain unchanged. Reads never modify the source tree.

Callers must read expressions, regex patterns and other syntax containing literal
percent sequences directly from the tree without substitution. REST proxy
`MatchExpression` follows this rule, including string literals inside expressions.

## Optional conversion and random-string results

`StringConversions::getSizeFromString` returns `std::optional<size_t>`:
malformed or out-of-range sizes produce `std::nullopt`, while `"0"` and
fractions that truncate to zero produce an engaged optional containing zero.

`Random::createRandomString` and `Random::createRandomHexString` return
`std::optional<std::string>`. Unsupported lengths and RNG failures produce
`std::nullopt`. A zero length succeeds with an empty string. Check the optional
before dereferencing it; an empty string is a valid result.

Internal consumers propagate failures through their existing error results.
`WebLog::Config::setMaxFileSize`, `Socket_Stream::deriveConnectionName` and
`HTTP::Content::setContainerType` now return `bool`; failure preserves the
previous value or container.
