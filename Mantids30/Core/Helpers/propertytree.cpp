#include "propertytree.h"

#include <boost/algorithm/string/replace.hpp>

std::string Mantids30::Core::Helpers::PropertyTree::getString(const boost::property_tree::ptree &config, const boost::property_tree::ptree::path_type &path,
                                                           const std::string &defaultValue, const std::map<std::string, std::string> &vars)
{
    std::string value = config.get<std::string>(path, defaultValue);
    // Preserve proxy substitution order and skip inserted text during each replacement pass.
    for (const auto &var : vars)
    {
        boost::replace_all(value, "%" + var.first + "%", var.second);
    }
    return value;
}
