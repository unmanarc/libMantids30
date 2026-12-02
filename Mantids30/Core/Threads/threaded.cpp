#include "threaded.h"
#include <memory>

using namespace Mantids30::Core::Threads;

Threaded::Threaded() : m_isRunning(false)
{
}

Threaded::~Threaded()
{
    join();
}

void Threaded::startInBackground()
{
    std::unique_lock<std::mutex> lock(m_threadMutex);
    if (m_isRunning || m_threadRunner == nullptr)
    {
        return;
    }
    auto self = shared_from_this();
    // A completed worker still owns a joinable handle until it is joined.
    if (m_threadObj.joinable())
    {
        m_threadObj.join();
    }
    m_isRunning = true;
    try
    {
        m_threadObj = std::thread(Threaded::bgRunner, self);
    }
    catch (...)
    {
        m_isRunning = false;
        throw;
    }
}

void Threaded::stop()
{
    std::unique_lock<std::mutex> lock(m_threadMutex);
    auto stopper = m_threadStopper;
    auto context = m_contextStopper;
    lock.unlock();
    if (stopper)
    {
        stopper(context);
    }
}

void Threaded::join()
{
    std::unique_lock<std::mutex> lock(m_threadMutex);
    if (m_threadObj.joinable())
    {
        if (m_threadObj.get_id() == std::this_thread::get_id())
        {
            m_threadObj.detach();
        }
        else
        {
            m_threadObj.join();
        }
    }
}

void Threaded::detach()
{
    std::unique_lock<std::mutex> lock(m_threadMutex);
    if (m_threadObj.joinable())
    {
        m_threadObj.detach();
    }
}

void Threaded::setThreadRunner(void (*threadRunner)(void *), void *context)
{
    std::unique_lock<std::mutex> lock(m_threadMutex);
    this->m_threadRunner = threadRunner;
    this->m_contextRunner = context;
}

void Threaded::setThreadStopper(void (*threadStopper)(void *), void *context)
{
    std::unique_lock<std::mutex> lock(m_threadMutex);
    this->m_threadStopper = threadStopper;
    this->m_contextStopper = context;
}

void Threaded::bgRunner(const std::shared_ptr<Threaded> &t)
{
    t->execRun();
}

void Threaded::execRun()
{
#ifdef __linux__
    pthread_setname_np(pthread_self(), "Thrd:Runner");
#endif

    std::unique_lock<std::mutex> lock(m_threadMutex);
    auto runner = m_threadRunner;
    auto context = m_contextRunner;
    m_isRunning = true;
    // Callbacks may call stop() or detach(); never invoke them under the lock.
    lock.unlock();
    if (runner)
    {
        runner(context);
    }
    m_isRunning = false;
}

bool Threaded::isRunning() const
{
    return m_isRunning;
}
