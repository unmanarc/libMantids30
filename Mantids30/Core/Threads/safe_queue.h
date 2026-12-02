#pragma once
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <queue>

namespace Mantids30::Core::Threads::Safe {

/**
* @brief The Thread Safe Queue class with shared_ptr
*/
template<class T>
class Queue
{
public:
    Queue()
    {
        m_maxItems = &m_localMaxItems;
    }

    ~Queue()
    {
        // No need for manual cleanup with shared_ptr
        std::unique_lock<std::mutex> lock(m_mQueue);
        while (!m_queue.empty())
        {
            m_queue.pop();
        }
    }

    /**
     * @brief setMaxItemsAsExternalPointer Set Max Queue Items as External Pointer
     * @param maxItems Max Queue Items Pointer.
     * @note The pointer must outlive its use by the queue. Null restores the local limit.
     * Use setMaxItems() to notify waiting producers when changing an external limit.
     */
    void setMaxItemsAsExternalPointer(std::atomic<size_t> *maxItems);

    /**
     * @brief setMaxItems Set the value of the current max items object
     * @param maxItems value
     */
    void setMaxItems(const size_t &maxItems);

    /**
     * @brief getMaxItems Get max items allowed
     * @return integer with max items allowed.
     */
    [[nodiscard]] size_t getMaxItems();

    /**
     * @brief push Push a new item
     * @param item shared_ptr to item to be pushed to the queue
     * @param tmout_msecs Timeout in milliseconds if the queue is full (default: 100 seconds), or zero if you don't want to wait
     * @return true if pushed successfully, false if timeout or no wait
     */
    bool push(const std::shared_ptr<T> &item, const uint32_t &tmout_msecs = 100000);

    /**
     * @brief pop Pop the item (automatically managed by shared_ptr)
     * @param tmout_msecs Timeout in milliseconds if the queue is empty (default: 100 seconds), or zero if you don't want to wait
     * @return shared_ptr to the first item in the queue or nullptr if timeout/empty
     */
    [[nodiscard]] std::shared_ptr<T> pop(const uint32_t &tmout_msecs = 100000);

    /**
     * @brief size Current Queue Size
     * @return size in size_t format
     */
    [[nodiscard]] size_t size();

    /**
     * @brief empty Check if queue is empty
     * @return true if empty, false otherwise
     */
    [[nodiscard]] bool empty();

private:
    std::atomic<size_t> *m_maxItems = nullptr;
    std::atomic<size_t> m_localMaxItems{std::numeric_limits<std::size_t>::max()};
    std::mutex m_mQueue;
    std::condition_variable m_notEmptyCond, m_notFullCond;
    std::queue<std::shared_ptr<T>> m_queue;
};

template<class T>
void Queue<T>::setMaxItemsAsExternalPointer(std::atomic<size_t> *maxItems)
{
    std::unique_lock<std::mutex> lock(m_mQueue);
    m_maxItems = maxItems ? maxItems : &m_localMaxItems;
    m_notFullCond.notify_all();
}

template<class T>
void Queue<T>::setMaxItems(const size_t &maxItems)
{
    std::unique_lock<std::mutex> lock(m_mQueue);
    (*this->m_maxItems) = maxItems;
    m_notFullCond.notify_all();
}

template<class T>
size_t Queue<T>::getMaxItems()
{
    std::unique_lock<std::mutex> lock(m_mQueue);
    return *m_maxItems;
}

template<class T>
bool Queue<T>::push(const std::shared_ptr<T> &item, const uint32_t &tmout_msecs)
{
    if (!item)
    { // Don't allow null shared_ptr
        return false;
    }

    std::unique_lock<std::mutex> lock(m_mQueue);

    // A predicate wait keeps one timeout budget across all notifications.
    if (m_queue.size() >= *m_maxItems)
    {
        if (tmout_msecs == 0)
        {
            return false;
        }

        if (!m_notFullCond.wait_for(lock, std::chrono::milliseconds(tmout_msecs), [this] { return m_queue.size() < *m_maxItems; }))
        {
            return false;
        }
    }

    m_queue.push(item);
    lock.unlock();
    m_notEmptyCond.notify_one();
    return true;
}

template<class T>
std::shared_ptr<T> Queue<T>::pop(const uint32_t &tmout_msecs)
{
    std::unique_lock<std::mutex> lock(m_mQueue);

    if (m_queue.empty())
    {
        if (tmout_msecs == 0)
        {
            return nullptr;
        }

        if (!m_notEmptyCond.wait_for(lock, std::chrono::milliseconds(tmout_msecs), [this] { return !m_queue.empty(); }))
        {
            return nullptr;
        }
    }

    std::shared_ptr<T> result = m_queue.front();
    m_queue.pop();
    lock.unlock();
    m_notFullCond.notify_one();
    return result;
}

template<class T>
size_t Queue<T>::size()
{
    std::unique_lock<std::mutex> lock(m_mQueue);
    return m_queue.size();
}

template<class T>
bool Queue<T>::empty()
{
    std::unique_lock<std::mutex> lock(m_mQueue);
    return m_queue.empty();
}

} // namespace Mantids30::Core::Threads::Safe
