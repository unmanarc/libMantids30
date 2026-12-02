#include <Mantids30/Network/Chains/socket_chain_aes.h>
#include <Mantids30/Network/Chains/socket_chain.h>
#include <Mantids30/Network/Interfaces/virtualnetworkinterface.h>
#include <Mantids30/Network/Sockets/socket_stream_dummy.h>
#include <Mantids30/Network/Sockets/streams_bridge.h>
#include <algorithm>
#include <array>
#include <cstdarg>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <filesystem>
#include <future>
#include <iostream>
#include <limits>
#include <linux/if_tun.h>
#include <stdexcept>
#include <sys/ioctl.h>
#include <unistd.h>

using namespace Mantids30::Network;
using namespace Mantids30::Network::Sockets;
using namespace Mantids30::Network::Sockets::NetStreams;
using namespace std::chrono_literals;

// Interface mutations are modeled here; tests never change host configuration.
static short interfaceFlags = IFF_UP;
static bool failFlags = false;
static bool failMTU = false;
static bool failConfiguration = false;
static std::string tapName;

/** @brief Substitute an unprivileged control socket for interface configuration tests. */
extern "C" int socket(int domain, int type, int protocol)
{
    using SocketFunction = int (*)(int, int, int);
    static const auto create = reinterpret_cast<SocketFunction>(dlsym(RTLD_NEXT, "socket"));
    if (domain == AF_INET && type == SOCK_RAW && protocol == IPPROTO_TCP)
    {
        return create(AF_INET, SOCK_DGRAM, 0);
    }
    return create(domain, type, protocol);
}

/** @brief Open a harmless descriptor in place of the TAP device. */
extern "C" int open(const char *path, int flags, ...)
{
    using OpenFunction = int (*)(const char *, int, ...);
    static const auto openFile = reinterpret_cast<OpenFunction>(dlsym(RTLD_NEXT, "open"));
    if (std::strcmp(path, "/dev/net/tun") == 0)
    {
        return openFile("/dev/null", flags);
    }
    if ((flags & O_CREAT) || (flags & O_TMPFILE) == O_TMPFILE)
    {
        va_list args;
        va_start(args, flags);
        const auto mode = va_arg(args, mode_t);
        va_end(args);
        return openFile(path, flags, mode);
    }
    return openFile(path, flags);
}

/** @brief Model TAP creation and flag/MTU writes while forwarding read-only queries. */
extern "C" int ioctl(int descriptor, unsigned long request, ...)
{
    va_list args;
    va_start(args, request);
    void *argument = va_arg(args, void *);
    va_end(args);
    auto *interface = static_cast<ifreq *>(argument);
    if (request == TUNSETIFF)
    {
        tapName = interface->ifr_name;
        std::strcpy(interface->ifr_name, "mantids-test");
        return 0;
    }
    if (interface && std::strcmp(interface->ifr_name, "mantids-test") == 0)
    {
        if (request == SIOCGIFFLAGS)
        {
            interface->ifr_flags = interfaceFlags;
            return 0;
        }
        if (request == SIOCSIFFLAGS)
        {
            if (failFlags || failConfiguration)
            {
                failFlags = false;
                errno = EPERM;
                return -1;
            }
            interfaceFlags = interface->ifr_flags;
            return 0;
        }
        if (request == SIOCSIFMTU)
        {
            return 0;
        }
    }
    if (request == SIOCGIFMTU && failMTU)
    {
        errno = ENODEV;
        return -1;
    }
    using IoctlFunction = int (*)(int, unsigned long, ...);
    static const auto control = reinterpret_cast<IoctlFunction>(dlsym(RTLD_NEXT, "ioctl"));
    return control(descriptor, request, argument);
}

/** @brief Fail a regression immediately when its invariant does not hold. */
static void require(bool condition, const char *message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

/** @brief Count descriptors including the temporary directory enumeration handle. */
static size_t descriptorCount()
{
    const auto entries = std::filesystem::directory_iterator("/proc/self/fd");
    return static_cast<size_t>(std::distance(begin(entries), end(entries)));
}

/** @brief Verify a default bridge processor allocates buffers before transferring. */
static void bridgeDefault()
{
    auto source = std::make_shared<Socket_Stream_Dummy>();
    auto destination = std::make_shared<Socket_Stream_Dummy>();
    require(source->getSender()->append("hello", 5).has_value(), "input setup failed");
    Bridge_Thread processor;
    processor.setSocketEndpoints(source, destination, false);
    require(processor.startPipeSync(), "processor initialization failed");
    require(processor.processPipe(Side::FORWARD) == 5, "default processor failed to transfer");
    require(destination->getReceiver()->compare("hello", 5), "bridge payload changed");
}

/** @brief Receive a full wire-sized chunk when local outgoing chunks are smaller. */
static void bridgeChunks()
{
    auto source = std::make_shared<Socket_Stream_Dummy>();
    auto destination = std::make_shared<Socket_Stream_Dummy>();
    const std::string payload(std::numeric_limits<uint16_t>::max(), 'x');
    const uint16_t length = htons(static_cast<uint16_t>(payload.size()));
    require(destination->getSender()->append(&length, sizeof(length)).has_value(), "chunk header setup failed");
    require(destination->getSender()->append(payload.data(), payload.size()).has_value(), "chunk input setup failed");
    Bridge_Thread processor;
    processor.setBlockSize(32);
    processor.setSocketEndpoints(source, destination, true);
    require(processor.startPipeSync(), "processor initialization failed");
    require(processor.processPipe(Side::BACKWARD) == static_cast<int>(payload.size()), "large chunk transfer failed");
    require(source->getReceiver()->compare(payload.data(), payload.size()), "chunk payload changed");
}

/** @brief Closing either source must wake the other bridge direction without a timeout. */
static void bridgeShutdown()
{
    for (const auto side : {Side::FORWARD, Side::BACKWARD})
    {
        auto left = Socket_Stream::GetSocketPair();
        auto right = Socket_Stream::GetSocketPair();
        require(left.first && right.first, "socketpair failed");
        Bridge bridge;
        Bridge_Thread processor;
        processor.setBlockSize();
        bridge.setCustomPipeProcessor(&processor, false);
        require(bridge.setPeer(Side::BACKWARD, left.first) && bridge.setPeer(Side::FORWARD, right.first), "bridge setup failed");
        auto finished = std::async(std::launch::async, [&] { return bridge.process(); });
        const auto peer = side == Side::FORWARD ? left.second : right.second;
        require(peer->shutdownSocket(SHUT_WR) == 0, "peer shutdown failed");
        const bool ready = finished.wait_for(500ms) == std::future_status::ready;
        if (!ready)
        {
            // Release both reads before reporting the failure, so futures can join.
            left.second->shutdownSocket();
            right.second->shutdownSocket();
        }
        finished.get();
        require(ready, "bridge did not wake its opposite reader");
    }
}

/** @brief Observe whether a custom processor was destroyed at the requested time. */
class CountingProcessor : public Bridge_Thread
{
public:
    /** @brief Retain the external destruction counter. */
    explicit CountingProcessor(int *count) : m_count(count) {}
    /** @brief Count deletion after bridge processing. */
    ~CountingProcessor() override { ++*m_count; }
private:
    int *m_count;
};

/** @brief Verify both owned and borrowed custom processor lifetimes. */
static void bridgeOwnership()
{
    int destroyed = 0;
    Bridge bridge;
    bridge.setPeer(Side::FORWARD, std::make_shared<Socket_Stream_Dummy>());
    bridge.setPeer(Side::BACKWARD, std::make_shared<Socket_Stream_Dummy>());
    auto *owned = new CountingProcessor(&destroyed);
    owned->setBlockSize();
    bridge.setCustomPipeProcessor(owned, true);
    bridge.process();
    const bool deleted = destroyed == 1;
    if (!deleted)
    {
        delete owned;
    }
    require(deleted, "owned custom processor was not deleted");
    CountingProcessor borrowed(&destroyed);
    borrowed.setBlockSize();
    bridge.setCustomPipeProcessor(&borrowed, false);
    bridge.process();
    require(destroyed == 1, "borrowed custom processor was deleted");
}

/** @brief Exchange AES data with different read/write boundaries and repeated regeneration. */
static void aesTransfer()
{
    auto pair = Socket_Stream::GetSocketPair();
    require(pair.first && pair.second, "socketpair failed");
    Chains::Socket_Chain_AES first;
    Chains::Socket_Chain_AES second;
    first.setSocketFD(pair.first->adquireSocketFD());
    second.setSocketFD(pair.second->adquireSocketFD());
    first.setReadTimeout(2);
    second.setReadTimeout(2);
    first.setPhase1Key("regression");
    second.setPhase1Key("regression");
    // Leave small residual buffers to exercise cleanup below sizeof(size_t).
    first.setAESRegenBlockSize(128);
    second.setAESRegenBlockSize(128);
    auto handshake = std::async(std::launch::async, [&] { return first.postAcceptSubInitialization(); });
    const bool initialized = second.postConnectSubInitialization();
    require(handshake.get() && initialized, "AES handshake failed");
    require(first.partialRead(nullptr, 0) == 0 && first.partialWrite(nullptr, 0) == 0, "empty AES operation failed");
    std::string payload(4097, '\0');
    for (size_t i = 0; i < payload.size(); ++i)
    {
        payload[i] = static_cast<char>(i % 251);
    }
    const std::array<size_t, 5> lengths{{127, 1, 129, 511, 3329}};
    size_t offset = 0;
    for (const size_t length : lengths)
    {
        require(first.writeFull(payload.data() + offset, length), "AES write failed");
        offset += length;
    }
    second.setChunkSize(53);
    std::string received(payload.size(), '\0');
    require(second.readFull(&received[0], received.size()) && received == payload, "AES segmented payload mismatch");
    require(second.writeFull(payload.data(), payload.size()), "AES reverse write failed");
    first.setChunkSize(127);
    require(first.readFull(&received[0], received.size()) && received == payload, "AES reverse payload mismatch");
}

/** @brief Invalid AES regeneration sizes must fail without looping or allocating huge buffers. */
static void aesInvalid()
{
    for (const size_t size : {size_t{0}, size_t{1}, std::numeric_limits<size_t>::max()})
    {
        Chains::Socket_Chain_AES socket;
        socket.setPhase1Key("regression");
        socket.setAESRegenBlockSize(size);
        auto pair = Socket_Stream::GetSocketPair();
        require(pair.first && pair.second, "socketpair failed");
        socket.setSocketFD(pair.first->adquireSocketFD());
        socket.setReadTimeout(1);
        require(!socket.postAcceptSubInitialization(), "invalid AES size accepted");
    }
}

/** @brief Reopening and failed interface operations must release all their descriptors. */
static void interfacesLifecycle()
{
    const size_t before = descriptorCount();
    {
        Interfaces::NetworkInterfaceConfiguration configuration;
        for (int i = 0; i < 8; ++i)
        {
            require(configuration.openInterface("lo"), "loopback interface open failed");
        }
        require(descriptorCount() == before + 1, "reopening leaked interface descriptors");
        for (int i = 0; i < 8; ++i)
        {
            require(!configuration.openInterface("missing-iface"), "missing interface accepted");
        }
        require(descriptorCount() == before, "failed interface open leaked a descriptor");
        require(configuration.openInterface("lo"), "loopback interface reopen failed");
        failMTU = true;
        for (int i = 0; i < 8; ++i)
        {
            require(configuration.getMTU() == 0, "failed MTU query succeeded");
        }
        failMTU = false;
        require(descriptorCount() == before + 1, "failed MTU query leaked descriptors");
        require(configuration.getMTU() > 0, "loopback MTU query failed");
    }
    require(descriptorCount() == before, "interface destruction leaked a descriptor");
}

/** @brief MTU updates must preserve flags and a failed flag write must remain pending. */
static void interfacesFlags()
{
    Interfaces::NetworkInterfaceConfiguration configuration;
    require(configuration.openInterface("mantids-test"), "modeled interface open failed");
    configuration.setMTU(1500);
    require(configuration.apply(), "MTU apply failed");
    configuration.setPromiscMode(true);
    require(configuration.apply(), "promiscuous mode apply failed");
    require(interfaceFlags == (IFF_UP | IFF_PROMISC), "MTU union corrupted interface flags");
    configuration.setUP(false);
    failFlags = true;
    require(!configuration.apply(), "flag write failure was ignored");
    require(configuration.apply(), "retry after flag write failure failed");
    require(!(interfaceFlags & IFF_UP), "failed flag write was not retried");
}

/** @brief Default TAP naming, repeated starts, and configuration failure must be well-defined. */
static void virtualInterface()
{
    const size_t before = descriptorCount();
    Interfaces::VirtualNetworkInterface interface;
    require(interface.start(), "default TAP start failed");
    require(tapName == "%d", "default TAP name is invalid");
    require(interface.start(nullptr, "tap5"), "numbered TAP start failed");
    require(tapName == "tap5", "numbered TAP name changed");
    require(descriptorCount() == before + 1, "repeated TAP start leaked a descriptor");
    interface.stop();
    require(descriptorCount() == before, "TAP stop leaked a descriptor");
    {
        Interfaces::NetworkInterfaceConfiguration configuration;
        failConfiguration = true;
        require(!interface.start(&configuration, "tap"), "failed TAP configuration accepted");
        require(interface.getInterfaceHandler() == -1, "failed TAP configuration retained its descriptor");
        failConfiguration = false;
    }
    require(descriptorCount() == before, "failed TAP configuration leaked descriptors");
}

/** @brief Reject missing chain endpoints without registering layers or starting workers. */
static void chainInvalid()
{
    auto pair = Socket_Stream::GetSocketPair();
    require(pair.first && pair.second, "socketpair failed");
    Chains::Socket_Chain empty(nullptr);
    require(!empty.addToChain(pair), "chain accepted a missing base socket");
    Chains::Socket_Chain chain(pair.first);
    require(!chain.addToChain(static_cast<Chains::Socket_Chain_ProtocolBase *>(nullptr)), "null chain element accepted");
    require(!chain.addToChain({nullptr, pair.second}, false, true, false, false, true), "null first endpoint accepted");
    require(!chain.addToChain({pair.second, nullptr}), "null second endpoint accepted");
    require(chain.getLayers() == 0, "invalid chain additions registered layers");
    auto layer = Socket_Stream::GetSocketPair();
    require(chain.addToChain(layer), "invalid endpoint attempt consumed endpoint mode");
    pair.second->shutdownSocket();
    layer.first->shutdownSocket();
    chain.waitUntilFinish();
}

/** @brief Transfer both directions and destroy a chain while remote endpoints remain open. */
static void chainLifecycle(bool detached)
{
    auto network = Socket_Stream::GetSocketPair();
    auto layer = Socket_Stream::GetSocketPair();
    require(network.first && layer.first, "socketpair failed");
    network.first->setReadTimeout(2);
    network.second->setReadTimeout(2);
    layer.first->setReadTimeout(2);
    auto begin = std::chrono::steady_clock::now();
    {
        Chains::Socket_Chain chain(network.first);
        require(chain.addToChain(layer, false, true, false, detached), "layer addition failed");
        require(network.second->writeFull("hello"), "chain input write failed");
        char received[5];
        require(chain.readFull(received, sizeof(received)) && std::memcmp(received, "hello", 5) == 0, "chain input changed");
        require(chain.writeFull("world"), "chain output write failed");
        require(network.second->readFull(received, sizeof(received)) && std::memcmp(received, "world", 5) == 0, "chain output changed");
        // Its destructor must wake the forwarding thread still reading the base.
        begin = std::chrono::steady_clock::now();
    }
    require(std::chrono::steady_clock::now() - begin < 500ms, "chain destruction waited for remote input");
    // Give detached workers a scheduling point after their owning chain is gone.
    // Reading EOF requires their reverse shutdown to have reached the remote peer.
    char byte;
    require(network.second->partialRead(&byte, 1) == 0, "chain destruction did not stop forwarding");
    network.first->shutdownSocket();
    const std::weak_ptr<Socket_Stream> base = network.first;
    network.first.reset();
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (!base.expired() && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::yield();
    }
    require(base.expired(), "detached forwarding workers retained the base socket");
}

/** @brief Hold a forwarding read just before its worker stores its final result. */
class PausedSocket : public Socket_Stream
{
public:
    /** @brief Configure the external gate used after the transport read ends. */
    explicit PausedSocket(std::shared_future<void> released) : m_released(released) {}
    /** @brief Notify the test that the worker has reached its final read result. */
    std::future<void> getBlocked() { return m_blocked.get_future(); }
    /** @brief Delay returning EOF until the chain object has already been destroyed. */
    ssize_t partialRead(void *data, const size_t &length) override
    {
        const ssize_t result = Socket_Stream::partialRead(data, length);
        m_blocked.set_value();
        m_released.wait();
        return result;
    }
private:
    std::promise<void> m_blocked;
    std::shared_future<void> m_released;
};

/** @brief Detached workers must retain result storage past chain destruction. */
static void chainDetached()
{
    auto network = Socket_Stream::GetSocketPair();
    auto layer = Socket_Stream::GetSocketPair();
    require(network.first && layer.first, "socketpair failed");
    std::promise<void> release;
    auto base = std::make_shared<PausedSocket>(release.get_future().share());
    base->setSocketFD(network.first->adquireSocketFD());
    auto blocked = base->getBlocked();
    {
        Chains::Socket_Chain chain(base);
        require(chain.addToChain(layer, false, true, false, true), "detached layer addition failed");
    }
    // Also unblock the original implementation so ASan can observe its late result write.
    base->shutdownSocket();
    const bool ready = blocked.wait_for(1s) == std::future_status::ready;
    release.set_value();
    require(ready, "detached reader did not terminate");
    const std::weak_ptr<PausedSocket> weakBase = base;
    base.reset();
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (!weakBase.expired() && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::yield();
    }
    require(weakBase.expired(), "detached workers did not release their state");
}

/** @brief Reject unrepresentable lengths while preserving valid narrow-prefix transfers. */
static void stringPrefix()
{
    auto stream = std::make_shared<Socket_Stream_Dummy>();
    const std::string tooLong(256, 'x');
    require(!stream->writeStringEx<uint8_t>(tooLong, 1024), "string prefix length was truncated");
    require(stream->getReceiver()->size() == 0, "invalid string wrote a truncated header");
    const std::string maximum(255, 'x');
    require(stream->writeStringEx<uint8_t>(maximum, 1024), "valid maximum string rejected");
    const unsigned char prefix = 255;
    require(stream->getReceiver()->compare(&prefix, sizeof(prefix)), "string prefix byte order changed");
    require(stream->getReceiver()->size() == maximum.size() + 1, "valid string length changed");
}

/** @brief Execute one independent regression so CTest can bound hangs and report failures. */
int main(int argc, char **argv)
{
    try
    {
        require(argc == 2, "one test case argument required");
        const std::string name = argv[1];
        if (name == "bridge_default") { bridgeDefault(); }
        else if (name == "bridge_chunks") { bridgeChunks(); }
        else if (name == "bridge_shutdown") { bridgeShutdown(); }
        else if (name == "bridge_ownership") { bridgeOwnership(); }
        else if (name == "aes_transfer") { aesTransfer(); }
        else if (name == "aes_invalid") { aesInvalid(); }
        else if (name == "interfaces_lifecycle") { interfacesLifecycle(); }
        else if (name == "interfaces_flags") { interfacesFlags(); }
        else if (name == "virtual_interface") { virtualInterface(); }
        else if (name == "chain_invalid") { chainInvalid(); }
        else if (name == "chain_lifecycle") { chainLifecycle(false); }
        else if (name == "chain_detached") { chainDetached(); }
        else if (name == "string_prefix") { stringPrefix(); }
        else { throw std::runtime_error("Unknown test case"); }
        std::cout << "PASS: " << name << '\n';
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
