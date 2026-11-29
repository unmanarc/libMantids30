#include <Mantids30/Core/Helpers/resource_monitor.h>

#include <cmath>
#include <cstdio>
#include <future>
#include <iostream>
#include <locale>
#include <memory>
#include <stdexcept>
#include <thread>
#include <vector>

#ifdef __linux__
#include <sys/prctl.h>
#endif

using Mantids30::Core::Helpers::ResourceMonitor;

namespace CoreHelpersTests::ResourceSampling
{

/** @brief Fails the test without relying on assertions enabled in the build. */
void require(bool condition, const char *message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

/** @brief Checks that a sampled percentage exists and is finite and bounded. */
void requirePercentage(const std::optional<double> &value)
{
    require(value && std::isfinite(*value) && *value >= 0.0 && *value <= 100.0, "Invalid percentage");
}

/** @brief Supplies decimal punctuation that must not affect procfs parsing. */
class CommaPunctuation : public std::numpunct<char>
{
protected:
    /** @brief Uses a comma as the global locale's decimal separator. */
    char do_decimal_point() const override
    {
        return ',';
    }
};

/** @brief Exercises native measurements and sampling history against real resources. */
void testSampling()
{
#ifdef __linux__
    // A process name is not a whitespace-delimited field and can contain ')'.
    require(prctl(PR_SET_NAME, "test ) monitor", 0, 0, 0) == 0, "Cannot set process name");
#endif
    ResourceMonitor monitor;
    const auto first = monitor.sample();
    require(first.processId > 0 && first.logicalProcessorCount > 0, "Missing host identity");
    require(!first.processCpuPercent && !first.systemCpuPercent, "First sample must not invent CPU usage");
    require(first.systemMemory && first.systemMemory->totalBytes > 0, "Missing physical memory");
    require(first.systemMemory->availableBytes <= first.systemMemory->totalBytes, "Invalid available memory");
    require(first.residentMemoryBytes && *first.residentMemoryBytes > 0, "Missing resident memory");
    require(first.peakResidentMemoryBytes && *first.peakResidentMemoryBytes > 0, "Missing peak memory");
    require(first.processCpuSeconds && *first.processCpuSeconds >= 0.0, "Missing CPU time");
    require(first.processUptimeSeconds && *first.processUptimeSeconds >= 0.0, "Missing process uptime");
    require(first.systemUptimeSeconds && *first.systemUptimeSeconds >= *first.processUptimeSeconds, "Invalid uptime");
    require(first.threadCount && *first.threadCount > 0, "Missing thread count");
    require(first.handleCount.has_value(), "Missing handle count");
    require(first.processIO.has_value(), "Missing process I/O");
    requirePercentage(first.processMemoryPercent);
#ifdef _WIN32
    require(first.privateCommitBytes.has_value() && !first.virtualMemoryBytes, "Windows commit must not be called virtual memory");
#else
    require(first.virtualMemoryBytes.has_value() && !first.privateCommitBytes, "Invalid Linux memory semantics");
    require(first.processIO->storageReadBytes.has_value(), "Missing Linux storage counters");
#endif

    // Touch actual pages; an uncommitted reservation would not exercise RSS.
    std::vector<unsigned char> memory(32 * 1024 * 1024, 0x5A);
    volatile unsigned char touched = memory.back();
    (void) touched;
    const auto allocated = monitor.sample();
    require(allocated.residentMemoryBytes && *allocated.residentMemoryBytes > *first.residentMemoryBytes + 16 * 1024 * 1024,
            "Touched allocation was not reflected in resident memory");

    // Keep the worker alive through sampling and release it even if a check throws.
    std::promise<void> release;
    const auto released = release.get_future().share();
    auto worker = std::async(std::launch::async, [released]
    {
        released.wait();
    });
    const auto threaded = monitor.sample();
    release.set_value();
    worker.get();
    require(threaded.threadCount && *threaded.threadCount > *first.threadCount, "Worker thread was not counted");

    const auto beforeFile = monitor.sample();
    const auto closeFile = [](FILE *stream)
    {
        std::fclose(stream);
    };
    std::unique_ptr<FILE, decltype(closeFile)> file(std::tmpfile(), closeFile);
    require(file != nullptr, "Cannot create temporary I/O fixture");
    require(std::fwrite(memory.data(), 1, memory.size(), file.get()) == memory.size(), "Cannot write I/O fixture");
    require(std::fflush(file.get()) == 0, "Cannot flush I/O fixture");
    const auto withFile = monitor.sample();
    require(withFile.handleCount && *withFile.handleCount > *beforeFile.handleCount, "Open file was not counted");
    require(withFile.processIO && withFile.processIO->writeBytes >= beforeFile.processIO->writeBytes + memory.size(),
            "Process writes were not counted");
    file.reset();
    const auto closed = monitor.sample();
    require(closed.handleCount && *closed.handleCount < *withFile.handleCount, "Closed file was still counted");

    monitor.reset();
    const auto baseline = monitor.sample();
    require(!baseline.processCpuPercent && !baseline.systemCpuPercent, "Reset did not clear CPU history");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
    volatile uint64_t work = 1;
    while (std::chrono::steady_clock::now() < deadline)
    {
        work = work * 6364136223846793005ULL + 1;
    }
    const auto busy = monitor.sample();
    requirePercentage(busy.processCpuPercent);
    require(*busy.processCpuPercent > 0.0, "CPU work was not measured");
    require(busy.processCpuSeconds && *busy.processCpuSeconds > *baseline.processCpuSeconds, "CPU time did not advance");
#ifdef _WIN32
    // A multi-group Windows host deliberately leaves the host-wide CPU value unset.
    if (busy.systemCpuPercent)
    {
        requirePercentage(busy.systemCpuPercent);
    }
#else
    requirePercentage(busy.systemCpuPercent);
#endif

    // Independent monitors keep separate baselines; shared calls serialize safely.
    ResourceMonitor independent;
    require(!independent.sample().processCpuPercent, "CPU history leaked between instances");
    std::vector<std::future<void>> readers;
    for (unsigned index = 0; index < 4; ++index)
    {
        readers.push_back(std::async(std::launch::async, [&monitor, &first]
        {
            const auto snapshot = monitor.sample();
            require(snapshot.processId == first.processId, "Concurrent sample lost process identity");
            requirePercentage(snapshot.processCpuPercent);
        }));
    }
    for (auto &reader : readers)
    {
        reader.get();
    }
}

} // namespace CoreHelpersTests::ResourceSampling

using namespace CoreHelpersTests::ResourceSampling;

/** @brief Runs native resource checks using locale-independent parsing. */
int main()
{
    const auto previousLocale = std::locale();
    try
    {
        std::locale::global(std::locale(previousLocale, new CommaPunctuation));
        testSampling();
        std::locale::global(previousLocale);
        return 0;
    }
    catch (const std::exception &error)
    {
        std::locale::global(previousLocale);
        std::cerr << error.what() << '\n';
        return 1;
    }
}
