# Runtime Sensing

`Mantids30_Runtime_Sensing` provides process resource sampling and bounded JSON
histories on top of `Core::Helpers::ResourceMonitor`. It depends on Core Helpers,
Boost.JSON and system threads, with no RPC or application configuration dependency.

```cpp
#include <Mantids30/Runtime/Sensing/resource_sensing.h>

Mantids30::Runtime::Sensing::ResourceSensing sensor;
sensor.start(300, {{"short", std::chrono::seconds(3)},
                   {"long", std::chrono::seconds(60)}}, "worker");
auto history = sensor.history("short");
sensor.stop();
```

Sampling begins immediately. Each resolution maintains its own CPU and I/O
baseline and monotonic deadline; missed deadlines are skipped. The configured
capacity bounds each history independently. Unavailable measurements and initial
rates remain JSON null. I/O deltas reject regressing counters and process changes.
Wall-clock milliseconds are included for display; rates use monotonic elapsed time.

`history()` copies samples in chronological order and returns `component`,
`resolution`, `intervalSeconds`, `capacity`, `running`, `latest` and `samples`.
The latest value is null before the first sample. Reads are thread-safe; callers
must serialize lifecycle operations. Invalid start settings preserve the existing
sampler. Valid starts reset all histories and native baselines. `stop()` wakes and
joins the worker without waiting for the next deadline, retaining its history.
Destruction stops the worker. Snapshots follow ResourceMonitor's platform support
and best-effort semantics; retention is in memory only.

For standalone serialization, include `resource_sample_json.h` and call
`resourceSampleJSON(current, previous, wallClockMilliseconds)`. It preserves
64-bit counters and calculates rates using matching process identities.

Link the CMake target `Mantids30_Runtime_Sensing`, or use the pkg-config module
with the same name. The standard libMantids30 runtime/development RPM globs cover
the new library, headers and pkg-config file.

Run `ctest --test-dir <build-directory> -R runtime_resource_sensing --output-on-failure`
with `MANTIDS30_BUILD_TESTS=ON` to check serialization and sampler lifecycle.
