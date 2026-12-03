/** @file @brief Exercise FastRPC1 framing, callbacks and connection lifetimes. */
#include <Mantids30/Protocol/FastRPC1/fastrpc.h>

#include <cstdlib>
#include <functional>
#include <future>
#include <iostream>
#include <limits>
#include <vector>

namespace FastRPC1Tests::Regression
{
using Mantids30::Network::Sockets::Socket_Stream;
using Mantids30::Protocol::FastRPC1;
using namespace std::chrono_literals;

/** @brief Fail a regression independently of build assertion settings. */
void require(bool condition, const char *message)
{
    if (!condition)
    {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

/** @brief Return the payload unchanged for round-trip checks. */
boost::json::value echo(const std::shared_ptr<void> &, const std::string &, const boost::json::value &payload,
                        const std::shared_ptr<void> &, const std::string &)
{
    return payload;
}

/** @brief Invoke a nested call from event hooks to check callback lock ownership. */
class TestRPC : public FastRPC1
{
public:
    /** @brief Use a small pool while retaining concurrent method execution. */
    TestRPC() : FastRPC1(2, 1) {}

    bool reenterTimeout = false;
    std::atomic<bool> reenterUnexpected{false};
    std::atomic<bool> captureUnexpected{false};
    std::promise<std::string> unexpectedAnswer;
    bool nestedSucceeded = false;

protected:
    /** @brief An event callback may use the same connection synchronously. */
    void eventRemoteExecutionTimedOut(const std::string &key, const std::string &, const boost::json::value &) override
    {
        if (reenterTimeout)
        {
            reenterTimeout = false;
            boost::json::value error;
            runRemoteRPCMethod(key, "nested", {}, &error, false);
            nestedSucceeded = error.at("succeed").as_bool();
        }
    }

    /** @brief Unexpected-answer hooks may also issue a call without answer-lock deadlocks. */
    void eventUnexpectedAnswerReceived(Connection *, const std::string &answer) override
    {
        if (captureUnexpected.exchange(false))
        {
            unexpectedAnswer.set_value(answer);
        }
        if (reenterUnexpected)
        {
            // The reader cannot wait for its own next frame, but it can register a call
            // with a zero timeout to exercise acquisition of the answer mutex.
            reenterUnexpected = false;
            setRemoteExecutionTimeoutInMS(0);
            runRemoteRPCMethod("peer", "nested", {}, nullptr, false);
        }
    }
};

/** @brief Own a real stream pair and keep the manager alive until its reader exits. */
struct Fixture
{
    TestRPC rpc;
    std::pair<std::shared_ptr<Socket_Stream>, std::shared_ptr<Socket_Stream>> streams = Socket_Stream::GetSocketPair();
    std::future<int> reader;

    /** @brief Register a connection with bounded waits for test failures. */
    Fixture()
    {
        require(streams.first && streams.second, "Cannot create socket pair");
        streams.second->setReadTimeout(2);
        streams.second->setWriteTimeout(2);
        rpc.setRemoteExecutionTimeoutInMS(100);
        reader = std::async(std::launch::async, [this] { return rpc.processConnection(streams.first, "peer"); });
        const auto deadline = std::chrono::steady_clock::now() + 2s;
        while (!rpc.checkConnectionKey("peer"))
        {
            require(std::chrono::steady_clock::now() < deadline, "Connection did not start");
            std::this_thread::yield();
        }
    }

    /** @brief Release a blocked reader before the manager and socket mutex are destroyed. */
    ~Fixture()
    {
        streams.second->shutdownSocket();
        if (reader.valid())
        {
            require(reader.wait_for(3s) == std::future_status::ready, "Connection did not finish");
            reader.get();
        }
    }

    /** @brief Read one complete query from the independently scripted peer. */
    uint64_t readQuery(const std::string &expectedMethod)
    {
        bool ok = false;
        require(streams.second->readU<uint8_t>(&ok) == 'Q' && ok, "Missing query frame");
        const auto id = streams.second->readU<uint64_t>(&ok);
        require(ok && id != 0, "Invalid query ID");
        const auto method = streams.second->readStringEx<uint8_t>(&ok);
        require(ok && method == expectedMethod, "Unexpected query method");
        streams.second->readStringEx<uint32_t>(&ok);
        require(ok, "Incomplete query payload");
        return id;
    }

    /** @brief Write a framed response, including intentionally empty or malformed JSON. */
    void answer(uint64_t id, uint8_t status, const std::string &payload)
    {
        require(streams.second->writeU<uint8_t>('A') && streams.second->writeU<uint64_t>(id)
                    && streams.second->writeU<uint8_t>(status) && streams.second->writeStringEx<uint32_t>(payload),
                "Cannot write answer");
    }

    /** @brief Write a query without using the RPC request implementation under test. */
    void query(uint64_t id, const std::string &method, const std::string &payload)
    {
        require(streams.second->writeU<uint8_t>('Q') && streams.second->writeU<uint64_t>(id)
                    && streams.second->writeStringEx<uint8_t>(method) && streams.second->writeStringEx<uint32_t>(payload),
                "Cannot write query");
    }
};

/** @brief Close returns the actual frame write result. */
void checkClose()
{
    Fixture fixture;
    require(fixture.rpc.runRemoteClose("peer"), "Successful remote close returned false");
    bool ok = false;
    require(fixture.streams.second->readU<uint8_t>(&ok) == 0 && ok, "Close frame missing");
    require(!fixture.rpc.runRemoteClose("missing"), "Missing connection close succeeded");
}

/** @brief Existing peers encode queue rejection with an empty response payload. */
void checkEmptyErrors()
{
    Fixture fixture;
    for (const auto status : {uint8_t(3), uint8_t(4), uint8_t(1), uint8_t(99)})
    {
        auto peer = std::async(std::launch::async, [&] { fixture.answer(fixture.readQuery("error"), status, ""); });
        boost::json::value error = {{"succeed", true}, {"errorId", 0}, {"errorMessage", "Execution OK."}};
        const auto result = fixture.rpc.runRemoteRPCMethod("peer", "error", {}, &error, false);
        peer.get();
        const int expected = status == 3 ? 4 : status == 4 ? 5 : 99;
        require(result.is_null() && !error.at("succeed").as_bool() && error.at("errorId").as_int64() == expected,
                "Empty error response became a timeout or retained stale success fields");
        require(error.at("errorMessage").as_string() != "Execution OK.", "Generic failure retained success message");
    }
}

/** @brief Produce a result larger than the request for deterministic response-size checks. */
boost::json::value largeResult(const std::shared_ptr<void> &, const std::string &, const boost::json::value &,
                               const std::shared_ptr<void> &, const std::string &)
{
    return boost::json::value(std::string(64, 'x'));
}

/** @brief The server must mark an oversized method result as a failed execution. */
void checkOversizedAnswer()
{
    Fixture fixture;
    require(fixture.rpc.addMethod("echo", {echo, nullptr}), "Cannot register echo");
    fixture.rpc.setMaxMessageSize(16);
    fixture.query(1, "echo", "\"small\"");
    bool ok = false;
    require(fixture.streams.second->readU<uint8_t>(&ok) == 'A' && ok, "Missing answer");
    require(fixture.streams.second->readU<uint64_t>(&ok) == 1 && ok, "Wrong answer ID");
    require(fixture.streams.second->readU<uint8_t>(&ok) == 2 && ok, "Small answer failed");
    require(fixture.streams.second->readStringEx<uint32_t>(&ok) == "\"small\"" && ok, "Small answer changed");

    require(fixture.rpc.addMethod("large", {largeResult, nullptr}), "Cannot register large result");
    fixture.query(2, "large", "null");
    require(fixture.streams.second->readU<uint8_t>(&ok) == 'A' && ok, "Missing bounded answer");
    fixture.streams.second->readU<uint64_t>(&ok);
    require(ok, "Missing bounded answer ID");
    const auto status = fixture.streams.second->readU<uint8_t>(&ok);
    require(ok, "Missing bounded answer status");
    const auto payload = fixture.streams.second->readStringEx<uint32_t>(&ok);
    require(ok && status == 1 && payload.empty(), "Oversized result did not produce a bounded generic failure");

    // A small limit must not replace an existing method-not-found status.
    fixture.rpc.setMaxMessageSize(1);
    fixture.query(3, "missing", "0");
    require(fixture.streams.second->readU<uint8_t>(&ok) == 'A' && ok, "Missing method answer absent");
    require(fixture.streams.second->readU<uint64_t>(&ok) == 3 && ok, "Missing method answer ID changed");
    require(fixture.streams.second->readU<uint8_t>(&ok) == 4 && ok, "Small limit replaced the method-not-found status");
    require(fixture.streams.second->readStringEx<uint32_t>(&ok).empty() && ok, "Small limit emitted an oversized error payload");
}

/** @brief Queue rejection must reach callers with the existing queue-overflow error. */
void checkQueueRejection()
{
    Fixture fixture;
    fixture.rpc.stop();
    fixture.query(7, "echo", "null");
    bool ok = false;
    require(fixture.streams.second->readU<uint8_t>(&ok) == 'A' && ok, "Queue rejection lost answer");
    require(fixture.streams.second->readU<uint64_t>(&ok) == 7 && ok, "Queue rejection lost ID");
    require(fixture.streams.second->readU<uint8_t>(&ok) == 3 && ok, "Queue rejection lost status");
    fixture.streams.second->readStringEx<uint32_t>(&ok);
    require(ok, "Queue rejection frame incomplete");
}

/** @brief Register another method from inside a method callback. */
boost::json::value registerMethod(const std::shared_ptr<void> &context, const std::string &, const boost::json::value &,
                                 const std::shared_ptr<void> &, const std::string &)
{
    return std::static_pointer_cast<FastRPC1>(context)->addMethod("added", {echo, nullptr});
}

/** @brief Registered callbacks must execute without holding the method registry lock. */
void checkMethodReentry()
{
    auto rpc = std::make_shared<FastRPC1>(1, 1);
    require(rpc->addMethod("register", {registerMethod, nullptr}), "Cannot register callback");
    rpc->setOverwriteObject(rpc);
    bool found = false;
    const auto result = rpc->runLocalRPCMethod("register", "peer", "", nullptr, {}, &found);
    rpc->setOverwriteObject(nullptr);
    require(found && result.as_bool(), "Callback could not register another method");
}

/** @brief A timeout event can issue an answered nested RPC on the same connection. */
void checkTimeoutReentry()
{
    Fixture fixture;
    fixture.rpc.reenterTimeout = true;
    auto peer = std::async(std::launch::async, [&] {
        fixture.readQuery("timeout");
        fixture.answer(fixture.readQuery("nested"), 2, "true");
    });
    boost::json::value error;
    fixture.rpc.runRemoteRPCMethod("peer", "timeout", {}, &error, false);
    peer.get();
    require(fixture.rpc.nestedSucceeded && error.at("errorId").as_int64() == 3, "Timeout callback reentry failed");
}

/** @brief An unexpected-answer event must be able to acquire the answer mutex. */
void checkUnexpectedReentry()
{
    Fixture fixture;
    fixture.rpc.reenterUnexpected = true;
    fixture.answer(999, 2, "null");
    fixture.readQuery("nested");
    require(fixture.streams.second->writeU<uint8_t>(0), "Cannot close peer");
    require(fixture.reader.wait_for(1s) == std::future_status::ready, "Unexpected-answer callback deadlocked");
}

/** @brief Preserve JSON parser compatibility and pass complete frames to event hooks. */
void checkCompleteJSON()
{
    Fixture fixture;
    auto peer = std::async(std::launch::async, [&] {
        fixture.answer(fixture.readQuery("malformed"), 2, std::string("true\0false", 10));
    });
    boost::json::value error;
    const auto result = fixture.rpc.runRemoteRPCMethod("peer", "malformed", {}, &error, false);
    peer.get();
    // The library's JSON reader intentionally accepts the first value with trailing data.
    require(result.is_bool() && result.as_bool() && error.at("succeed").as_bool(), "Existing JSON parsing behavior changed");

    fixture.rpc.captureUnexpected = true;
    auto unexpected = fixture.rpc.unexpectedAnswer.get_future();
    const std::string binary("true\0false", 10);
    fixture.answer(999, 2, binary);
    require(unexpected.wait_for(1s) == std::future_status::ready && unexpected.get() == binary,
            "Unexpected-answer callback lost bytes after an embedded NUL");
}

/** @brief Reject method names that cannot fit the existing one-byte name framing. */
void checkMethodLength()
{
    Fixture fixture;
    boost::json::value error;
    fixture.rpc.runRemoteRPCMethod("peer", std::string(255, 'x'), {}, &error, false);
    require(error.at("errorId").as_int64() == 1, "Unencodable method was sent as a partial frame");
    auto peer = std::async(std::launch::async, [&] { fixture.answer(fixture.readQuery(std::string(254, 'x')), 2, "true"); });
    fixture.rpc.runRemoteRPCMethod("peer", std::string(254, 'x'), {}, &error, false);
    peer.get();
    require(error.at("succeed").as_bool(), "Rejected name damaged the next valid request");
}

/** @brief Keep the result of a nested call made by a server method. */
struct NestedState
{
    FastRPC1 *rpc = nullptr;
    std::promise<boost::json::value> result;
};

/** @brief Issue a call whose peer disconnects while the method is still running. */
boost::json::value nestedMethod(const std::shared_ptr<void> &context, const std::string &key, const boost::json::value &,
                               const std::shared_ptr<void> &, const std::string &)
{
    const auto state = std::static_pointer_cast<NestedState>(context);
    boost::json::value error;
    state->rpc->runRemoteRPCMethod(key, "nested", {}, &error, false);
    state->result.set_value(error);
    return {};
}

/** @brief Disconnect must wake nested calls before waiting for worker completion. */
void checkTaskDisconnect()
{
    Fixture fixture;
    fixture.rpc.setRemoteExecutionTimeoutInMS(2500);
    auto state = std::make_shared<NestedState>();
    state->rpc = &fixture.rpc;
    auto result = state->result.get_future();
    require(fixture.rpc.addMethod("outer", {nestedMethod, state}), "Cannot register nested method");
    fixture.query(1, "outer", "null");
    fixture.readQuery("nested");
    require(fixture.streams.second->writeU<uint8_t>(0), "Cannot send close");
    require(result.wait_for(800ms) == std::future_status::ready, "Disconnect waited for a running method before waking its call");
    require(result.get().at("errorId").as_int64() == 6, "Nested call did not report termination");
    require(fixture.reader.wait_for(1s) == std::future_status::ready, "Task reference prevented connection cleanup");
}

/** @brief Rapid destruction must not miss a pinger shutdown notification. */
void checkShutdown()
{
    for (unsigned i = 0; i < 100; ++i)
    {
        FastRPC1 rpc(1, 1);
    }
}

/** @brief A null callback must never be accepted as a callable method. */
void checkNullMethod()
{
    FastRPC1 rpc(1, 1);
    require(!rpc.addMethod("null", {nullptr, nullptr}), "Null method callback accepted");
}

/** @brief Exchange concurrent calls in both directions and preserve existing error codes. */
void checkBidirectional()
{
    Fixture fixture;
    FastRPC1 peer(2, 1);
    peer.setRemoteExecutionTimeoutInMS(1000);
    fixture.rpc.setRemoteExecutionTimeoutInMS(1000);
    require(peer.addMethod("echo", {echo, nullptr}) && fixture.rpc.addMethod("echo", {echo, nullptr}), "Cannot register echo methods");
    auto reader = std::async(std::launch::async, [&] { return peer.processConnection(fixture.streams.second, "server"); });
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (!peer.checkConnectionKey("server"))
    {
        require(std::chrono::steady_clock::now() < deadline, "Peer connection did not start");
        std::this_thread::yield();
    }

    std::vector<std::future<void>> callers;
    for (unsigned caller = 0; caller < 8; ++caller)
    {
        callers.push_back(std::async(std::launch::async, [&, caller] {
            FastRPC1 &rpc = caller % 2 == 0 ? static_cast<FastRPC1 &>(fixture.rpc) : peer;
            const std::string key = caller % 2 == 0 ? "peer" : "server";
            for (unsigned i = 0; i < 25; ++i)
            {
                const boost::json::value payload = {{"caller", caller}, {"sequence", i}, {"text", "a\nb"}};
                boost::json::value error;
                const auto result = rpc.runRemoteRPCMethod(key, "echo", payload, &error, false);
                require(error.at("succeed").as_bool() && result == payload, "Concurrent bidirectional result changed");
            }
        }));
    }
    for (auto &caller : callers)
    {
        caller.get();
    }

    boost::json::value error;
    fixture.rpc.runRemoteRPCMethod("peer", "missing", {}, &error, false);
    require(error.at("errorId").as_int64() == 5, "Missing method error changed");
    peer.stop();
    fixture.rpc.runRemoteRPCMethod("peer", "echo", {}, &error, false);
    require(error.at("errorId").as_int64() == 4, "Queue rejection was not reported end to end");
    require(fixture.rpc.runRemoteClose("peer"), "Bidirectional close failed");
    require(reader.wait_for(2s) == std::future_status::ready && reader.get() == 0, "Peer reader did not close normally");
}

/** @brief Keep queued methods blocked until the connection has received a close frame. */
struct DrainState
{
    std::promise<void> release;
    std::shared_future<void> ready = release.get_future().share();
    std::atomic<unsigned> completed{0};
};

/** @brief Record method completion only after the test releases its execution gate. */
boost::json::value drainMethod(const std::shared_ptr<void> &context, const std::string &, const boost::json::value &payload,
                              const std::shared_ptr<void> &, const std::string &)
{
    const auto state = std::static_pointer_cast<DrainState>(context);
    state->ready.wait();
    ++state->completed;
    return payload;
}

/** @brief Closing a connection must retain all queued and running method resources. */
void checkTaskDrain()
{
    Fixture fixture;
    auto state = std::make_shared<DrainState>();
    require(fixture.rpc.addMethod("drain", {drainMethod, state}), "Cannot register draining method");
    for (uint64_t id = 1; id <= 12; ++id)
    {
        fixture.query(id, "drain", "true");
    }
    require(fixture.streams.second->writeU<uint8_t>(0), "Cannot close queued connection");
    require(fixture.reader.wait_for(50ms) == std::future_status::timeout, "Connection destroyed resources of queued methods");
    state->release.set_value();
    std::set<uint64_t> answers;
    for (unsigned i = 0; i < 12; ++i)
    {
        bool ok = false;
        require(fixture.streams.second->readU<uint8_t>(&ok) == 'A' && ok, "Queued answer missing");
        const auto id = fixture.streams.second->readU<uint64_t>(&ok);
        require(ok && id >= 1 && id <= 12 && answers.insert(id).second, "Queued answer ID changed or repeated");
        require(fixture.streams.second->readU<uint8_t>(&ok) == 2 && ok, "Queued method failed");
        require(fixture.streams.second->readStringEx<uint32_t>(&ok) == "true" && ok, "Queued answer payload changed");
    }
    require(fixture.reader.wait_for(1s) == std::future_status::ready && state->completed == 12, "Queued methods did not drain");
}

/** @brief Emulate a failed writer while its reader remains occupied until explicitly released. */
class FailedWriteStream : public Socket_Stream
{
public:
    /** @brief Block reception independently of write-side failure notifications. */
    ssize_t partialRead(void *, const size_t &) override
    {
        std::unique_lock<std::mutex> lock(mutex);
        changed.wait(lock, [this] { return finished; });
        return 0;
    }

    /** @brief Fail every write before a complete request can be sent. */
    ssize_t partialWrite(const void *, const size_t &) override { return -1; }

    /** @brief Keep the scripted reader occupied to isolate failed-send handling. */
    int shutdownSocket(int = SHUT_RDWR) override { return 0; }

    /** @brief Allow the reader to observe EOF after the caller has handled its send failure. */
    void finishReading()
    {
        std::unique_lock<std::mutex> lock(mutex);
        finished = true;
        changed.notify_all();
    }

private:
    std::mutex mutex;
    std::condition_variable changed;
    bool finished = false;
};

/** @brief A failed send must finish without waiting for the execution timeout or reader. */
void checkFailedWrite()
{
    FastRPC1 rpc(1, 1);
    rpc.setRemoteExecutionTimeoutInMS(2000);
    auto stream = std::make_shared<FailedWriteStream>();
    auto reader = std::async(std::launch::async, [&] { return rpc.processConnection(stream, "peer"); });
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (!rpc.checkConnectionKey("peer"))
    {
        require(std::chrono::steady_clock::now() < deadline, "Failed-write connection did not start");
        std::this_thread::yield();
    }
    auto caller = std::async(std::launch::async, [&] {
        boost::json::value error;
        rpc.runRemoteRPCMethod("peer", "failed", {}, &error, false);
        return error;
    });
    require(caller.wait_for(400ms) == std::future_status::ready, "Failed write waited for an execution timeout");
    require(caller.get().at("errorId").as_int64() == 6, "Failed write did not report termination");
    require(!rpc.runRemoteClose("peer"), "Failed close write returned success");
    stream->finishReading();
    require(reader.wait_for(1s) == std::future_status::ready, "Failed-write reader did not finish");
    reader.get();
}

/** @brief Configuration setters may run while callbacks and getters use their snapshots. */
void checkConcurrentConfiguration()
{
    FastRPC1 rpc(1, 1);
    require(rpc.addMethod("echo", {echo, nullptr}), "Cannot register configuration test callback");
    auto writer = std::async(std::launch::async, [&] {
        for (unsigned i = 0; i < 2000; ++i)
        {
            rpc.setOverwriteObject(std::make_shared<unsigned>(i));
            rpc.setPingInterval(i % 10 + 1);
            rpc.setRWTimeout(i % 20 + 1);
        }
    });
    for (unsigned i = 0; i < 2000; ++i)
    {
        bool found = false;
        const auto result = rpc.runLocalRPCMethod("echo", "peer", "", nullptr, true, &found);
        require(found && result.as_bool(), "Configuration update damaged method execution");
        const auto context = rpc.getOverwriteObject();
        if (context)
        {
            require(*std::static_pointer_cast<unsigned>(context) < 2000, "Invalid context snapshot");
        }
        require(rpc.getPingInterval() <= 20 && rpc.getRWTimeout() <= 40, "Invalid configuration snapshot");
    }
    writer.get();
}

/** @brief Reject incomplete request IDs even when their received bytes form a nonzero value. */
void checkTruncatedFrames()
{
    for (char type : {'Q', 'A'})
    {
        Fixture fixture;
        const char frame[] = {type, 1};
        require(fixture.streams.second->writeFull(frame, sizeof(frame)), "Cannot write truncated header");
        fixture.streams.second->shutdownSocket(SHUT_WR);
        require(fixture.reader.wait_for(1s) == std::future_status::ready, "Truncated frame did not close the reader");
        require(fixture.reader.get() == -1, "Incomplete request ID was treated as a complete header");
    }
}
} // namespace FastRPC1Tests::Regression

/** @brief Run one independent regression per CTest invocation. */
int main(int argc, char **argv)
{
    using namespace FastRPC1Tests::Regression;
    const std::map<std::string, std::function<void()>> cases = {
        {"close", checkClose}, {"empty_errors", checkEmptyErrors}, {"oversized_answer", checkOversizedAnswer},
        {"queue_rejection", checkQueueRejection}, {"method_reentry", checkMethodReentry},
        {"timeout_reentry", checkTimeoutReentry}, {"unexpected_reentry", checkUnexpectedReentry},
        {"complete_json", checkCompleteJSON}, {"method_length", checkMethodLength},
        {"task_disconnect", checkTaskDisconnect}, {"shutdown", checkShutdown}, {"null_method", checkNullMethod},
        {"bidirectional", checkBidirectional}, {"task_drain", checkTaskDrain}, {"failed_write", checkFailedWrite},
        {"configuration", checkConcurrentConfiguration}, {"truncated_frames", checkTruncatedFrames}
    };
    require(argc == 2 && cases.find(argv[1]) != cases.end(), "Expected a regression case name");
    cases.at(argv[1])();
    return EXIT_SUCCESS;
}
