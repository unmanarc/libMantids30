#pragma once

#include <optional>
#include <string>

namespace Mantids30::Core::Helpers {

/**
 * Provides utility functions for working with string conversions.
 */
class StringConversions
{
public:
    /**
     * @brief Convert a byte count with optional binary K, M, G or T units.
     * @param szString Nonnegative decimal size, optionally surrounded by whitespace.
     * @return Whole bytes, truncating after unit multiplication; std::nullopt for
     *         malformed input or a byte count that cannot fit in size_t. Zero is valid.
     */
    [[nodiscard]] static std::optional<size_t> getSizeFromString(const std::string &szString);
};

} // namespace Mantids30::Core::Helpers
