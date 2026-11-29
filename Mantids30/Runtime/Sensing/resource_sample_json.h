/** @file @brief Resource snapshot JSON adapter. */
#pragma once

#include <Mantids30/Core/Helpers/resource_monitor.h>
#include <boost/json.hpp>

namespace Mantids30::Runtime::Sensing {
/**
 * @brief Serialize all available OS measurements, preserving unavailable values as null.
 * @param current Current native snapshot.
 * @param previous Previous snapshot of the same resolution, or nullptr for the baseline.
 * @param timestamp Unix wall-clock milliseconds for display; rates use monotonic time.
 * @return Snapshot with cumulative I/O counters and interval-average byte rates.
 */
boost::json::object resourceSampleJSON(const Mantids30::Core::Helpers::ResourceMonitor::Snapshot &current, const Mantids30::Core::Helpers::ResourceMonitor::Snapshot *previous, int64_t timestamp);

} // namespace Mantids30::Runtime::Sensing
