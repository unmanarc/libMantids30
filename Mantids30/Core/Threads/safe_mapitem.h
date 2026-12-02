#pragma once

#include <atomic>

namespace Mantids30::Core::Threads::Safe {

class MapItem
{
public:
    MapItem() = default;

    /** @brief Releases derived items when deleted through a MapItem pointer. */
    virtual ~MapItem() = default;

    /**
     * @brief stopReaders: stop and wait for all readers to finish...
     */
    void stopReaders();

protected:
    // Multiple readers can be accessing this, so StopSignal should
    // defuse/close waiting sockets and all functions.
    virtual void stopSignal();

    /**
     * @brief xMapFinished this map is finished.
     */
    std::atomic<bool> m_mapFinished{false};
};

} // namespace Mantids30::Core::Threads::Safe
