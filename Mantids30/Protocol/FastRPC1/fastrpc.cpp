#include "fastrpc.h"
#include <Mantids30/Core/Helpers/defines.h>
#include <shared_mutex>
#include <mutex>
#include <memory>
#include <limits>
#include <thread>

using namespace Mantids30::Protocol;
using namespace Mantids30;
using Ms = std::chrono::milliseconds;
using S = std::chrono::seconds;

/** @brief Send periodic pings until the RPC manager finishes. */
void fastRPCPingerThread(FastRPC1 *obj)
{
#ifndef WIN32
    pthread_setname_np(pthread_self(), "fRPC1:Pings");
#endif

    while (obj->waitPingInterval())
    {
        obj->sendPings(); // send pings to every registered client...
    }
}

Mantids30::Protocol::FastRPC1::FastRPC1(uint32_t threadsCount, uint32_t taskQueues)
{
    m_threadPool = new Mantids30::Core::Threads::Pool::ThreadPool(threadsCount, taskQueues);
    m_threadPool->start();
    m_pinger = std::thread(fastRPCPingerThread, this);
}

FastRPC1::~FastRPC1()
{
    // Set pings to cease (the current one will continue)
    m_finished = true;

    // Notify that pings should stop now... This can take a while (while pings are cycled)...
    {
        std::unique_lock<std::mutex> lk(m_pingMutex);
        m_pingCond.notify_all();
    }

    // Wait until the loop ends...
    m_pinger.join();

    delete m_threadPool;
}

void Mantids30::Protocol::FastRPC1::stop()
{
    m_threadPool->stop();
}

void Mantids30::Protocol::FastRPC1::setQueuePushTimeoutInMS(const uint32_t &value)
{
    this->m_queuePushTimeoutInMS = value;
}

bool Mantids30::Protocol::FastRPC1::addMethod(const std::string &methodName, const Mantids30::Protocol::FastRPC1::Method &method)
{
    if (method.method == nullptr)
    {
        return false;
    }
    std::unique_lock<std::shared_mutex> lock(m_methodsMutex);
    if (m_methods.find(methodName) == m_methods.end())
    {
        // Put the method.
        m_methods[methodName] = method;
        return true;
    }
    return false;
}

void Mantids30::Protocol::FastRPC1::sendPings()
{
    // This will create some traffic:
    std::set<std::string> keys = m_connectionsByKeyId.getKeys();
    for (const std::string &i : keys)
    {
        // Avoid to ping more hosts during program finalization...
        if (m_finished)
        {
            return;
        }
        // Run unexistant remote function
        runRemoteRPCMethod(i, "_pingNotFound_", {}, nullptr, false);
    }
}

void Mantids30::Protocol::FastRPC1::setPingInterval(uint32_t _intvl)
{
    m_pingIntvl = _intvl;
}

uint32_t Mantids30::Protocol::FastRPC1::getPingInterval() const
{
    return m_pingIntvl;
}

bool Mantids30::Protocol::FastRPC1::waitPingInterval()
{
    std::unique_lock<std::mutex> lk(m_pingMutex);
    // A notification may precede this wait; spurious wakeups must not stop pings.
    return !m_pingCond.wait_for(lk, S(m_pingIntvl.load()), [this] { return m_finished.load(); });
}

boost::json::value Mantids30::Protocol::FastRPC1::runLocalRPCMethod(std::string_view methodName, const std::string &connectionKey, const std::string &data, const std::shared_ptr<void> &context, const boost::json::value &payload, bool *found)
{
    boost::json::value r;
    std::shared_lock<std::shared_mutex> lock(m_methodsMutex);
    const std::string mName{methodName};
    const auto method = m_methods.find(mName);
    if (method != m_methods.end())
    {
        // Callbacks may register methods or replace the execution context.
        const Method registeredMethod = method->second;
        const auto overwriteContext = std::atomic_load(&m_overwriteContext);
        lock.unlock();
        r = registeredMethod.method(overwriteContext ? overwriteContext : registeredMethod.context, connectionKey, payload, context, data);
        SET_OK_BOOLEAN(found, true);
    }
    else
    {
        SET_OK_BOOLEAN(found, false);
    }
    return r;
}

void Mantids30::Protocol::FastRPC1::eventUnexpectedAnswerReceived(Mantids30::Protocol::FastRPC1::Connection *, const std::string &) {}

int Mantids30::Protocol::FastRPC1::processAnswer(Mantids30::Protocol::FastRPC1::Connection *connection)
{
    uint32_t maxAlloc = m_maxMessageSize;
    uint64_t requestId;
    uint8_t executionStatus;
    char *payloadBytes;
    bool readOK;

    ////////////////////////////////////////////////////////////
    // READ THE REQUEST ID.
    requestId = connection->stream->readU<uint64_t>(&readOK);
    if (!readOK || !requestId)
    {
        return -1;
    }
    ////////////////////////////////////////////////////////////
    // READ IF EXECUTED.
    executionStatus = connection->stream->readU<uint8_t>(&readOK);
    if (!readOK)
    {
        return -3;
    }

    // READ THE PAYLOAD...
    payloadBytes = connection->stream->readBlockWAllocEx<uint32_t>(&maxAlloc);
    if (payloadBytes == nullptr)
    {
        return -3;
    }

    ////////////////////////////////////////////////////////////
    {
        std::unique_lock<std::mutex> lk(connection->mtAnswers);
        if (connection->pendingRequests.find(requestId) != connection->pendingRequests.end())
        {
            connection->executionStatus[requestId] = executionStatus;

            Mantids30::DataFormat::JSON::Reader reader;
            // Existing peers send empty payloads for queue and execution failures.
            // Parse all received bytes rather than stopping at an embedded NUL.
            const bool parsingSuccessful = (maxAlloc == 0 && executionStatus != static_cast<uint8_t>(TaskExecutionStatus::SUCCESS))
                || reader.parse(std::string_view(payloadBytes, maxAlloc), connection->answers[requestId]);
            if (parsingSuccessful)
            {
                if (maxAlloc == 0)
                {
                    connection->answers[requestId] = nullptr;
                }
                // Notify that there is a new answer... everyone have to check if it's for him.
                connection->cvAnswers.notify_all();
            }
            else
            {
                // if not able to answer, please remove from answers...
                // TODO: notify this malformed data...
                connection->answers.erase(requestId);
                connection->executionStatus.erase(requestId);
                connection->pendingRequests.erase(requestId);
            }
        }
        else
        {
            lk.unlock();
            eventUnexpectedAnswerReceived(connection, std::string(payloadBytes, maxAlloc));
        }
    }

    delete[] payloadBytes;
    return 1;
}

int Mantids30::Protocol::FastRPC1::processQuery(const std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> &stream, const std::string &key, const float &priority, std::shared_mutex *mtDone, std::mutex *mtSocket,
                           const std::shared_ptr<void> &context, const std::string &data)
{
    uint32_t maxAlloc = m_maxMessageSize;
    uint64_t requestId;
    char *payloadBytes;
    bool ok;

    ////////////////////////////////////////////////////////////
    // READ THE REQUEST ID.
    requestId = stream->readU<uint64_t>(&ok);
    if (!ok || !requestId)
    {
        return -1;
    }
    // READ THE METHOD NAME.
    std::string methodName = stream->readStringEx<uint8_t>(&ok);
    if (!ok)
    {
        return -2;
    }
    // READ THE PAYLOAD...
    payloadBytes = stream->readBlockWAllocEx<uint32_t>(&maxAlloc);
    if (payloadBytes == nullptr)
    {
        return -3;
    }

    ////////////////////////////////////////////////////////////
    // Process / Inject task:
    Mantids30::DataFormat::JSON::Reader reader;
    std::shared_ptr<Mantids30::Protocol::FastRPC1::ThreadParameters> params = std::make_shared<Mantids30::Protocol::FastRPC1::ThreadParameters>();
    params->requestId = requestId;
    params->methodName = methodName;
    params->done = mtDone;
    params->mtSocket = mtSocket;
    params->streamBack = stream;
    params->caller = this;
    params->key = key;
    params->data = data;
    params->context = context;
    params->maxMessageSize = m_maxMessageSize;

    bool parsingSuccessful = reader.parse(std::string_view(payloadBytes, maxAlloc), params->payload);
    delete[] payloadBytes;

    if (!parsingSuccessful)
    {
        // Bad Incoming JSON... Disconnect
        //delete params;
        return -3;
    }
    else
    {
        // The map reference keeps the connection and its socket mutex alive.
        // Unlike a shared_mutex lock, it may be released by the worker thread.
        m_connectionsByKeyId.openElement(key);
        if (!m_threadPool->pushTask(executeRPCTask, params, m_queuePushTimeoutInMS, priority, key))
        {
            // Can't push the task in the queue. Null answer.
            eventFullQueueDrop(params.get());
            sendRPCAnswer(params.get(), "", static_cast<uint8_t>(TaskExecutionStatus::ERR_REMOTE_QUEUE_OVERFLOW));
            m_connectionsByKeyId.releaseElement(key);
            //delete params;
        }
    }
    return 1;
}

std::shared_ptr<void> Mantids30::Protocol::FastRPC1::getOverwriteObject() const
{
    return std::atomic_load(&m_overwriteContext);
}

void Mantids30::Protocol::FastRPC1::setOverwriteObject(const std::shared_ptr<void> &newOverwriteObject)
{
    std::atomic_store(&m_overwriteContext, newOverwriteObject);
}

uint32_t Mantids30::Protocol::FastRPC1::getRWTimeout() const
{
    return m_rwTimeout;
}

void Mantids30::Protocol::FastRPC1::setRWTimeout(uint32_t _rwTimeout)
{
    m_rwTimeout = _rwTimeout;
}

void Mantids30::Protocol::FastRPC1::setRemoteExecutionDisconnectedTries(const uint32_t &value)
{
    m_remoteExecutionDisconnectedTries = value;
}

void Mantids30::Protocol::FastRPC1::setRemoteExecutionTimeoutInMS(const uint32_t &value)
{
    m_remoteExecutionTimeoutInMS = value;
}

int Mantids30::Protocol::FastRPC1::processConnection(const std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> &stream, const std::string &key, const Mantids30::Protocol::FastRPC1::CallBackOnConnected &_cb_OnConnected, const float &keyDistFactor,
                                const std::shared_ptr<void> &context, const std::string &data)
{
#ifndef _WIN32
    pthread_setname_np(pthread_self(), "FRPC:procCNT");
#endif

    int ret = 1;

    std::shared_mutex mtDone;
    std::mutex mtSocket;

    Mantids30::Protocol::FastRPC1::Connection *connection = new Mantids30::Protocol::FastRPC1::Connection;
    connection->context = context;
    connection->data = data;
    connection->mtSocket = &mtSocket;
    connection->key = key;
    connection->stream = stream;

    if (!m_connectionsByKeyId.addElement(key, connection))
    {
        delete connection;
        return -2;
    }

    // Now here is connected....
    if (_cb_OnConnected.fastRPCCB_OnConnected != nullptr)
    {
        std::thread i = std::thread(_cb_OnConnected.fastRPCCB_OnConnected, key, _cb_OnConnected.context);
        i.detach();
    }

    stream->setReadTimeout(m_rwTimeout);
    stream->setWriteTimeout(m_rwTimeout);

    while (ret > 0)
    {
        ////////////////////////////////////////////////////////////
        // READ THE REQUEST TYPE.
        bool readOK;
        switch (stream->readU<uint8_t>(&readOK))
        {
        case 'A':
            // Process Answer
            ret = processAnswer(connection);
            break;
        case 'Q':
            // Process Query
            ret = processQuery(stream, key, keyDistFactor, &mtDone, &mtSocket, context, data);
            break;
        case 0:
            // Remote shutdown
            // TODO: clean up on exit and send the signal back?
            if (!readOK)
            { // <- read timeout.
                ret = -101;
            }
            else
            {
                ret = 0;
            }
            break;
        default:
            // Invalid protocol.
            ret = -100;
            break;
        }
        //        connection->lastReceivedData = time(nullptr);
    }

    {
        // Wake calls before waiting for workers: a method may itself be awaiting a reply.
        std::unique_lock<std::mutex> lk(connection->mtAnswers);
        connection->terminated = true;
    }
    connection->cvAnswers.notify_all();

    // Wait for both queued methods and remote callers before destroying local mutexes.
    m_connectionsByKeyId.destroyElement(key);
    stream->shutdownSocket();

    return ret;
}

void Mantids30::Protocol::FastRPC1::executeRPCTask(const std::shared_ptr<void> &taskData)
{
    Mantids30::Protocol::FastRPC1::ThreadParameters *params = static_cast<Mantids30::Protocol::FastRPC1::ThreadParameters *>(taskData.get());

    bool found = false;
    boost::json::value r = (static_cast<FastRPC1 *>(params->caller))->runLocalRPCMethod(params->methodName, params->key, params->data, params->context, params->payload, &found);
    std::string output = boost::json::serialize(r);
    sendRPCAnswer(params, output, found ? static_cast<uint8_t>(TaskExecutionStatus::SUCCESS) : static_cast<uint8_t>(TaskExecutionStatus::ERR_METHOD_NOT_FOUND));
    // Release at task completion, since the pool may retain taskData while idle.
    static_cast<FastRPC1 *>(params->caller)->m_connectionsByKeyId.releaseElement(params->key);
}

void Mantids30::Protocol::FastRPC1::sendRPCAnswer(Mantids30::Protocol::FastRPC1::ThreadParameters *params, const std::string &answer, uint8_t executionStatus)
{
    if (answer.size() > params->maxMessageSize && executionStatus == static_cast<uint8_t>(TaskExecutionStatus::SUCCESS))
    {
        // An omitted result must not be advertised as a successful execution.
        executionStatus = static_cast<uint8_t>(TaskExecutionStatus::ERR_GENERIC);
    }
    // Send a block.
    params->mtSocket->lock();
    if (params->streamBack->writeU<uint8_t>('A') && // ANSWER
        params->streamBack->writeU<uint64_t>(params->requestId) && params->streamBack->writeU<uint8_t>(executionStatus)
        && params->streamBack->writeStringEx<uint32_t>(answer.size() <= params->maxMessageSize ? answer : "", params->maxMessageSize))
    {
    }
    params->mtSocket->unlock();
}

void Mantids30::Protocol::FastRPC1::setMaxMessageSize(const uint32_t &value)
{
    m_maxMessageSize = value;
}

boost::json::value Mantids30::Protocol::FastRPC1::runRemoteRPCMethod(const std::string &connectionKey, std::string_view methodName, const boost::json::value &payload, boost::json::value *error, bool retryIfDisconnected)
{
    boost::json::value r;
    const std::string mMethodName{methodName};

    std::string output = boost::json::serialize(payload);
    const uint32_t maxMessageSize = m_maxMessageSize;

    // Match the method-name limit used by readStringEx/writeStringEx<uint8_t>.
    // Validate before writing any header bytes so the connection remains usable.
    if (mMethodName.size() > std::numeric_limits<uint8_t>::max() - 1)
    {
        if (error)
        {
            Mantids30::DataFormat::JSON::setMember(*error, "succeed", false);
            Mantids30::DataFormat::JSON::setMember(*error, "errorId", 1);
            Mantids30::DataFormat::JSON::setMember(*error, "errorMessage", "Method name exceeds the Maximum Method Name Size.");
        }
        return r;
    }

    if (output.size() > maxMessageSize)
    {
        if (error)
        {
            Mantids30::DataFormat::JSON::setMember(*error, "succeed", false);
            Mantids30::DataFormat::JSON::setMember(*error, "errorId", 1);
            Mantids30::DataFormat::JSON::setMember(*error, "errorMessage", "Payload exceed the Maximum Message Size.");
        }
        return r;
    }

    Mantids30::Protocol::FastRPC1::Connection *connection;

    uint32_t _tries = 0;
    while ((connection = static_cast<Mantids30::Protocol::FastRPC1::Connection *>(m_connectionsByKeyId.openElement(connectionKey))) == nullptr)
    {
        _tries++;
        if (_tries >= m_remoteExecutionDisconnectedTries || !retryIfDisconnected)
        {
            eventRemotePeerDisconnected(connectionKey, mMethodName, payload);
            if (error)
            {
                Mantids30::DataFormat::JSON::setMember(*error, "succeed", false);
                Mantids30::DataFormat::JSON::setMember(*error, "errorId", 2);
                Mantids30::DataFormat::JSON::setMember(*error, "errorMessage", "Abort after remote peer not found/connected.");
            }
            return r;
        }
        sleep(1);
    }

    uint64_t requestId;
    // Create a request ID.
    connection->mtReqIdCt.lock();
    requestId = connection->requestIdCounter++;
    connection->mtReqIdCt.unlock();

    {
        std::unique_lock<std::mutex> lk(connection->mtAnswers);
        // Create authorization to be inserted:
        connection->pendingRequests.insert(requestId);
    }

    connection->mtSocket->lock();
    const bool sent = connection->stream->writeU<uint8_t>('Q') && // QUERY FOR ANSWER
        connection->stream->writeU<uint64_t>(requestId) && connection->stream->writeStringEx<uint8_t>(mMethodName)
        && connection->stream->writeStringEx<uint32_t>(output, maxMessageSize);
    connection->mtSocket->unlock();

    if (!sent)
    {
        // Failed writes cannot receive a reply; wake every pending caller promptly.
        std::unique_lock<std::mutex> lk(connection->mtAnswers);
        connection->terminated = true;
        connection->cvAnswers.notify_all();
    }

    // Use one deadline so unrelated answers cannot extend this request's timeout.
    const auto deadline = std::chrono::steady_clock::now() + Ms(m_remoteExecutionTimeoutInMS);
    for (;;)
    {
        std::unique_lock<std::mutex> lk(connection->mtAnswers);

        // Check state before sleeping: the reader may have answered during the send.
        if (!connection->cvAnswers.wait_until(lk, deadline, [&] {
                return connection->answers.find(requestId) != connection->answers.end() || connection->terminated;
            }))
        {
            // break by timeout. (no answer)
            lk.unlock();
            eventRemoteExecutionTimedOut(connectionKey, mMethodName, payload);
            if (error)
            {
                Mantids30::DataFormat::JSON::setMember(*error, "succeed", false);
                Mantids30::DataFormat::JSON::setMember(*error, "errorId", 3);
                Mantids30::DataFormat::JSON::setMember(*error, "errorMessage", "Remote Execution Timed Out: No Answer Received.");
            }
            break;
        }

        if (lk.owns_lock() && connection->answers.find(requestId) != connection->answers.end())
        {
            // break by element found. (answer)
            uint8_t executionStatus = connection->executionStatus[requestId];
            r = connection->answers[requestId];
            if (error)
            {
                switch (executionStatus)
                {
                case 2:
                    Mantids30::DataFormat::JSON::setMember(*error, "succeed", true);
                    Mantids30::DataFormat::JSON::setMember(*error, "errorId", 0);
                    Mantids30::DataFormat::JSON::setMember(*error, "errorMessage", "Execution OK.");
                    break;
                case 3:
                    Mantids30::DataFormat::JSON::setMember(*error, "succeed", false);
                    Mantids30::DataFormat::JSON::setMember(*error, "errorId", 4);
                    Mantids30::DataFormat::JSON::setMember(*error, "errorMessage", "Remote Execution Failed: Full Queue.");
                    break;
                case 4:
                    Mantids30::DataFormat::JSON::setMember(*error, "succeed", false);
                    Mantids30::DataFormat::JSON::setMember(*error, "errorId", 5);
                    Mantids30::DataFormat::JSON::setMember(*error, "errorMessage", "Remote Execution Failed: Method Not Found.");
                    break;
                default:
                    Mantids30::DataFormat::JSON::setMember(*error, "succeed", false);
                    Mantids30::DataFormat::JSON::setMember(*error, "errorId", 99);
                    Mantids30::DataFormat::JSON::setMember(*error, "errorMessage", "Unknown Error.");
                    break;
                }
            }
            break;
        }

        if (lk.owns_lock() && connection->terminated)
        {
            if (error)
            {
                Mantids30::DataFormat::JSON::setMember(*error, "succeed", false);
                Mantids30::DataFormat::JSON::setMember(*error, "errorId", 6);
                Mantids30::DataFormat::JSON::setMember(*error, "errorMessage", "Connection is terminated: No Answer Received.");
            }
            break;
        }
    }

    {
        std::unique_lock<std::mutex> lk(connection->mtAnswers);
        // Revoke authorization to be inserted, clean results...
        connection->answers.erase(requestId);
        connection->executionStatus.erase(requestId);
        connection->pendingRequests.erase(requestId);
    }

    m_connectionsByKeyId.releaseElement(connectionKey);

    if (error)
    {
        if (!Mantids30::DataFormat::JSON::HAS_MEMBER(*error, "succeed"))
        {
            Mantids30::DataFormat::JSON::setMember(*error, "succeed", false);
            Mantids30::DataFormat::JSON::setMember(*error, "errorId", 99);
            Mantids30::DataFormat::JSON::setMember(*error, "errorMessage", "Unknown Error.");
        }
    }

    return r;
}

bool Mantids30::Protocol::FastRPC1::runRemoteClose(const std::string &connectionKey)
{
    bool r = false;

    Mantids30::Protocol::FastRPC1::Connection *connection;
    if ((connection = static_cast<Mantids30::Protocol::FastRPC1::Connection *>(m_connectionsByKeyId.openElement(connectionKey))) != nullptr)
    {
        connection->mtSocket->lock();
        r = connection->stream->writeU<uint8_t>(0);
        connection->mtSocket->unlock();

        m_connectionsByKeyId.releaseElement(connectionKey);
    }
    else
    {
        eventRemotePeerDisconnected(connectionKey, "", {});
    }
    return r;
}

std::set<std::string> Mantids30::Protocol::FastRPC1::getConnectionKeys()
{
    return m_connectionsByKeyId.getKeys();
}

bool Mantids30::Protocol::FastRPC1::checkConnectionKey(std::string_view connectionKey)
{
    return m_connectionsByKeyId.isMember(std::string(connectionKey));
}

void Mantids30::Protocol::FastRPC1::eventFullQueueDrop(Mantids30::Protocol::FastRPC1::ThreadParameters *) {}

void Mantids30::Protocol::FastRPC1::eventRemotePeerDisconnected(const std::string &, const std::string &, const boost::json::value &) {}

void Mantids30::Protocol::FastRPC1::eventRemoteExecutionTimedOut(const std::string &, const std::string &, const boost::json::value &) {}
