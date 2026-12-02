#pragma once

#include "socket_stream.h"
#include <atomic>
#include <mutex>

namespace Mantids30::Network::Sockets::NetStreams {
enum Side : uint8_t
{
    FORWARD = 1,
    BACKWARD = 0
};

class Bridge_Thread
{
public:
    Bridge_Thread() = default;
    virtual ~Bridge_Thread();

    void setSocketEndpoints(const std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> &src, const std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> &dst, bool chunked);

    bool sendPing();

    /**
     * @brief simpleProcessPipe simple pipe processor (data in, data out as is)
     * @param src socket to read from.
     * @param dst socket to read from.
     * @return -1 if src terminated the connection, -2 if dst terminated the connection, otherwise, bytes processed.
     */
    int processPipe(Side fwd);

    /** @brief Allocate transfer buffers and prepare configured endpoints for processing. */
    virtual bool startPipeSync();
    /**
     * @brief setBlockSize Set Transfer Block Chunk Size
     * @param value Chunk size, default 8192
     */
    void setBlockSize(uint16_t value = 8192);
    /**
     * @brief writeBlock write a whole data into next socket
     * @param data data to be written
     * @param datalen data length to be written
     * @return true if success
     */
    bool writeBlockL(const void *data, const size_t &datalen, bool fwd = true);

    void terminate();

protected:
    std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> src;
    char *block_fwd = nullptr;
    uint16_t blockSize{8192};
    // ssize_t partialReadL(void *data, const size_t &datalen, bool fwd = true);

private:
    std::atomic<bool> m_terminated{false};
    bool m_chunked = false;

    std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> m_dstSocket;
    char *m_block_rev = nullptr;

    std::mutex mt_fwd, mt_rev;
};

} // namespace Mantids30::Network::Sockets::NetStreams
