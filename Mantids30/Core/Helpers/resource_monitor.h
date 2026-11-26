#pragma once

#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>

namespace Mantids30::Core::Helpers {

/**
 * @brief Samples resource usage of the calling process and its host system.
 *
 * Supported on Linux and Windows 7 or newer. Calls on the same instance are
 * serialized. CPU percentages need two successful samples and range from 0 to
 * 100, where 100 represents all online logical processors. Memory is in bytes,
 * durations are in seconds, and unavailable measurements are std::nullopt.
 * Host totals are not adjusted for process affinity or container limits.
 */
class ResourceMonitor
{
public:
    /** @brief Physical memory capacity and availability at sampling time. */
    struct SystemMemory
    {
        uint64_t totalBytes = 0;     ///< Total physical RAM.
        uint64_t availableBytes = 0; ///< RAM available without swapping, including reclaimable caches.
        double usedPercent = 0.0;   ///< 100 * (total - available) / total.
    };

    /** @brief Cumulative process I/O; semantics follow the operating system. */
    struct ProcessIO
    {
        uint64_t readBytes = 0;  ///< Linux rchar / Windows ReadTransferCount; includes cached I/O.
        uint64_t writeBytes = 0; ///< Linux wchar / Windows WriteTransferCount; includes cached I/O.
        std::optional<uint64_t> storageReadBytes;  ///< Linux read_bytes; unavailable on Windows.
        std::optional<uint64_t> storageWriteBytes; ///< Linux write_bytes, before cancelled writes.
    };

    /** @brief Best-effort snapshot; OS queries are sequential rather than atomic. */
    struct Snapshot
    {
        std::chrono::steady_clock::time_point sampledAt; ///< Monotonic sampling timestamp.
        uint64_t processId = 0;                          ///< Calling process identifier.
        uint32_t logicalProcessorCount = 0;               ///< Online host CPUs; zero if unavailable.
        std::optional<double> processCpuPercent;          ///< Process CPU / total host CPU capacity.
        std::optional<double> systemCpuPercent;           ///< Busy host CPU; Linux excludes I/O wait.
        std::optional<double> processCpuSeconds;          ///< Cumulative user + kernel CPU time.
        std::optional<double> processUptimeSeconds;       ///< Elapsed time since process creation.
        std::optional<double> systemUptimeSeconds;        ///< Elapsed time since system boot.
        std::optional<SystemMemory> systemMemory;
        std::optional<uint64_t> residentMemoryBytes;      ///< Process RSS / Windows working set.
        std::optional<uint64_t> peakResidentMemoryBytes;  ///< Peak RSS / peak working set.
        std::optional<double> processMemoryPercent;       ///< Resident memory / total physical RAM.
        std::optional<uint64_t> virtualMemoryBytes;       ///< Linux VmSize; unavailable on Windows.
        std::optional<uint64_t> privateCommitBytes;       ///< Windows PrivateUsage; unavailable on Linux.
        std::optional<uint64_t> threadCount;              ///< Threads belonging to this process.
        std::optional<uint64_t> handleCount;              ///< Linux file descriptors / Windows handles.
        std::optional<ProcessIO> processIO;
    };

    /** @brief Creates a monitor with no previous CPU sampling baseline. */
    ResourceMonitor() = default;

    /**
     * @brief Collects a fresh snapshot without sleeping or creating a background worker.
     * @return Available measurements; a failed query affects only dependent fields.
     *
     * Use intervals of at least 100 ms for useful CPU readings. The first call,
     * or the first call after reset(), leaves CPU percentages unset. Failed or
     * regressing CPU counters invalidate their baseline until the next sample.
     * On Windows with multiple processor groups, systemCpuPercent is unavailable
     * because GetSystemTimes only reports the calling thread's processor group.
     */
    [[nodiscard]] Snapshot sample();

    /** @brief Discards CPU history; does not reset OS cumulative counters. */
    void reset();

private:
    /** @brief Cumulative system CPU counters in platform-specific time units. */
    struct SystemCpuTimes
    {
        uint64_t total = 0;
        uint64_t idle = 0;
    };

    /** @brief Collects native counters; CPU deltas are calculated by sample(). */
    static void collect(Snapshot &snapshot, std::optional<SystemCpuTimes> &systemCpu);

    std::mutex m_mutex; ///< Protects per-instance CPU history.
    std::optional<SystemCpuTimes> m_previousSystemCpu;
    std::optional<double> m_previousProcessCpuSeconds;
    std::chrono::steady_clock::time_point m_previousSampleTime{};
    uint32_t m_previousProcessorCount = 0;
};

} // namespace Mantids30::Core::Helpers
