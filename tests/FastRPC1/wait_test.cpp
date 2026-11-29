/** @file @brief Regress early RPC answers and timeout extension by unrelated answers. */
#include <Mantids30/Protocol/FastRPC1/fastrpc.h>
#include <boost/endian/conversion.hpp>
#include <algorithm>
#include <deque>
#include <functional>
#include <future>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>

using Mantids30::Protocol::FastRPC1;
using Mantids30::Network::Sockets::Socket_Stream;
using namespace std::chrono_literals;

namespace FastRPC1Tests::Wait
{
/** @brief Fail independently of build assertion settings. */
void require(bool condition, const char *message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

/** @brief Emulate a framed peer and observe when FastRPC has finished processing an answer. */
class PeerStream : public Socket_Stream
{
public:
    std::function<void(uint64_t, const std::string &)> onQuery;

    /** @brief Decode complete outbound queries before invoking the scripted peer. */
    ssize_t partialWrite(const void *data, const size_t &size) override
    {
        const auto *bytes = static_cast<const unsigned char *>(data);
        output.insert(output.end(), bytes, bytes + size);
        if (output.size() >= 10)
        {
            const size_t headerSize = 10 + output[9] + 4;
            if (output.size() >= headerSize)
            {
                const auto length = boost::endian::endian_load<uint32_t, 4, boost::endian::order::big>(output.data() + headerSize - 4);
                if (output.size() == headerSize + length)
                {
                    const auto id = boost::endian::endian_load<uint64_t, 8, boost::endian::order::big>(output.data() + 1);
                    const std::string method(output.begin() + 10, output.begin() + headerSize - 4);
                    output.clear();
                    onQuery(id, method);
                }
            }
        }
        return static_cast<ssize_t>(size);
    }

    /** @brief Deliver frames; the following read proves the preceding answer was processed. */
    ssize_t partialRead(void *data, const size_t &size) override
    {
        std::unique_lock<std::mutex> lock(mutex);
        if (consumed)
        {
            ++processed;
            consumed = false;
            changed.notify_all();
        }
        changed.wait(lock, [&] { return !frames.empty(); });
        auto &frame = frames.front();
        const auto count = std::min(size, frame.size() - offset);
        std::copy_n(frame.data() + offset, count, static_cast<unsigned char *>(data));
        offset += count;
        if (offset == frame.size())
        {
            frames.pop_front();
            offset = 0;
            consumed = true;
        }
        return static_cast<ssize_t>(count);
    }

    /** @brief Queue a successful answer and optionally hold the sender until it is processed. */
    void answer(uint64_t id, bool beforeWriteReturns = false)
    {
        // FastRPC answer: type, request ID, success status, length and JSON payload.
        std::vector<unsigned char> frame(16);
        frame[0] = 'A';
        boost::endian::endian_store<uint64_t, 8, boost::endian::order::big>(frame.data() + 1, id);
        frame[9] = static_cast<uint8_t>(FastRPC1::TaskExecutionStatus::SUCCESS);
        boost::endian::endian_store<uint32_t, 4, boost::endian::order::big>(frame.data() + 10, 2);
        frame[14] = '{';
        frame[15] = '}';
        std::unique_lock<std::mutex> lock(mutex);
        const auto target = ++submitted;
        frames.push_back(std::move(frame));
        changed.notify_all();
        if (beforeWriteReturns)
        {
            require(changed.wait_for(lock, 2s, [&] { return processed >= target; }), "Answer was not processed before sender resumed");
        }
    }

    /** @brief End the protocol reader with a normal FastRPC close frame. */
    void closePeer()
    {
        std::scoped_lock lock(mutex);
        frames.push_back({0});
        changed.notify_all();
    }

private:
    std::vector<unsigned char> output;
    std::mutex mutex;
    std::condition_variable changed;
    std::deque<std::vector<unsigned char>> frames;
    size_t offset = 0;
    size_t submitted = 0;
    size_t processed = 0;
    bool consumed = false;
};

/** @brief Own the reader thread and close it even when a regression check fails. */
struct Fixture
{
    FastRPC1 rpc;
    std::shared_ptr<PeerStream> stream = std::make_shared<PeerStream>();
    std::future<int> reader;

    /** @brief Start a connection with a short test timeout. */
    Fixture()
    {
        rpc.setRemoteExecutionTimeoutInMS(200);
        reader = std::async(std::launch::async, [&] { return rpc.processConnection(stream, "peer"); });
        const auto deadline = std::chrono::steady_clock::now() + 2s;
        while (!rpc.checkConnectionKey("peer"))
        {
            require(std::chrono::steady_clock::now() < deadline, "Connection did not start");
            std::this_thread::yield();
        }
    }

    /** @brief Unblock and join the protocol reader before destroying the RPC manager. */
    ~Fixture()
    {
        stream->closePeer();
        reader.wait();
    }
};

/** @brief A response processed during the send must succeed without any later notification. */
void checkEarlyAnswer()
{
    Fixture fixture;
    fixture.stream->onQuery = [&](uint64_t id, const std::string &) { fixture.stream->answer(id, true); };
    boost::json::value error;
    const auto result = fixture.rpc.runRemoteRPCMethod("peer", "early", {}, &error, false);
    require(error.at("succeed").as_bool() && result.is_object(), "Already received answer was lost and reported as a timeout");
}

/** @brief Other calls must not extend the deadline of a request that never receives an answer. */
void checkFixedDeadline()
{
    Fixture fixture;
    std::promise<void> sent;
    fixture.stream->onQuery = [&](uint64_t id, const std::string &method) {
        if (method == "missing")
        {
            sent.set_value();
        }
        else
        {
            fixture.stream->answer(id);
        }
    };
    auto pending = std::async(std::launch::async, [&] {
        boost::json::value error;
        fixture.rpc.runRemoteRPCMethod("peer", "missing", {}, &error, false);
        return error;
    });
    sent.get_future().wait();
    auto traffic = std::async(std::launch::async, [&] {
        for (int i = 0; i < 20; ++i)
        {
            std::this_thread::sleep_for(25ms);
            boost::json::value error;
            fixture.rpc.runRemoteRPCMethod("peer", "answered", {}, &error, false);
            require(error.at("succeed").as_bool(), "Unrelated RPC failed");
        }
    });
    const bool onTime = pending.wait_for(400ms) == std::future_status::ready;
    traffic.get();
    const auto error = pending.get();
    require(onTime, "Unrelated answers extended the execution timeout");
    require(!error.at("succeed").as_bool() && error.at("errorId").as_int64() == 3, "Missing answer did not report an execution timeout");
}
/** @brief Disconnecting a peer must wake a pending call and retain its distinct error. */
void checkDisconnected()
{
    Fixture fixture;
    fixture.stream->onQuery = [&](uint64_t, const std::string &) { fixture.stream->closePeer(); };
    boost::json::value error;
    fixture.rpc.runRemoteRPCMethod("peer", "disconnect", {}, &error, false);
    require(!error.at("succeed").as_bool() && error.at("errorId").as_int64() == 6, "Disconnect was reported as an execution timeout");
}
} // namespace FastRPC1Tests::Wait

using namespace FastRPC1Tests::Wait;

/** @brief Run the deterministic notification regression and concurrent deadline check. */
int main(int argc, char **argv)
{
    try
    {
        if (argc > 1 && std::string(argv[1]) == "deadline")
        {
            checkFixedDeadline();
        }
        else if (argc > 1 && std::string(argv[1]) == "disconnect")
        {
            checkDisconnected();
        }
        else
        {
            checkEarlyAnswer();
        }
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
