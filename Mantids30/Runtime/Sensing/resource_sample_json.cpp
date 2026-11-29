/** @file @brief Serialize native resource snapshots and monotonic interval rates. */
#include "resource_sample_json.h"

using Mantids30::Core::Helpers::ResourceMonitor;

namespace Mantids30::Runtime::Sensing::Detail::ResourceSerialization
{
/** @brief Preserve optional OS counters instead of representing missing data as zero. */
template<typename T>
static boost::json::value nullable(const std::optional<T> &value)
{
    if (value)
    {
        return *value;
    }
    return nullptr;
}

/** @brief Calculate rates only across valid, non-regressing counters and positive time. */
static boost::json::value rate(const std::optional<uint64_t> &current, const std::optional<uint64_t> &previous, double elapsed)
{
    if (!current || !previous || *current < *previous || elapsed <= 0.0)
    {
        return nullptr;
    }
    return static_cast<double>(*current - *previous) / elapsed;
}
} // namespace Mantids30::Runtime::Sensing::Detail::ResourceSerialization

using namespace Mantids30::Runtime::Sensing::Detail::ResourceSerialization;

boost::json::object Mantids30::Runtime::Sensing::resourceSampleJSON(const ResourceMonitor::Snapshot &current, const ResourceMonitor::Snapshot *previous, int64_t timestamp)
{
    boost::json::object sample{{"timestamp", timestamp},
                               {"processId", current.processId},
                               {"logicalProcessorCount", current.logicalProcessorCount},
                               {"processCpuPercent", nullable(current.processCpuPercent)},
                               {"systemCpuPercent", nullable(current.systemCpuPercent)},
                               {"processCpuSeconds", nullable(current.processCpuSeconds)},
                               {"processUptimeSeconds", nullable(current.processUptimeSeconds)},
                               {"systemUptimeSeconds", nullable(current.systemUptimeSeconds)},
                               {"residentMemoryBytes", nullable(current.residentMemoryBytes)},
                               {"peakResidentMemoryBytes", nullable(current.peakResidentMemoryBytes)},
                               {"processMemoryPercent", nullable(current.processMemoryPercent)},
                               {"virtualMemoryBytes", nullable(current.virtualMemoryBytes)},
                               {"privateCommitBytes", nullable(current.privateCommitBytes)},
                               {"threadCount", nullable(current.threadCount)},
                               {"handleCount", nullable(current.handleCount)},
                               {"systemMemory", nullptr},
                               {"processIO", nullptr}};
    if (current.systemMemory)
    {
        sample["systemMemory"] = boost::json::object{{"totalBytes", current.systemMemory->totalBytes},
                                                     {"availableBytes", current.systemMemory->availableBytes},
                                                     {"usedPercent", current.systemMemory->usedPercent}};
    }
    if (current.processIO)
    {
        const auto &io = *current.processIO;
        const auto *old = previous && previous->processIO && previous->processId == current.processId ? &*previous->processIO : nullptr;
        const double elapsed = previous ? std::chrono::duration<double>(current.sampledAt - previous->sampledAt).count() : 0.0;
        sample["processIO"] = boost::json::object{{"readBytes", io.readBytes},
                                                  {"writeBytes", io.writeBytes},
                                                  {"storageReadBytes", nullable(io.storageReadBytes)},
                                                  {"storageWriteBytes", nullable(io.storageWriteBytes)},
                                                  {"readBytesPerSecond", rate(io.readBytes, old ? std::optional<uint64_t>(old->readBytes) : std::nullopt, elapsed)},
                                                  {"writeBytesPerSecond", rate(io.writeBytes, old ? std::optional<uint64_t>(old->writeBytes) : std::nullopt, elapsed)},
                                                  {"storageReadBytesPerSecond", rate(io.storageReadBytes, old ? old->storageReadBytes : std::nullopt, elapsed)},
                                                  {"storageWriteBytesPerSecond", rate(io.storageWriteBytes, old ? old->storageWriteBytes : std::nullopt, elapsed)}};
    }
    return sample;
}
