#include "images.h"
#include "b_mem.h"
#include "b_ref.h"

#include <boost/algorithm/string/predicate.hpp>
#include <boost/crc.hpp>

#include <algorithm>
#include <array>
#include <string>
#include <utility>

using Mantids30::Core::Memory::Images;
using Mantids30::Core::Memory::Containers::B_Base;
using Mantids30::Core::Memory::Containers::B_MEM;
using Mantids30::Core::Memory::Containers::B_Ref;

namespace Mantids30::Core::Memory::Detail::ImageInspection
{
/** @brief Check declared dimensions against the caller's explicit limits. */
static bool withinLimits(const Images::Info &info, const Images::Limits &limits)
{
    return info.width != 0 && info.height != 0 && info.width <= limits.maxWidth && info.height <= limits.maxHeight;
}

/** @brief Consume a GIF palette through its size code, returning false on truncation. */
static bool skipPalette(B_Base &input, uint8_t flags)
{
    const size_t bytes = 3u << ((flags & 7) + 1);
    return !(flags & 0x80) || input.displace(bytes) == bytes;
}

/** @brief Consume length-prefixed GIF sub-blocks and propagate missing lengths or payloads. */
static bool skipSubBlocks(B_Base &input)
{
    while (const auto length = input.readAndDisplaceByte())
    {
        if (*length == 0)
        {
            return true;
        }
        if (input.displace(*length) != *length)
        {
            return false;
        }
    }
    return false;
}

/** @brief Inspect one GIF frame and its canvas without decoding LZW data. */
static bool inspectGIF(B_Base &input, Images::Info &info, const Images::Limits &limits)
{
    if (input.displace(6) != 6) // The dispatcher has already identified the signature.
    {
        return false;
    }
    const auto width = input.readAndDisplaceLittleEndian16();
    const auto height = input.readAndDisplaceLittleEndian16();
    const auto flags = input.readAndDisplaceByte();
    if (!width || !height || !flags)
    {
        return false;
    }
    info.width = *width;
    info.height = *height;
    // Skip the background palette index and pixel aspect ratio before the global palette.
    if (!withinLimits(info, limits) || input.displace(2) != 2 || !skipPalette(input, *flags))
    {
        return false;
    }
    unsigned frames = 0;
    while (const auto marker = input.readAndDisplaceByte())
    {
        if (*marker == 0x3b)
        {
            return frames == 1 && input.isNull();
        }
        if (*marker == 0x2c)
        {
            if (++frames > 1)
            {
                return false;
            }
            const auto left = input.readAndDisplaceLittleEndian16();
            const auto top = input.readAndDisplaceLittleEndian16();
            const auto frameWidth = input.readAndDisplaceLittleEndian16();
            const auto frameHeight = input.readAndDisplaceLittleEndian16();
            const auto frameFlags = input.readAndDisplaceByte();
            if (!left || !top || !frameWidth || !frameHeight || !frameFlags || *frameWidth == 0 || *frameHeight == 0
                || static_cast<uint32_t>(*left) + *frameWidth > info.width
                || static_cast<uint32_t>(*top) + *frameHeight > info.height
                || !skipPalette(input, *frameFlags))
            {
                return false;
            }
            const auto codeSize = input.readAndDisplaceByte();
            if (!codeSize || *codeSize < 2 || *codeSize > 8)
            {
                return false;
            }
        }
        else if (*marker == 0x21)
        {
            if (input.displace(1) != 1) // The extension label precedes an opaque sub-block sequence.
            {
                return false;
            }
        }
        else
        {
            return false;
        }
        if (!skipSubBlocks(input))
        {
            return false;
        }
    }
    return false;
}

/** @brief Inspect a fixed PNG IHDR section using typed fields without positional indexing. */
static bool inspectPNGHeader(B_Base &header, Images::Info &info, const Images::Limits &limits)
{
    if (header.size() != 13)
    {
        return false;
    }
    const auto width = header.readAndDisplaceBigEndian32();
    const auto height = header.readAndDisplaceBigEndian32();
    const auto depth = header.readAndDisplaceByte();
    const auto color = header.readAndDisplaceByte();
    const auto compression = header.readAndDisplaceByte();
    const auto filter = header.readAndDisplaceByte();
    const auto interlace = header.readAndDisplaceByte();
    if (!width || !height || !depth || !color || !compression || !filter || !interlace)
    {
        return false;
    }
    info.width = *width;
    info.height = *height;
    constexpr std::array<std::pair<unsigned, unsigned>, 15> formats{{
        {0, 1}, {0, 2}, {0, 4}, {0, 8}, {0, 16}, {2, 8}, {2, 16},
        {3, 1}, {3, 2}, {3, 4}, {3, 8}, {4, 8}, {4, 16}, {6, 8}, {6, 16}}};
    return withinLimits(info, limits) && *compression == 0 && *filter == 0 && *interlace <= 1
        && std::find(formats.begin(), formats.end(), std::pair<unsigned, unsigned>{*color, *depth}) != formats.end();
}

/** @brief Inspect PNG chunk boundaries, CRCs and dimensions without inflating compressed pixels. */
static bool inspectPNG(B_Base &input, Images::Info &info, const Images::Limits &limits)
{
    if (input.displace(8) != 8)
    {
        return false;
    }
    bool header = false;
    bool data = false;
    while (!input.isNull())
    {
        const auto length = input.readAndDisplaceBigEndian32();
        const auto type = input.toString(4);
        if (!length || !type || input.displace(4) != 4)
        {
            return false;
        }
        const auto payload = input.toString(*length);
        if (!payload || payload->size() != *length || input.displace(*length) != *length)
        {
            return false;
        }
        const auto expectedCRC = input.readAndDisplaceBigEndian32();
        if (!expectedCRC)
        {
            return false;
        }
        boost::crc_32_type crc;
        crc.process_bytes(type->data(), type->size());
        crc.process_bytes(payload->data(), payload->size());
        if (crc.checksum() != *expectedCRC || (!header && *type != "IHDR"))
        {
            return false;
        }
        if (*type == "IHDR")
        {
            B_MEM properties(payload->data(), payload->size());
            if (header || !inspectPNGHeader(properties, info, limits))
            {
                return false;
            }
            header = true;
        }
        else if (*type == "acTL" || *type == "fcTL" || *type == "fdAT")
        {
            return false;
        }
        else if (*type == "IDAT")
        {
            data = data || !payload->empty();
        }
        else if (*type == "IEND")
        {
            return payload->empty() && data && input.isNull();
        }
    }
    return false;
}

/** @brief Read a JPEG marker, returning nullopt for a missing prefix or truncated marker. */
static std::optional<uint8_t> jpegMarker(B_Base &input, bool entropy)
{
    if (entropy)
    {
        const auto prefix = input.findChar(0xff, 0, 0, true);
        if (!prefix)
        {
            return std::nullopt;
        }
        if (input.displace(*prefix + 1) != *prefix + 1)
        {
            return std::nullopt;
        }
    }
    else if (input.readAndDisplaceByte() != 0xff)
    {
        return std::nullopt;
    }
    // Fill bytes may repeat the prefix; EOF must remain distinct from a stuffed zero byte.
    while (const auto marker = input.readAndDisplaceByte())
    {
        if (*marker != 0xff)
        {
            return marker;
        }
    }
    return std::nullopt;
}

/** @brief Inspect JPEG markers and a single frame using bounded binary containers. */
static bool inspectJPEG(B_Base &input, Images::Info &info, const Images::Limits &limits)
{
    if (input.displace(2) != 2)
    {
        return false;
    }
    constexpr std::array<uint8_t, 13> frameMarkers{
        0xc0, 0xc1, 0xc2, 0xc3, 0xc5, 0xc6, 0xc7, 0xc9, 0xca, 0xcb, 0xcd, 0xce, 0xcf};
    constexpr std::array<uint8_t, 8> restarts{0xd0, 0xd1, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7};
    bool frame = false;
    bool scan = false;
    bool entropy = false;
    while (const auto marker = jpegMarker(input, entropy))
    {
        if (*marker == 0 || std::find(restarts.begin(), restarts.end(), *marker) != restarts.end())
        {
            if (!entropy)
            {
                return false;
            }
            continue;
        }
        if (*marker == 0xd9)
        {
            return frame && scan && input.isNull();
        }
        entropy = false;
        if (*marker == 0xd8 || *marker == 0xdc || *marker == 0xde || *marker == 0xdf)
        {
            return false; // Reject additional frames and extensions that redefine dimensions.
        }
        const auto length = input.readAndDisplaceBigEndian16();
        if (!length || *length < 2)
        {
            return false;
        }
        const size_t payloadSize = *length - 2;
        const auto payload = input.toString(payloadSize);
        if (!payload || payload->size() != payloadSize || input.displace(payloadSize) != payloadSize)
        {
            return false;
        }
        B_MEM properties(payload->data(), payload->size());
        if (std::find(frameMarkers.begin(), frameMarkers.end(), *marker) != frameMarkers.end())
        {
            if (frame || (*marker != 0xc0 && *marker != 0xc2))
            {
                return false;
            }
            const auto precision = properties.readAndDisplaceByte();
            const auto height = properties.readAndDisplaceBigEndian16();
            const auto width = properties.readAndDisplaceBigEndian16();
            const auto components = properties.readAndDisplaceByte();
            if (!precision || !height || !width || !components || *precision != 8 || *components == 0 || *components > 4
                || properties.size() != 3u * *components)
            {
                return false;
            }
            info.height = *height;
            info.width = *width;
            if (!withinLimits(info, limits))
            {
                return false;
            }
            frame = true;
        }
        if (*marker == 0xda)
        {
            const auto components = properties.readAndDisplaceByte();
            if (!frame || !components || *components == 0 || *components > 4
                || properties.size() != 3u + 2u * *components)
            {
                return false;
            }
            scan = true;
            entropy = true;
        }
    }
    return false;
}
} // namespace Mantids30::Core::Memory::Detail::ImageInspection

using namespace Mantids30::Core::Memory::Detail::ImageInspection;

std::optional<Images::Info> Images::inspect(std::string_view bytes, const Limits &limits)
{
    if (bytes.empty() || bytes.size() > limits.maxBytes || !limits.maxWidth || !limits.maxHeight)
    {
        return std::nullopt;
    }
    B_MEM source(bytes.data(), bytes.size());
    B_Ref input(&source);
    Info info;
    bool valid = false;
    if (boost::starts_with(bytes, std::string_view("\x89PNG\r\n\x1a\n", 8)))
    {
        info.mimeType = "image/png";
        valid = inspectPNG(input, info, limits);
    }
    else if (boost::starts_with(bytes, std::string_view("\xff\xd8", 2)))
    {
        info.mimeType = "image/jpeg";
        valid = inspectJPEG(input, info, limits);
    }
    else if (boost::starts_with(bytes, "GIF87a") || boost::starts_with(bytes, "GIF89a"))
    {
        info.mimeType = "image/gif";
        valid = inspectGIF(input, info, limits);
    }
    if (valid)
    {
        return info;
    }
    return std::nullopt;
}
