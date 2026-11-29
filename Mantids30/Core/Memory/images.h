#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace Mantids30::Core::Memory {

/** @brief Inspect bounded raster containers without codecs, pixel decompression or image transformation. */
class Images
{
public:
    /** @brief Explicit resource limits supplied by the caller; zero rejects all images. */
    struct Limits
    {
        size_t maxBytes = 0;     ///< Maximum size of the original binary container.
        uint32_t maxWidth = 0;   ///< Maximum declared width in pixels.
        uint32_t maxHeight = 0;  ///< Maximum declared height in pixels.
    };

    /** @brief Container metadata; the MIME view references a static literal owned by the library. */
    struct Info
    {
        std::string_view mimeType; ///< Detected image/png, image/jpeg or image/gif format.
        uint32_t width = 0;        ///< Declared canvas/frame width, without EXIF rotation.
        uint32_t height = 0;       ///< Declared canvas/frame height, without EXIF rotation.
    };

    /**
     * @brief Inspect static PNG/GIF or baseline/progressive 8-bit JPEG using bounded binary containers.
     * @param bytes Original binary image container; no base64 or data URL decoding is performed.
     * @param limits Required file size and dimension ceilings, independent of any account policy.
     * @return Metadata on success; null for unsupported, truncated, malformed or out-of-policy containers.
     * @note Compressed pixels and embedded metadata are not decoded. Success does not certify renderability.
     */
    [[nodiscard]] static std::optional<Info> inspect(std::string_view bytes, const Limits &limits);
};

} // namespace Mantids30::Core::Memory
