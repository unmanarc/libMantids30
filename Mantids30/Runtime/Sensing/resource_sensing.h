/** @file @brief Process resource sampling with configurable bounded histories. */
#pragma once

#include <Mantids30/Core/Helpers/resource_monitor.h>
#include <boost/json.hpp>
#include <chrono>
#include <cstddef>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace Mantids30::Runtime::Sensing {

/** @brief Own an interruptible sampler with independent baselines per resolution. */
class ResourceSensing
{
public:
    /** @brief Identify a history and its sampling period. */
    struct Resolution
    {
        std::string name;
        std::chrono::seconds interval;
    };

    /** @brief Construct an idle sampler with no configured histories. */
    ResourceSensing() = default;
    /** @brief Interrupt and join the sampler before destroying its state. */
    ~ResourceSensing();
    ResourceSensing(const ResourceSensing &) = delete;
    ResourceSensing &operator=(const ResourceSensing &) = delete;

    /**
     * @brief Start fresh histories with caller-selected periods and retention.
     * @param capacity Maximum samples in each history, greater than zero.
     * @param resolutions Nonempty list of unique, nonempty names and positive periods.
     * @param component Optional label included in history responses.
     * @throws std::invalid_argument On invalid configuration, preserving the current sampler.
     * @note Sampling starts immediately. Lifecycle calls require external serialization;
     *       history reads are thread-safe. Each resolution has its own CPU/I/O baseline.
     */
    void start(size_t capacity, const std::vector<Resolution> &resolutions, const std::string &component = {});
    /** @brief Interrupt the sampling deadline and join the worker; safe to repeat. */
    void stop();
    /**
     * @brief Copy one history in chronological order without sampling the OS.
     * @param resolution Name configured by start().
     * @return Component, resolution, intervalSeconds, capacity, running, latest and samples.
     * @throws std::invalid_argument If the resolution has not been configured.
     * @note latest is null before the first sample; stop() retains the last history.
     */
    boost::json::object history(const std::string &resolution) const;

private:
    /** @brief Hold one resolution's independent native baseline, deadline and history. */
    struct Series
    {
        /** @brief Initialize metadata before sampling begins. */
        explicit Series(const Resolution &resolution) : name(resolution.name), interval(resolution.interval) {}
        std::string name;
        std::chrono::seconds interval;
        Core::Helpers::ResourceMonitor monitor;
        std::optional<Core::Helpers::ResourceMonitor::Snapshot> previous;
        std::chrono::steady_clock::time_point next;
        std::deque<boost::json::object> samples;
    };
    /** @brief Sample due series, skip missed deadlines and wait interruptibly. */
    void run();

    std::vector<std::unique_ptr<Series>> m_series; ///< Stable storage for nonmovable native monitors.
    mutable std::mutex m_mutex; ///< Protect published histories, metadata and stop state.
    std::condition_variable m_wake;
    std::thread m_worker;
    bool m_stopping = true;
    size_t m_capacity = 0;
    std::string m_component;
};
} // namespace Mantids30::Runtime::Sensing
