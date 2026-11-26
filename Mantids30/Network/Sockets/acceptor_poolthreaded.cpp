#include "acceptor_poolthreaded.h"
#include <memory>

using namespace Mantids30::Network;
using namespace Mantids30::Network::Sockets::Acceptors;

void PoolThreaded::init()
{
    setThreadRunner(runner, this);
    setThreadStopper(stopper, this);
}

PoolThreaded::PoolThreaded()
{
    init();
}

void PoolThreaded::run()
{
    std::unique_lock<std::mutex> lock(this->m_runMutex);

    // Create pool as local variable (lifetime contained within run())
    std::unique_ptr<Mantids30::Core::Threads::Pool::ThreadPool> pool = std::make_unique<Mantids30::Core::Threads::Pool::ThreadPool>(parameters.threadsCount, parameters.taskQueues);
    pool->start();

    // Create one thread per acceptor socket using lambda
    // Each thread runs its own blocking acceptConnection() loop
    std::unique_lock<std::mutex> socketsLock(m_acceptorSocketsMutex);
    for (std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> &acceptorSocket : m_acceptorSocketList)
    {
        if (!acceptorSocket)
        {
            continue;
        }

        // Capture raw pointer to pool (safe: pool outlives all threads due to join() below)
        m_acceptorThreads.emplace_back(
            [this, poolPtr = pool.get(), acceptorSocket]()
            {
#ifndef _WIN32
                pthread_setname_np(pthread_self(), "acc:sck");
#endif
                while (this->m_running && acceptorSocket)
                {
                    std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> clientSocket = acceptorSocket->acceptConnection();
                    if (clientSocket)
                    {
                        std::shared_ptr<ConnectionTaskData> taskData = std::make_shared<ConnectionTaskData>();

                        if (this->parameters.debugOptions.enabled)
                        {
                            uint32_t debugOptions = Socket::DebugOptions::PRINT_CLOSE | Socket::DebugOptions::PRINT_ERRORS;

                            if (this->parameters.debugOptions.printHex)
                            {
                                debugOptions |= Socket::DebugOptions::PRINT_WRITE_HEX | Socket::DebugOptions::PRINT_READ_HEX;
                            }

                            if (this->parameters.debugOptions.printPlainText)
                            {
                                debugOptions |= Socket::DebugOptions::PRINT_READ_PLAIN | Socket::DebugOptions::PRINT_WRITE_PLAIN;
                            }

                            clientSocket->setDebugOptions(debugOptions);
                            clientSocket->setDebugOutput(this->parameters.debugOptions.dir);
                        }

                        taskData->onConnect = this->callbacks.onClientConnected;
                        taskData->onInitFail = this->callbacks.onProtocolInitializationFailure;
                        taskData->contextOnConnect = this->callbacks.contextOnConnect;
                        taskData->contextOnInitFail = this->callbacks.contextOnInitFail;
                        taskData->clientSocket = clientSocket;
                        taskData->key = clientSocket->getRemotePairStr();

                        // Include admission backpressure as part of the wait for execution.
                        taskData->queuedAt = std::chrono::steady_clock::now();
                        if (!poolPtr->pushTask(&acceptorTask, taskData, this->parameters.timeoutMS, this->parameters.queuesKeyRatio, taskData->key))
                        {
                            if (this->callbacks.onClientAcceptTimeoutOccurred != nullptr)
                            {
                                this->callbacks.onClientAcceptTimeoutOccurred(this->callbacks.contextOnTimedOut, clientSocket);
                            }
                        }
                    }
                }
            });
    }

    socketsLock.unlock();

    // Wait until stop is signaled (m_running set to false), then join all acceptor threads
    for (std::thread &t : m_acceptorThreads)
    {
        if (t.joinable())
        {
            t.join();
        }
    }

    m_acceptorThreads.clear();
    {
        std::lock_guard<std::mutex> socketsLock(m_acceptorSocketsMutex);
        m_acceptorSocketList.clear();
    }

    // Stop the pool (safe: all threads joined, no one uses poolPtr anymore)
    pool->stop();
}

void PoolThreaded::_stop()
{
    m_running = false;

    std::lock_guard<std::mutex> socketsLock(m_acceptorSocketsMutex);
    for (std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> &sock : m_acceptorSocketList)
    {
        if (sock)
        {
            sock->shutdownSocket();
        }
    }
}

void PoolThreaded::addAcceptorSocket(const std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> &value)
{
    std::lock_guard<std::mutex> socketsLock(m_acceptorSocketsMutex);
    m_acceptorSocketList.push_back(value);
}

void PoolThreaded::runner(void *data)
{
    (static_cast<PoolThreaded *>(data))->run();
}

void PoolThreaded::stopper(void *data)
{
    (static_cast<PoolThreaded *>(data))->_stop();
}

void PoolThreaded::acceptorTask(const std::shared_ptr<void> &data)
{
#ifndef _WIN32
    pthread_setname_np(pthread_self(), "poolthr:sckacpt");
#endif
    ConnectionTaskData *taskData = static_cast<ConnectionTaskData *>(data.get());
    // Stop queue timing before TLS or other protocol initialization begins.
    taskData->clientSocket->setExecutionQueueWaitTimeMs(
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - taskData->queuedAt).count());
    if (taskData->clientSocket->postAcceptSubInitialization())
    {
        // Start
        if (taskData->onConnect)
        {
            taskData->onConnect(taskData->contextOnConnect, taskData->clientSocket);
        }
    }
    else
    {
        if (taskData->onInitFail)
        {
            taskData->onInitFail(taskData->contextOnInitFail, taskData->clientSocket);
        }
    }
}
