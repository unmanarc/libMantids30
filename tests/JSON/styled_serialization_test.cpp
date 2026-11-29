/** @file @brief Preserve indented JSON representation and round-trip values. */
#include <Mantids30/DataFormat/JSON/json.h>
#include <iostream>
#include <limits>
#include <stdexcept>

/** @brief Fail with a useful diagnostic in every build type. */
static void require(bool condition, const char *message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

/** @brief Check exact indentation, escaping, empty containers and numeric boundaries. */
int main()
{
    using Mantids30::DataFormat::JSON::toStyledString;
    try
    {
        const boost::json::value value = boost::json::object{
            {"name", "plain"}, {"items", boost::json::array{1, nullptr, boost::json::object{}}}};
        const std::string expected = R"json({
   "name" : "plain",
   "items" : [
      1,
      null,
      {}
   ]
})json" "\n";
        require(toStyledString(value) == expected, "Styled JSON representation changed");
        require(toStyledString(boost::json::object{}) == "{}\n", "Empty object expanded");
        require(toStyledString(boost::json::array{}) == "[]\n", "Empty array expanded");
        require(toStyledString(nullptr) == "null\n", "Null representation changed");
        const boost::json::array values{true, false, 1.5, std::numeric_limits<int64_t>::min(),
            std::numeric_limits<uint64_t>::max(), std::string("embedded\0NUL", 12),
            boost::json::object{{"escaped\"\\\nkey", boost::json::array{boost::json::array{}, "Quotes \"\\\n λ"}}}};
        require(boost::json::parse(toStyledString(values)) == values, "Styled serialization lost values");
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
