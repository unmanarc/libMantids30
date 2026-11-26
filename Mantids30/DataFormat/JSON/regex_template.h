#pragma once

#include <Mantids30/Core/Memory/a_var.h>

#include <boost/json.hpp>
#include <boost/regex.hpp>
#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace Mantids30::DataFormat::JSON {

/**
 * @brief Compiles typed placeholders into a reusable JSON document.
 *
 * Values may be written as (string)<$1> or (integer)<$name>, optionally
 * enclosed in JSON quotes. Supported types are string, integer (int64),
 * unsigned (uint64), number (double), boolean and null. $0 denotes the whole
 * match. Named groups use ASCII identifiers: [A-Za-z_][A-Za-z0-9_]*.
 * Placeholders must occupy a complete value; object keys are always literal.
 *
 * Compilation builds a default document and prunes an index tree to only the
 * branches containing placeholders. Rendering copies that document and visits
 * the precompiled branches without parsing JSON, searching keys or scanning
 * literal values. Named capture lookup follows Boost.Regex semantics, including
 * duplicate names. Missing, unmatched or invalid captures retain their defaults.
 * Replacements may also come from maps of Core/Memory abstract variables.
 * Concurrent render() calls are safe with separate results and a thread-safe
 * storage resource. The default Boost.JSON resource satisfies this requirement.
 */
class RegexTemplate
{
public:
    /** @brief Variables keyed by numeric placeholder indices, including zero. */
    using IndexedVariables = std::map<int, std::shared_ptr<Core::Memory::Abstract::Var>>;
    /** @brief Variables keyed by placeholder names or decimal indices. */
    using NamedVariables = std::map<std::string, std::shared_ptr<Core::Memory::Abstract::Var>>;

    /**
     * @brief Compile a JSON template, accepting unquoted typed placeholders.
     * @param document JSON text extended with (type)<$index> / (type)<$name>.
     * @throws std::invalid_argument For invalid placeholder types or groups.
     * @throws boost::system::system_error For invalid JSON syntax.
     */
    explicit RegexTemplate(std::string_view document);

    /** @brief Return the compiled document containing type-specific defaults. */
    [[nodiscard]] const boost::json::value &base() const noexcept
    {
        return m_base;
    }

    /** @brief Return the number of placeholder occurrences in the document. */
    [[nodiscard]] size_t placeholderCount() const noexcept
    {
        return m_placeholderCount;
    }

    /**
     * @brief Copy the base document and fill its precompiled placeholder slots.
     * @param matches Boost.Regex results over a contiguous narrow string. The
     * matched input must remain alive and unchanged throughout this call.
     * @param storage Resource for the returned independent JSON document.
     * @return Filled document, or the defaults if no complete match exists.
     * @note Supports boost::smatch, boost::cmatch and mutable string iterators.
     * Numeric conversion consumes the entire capture, is locale independent
     * and rejects overflow and non-finite numbers. Booleans accept true/false
     * and 1/0, case sensitively. No trimming or implicit string coercion occurs.
     */
    template<class Iterator, class Allocator>
    [[nodiscard]] boost::json::value render(const boost::match_results<Iterator, Allocator> &matches,
                                            boost::json::storage_ptr storage = {}) const
    {
        static_assert(std::is_same_v<Iterator, const char *> || std::is_same_v<Iterator, char *> ||
                      std::is_same_v<Iterator, std::string::const_iterator> ||
                      std::is_same_v<Iterator, std::string::iterator>,
                      "RegexTemplate requires contiguous narrow string iterators");
        boost::json::value result(m_base, storage);
        if (!matches.empty() && matches[0].matched)
        {
            apply(m_plan, result, [&](const Node &node, boost::json::value &value)
            {
                if (node.groupName.empty() && static_cast<size_t>(node.groupIndex) >= matches.size())
                {
                    return;
                }
                const auto &capture = node.groupName.empty()
                    ? matches[node.groupIndex]
                    : matches.named_subexpression(node.groupName.data(), node.groupName.data() + node.groupName.size());
                if (capture.matched)
                {
                    // Avoid dereferencing end() for empty captures. Other captures
                    // reference contiguous input directly, including embedded NULs.
                    const auto length = static_cast<size_t>(capture.second - capture.first);
                    const std::string_view text = length == 0 ? std::string_view{}
                        : std::string_view(std::addressof(*capture.first), length);
                    replace(value, node.type, text);
                }
            });
        }
        return result;
    }

    /**
     * @brief Fill numeric placeholders from abstract variables without regex matching.
     * @param variables Variables indexed by $0, $1, etc.; named placeholders keep defaults.
     * @param storage Resource for the returned independent JSON document.
     * @return Filled document using the same strict conversions as regex captures.
     * @note toJSON() supplies scalar values: strings use their contents, numbers
     * and booleans use their JSON spelling. Missing keys, null pointers, JSON null,
     * arrays and objects retain defaults. Numeric precision is preserved before
     * conversion. Variables must support concurrent reads if shared by renderers.
     */
    [[nodiscard]] boost::json::value render(const IndexedVariables &variables,
                                            boost::json::storage_ptr storage = {}) const;

    /**
     * @brief Fill named and numeric placeholders from string-keyed abstract variables.
     * @param variables Keys omit '$'; numeric selectors use their canonical decimal
     * index (e.g. $01 looks up "1"). Conversions and defaults match IndexedVariables.
     * @param storage Resource for the returned independent JSON document.
     * @return Filled document without modifying the template or input variables.
     */
    [[nodiscard]] boost::json::value render(const NamedVariables &variables,
                                            boost::json::storage_ptr storage = {}) const;

private:
    /** @brief Native JSON representation and conversion for a placeholder. */
    enum class Type { String, Integer, Unsigned, Number, Boolean, Null };

    /** @brief One indexed branch; literal-only branches are discarded at compile time. */
    struct Node
    {
        size_t index = 0;
        bool object = false;
        bool placeholder = false;
        Type type = Type::Null;
        int groupIndex = 0;
        std::string groupName;
        std::vector<Node> children;
    };

    /** @brief Recognize a whole placeholder and validate its type and selector. */
    static bool parsePlaceholder(std::string_view text, Node &node);
    /** @brief Quote unquoted placeholders while preserving JSON string contents. */
    static std::string normalize(std::string_view document);
    /** @brief Replace placeholders with defaults and retain only required branches. */
    bool compile(boost::json::value &value, Node &node);
    /** @brief Assign a valid capture; leave the default unchanged on conversion failure. */
    static void replace(boost::json::value &value, Type type, std::string_view capture);
    /** @brief Convert a scalar abstract variable through the common capture rules. */
    static void replace(boost::json::value &value, Type type, Core::Memory::Abstract::Var &variable);
    /** @brief Resolve either map key type while sharing the compiled traversal. */
    template<class Key>
    [[nodiscard]] boost::json::value renderVariables(
        const std::map<Key, std::shared_ptr<Core::Memory::Abstract::Var>> &variables,
        boost::json::storage_ptr storage) const;

    /** @brief Walk the immutable index tree and resolve only placeholder leaves. */
    template<class Resolver>
    static void apply(const Node &node, boost::json::value &value, const Resolver &resolve)
    {
        if (node.placeholder)
        {
            resolve(node, value);
            return;
        }
        for (const Node &child : node.children)
        {
            // Copying Boost.JSON containers preserves their element order.
            // Replacing leaves never changes parent container sizes or indices.
            auto &slot = node.object ? (value.as_object().begin() + child.index)->value()
                                     : value.as_array()[child.index];
            apply(child, slot, resolve);
        }
    }

    boost::json::value m_base; ///< Immutable default document, independent of the source text.
    Node m_plan; ///< Shared prefixes are traversed once per rendering.
    size_t m_placeholderCount = 0; ///< Number of retained leaf replacements.
};

}
