#pragma once

#include "json.h"
#include <Mantids30/Core/Memory/streamable_object.h>

namespace Mantids30::DataFormat::JSON {

class StreamableJSON : public Mantids30::Core::Memory::Streams::StreamableObject
{
public:
    StreamableJSON() = default;

    /** @brief Serialize the current value without modifying pending input. */
    bool streamTo(Mantids30::Core::Memory::Streams::StreamableObject *out) override;
    /** @brief Append bounded JSON input, parsing it on a zero-length EOF write. */
    std::optional<size_t> writeImpl(const void *buf, const size_t &count) override;
    size_t size() override;

    /** @brief Clear the value, pending input and write state so the stream can be reused. */
    void clear();

    /**
     * @brief processValue Proccess current string into m_root and return the internal boost::json::value pointer if parsing succeed, otherwise return nullptr.
     * @return
     */
    boost::json::value *processValue();
    /**
     * @brief getValue Return the pointer to the internal boost::json::value.
     * @return
     */
    boost::json::value *getValue();

    bool isEmpty();

    StreamableJSON &operator=(const boost::json::value &value);

    void setValue(const boost::json::value &value);
    bool setValue(const std::string &value);

    void setMaxSize(const size_t &value);

    bool getIsFormatted() const;
    void setIsFormatted(bool value);

private:
    size_t m_maxSize = std::numeric_limits<size_t>::max();
    std::string m_strValue;
    boost::json::value m_root{boost::json::object{}};
    bool m_isFormatted = true;
    bool m_isFull = false;
};

} // namespace Mantids30::DataFormat::JSON
