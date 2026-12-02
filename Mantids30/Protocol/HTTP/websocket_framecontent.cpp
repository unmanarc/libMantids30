#include "websocket_framecontent.h"
#include <Mantids30/Core/Memory/subparser.h>
#include <cstdint>
#include <cstring>
#include <optional>
#include <boost/locale/utf.hpp>

using namespace Mantids30::Protocol::HTTP::WebSocket;

FrameContent::FrameContent()
{
    setParseStrategy(Mantids30::Core::Memory::Streams::SubParser::ParseStrategy::SIZE);
    m_content = std::make_shared<Mantids30::Core::Memory::Containers::B_Chunks>();
    m_subParserName = "WebSocket_FrameContent";
    reset();
}

FrameContent::~FrameContent() = default;

void FrameContent::reset()
{
    clear();
    m_isFirstFrame = true;
    m_isComplete = false;
    m_masked = false;
    m_validateUtf8 = false;
    m_maskingKey = {0, 0, 0, 0};
    m_lastValidationResult = ValidationResult::SUCCESS;
    m_content->clear();
}

bool FrameContent::streamToUpstream()
{
    std::optional<size_t> x = m_content->appendTo(*m_upStream);
    return x != std::nullopt && *x == m_content->size();
}

void FrameContent::setPayloadLength(uint64_t length)
{
    m_isFirstFrame = false;
    setParseDataTargetSize(length);
}

void FrameContent::setMasked(bool masked)
{
    m_masked = masked;
}

void FrameContent::setMaskingKey(const std::array<uint8_t, 4> &key)
{
    m_maskingKey = key;
}

void FrameContent::setValidateUtf8(bool validate)
{
    m_validateUtf8 = validate;
}

Mantids30::Core::Memory::Streams::SubParser::ParseResult FrameContent::parse()
{
    Mantids30::Core::Memory::Containers::B_Base *buffer = getParsedBuffer();
    if (!buffer)
    {
        return ParseResult::PARSE_ERROR;
    }

    // Apply the message limit across all continuation frames before appending.
    if (m_content->size() > m_maxContentSize || buffer->size() > m_maxContentSize - m_content->size())
    {
        m_lastValidationResult = ValidationResult::ERROR;
        return ParseResult::PARSE_ERROR;
    }

    std::vector<char> currentPayload = buffer->copyToBuffer();

    // Unmask if needed
    if (m_masked)
    {
        unmaskData(reinterpret_cast<uint8_t *>(currentPayload.data()), currentPayload.size());
    }

    std::optional<size_t> x = m_content->append(currentPayload.data(), currentPayload.size());
    if (x == std::nullopt)
    {
        return ParseResult::PARSE_ERROR;
    }

    // Validate UTF-8 if needed
    if (m_isComplete && m_validateUtf8 && !validateUtf8Payload())
    {
        m_lastValidationResult = ValidationResult::INVALID_UTF8;
        return ParseResult::PARSE_ERROR;
    }

    return ParseResult::GOTO_NEXT_SUBPARSER;
}

void FrameContent::unmaskData(uint8_t *data, size_t length)
{
    for (size_t i = 0; i < length; ++i)
    {
        data[i] ^= m_maskingKey[(i) % 4];
    }
}

bool FrameContent::validateUtf8Payload()
{
    // Boost rejects incomplete sequences, overlong encodings and invalid scalar values.
    const auto payload = m_content->copyToBuffer();
    auto current = payload.begin();
    while (current != payload.end())
    {
        const auto codepoint = boost::locale::utf::utf_traits<char>::decode(current, payload.end());
        if (codepoint == boost::locale::utf::illegal || codepoint == boost::locale::utf::incomplete)
        {
            return false;
        }
    }
    return true;
}

bool FrameContent::isValidUtf8Continuation(uint8_t byte)
{
    return (byte & 0xC0) == 0x80;
}

std::optional<std::string> FrameContent::getContentAsString()
{
    return m_content->toString();
}

std::shared_ptr<Mantids30::Core::Memory::Containers::B_Chunks> FrameContent::getContent() const
{
    return m_content;
}

FrameContent::ValidationResult FrameContent::validateContent()
{
    if (!m_validateUtf8)
    {
        return ValidationResult::SUCCESS;
    }

    if (m_lastValidationResult != ValidationResult::SUCCESS)
    {
        return m_lastValidationResult;
    }

    if (m_isComplete && !validateUtf8Payload())
    {
        m_lastValidationResult = ValidationResult::INVALID_UTF8;
        return m_lastValidationResult;
    }

    return ValidationResult::SUCCESS;
}
