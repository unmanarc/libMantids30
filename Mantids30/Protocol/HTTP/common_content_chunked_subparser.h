#pragma once

#include <Mantids30/Core/Memory/streamable_object.h>

namespace Mantids30::Protocol::HTTP {

class ContentChunkedTransformer : public Mantids30::Core::Memory::Streams::StreamableObject
{
public:
    ContentChunkedTransformer(Mantids30::Core::Memory::Streams::StreamableObject *upStreamOut);
    ~ContentChunkedTransformer() override;

    /** @brief Write a chunk, or finish the chunk stream once when count is zero. */
    std::optional<size_t> writeImpl(const void *buf, const size_t &count) override;

private:
    size_t m_pos = 0;
    Mantids30::Core::Memory::Streams::StreamableObject *upStreamOut = nullptr;
};

} // namespace Mantids30::Protocol::HTTP
