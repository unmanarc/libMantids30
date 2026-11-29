#include "resource_monitor.h"

#include <algorithm>
#include <limits>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>
#elif defined(__linux__)
#include <cerrno>
#include <dirent.h>
#include <fstream>
#include <locale>
#include <sstream>
#include <string>
#include <sys/resource.h>
#include <unistd.h>
#include <unordered_map>
#endif

using Mantids30::Core::Helpers::ResourceMonitor;

namespace Mantids30::Core::Helpers::Detail::ResourceSampling
{

/** @brief Calculates a bounded percentage from a positive capacity. */
static double percentage(double used, double total)
{
    return std::clamp(100.0 * used / total, 0.0, 100.0);
}

#ifdef _WIN32
/** @brief Converts a Windows FILETIME to an unsigned count of 100 ns units. */
static uint64_t fileTimeValue(const FILETIME &value)
{
    return (static_cast<uint64_t>(value.dwHighDateTime) << 32) | value.dwLowDateTime;
}
#elif defined(__linux__)
using Counters = std::unordered_map<std::string, uint64_t>;

/** @brief Reads numeric procfs key/value fields, converting kB values to bytes. */
static Counters readCounters(const char *path)
{
    std::ifstream input(path);
    Counters counters;
    std::string line;
    while (std::getline(input, line))
    {
        const auto separator = line.find(':');
        if (separator == std::string::npos)
        {
            continue;
        }
        std::istringstream valueStream(line.substr(separator + 1));
        valueStream.imbue(std::locale::classic());
        uint64_t value;
        if (!(valueStream >> value))
        {
            continue;
        }
        std::string unit;
        if (valueStream >> unit)
        {
            if (unit != "kB" || value > std::numeric_limits<uint64_t>::max() / 1024)
            {
                continue;
            }
            value *= 1024;
        }
        counters.emplace(line.substr(0, separator), value);
    }
    return counters;
}

/** @brief Retrieves a procfs counter without treating a missing field as zero. */
static std::optional<uint64_t> counter(const Counters &counters, const char *name)
{
    const auto found = counters.find(name);
    if (found == counters.end())
    {
        return std::nullopt;
    }
    return found->second;
}

/** @brief Counts open descriptors, excluding the descriptor used for enumeration. */
static std::optional<uint64_t> descriptorCount()
{
    DIR *directory = opendir("/proc/self/fd");
    if (!directory)
    {
        return std::nullopt;
    }
    uint64_t count = 0;
    // readdir signals end-of-directory and errors through the same null result.
    errno = 0;
    while (const auto entry = readdir(directory))
    {
        if (entry->d_name[0] != '.')
        {
            ++count;
        }
    }
    const int readError = errno;
    closedir(directory);
    if (readError != 0 || count == 0)
    {
        return std::nullopt;
    }
    return count - 1;
}

/** @brief Reads process start time, tolerating spaces and parentheses in comm. */
static std::optional<double> processStartSeconds()
{
    std::ifstream input("/proc/self/stat");
    std::string line;
    if (!std::getline(input, line))
    {
        return std::nullopt;
    }
    const auto nameEnd = line.rfind(')');
    if (nameEnd == std::string::npos)
    {
        return std::nullopt;
    }
    std::istringstream fields(line.substr(nameEnd + 1));
    fields.imbue(std::locale::classic());
    // Fields 1 and 2 (pid and comm) precede the suffix; starttime is field 22.
    std::string ignored;
    for (unsigned field = 3; field < 22; ++field)
    {
        if (!(fields >> ignored))
        {
            return std::nullopt;
        }
    }
    uint64_t startTicks;
    const long ticksPerSecond = sysconf(_SC_CLK_TCK);
    if (!(fields >> startTicks) || ticksPerSecond <= 0)
    {
        return std::nullopt;
    }
    return static_cast<double>(startTicks) / static_cast<double>(ticksPerSecond);
}
#endif

} // namespace Mantids30::Core::Helpers::Detail::ResourceSampling

using namespace Mantids30::Core::Helpers::Detail::ResourceSampling;

ResourceMonitor::Snapshot ResourceMonitor::sample()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    Snapshot snapshot;
    std::optional<SystemCpuTimes> systemCpu;
    collect(snapshot, systemCpu);
    snapshot.sampledAt = std::chrono::steady_clock::now();

    if (systemCpu && m_previousSystemCpu &&
        snapshot.logicalProcessorCount == m_previousProcessorCount &&
        systemCpu->total > m_previousSystemCpu->total &&
        systemCpu->idle >= m_previousSystemCpu->idle)
    {
        const auto total = systemCpu->total - m_previousSystemCpu->total;
        const auto idle = systemCpu->idle - m_previousSystemCpu->idle;
        if (idle <= total)
        {
            snapshot.systemCpuPercent = percentage(static_cast<double>(total - idle), static_cast<double>(total));
        }
    }

    if (snapshot.processCpuSeconds && m_previousProcessCpuSeconds &&
        snapshot.logicalProcessorCount > 0 &&
        snapshot.logicalProcessorCount == m_previousProcessorCount &&
        *snapshot.processCpuSeconds >= *m_previousProcessCpuSeconds)
    {
        const double elapsed = std::chrono::duration<double>(snapshot.sampledAt - m_previousSampleTime).count();
        if (elapsed > 0.0)
        {
            snapshot.processCpuPercent = percentage(*snapshot.processCpuSeconds - *m_previousProcessCpuSeconds,
                                                    elapsed * snapshot.logicalProcessorCount);
        }
    }

    if (snapshot.residentMemoryBytes && snapshot.systemMemory)
    {
        snapshot.processMemoryPercent = percentage(static_cast<double>(*snapshot.residentMemoryBytes),
                                                   static_cast<double>(snapshot.systemMemory->totalBytes));
    }

    // A failed native query clears its history, preventing deltas across missing samples.
    m_previousSystemCpu = systemCpu;
    m_previousProcessCpuSeconds = snapshot.processCpuSeconds;
    m_previousSampleTime = snapshot.sampledAt;
    m_previousProcessorCount = snapshot.logicalProcessorCount;
    return snapshot;
}

void ResourceMonitor::reset()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_previousSystemCpu.reset();
    m_previousProcessCpuSeconds.reset();
    m_previousProcessorCount = 0;
}

void ResourceMonitor::collect(Snapshot &snapshot, std::optional<SystemCpuTimes> &systemCpu)
{
#ifdef _WIN32
    const HANDLE process = GetCurrentProcess(); // Pseudo-handle; must not be closed.
    snapshot.processId = GetCurrentProcessId();
    snapshot.logicalProcessorCount = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    snapshot.systemUptimeSeconds = static_cast<double>(GetTickCount64()) / 1000.0;

    FILETIME creation{}, exit{}, kernel{}, user{}, idle{};
    if (GetProcessTimes(process, &creation, &exit, &kernel, &user))
    {
        snapshot.processCpuSeconds = (static_cast<double>(fileTimeValue(kernel)) +
                                      static_cast<double>(fileTimeValue(user))) / 10000000.0;
        FILETIME now{};
        GetSystemTimeAsFileTime(&now);
        if (fileTimeValue(now) >= fileTimeValue(creation))
        {
            snapshot.processUptimeSeconds = static_cast<double>(fileTimeValue(now) - fileTimeValue(creation)) / 10000000.0;
        }
    }
    // GetSystemTimes cannot provide a host total across multiple processor groups.
    if (GetActiveProcessorGroupCount() == 1 && GetSystemTimes(&idle, &kernel, &user))
    {
        systemCpu = SystemCpuTimes{fileTimeValue(kernel) + fileTimeValue(user), fileTimeValue(idle)};
    }

    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    if (GlobalMemoryStatusEx(&memory) && memory.ullTotalPhys > 0 && memory.ullAvailPhys <= memory.ullTotalPhys)
    {
        snapshot.systemMemory = SystemMemory{memory.ullTotalPhys, memory.ullAvailPhys,
            percentage(static_cast<double>(memory.ullTotalPhys - memory.ullAvailPhys), static_cast<double>(memory.ullTotalPhys))};
    }
    PROCESS_MEMORY_COUNTERS_EX processMemory{};
    processMemory.cb = sizeof(processMemory);
    if (GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&processMemory), sizeof(processMemory)))
    {
        snapshot.residentMemoryBytes = processMemory.WorkingSetSize;
        snapshot.peakResidentMemoryBytes = processMemory.PeakWorkingSetSize;
        snapshot.privateCommitBytes = processMemory.PrivateUsage;
    }
    IO_COUNTERS io{};
    if (GetProcessIoCounters(process, &io))
    {
        snapshot.processIO = ProcessIO{io.ReadTransferCount, io.WriteTransferCount, std::nullopt, std::nullopt};
    }
    DWORD handles = 0;
    if (GetProcessHandleCount(process, &handles))
    {
        snapshot.handleCount = handles;
    }

    const HANDLE processes = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (processes != INVALID_HANDLE_VALUE)
    {
        PROCESSENTRY32 entry{};
        entry.dwSize = sizeof(entry);
        if (Process32First(processes, &entry))
        {
            do
            {
                if (entry.th32ProcessID == snapshot.processId)
                {
                    snapshot.threadCount = entry.cntThreads;
                    break;
                }
            } while (Process32Next(processes, &entry));
        }
        CloseHandle(processes);
    }
#elif defined(__linux__)
    snapshot.processId = static_cast<uint64_t>(getpid());
    const long processorCount = sysconf(_SC_NPROCESSORS_ONLN);
    if (processorCount > 0 && static_cast<unsigned long>(processorCount) <= std::numeric_limits<uint32_t>::max())
    {
        snapshot.logicalProcessorCount = static_cast<uint32_t>(processorCount);
    }

    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) == 0)
    {
        snapshot.processCpuSeconds = static_cast<double>(usage.ru_utime.tv_sec) + static_cast<double>(usage.ru_stime.tv_sec) +
            (static_cast<double>(usage.ru_utime.tv_usec) + static_cast<double>(usage.ru_stime.tv_usec)) / 1000000.0;
        snapshot.peakResidentMemoryBytes = static_cast<uint64_t>(usage.ru_maxrss) * 1024;
    }
    std::ifstream uptime("/proc/uptime");
    uptime.imbue(std::locale::classic());
    double seconds;
    if (uptime >> seconds && seconds >= 0.0)
    {
        snapshot.systemUptimeSeconds = seconds;
        const auto start = processStartSeconds();
        if (start && seconds >= *start)
        {
            snapshot.processUptimeSeconds = seconds - *start;
        }
    }

    std::ifstream cpu("/proc/stat");
    cpu.imbue(std::locale::classic());
    std::string label;
    uint64_t user = 0, nice = 0, kernel = 0, idle = 0, wait = 0, irq = 0, softirq = 0, steal = 0;
    if (cpu >> label >> user >> nice >> kernel >> idle >> wait >> irq >> softirq >> steal && label == "cpu")
    {
        // Guest counters are already included in user/nice and must not be added again.
        systemCpu = SystemCpuTimes{user + nice + kernel + idle + wait + irq + softirq + steal, idle + wait};
    }

    const auto memory = readCounters("/proc/meminfo");
    const auto total = counter(memory, "MemTotal");
    const auto available = counter(memory, "MemAvailable");
    if (total && available && *total > 0 && *available <= *total)
    {
        snapshot.systemMemory = SystemMemory{*total, *available,
            percentage(static_cast<double>(*total - *available), static_cast<double>(*total))};
    }
    const auto status = readCounters("/proc/self/status");
    snapshot.residentMemoryBytes = counter(status, "VmRSS");
    snapshot.virtualMemoryBytes = counter(status, "VmSize");
    snapshot.threadCount = counter(status, "Threads");
    snapshot.handleCount = descriptorCount();

    const auto io = readCounters("/proc/self/io");
    const auto read = counter(io, "rchar");
    const auto written = counter(io, "wchar");
    if (read && written)
    {
        snapshot.processIO = ProcessIO{*read, *written, counter(io, "read_bytes"), counter(io, "write_bytes")};
    }
#else
    // Unsupported platforms return an empty snapshot instead of fabricated values.
    (void) snapshot;
    (void) systemCpu;
#endif
}
