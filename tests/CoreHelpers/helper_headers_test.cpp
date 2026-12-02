/** @file @brief Exercise public helper templates and inline linkage without incidental includes. */
#include <Mantids30/Core/Helpers/stdlist.h>
#include <Mantids30/Core/Helpers/stdmap.h>
#include <Mantids30/Core/Helpers/stdset.h>
#include <Mantids30/Core/Helpers/stdvector.h>
#include <Mantids30/Core/Helpers/encoders.h>
#include <Mantids30/Core/Helpers/safeint.h>

namespace CoreHelpersTests::Regressions
{

/** @brief A key needs ordering, but associative lookup must not require equality. */
struct OrderedKey
{
    int value;

    /** @brief Order keys by their stored integer. */
    bool operator<(const OrderedKey &other) const
    {
        return value < other.value;
    }
};

} // namespace CoreHelpersTests::Regressions

/** @brief Verify public templates and conversions across translation units. */
bool verifyHelperHeaders()
{
    using namespace Mantids30::Core::Helpers;
    using CoreHelpersTests::Regressions::OrderedKey;
    static_assert(Encoders::hexToValue('F') == 15, "Hex conversion must be usable in constant expressions");
    static_assert(TB_MULT == 1099511627776ULL, "Terabyte multiplier must not overflow int");
    const std::map<OrderedKey, int> map{{{1}, 2}};
    const std::set<OrderedKey> set{{1}};
    return contains(map, OrderedKey{1}) && !contains(map, OrderedKey{2}) &&
        contains(set, OrderedKey{1}) && !contains(set, OrderedKey{2}) &&
        contains(std::vector<int>{1, 2}, 2) && !contains(std::vector<int>{}, 2) &&
        contains(std::list<int>{1, 2}, 2) && !contains(std::list<int>{}, 2) &&
        listToString({"header"}) == "header\n" &&
        Encoders::toHexFrom4bitChar(static_cast<char>(0xFF), 1) == 'F';
}
