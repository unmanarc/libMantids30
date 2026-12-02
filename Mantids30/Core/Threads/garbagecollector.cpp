#include "garbagecollector.h"

#include <string>

using namespace Mantids30::Core::Threads;

using Ms = std::chrono::milliseconds;

GarbageCollector::GarbageCollector(const uint32_t &intervalMS)
{
    m_gcFinished = false;
    m_gcIntervalMs = intervalMS;
}

void GarbageCollector::startGarbageCollector(void (*garbageCollectorFunction)(void *), void *parameter, const char *threadName)
{
    std::unique_lock<std::mutex> lock(m_endNotificationMutex);
    if (m_gcThreadObject.joinable() || garbageCollectorFunction == nullptr)
    {
        return;
    }
    this->m_gcFunction = garbageCollectorFunction;
    this->m_gcParameter = parameter;
    m_gcFinished = false;
    // The caller's name buffer may expire before the worker starts.
    m_gcThreadObject = std::thread([this, name = std::string(threadName ? threadName : "GC:Generic")]
    {
        backgroundGarbageCollectorLoop(this, name.c_str());
    });
}

GarbageCollector::~GarbageCollector()
{
    stopGarbageCollector();
    if (m_gcThreadObject.joinable())
    {
        m_gcThreadObject.join();
    }
}

void GarbageCollector::loopGarbageCollector()
{
    std::unique_lock<std::mutex> lock(m_endNotificationMutex);

    while (!m_gcFinished)
    {
        if (!m_endNotificationCondition.wait_for(lock, Ms(m_gcIntervalMs.load()), [this] { return m_gcFinished; }) && m_gcFunction)
        {
            // A callback may stop the collector itself.
            lock.unlock();
            m_gcFunction(m_gcParameter);
            lock.lock();
        }
    }
}

void GarbageCollector::setGarbageCollectorInterval(const uint32_t &intervalMs)
{
    m_gcIntervalMs = intervalMs;
}

void GarbageCollector::stopGarbageCollector()
{
    std::unique_lock<std::mutex> lock(m_endNotificationMutex);
    m_gcFinished = true;
    m_endNotificationCondition.notify_one();
}

void GarbageCollector::backgroundGarbageCollectorLoop(GarbageCollector *threadClass, const char *threadName)
{
#ifndef WIN32
    pthread_setname_np(pthread_self(), threadName);
#endif
    threadClass->loopGarbageCollector();
}
