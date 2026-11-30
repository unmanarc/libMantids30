#pragma once

#include <boost/property_tree/ptree.hpp>
#include <map>
#include <string>

namespace Mantids30::Core::Helpers {

/** @brief Property-tree string reads with configuration variable substitution. */
class PropertyTree
{
public:
    /**
     * @brief Read a string and replace each %NAME% using the supplied variables.
     * @param config Configuration tree, which is never modified.
     * @param path Property path; an empty path reads the current node's value.
     * @param defaultValue Fallback for a missing property, also subject to substitution.
     * @param vars Case-sensitive variables applied once each in map order, as in proxy headers.
     * @return Resolved string; unknown placeholders remain unchanged.
     */
    [[nodiscard]] static std::string getString(const boost::property_tree::ptree &config, const boost::property_tree::ptree::path_type &path,
                                             const std::string &defaultValue, const std::map<std::string, std::string> &vars = {});
};

} // namespace Mantids30::Core::Helpers
