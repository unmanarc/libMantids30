#include "streamable_process.h"
#include <optional>

#ifndef _WIN32
Mantids30::Core::Memory::Streams::StreamableProcess::StreamableProcess(Mantids30::Core::Helpers::AppSpawn *spawner)
{
    this->m_spawner = spawner;
}

Mantids30::Core::Memory::Streams::StreamableProcess::~StreamableProcess()
{
    delete this->m_spawner;
}

bool Mantids30::Core::Memory::Streams::StreamableProcess::streamTo(StreamableObject *out)
{
    for (;;)
    {
        std::set<int> rsp = m_spawner->pollResponse();

        // Nothing to read?
        if (rsp.empty())
        {
            break;
        }

        // Forward each ready pipe before reading another one into the same buffer.
        for (const int fd : rsp)
        {
            char buf[4096];
            const ssize_t rsize = m_spawner->read(fd, buf, sizeof(buf));
            if (rsize < 0)
            {
                return false;
            }
            // EOF closes only this pipe; the other captured stream may still have data.
            if (rsize == 0)
            {
                continue;
            }
            if (!out->writeFullStream(buf, static_cast<size_t>(rsize)))
            {
                return false;
            }

            if (out->writeStatus.finished)
            {
                // Protocol finished. Stop writting into.
                return true;
            }

            if (!out->writeStatus.succeed)
            {
                // Transmission error, stop doing anything... (TODO: close the program?)
                return false;
            }
        }
    }

    m_spawner->waitUntilProcessEnds();
    return true;
}

std::optional<size_t> Mantids30::Core::Memory::Streams::StreamableProcess::writeImpl(const void *buf, const size_t &count)
{
    // TODO: how to write into the process??
    writeStatus += -1;
    return std::nullopt;
}
#endif
