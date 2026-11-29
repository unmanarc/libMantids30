#pragma once

/**
 * JSON path resolution (jsoncpp-style Path expressions).
 */

#include <boost/json.hpp>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace Mantids30::DataFormat::JSON {

/**
 * Resolves a jsoncpp-style JSON path expression against a JSON value.
 *
 * Supported syntax (jsoncpp-style paths extended with dynamic selectors):
 *   - Root token: "." or "$" (both are ignored).
 *   - Member access by name: `.name` or `["name"]` (also `['name']`).
 *   - Array index access: `[0]`.
 *   - Dynamic member/index access: `[$selector.path]`. The selector is resolved
 *     against the same root context, including nested selectors. Strings select
 *     literal object keys; nonnegative integers select array elements.
 *
 * Resolution is performed left-to-right. If a step fails (wrong type or
 * out-of-range), the result is null, mirroring Json::Path::resolve().
 */
class Path
{
public:
    /** @brief Store a path expression for subsequent resolution. */
    explicit Path(std::string_view expr)
        : m_expr(expr)
    {}

    /** @brief Resolve a complete path; return nullptr for missing or invalid steps. */
    [[nodiscard]] const boost::json::value *resolve(const boost::json::value &root) const noexcept
    {
        std::string_view path = m_expr;
        const auto *result = resolvePath(root, path, 0);
        return path.empty() ? result : nullptr;
    }

private:
    /**
     * @brief Resolve a path prefix, leaving a selector's closing bracket unconsumed.
     * @param root Shared context for both the target and every dynamic selector.
     * @param path Unconsumed input, advanced while parsing each path step.
     * @param depth Selector nesting depth, limited to 64 to bound stack use.
     */
    static const boost::json::value *resolvePath(const boost::json::value &root,
                                                std::string_view &path,
                                                size_t depth) noexcept
    {
        if (depth > 64)
        {
            return nullptr;
        }

        const auto *cur = &root;

        if (path.empty() || path == "." || path == "$")
        {
            path = {};
            return cur;
        }

        if (path.front() == '$')
        {
            path.remove_prefix(1);
        }

        auto skipSpaces = [](std::string_view &s)
        {
            // Preserve the path grammar's locale-independent space/tab handling.
            const auto first = s.find_first_not_of(" \t");
            s.remove_prefix(first == std::string_view::npos ? s.size() : first);
        };

        auto member = [&](std::string_view key) -> bool
        {
            const auto *obj = cur->if_object();
            cur = obj ? obj->if_contains({key.data(), key.size()}) : nullptr;
            return cur != nullptr;
        };

        auto element = [&](uint64_t index) -> bool
        {
            const auto *arr = cur->if_array();
            if (!arr || index >= arr->size())
            {
                return false;
            }
            cur = &(*arr)[static_cast<size_t>(index)];
            return true;
        };

        bool first = true;

        while (true)
        {
            skipSpaces(path);
            if (path.empty() || path.front() == ']')
            {
                return cur;
            }

            if (path.front() == '.')
            {
                path.remove_prefix(1);
                if (path.empty() || path.front() == '[')
                {
                    return nullptr;
                }
            }
            else if (path.front() != '[' && !first)
            {
                return nullptr;
            }

            if (path.front() != '[')
            {
                const auto len = path.find_first_of(".[] \t");
                const auto key = path.substr(0, len);

                if (key.empty() || !member(key))
                {
                    return nullptr;
                }

                path.remove_prefix(key.size());
            }
            else
            {
                path.remove_prefix(1);
                skipSpaces(path);

                if (path.empty())
                {
                    return nullptr;
                }

                if (path.front() == '"' || path.front() == '\'')
                {
                    const char quote = path.front();
                    path.remove_prefix(1);

                    const auto end = path.find(quote);
                    if (end == std::string_view::npos)
                    {
                        return nullptr;
                    }

                    const auto key = path.substr(0, end);
                    path.remove_prefix(end + 1);

                    skipSpaces(path);
                    if (path.empty() || path.front() != ']')
                    {
                        return nullptr;
                    }

                    path.remove_prefix(1);

                    if (!member(key))
                    {
                        return nullptr;
                    }
                }
                else if (path.front() == '$')
                {
                    // Consume the selector structurally; its value is never
                    // interpolated into path syntax (IP addresses stay literal).
                    const auto *selector = resolvePath(root, path, depth + 1);
                    if (selector == nullptr || path.empty() || path.front() != ']')
                    {
                        return nullptr;
                    }
                    path.remove_prefix(1);

                    if (selector->is_string())
                    {
                        const auto &key = selector->as_string();
                        if (!member({key.data(), key.size()}))
                        {
                            return nullptr;
                        }
                    }
                    else if (selector->is_uint64())
                    {
                        if (!element(selector->as_uint64()))
                        {
                            return nullptr;
                        }
                    }
                    else if (selector->is_int64() && selector->as_int64() >= 0)
                    {
                        if (!element(static_cast<uint64_t>(selector->as_int64())))
                        {
                            return nullptr;
                        }
                    }
                    else
                    {
                        return nullptr;
                    }
                }
                else
                {
                    const auto end = path.find(']');
                    if (end == std::string_view::npos)
                    {
                        return nullptr;
                    }

                    auto token = path.substr(0, end);
                    const auto last = token.find_last_not_of(" \t");
                    token = token.substr(0, last == std::string_view::npos ? 0 : last + 1);

                    std::size_t index = 0;
                    const auto [ptr, ec] = std::from_chars(token.data(), token.data() + token.size(), index);

                    if (token.empty() || ec != std::errc{} || ptr != token.data() + token.size())
                    {
                        return nullptr;
                    }

                    path.remove_prefix(end + 1);

                    if (!element(index))
                    {
                        return nullptr;
                    }
                }
            }

            first = false;
        }
    }

    std::string m_expr;
};

} // namespace Mantids30::DataFormat::JSON
