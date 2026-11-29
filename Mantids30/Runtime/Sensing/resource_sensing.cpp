/** @file @brief Resource sampling worker, retention and lifecycle. */
#include "resource_sensing.h"
#include "resource_sample_json.h"
#include <algorithm>
#include <set>
#include <stdexcept>
#include <utility>

Mantids30::Runtime::Sensing::ResourceSensing::~ResourceSensing()
{
    stop();
}

void Mantids30::Runtime::Sensing::ResourceSensing::start(size_t capacity, const std::vector<Resolution> &resolutions, const std::string &component)
{
    if (capacity == 0 || resolutions.empty())
    {
        throw std::invalid_argument("Expected positive retention and at least one resolution");
    }
    // Validate and allocate before stopping the existing sampler.
    std::set<std::string> names;
    std::vector<std::unique_ptr<Series>> series;
    for (const auto &resolution : resolutions)
    {
        if (resolution.name.empty() || resolution.interval <= std::chrono::seconds::zero() ||
            !names.insert(resolution.name).second)
        {
            throw std::invalid_argument("Expected unique resolution names and positive intervals");
        }
        series.push_back(std::make_unique<Series>(resolution));
    }
    auto label = component;
    stop();
    std::scoped_lock lock(m_mutex);
    m_capacity = capacity;
    m_component = std::move(label);
    m_series = std::move(series);
    const auto now = std::chrono::steady_clock::now();
    for (auto &entry : m_series)
    {
        entry->next = now;
    }
    m_stopping = false;
    try
    {
        m_worker = std::thread(&ResourceSensing::run, this);
    }
    catch (...)
    {
        m_stopping = true;
        throw;
    }
}

void Mantids30::Runtime::Sensing::ResourceSensing::stop()
{
    {
        std::scoped_lock lock(m_mutex);
        m_stopping = true;
    }
    m_wake.notify_all();
    if (m_worker.joinable())
    {
        m_worker.join();
    }
}

boost::json::object Mantids30::Runtime::Sensing::ResourceSensing::history(const std::string &resolution) const
{
    std::scoped_lock lock(m_mutex);
    const auto found = std::find_if(m_series.begin(), m_series.end(), [&](const auto &series) { return resolution == series->name; });
    if (found == m_series.end())
    {
        throw std::invalid_argument("Unknown resource sensing resolution");
    }
    boost::json::array samples;
    samples.reserve((*found)->samples.size());
    for (const auto &sample : (*found)->samples)
    {
        samples.emplace_back(sample);
    }
    return {{"component", m_component},
            {"resolution", resolution},
            {"intervalSeconds", (*found)->interval.count()},
            {"capacity", m_capacity},
            {"running", !m_stopping},
            {"latest", samples.empty() ? boost::json::value(nullptr) : samples.back()},
            {"samples", std::move(samples)}};
}

void Mantids30::Runtime::Sensing::ResourceSensing::run()
{
    std::unique_lock<std::mutex> lock(m_mutex);
    while (!m_stopping)
    {
        for (auto &entry : m_series)
        {
            auto &series = *entry;
            if (std::chrono::steady_clock::now() < series.next)
            {
                continue;
            }
            // Native reads and JSON construction do not block API readers.
            lock.unlock();
            const auto current = series.monitor.sample();
            const auto timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
            auto sample = resourceSampleJSON(current, series.previous ? &*series.previous : nullptr, timestamp);
            series.previous = current;
            // Skip missed deadlines instead of generating a burst of artificial samples.
            do
            {
                series.next += series.interval;
            }
            while (series.next <= std::chrono::steady_clock::now());
            lock.lock();
            series.samples.push_back(std::move(sample));
            if (series.samples.size() > m_capacity)
            {
                series.samples.pop_front();
            }
            if (m_stopping)
            {
                break;
            }
        }
        const auto next = (*std::min_element(m_series.begin(), m_series.end(), [](const auto &left, const auto &right) { return left->next < right->next; }))->next;
        m_wake.wait_until(lock, next, [this] { return m_stopping; });
    }
}
