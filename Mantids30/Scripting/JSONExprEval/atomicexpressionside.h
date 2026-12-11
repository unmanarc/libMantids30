#pragma once

#include <Mantids30/DataFormat/JSON/json.h>
#include <boost/regex.hpp>
#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace Mantids30::Scripting::JSONExprEval {

class AtomicExpressionSide
{
public:
    /** @brief Operand categories, using names compatible with Windows headers. */
    enum class Type : uint8_t
    {
        NUMERIC,
        STATIC_STRING,
        JSONPATH,
        VOID_VALUE, ///< Empty operand; avoids the Windows VOID macro.
        UNDEFINED
    };

    AtomicExpressionSide(const std::shared_ptr<std::vector<std::string>> &staticTexts);

    /** @brief Classify the operand, rejecting invalid or out-of-range literal indices. */
    bool determineExpressionType();
    [[nodiscard]] Type getExpressionType() const;
    [[nodiscard]] std::string getRawExpression() const;
    /** @brief Replace the operand text and invalidate its cached path and regex. */
    void setRawExpression(const std::string &value);
    /** @brief Resolve scalar values or compile a literal regex for the requested case mode. */
    std::set<std::string> resolveValueSet(const boost::json::value &v, bool resolveRegex, bool ignoreCase);
    [[nodiscard]] std::shared_ptr<boost::regex> getCompiledRegex() const;
    /** @brief Supply an explicit regex override, or null to resume pattern compilation. */
    void setCompiledRegex(const std::shared_ptr<boost::regex> &value);

private:
    /** @brief Cache the complete pattern, rebuilding when its text or case mode changes. */
    void compileRegexPattern(const std::string &r, bool ignoreCase);

    std::shared_ptr<boost::regex> m_regexp;
    std::shared_ptr<std::vector<std::string>> m_staticTexts;
    std::shared_ptr<Mantids30::DataFormat::JSON::Path> m_jsonPath;
    uint32_t m_staticIndex{0};
    std::string m_expr;
    Type m_type = Type::UNDEFINED;
    bool m_regexOverride = false;
};

}
