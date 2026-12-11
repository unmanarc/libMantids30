#pragma once

#include <Mantids30/Core/Memory/subparser.h>
#include <array>
#include <boost/optional.hpp>
#include <cstdint>
#include <memory>

namespace Mantids30::Protocol::HTTP::WebSocket {

class FrameContent : public Mantids30::Core::Memory::Streams::SubParser
{
public:
    /** @brief Validation outcome for an accumulated WebSocket message. */
    enum class ValidationResult : uint8_t
    {
        SUCCESS,
        INVALID_UTF8,
        INCOMPLETE_UTF8,
        ERR ///< Content processing failed; avoids the Windows ERROR macro.
    };

    FrameContent();
    ~FrameContent() override;

    // Configuration
    void setPayloadLength(uint64_t length);
    void setMasked(bool masked);
    void setMaskingKey(const std::array<uint8_t, 4> &key);
    void setValidateUtf8(bool validate);

    // Get content as string
    std::optional<std::string> getContentAsString();

    // Get content as a binary container.
    std::shared_ptr<Mantids30::Core::Memory::Containers::B_Chunks> getContent() const;

    /** @brief Validate complete text messages and report any prior content error. */
    ValidationResult validateContent();
    bool isComplete() const { return m_isComplete; }
    void setComplete(bool complete) { m_isComplete = complete; }
    bool isFirstFrame() const { return m_isFirstFrame; }
    void setMaxContentSize(uint64_t maxSize) { m_maxContentSize = maxSize; }

    /** @brief Clear message bytes, parser state and validation for a new message. */
    void reset();

    bool streamToUpstream() override;

protected:
    ParseResult parse() override;

private:
    void unmaskData(uint8_t *data, size_t length);
    /** @brief Check complete UTF-8 scalar sequences in the accumulated message. */
    bool validateUtf8Payload();
    bool isValidUtf8Continuation(uint8_t byte);

    // Configuration
    bool m_masked = false;
    std::array<uint8_t, 4> m_maskingKey = {0, 0, 0, 0};
    bool m_validateUtf8 = false;

    // Content storage
    std::shared_ptr<Mantids30::Core::Memory::Containers::B_Chunks> m_content;

    bool m_isComplete = false;
    bool m_isFirstFrame = false;

    // UTF-8 validation state
    ValidationResult m_lastValidationResult = ValidationResult::SUCCESS;

    uint64_t m_maxContentSize = 512 * 1024; // 512Kb default
};

} // namespace Mantids30::Protocol::HTTP::WebSocket
