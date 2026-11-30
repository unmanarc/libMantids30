#pragma once

#include <boost/property_tree/ptree.hpp>
#include <map>
#include <string>
#include <type_traits>

namespace Mantids30::Core::Helpers {

/** @brief Typed property-tree reads with configuration variable substitution. */
class PropertyTree
{
public:
    /**
     * @brief Resolve variables in a property and convert the resulting text to T.
     * @tparam T Value type supported by Boost.PropertyTree's translator.
     * @param config Configuration tree, which is never modified.
     * @param path Property path; an empty path reads the current node's value.
     * @param vars Case-sensitive variables applied once each in map order.
     * @return Converted value; unknown placeholders remain unchanged in strings.
     * @throws boost::property_tree::ptree_bad_path If the property is missing.
     * @throws boost::property_tree::ptree_bad_data If conversion fails.
     */
    template<typename T>
    [[nodiscard]] static T get(const boost::property_tree::ptree &config, const boost::property_tree::ptree::path_type &path,
                               const std::map<std::string, std::string> &vars = {})
    {
        // Reuse Boost's translators for range checks, booleans and complete-input validation.
        const boost::property_tree::ptree resolved(resolveVariables(config.get<std::string>(path), vars));
        return resolved.get_value<T>();
    }

    /**
     * @brief Resolve and convert a property, falling back for missing or invalid values.
     * @tparam T Value type supported by Boost.PropertyTree's translator.
     * @param config Configuration tree, which is never modified.
     * @param path Property path; an empty path reads the current node's value.
     * @param defaultValue Fallback value; string defaults also undergo substitution.
     * @param vars Case-sensitive variables applied once each in map order.
     * @return Resolved value or the fallback, following Boost.PropertyTree get semantics.
     */
    template<typename T>
    [[nodiscard]] static T get(const boost::property_tree::ptree &config, const boost::property_tree::ptree::path_type &path,
                               const T &defaultValue, const std::map<std::string, std::string> &vars = {})
    {
        if (const auto node = config.get_child_optional(path))
        {
            const boost::property_tree::ptree resolved(resolveVariables(node->data(), vars));
            if (const auto value = resolved.get_value_optional<T>())
            {
                return *value;
            }
        }
        if constexpr (std::is_same_v<T, std::string>)
        {
            return resolveVariables(defaultValue, vars);
        }
        return defaultValue;
    }

private:
    /** @brief Replace placeholders once per variable in map order, preserving unknown names. */
    [[nodiscard]] static std::string resolveVariables(std::string value, const std::map<std::string, std::string> &vars);
};

} // namespace Mantids30::Core::Helpers
