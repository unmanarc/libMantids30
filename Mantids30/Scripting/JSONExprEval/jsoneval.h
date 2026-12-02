#pragma once

#include "atomicexpression.h"
#include <Mantids30/DataFormat/JSON/json.h>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Mantids30::Scripting::JSONExprEval {

class JSONEval
{
public:
    enum class EvaluationMode : uint8_t
    {
        OR,
        AND,
        UNDEFINED
    };

    JSONEval() = default;
    JSONEval(const std::string &expr);
    JSONEval(const std::string &expr, const std::shared_ptr<std::vector<std::string>> &staticTexts, bool negativeExpression);

    /** @brief Compile atomic comparisons and explicitly grouped logical expressions. */
    bool parseExpression(std::string_view expr);
    bool evaluate(const boost::json::value &values);
    /**
     * @brief Evaluates an expression and reports errors separately from a non-match.
     * @param values JSON context used to resolve operands.
     * @param result Evaluation result; false on failure.
     * @param error Optional output for the compilation or evaluation error.
     * @return true on successful evaluation, false on error.
     */
    bool evaluate(const boost::json::value &values, bool &result, std::string *error = nullptr);
    [[nodiscard]] std::string getLastCompilerError() const;
    [[nodiscard]] bool isCompiled() const;

private:
    [[nodiscard]] bool applyNegation(bool r) const;
    /** @brief Extract a balanced grouping, rejecting text attached to its closing parenthesis. */
    size_t extractSubExpressions(std::string &expr, size_t start);

    std::string m_expression, m_lastError;
    std::shared_ptr<std::vector<std::string>> m_staticTexts = nullptr;
    std::vector<std::shared_ptr<JSONEval>> m_subExpressions;
    std::vector<std::pair<std::shared_ptr<AtomicExpression>, size_t>> m_atomExpressions;
    bool m_negativeExpression = false;
    bool m_isCompiled = false;
    EvaluationMode m_evaluationMode = EvaluationMode::UNDEFINED;
};

}
