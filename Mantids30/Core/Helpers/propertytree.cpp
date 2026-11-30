#include "propertytree.h"

#include <boost/algorithm/string/replace.hpp>

std::string Mantids30::Core::Helpers::PropertyTree::resolveVariables(std::string value, const std::map<std::string, std::string> &vars)
{
    // Preserve proxy substitution order and skip inserted text during each replacement pass.
    for (const auto &var : vars)
    {
        boost::replace_all(value, "%" + var.first + "%", var.second);
    }
    return value;
}
