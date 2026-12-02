#include "jwt.h"
#include <boost/thread/pthread/shared_mutex.hpp>

using namespace Mantids30::DataFormat;

void JWT::Cache::setCacheMaxByteCount(std::size_t maxByteCount)
{
    {
        std::unique_lock<std::shared_mutex> writeLock(m_cachedTokensMutex);

        m_cacheMaxByteCount = maxByteCount;
    }
    evictCache();
}

std::size_t JWT::Cache::getCacheMaxByteCount()
{
    std::shared_lock<std::shared_mutex> readLock(m_cachedTokensMutex);
    return m_cacheMaxByteCount;
}

void JWT::Cache::clear()
{
    std::unique_lock<std::shared_mutex> writeLock(m_cachedTokensMutex);
    while (!m_cacheQueue.empty())
    {
        m_cacheQueue.pop();
    }
    m_tokenCache.clear();
    m_cacheCurrentByteCount = 0;
}

bool JWT::Cache::isEnabled()
{
    std::shared_lock<std::shared_mutex> readLock(m_cachedTokensMutex);
    return m_enabled;
}

void JWT::Cache::setEnabled(bool newEnabled)
{
    std::unique_lock<std::shared_mutex> writeLock(m_cachedTokensMutex);
    if (!newEnabled)
    {
        // Destroy the cache...
        while (!m_cacheQueue.empty())
        {
            m_cacheQueue.pop();
        }
        m_tokenCache.clear();
        m_cacheCurrentByteCount = 0;
    }
    m_enabled = newEnabled;
}

bool JWT::Cache::checkToken(const std::string &payload)
{
    std::shared_lock<std::shared_mutex> readLock(m_cachedTokensMutex);

    // Don't report any token
    if (!m_enabled)
    {
        return false;
    }

    std::unordered_map<std::string, bool>::iterator it = m_tokenCache.find(payload);
    return it != m_tokenCache.end();
}

void JWT::Cache::add(const std::string &payload)
{
    {
        std::unique_lock<std::shared_mutex> writeLock(m_cachedTokensMutex);

        // TODO: use hash instead? / payload can be huge.

        // Don't add anything to the cache...
        if (!m_enabled || m_tokenCache.find(payload) != m_tokenCache.end())
        {
            return;
        }

        // Evict before adding so byte accounting cannot overflow.
        while (!m_cacheQueue.empty() && (payload.size() > m_cacheMaxByteCount
               || m_cacheCurrentByteCount > m_cacheMaxByteCount - payload.size()))
        {
            const std::string &evictedToken = m_cacheQueue.front();
            m_cacheCurrentByteCount -= evictedToken.size();
            m_tokenCache.erase(evictedToken);
            m_cacheQueue.pop();
        }
        if (payload.size() > m_cacheMaxByteCount)
        {
            return;
        }
        m_cacheQueue.push(payload);
        m_tokenCache[payload] = true;
        m_cacheCurrentByteCount += payload.size();
    }
    evictCache();
}

void JWT::Cache::evictCache()
{
    std::unique_lock<std::shared_mutex> writeLock(m_cachedTokensMutex);

    while (m_cacheCurrentByteCount > m_cacheMaxByteCount)
    {
        const std::string &evictedToken = m_cacheQueue.front();
        m_cacheCurrentByteCount -= evictedToken.size();
        m_tokenCache.erase(evictedToken);
        m_cacheQueue.pop();
    }
}
