#include "threadpool.h"

#include <Mantids30/Core/Helpers/random.h>

#include <algorithm>
#include <vector>

using namespace Mantids30::Core::Threads::Pool;

ThreadPool::ThreadPool(uint32_t threadsCount, uint32_t taskQueues)
{
    std::random_device rd;
    m_lRand.seed(rd());

    setMaxTasksPerQueue(100);

    m_terminate = false;
    m_queuedElements = 0;
    this->m_threadCount = threadsCount;
    for (size_t i = 0; i < taskQueues; i++)
    {
        m_queues[i].init = true;
    }
}

ThreadPool::~ThreadPool()
{
    stop();
    for (auto &thread : m_threads)
    {
        if (thread.second.joinable())
        {
            thread.second.join();
        }
    }
}

void ThreadPool::start()
{
    std::unique_lock<std::mutex> lk(m_queuesMutex);
    if (m_terminate || !m_threads.empty())
    {
        return;
    }
    for (size_t i = 0; i < m_threadCount; i++)
    {
        m_threads[i] = std::thread(taskProcessor, this);
    }
}

void ThreadPool::stop()
{
    std::unique_lock<std::mutex> lk(m_queuesMutex);
    m_terminate = true;
    m_insertedElementCond.notify_all();
    for (auto &queue : m_queues)
    {
        queue.second.cond_removedElement.notify_all();
    }
}

bool ThreadPool::pushTask(void (*task)(const std::shared_ptr<void> &), const std::shared_ptr<void> &taskData, uint32_t timeoutMS, const float &priority, const std::string &key)
{
    // TODO: put to best place first
    std::unique_lock<std::mutex> lk(m_queuesMutex);

    // Don't insert on termination...
    if (m_terminate || m_queues.empty() || task == nullptr)
    {
        return false;
    }
    size_t currentQueue = getRandomQueueByKey(key, priority);

    // Check if the queue is up the limit
    // Preserve one timeout budget even when capacity notifications repeat.
    auto canInsert = [this, currentQueue] { return m_terminate || m_queues[currentQueue].tasks.size() < m_maxTasksPerQueue; };
    if (!canInsert())
    {
        if (timeoutMS == static_cast<uint32_t>(-1))
        {
            m_queues[currentQueue].cond_removedElement.wait(lk, canInsert);
        }
        else
        {
            if (!m_queues[currentQueue].cond_removedElement.wait_for(lk, std::chrono::milliseconds(timeoutMS), canInsert))
            {
                return false;
            }
        }
    }

    if (m_terminate)
    {
        return false;
    }
    // Now is not full, insert it.
    Task toInsert;
    toInsert.data = taskData;
    toInsert.task = task;
    m_queues[currentQueue].tasks.push(toInsert);

    // Notify that there is one element in one of the lists...
    lk.unlock();
    m_insertedElementCond.notify_one();
    return true;
}

ThreadPool::Task ThreadPool::popTask()
{
#ifndef _WIN32
    pthread_setname_np(pthread_self(), "tp_poptask");
#endif

    // lock and wait for an incoming task
    std::unique_lock<std::mutex> lk(m_queuesMutex);

    TasksQueue *tq = getRandomTaskQueueWithElements();
    while (tq == nullptr)
    {
        // stop() can precede this call; do not wait for another notification.
        if (m_terminate)
        {
            Task r;
            return r;
        }
        // No available elements...
        m_insertedElementCond.wait(lk);

        // On termination, empty queue means exit
        if (m_terminate && (tq = getRandomTaskQueueWithElements()) == nullptr)
        {
            Task r;
            return r;
        }
        else if (!m_terminate)
        {
            tq = getRandomTaskQueueWithElements();
        }
    }

    Task r = tq->tasks.front();
    tq->tasks.pop();

    // Notify!
    lk.unlock();
    tq->cond_removedElement.notify_one();
    return r;
}

ThreadPool::TasksQueue *ThreadPool::getRandomTaskQueueWithElements()
{
    std::vector<size_t> fullVector;
    // Randomize the full vector
    for (size_t i = 0; i < m_queues.size(); ++i)
    {
        fullVector.push_back(i);
    }
    std::uniform_int_distribution<size_t> dis;
    {
        std::unique_lock<std::mutex> lock(m_randomMutex);
        Mantids30::Core::Helpers::Random::safe_random_shuffle(fullVector.begin(), fullVector.end(), static_cast<size_t>(dis(m_lRand)));
    }

    // Iterate full Vector...
    for (size_t i : fullVector)
    {
        if (!m_queues[i].tasks.empty())
        {
            return &(m_queues[i]);
        }
    }
    return nullptr;
}

size_t ThreadPool::getRandomQueueByKey(const std::string &key, const float &priority)
{
    size_t x;
    std::vector<size_t> reducedVector;
    std::vector<size_t> fullVector;

    // Convert priority in vector elements...
    // Bound the floating-point value before converting it to an integer.
    // NaN and nonpositive priorities retain the minimum of one queue.
    size_t elements = 1;
    if (priority >= 1.0f)
    {
        elements = m_queues.size();
    }
    else if (priority > 0.0f)
    {
        elements = std::max(size_t{1}, static_cast<size_t>(m_queues.size() * priority));
    }

    // Randomize the full vector using the hash of key
    for (size_t i = 0; i < m_queues.size(); ++i)
    {
        fullVector.push_back(i);
    }
    Mantids30::Core::Helpers::Random::safe_random_shuffle(fullVector.begin(), fullVector.end(), m_hashFunction(key));

    // Copy the first n-elements (based on priority)
    for (size_t i = 0; i < elements; i++)
    {
        reducedVector.push_back(fullVector[i]);
    }

    // Get random element from the reduced vector:
    std::uniform_int_distribution<> dis(0, static_cast<int>(elements - 1));
    std::unique_lock<std::mutex> lock(m_randomMutex);
    x = reducedVector.at(static_cast<size_t>(dis(m_lRand)));

    return x;
}

uint32_t ThreadPool::getMaxTasksPerQueue() const
{
    return m_maxTasksPerQueue;
}

void ThreadPool::setMaxTasksPerQueue(const uint32_t &value)
{
    std::unique_lock<std::mutex> lk(m_queuesMutex);
    m_maxTasksPerQueue = value;

    for (std::pair<const size_t, TasksQueue> &i : m_queues)
    {
        i.second.cond_removedElement.notify_all();
    }
}

void ThreadPool::taskProcessor(ThreadPool *tp)
{
#ifdef __linux__
    pthread_setname_np(pthread_self(), "ThrPool:TaskC");
#endif

    for (Task task = tp->popTask(); !task.isNull(); task = tp->popTask())
    {
        //std::cout << "ejecutando " << task.data << '\n' << std::flush;
        task.task(task.data);
    }
}
