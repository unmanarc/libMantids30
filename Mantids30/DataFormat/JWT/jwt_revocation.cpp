#include "jwt.h"
#include <algorithm>

using namespace Mantids30::DataFormat;

JWT::Revocation::Revocation()
{
    m_garbageCollectorThread = std::thread(&Revocation::garbageCollector, this);
}

JWT::Revocation::~Revocation()
{
    {
        // Synchronize with wait_for() so a shutdown notification cannot be lost.
        std::lock_guard<std::mutex> lock(m_garbageCollectorMutex);
        m_stopGarbageCollector = true;
    }
    m_garbageCollectorCondition.notify_one();
    if (m_garbageCollectorThread.joinable())
    {
        m_garbageCollectorThread.join();
    }
}

void JWT::Revocation::addToRevocationList(const std::string &signature, time_t expirationTime)
{
    std::unique_lock<std::shared_mutex> writeLock(m_revokedTokensMutex);
    if (m_revokedTokens.find(signature) != m_revokedTokens.end())
    {
        // Keep one expiration record; a shorter duplicate must not undo a later one.
        const auto existing = std::find_if(m_expirationSignatures.begin(), m_expirationSignatures.end(),
                                           [&](const auto &entry) { return entry.second == signature; });
        if (existing != m_expirationSignatures.end())
        {
            if (existing->first >= expirationTime)
            {
                return;
            }
            m_expirationSignatures.erase(existing);
        }
    }
    m_expirationSignatures.insert({expirationTime, signature});
    m_revokedTokens.insert(signature);
}

bool JWT::Revocation::isSignatureRevoked(const std::string &signature)
{
    std::shared_lock<std::shared_mutex> readLock(m_revokedTokensMutex);

    return m_revokedTokens.find(signature) != m_revokedTokens.end();
}

void JWT::Revocation::clear()
{
    std::unique_lock<std::shared_mutex> writeLock(m_revokedTokensMutex);
    m_expirationSignatures.clear();
    m_revokedTokens.clear();
}

void JWT::Revocation::removeExpiredTokensFromRevocationList()
{
    std::unique_lock<std::shared_mutex> writeLock(m_revokedTokensMutex);

    time_t now = std::time(nullptr);
    std::multimap<time_t, std::string>::iterator upperBound = m_expirationSignatures.upper_bound(now);
    for (std::multimap<time_t, std::string>::iterator it = m_expirationSignatures.begin(); it != upperBound; ++it)
    {
        m_revokedTokens.erase(it->second);
    }

    m_expirationSignatures.erase(m_expirationSignatures.begin(), upperBound);
}

std::chrono::seconds JWT::Revocation::garbageCollectorInterval() const
{
    std::lock_guard<std::mutex> lock(m_garbageCollectorMutex);
    return m_garbageCollectorInterval;
}

void JWT::Revocation::setGarbageCollectorInterval(const std::chrono::seconds &newGarbageCollectorInterval)
{
    {
        std::lock_guard<std::mutex> lock(m_garbageCollectorMutex);
        m_garbageCollectorInterval = newGarbageCollectorInterval;
    }
    m_garbageCollectorCondition.notify_one();
}

void JWT::Revocation::garbageCollector()
{
#ifndef _WIN32
    pthread_setname_np(pthread_self(), "JWT:Revok:GC");
#endif
    std::unique_lock<std::mutex> lock(m_garbageCollectorMutex);
    while (!m_stopGarbageCollector)
    {
        m_garbageCollectorCondition.wait_for(lock, m_garbageCollectorInterval);
        if (!m_stopGarbageCollector)
        {
            removeExpiredTokensFromRevocationList();
        }
    }
}
