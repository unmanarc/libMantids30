#pragma once

#include <algorithm>
#include <boost/algorithm/string/case_conv.hpp>
#include <locale>
#include <string>

namespace Mantids30::DB::Common::SQLUtils {

/** @brief Classify SQL identifier characters using the ASCII-compatible classic locale. */
inline bool isIdentifier(char value)
{
    return std::isalnum(value, std::locale::classic()) || value == '_' || value == '$';
}

/**
 * @brief Mask quoted text and comments while preserving SQL character positions.
 * @param sql Original SQL text.
 * @param mariaDB Enable backslash escapes, backticks and hash comments.
 * @param postgreSQL Enable dollar quotes, escape strings and nested block comments.
 * @return SQL with non-code characters replaced by spaces.
 */
inline std::string maskNonCode(const std::string &sql, bool mariaDB, bool postgreSQL)
{
    std::string result = sql;
    size_t pos = 0;
    while (pos < sql.size())
    {
        const size_t start = pos;
        const char quote = sql[pos];
        if (quote == '\'' || quote == '"' || (mariaDB && quote == '`'))
        {
            const bool escape = mariaDB || (postgreSQL && quote == '\'' && pos > 0 &&
                                            (sql[pos - 1] == 'E' || sql[pos - 1] == 'e') &&
                                            (pos == 1 || !isIdentifier(sql[pos - 2])));
            pos++;
            while (pos < sql.size())
            {
                if (escape && sql[pos] == '\\')
                {
                    pos += std::min(size_t(2), sql.size() - pos);
                }
                else if (sql[pos++] == quote)
                {
                    if (pos < sql.size() && sql[pos] == quote)
                    {
                        pos++;
                    }
                    else
                    {
                        break;
                    }
                }
            }
        }
        else if ((sql.compare(pos, 2, "--") == 0 && (!mariaDB || pos + 2 == sql.size() || std::isspace(sql[pos + 2], std::locale::classic()))) ||
                 (mariaDB && quote == '#'))
        {
            pos = sql.find_first_of("\r\n", pos);
            if (pos == std::string::npos)
            {
                pos = sql.size();
            }
        }
        else if (sql.compare(pos, 2, "/*") == 0)
        {
            pos += 2;
            size_t depth = 1;
            while (pos < sql.size() && depth > 0)
            {
                if (postgreSQL && sql.compare(pos, 2, "/*") == 0)
                {
                    depth++;
                    pos += 2;
                }
                else if (sql.compare(pos, 2, "*/") == 0)
                {
                    depth--;
                    pos += 2;
                }
                else
                {
                    pos++;
                }
            }
        }
        else if (postgreSQL && quote == '$' && (pos == 0 || !isIdentifier(sql[pos - 1])))
        {
            const size_t tagEnd = sql.find('$', pos + 1);
            const bool validTag = tagEnd != std::string::npos &&
                                  (tagEnd == pos + 1 || std::isalpha(sql[pos + 1], std::locale::classic()) || sql[pos + 1] == '_') &&
                                  std::all_of(sql.begin() + pos + 1, sql.begin() + tagEnd, [](char c) {
                                      return std::isalnum(c, std::locale::classic()) || c == '_';
                                  });
            if (validTag)
            {
                const std::string tag = sql.substr(pos, tagEnd - pos + 1);
                const size_t end = sql.find(tag, tagEnd + 1);
                pos = end == std::string::npos ? sql.size() : end + tag.size();
            }
        }

        if (pos == start)
        {
            pos++;
        }
        else
        {
            std::fill(result.begin() + start, result.begin() + pos, ' ');
        }
    }
    return result;
}

/** @brief Add a predicate to the outer WHERE clause, preserving existing OR expressions and trailing clauses. */
inline std::string addWhereFilter(const std::string &sql, const std::string &filter, bool mariaDB, bool postgreSQL)
{
    if (filter.empty())
    {
        return sql;
    }
    const std::string code = maskNonCode(sql, mariaDB, postgreSQL);
    size_t where = std::string::npos;
    size_t tail = sql.size();
    size_t depth = 0;
    for (size_t pos = 0; pos < code.size(); pos++)
    {
        if (code[pos] == '(')
        {
            depth++;
        }
        else if (code[pos] == ')' && depth > 0)
        {
            depth--;
        }
        else if (depth == 0 && std::isalpha(code[pos], std::locale::classic()) &&
                 (pos == 0 || (!isIdentifier(code[pos - 1]) && code[pos - 1] != ':' && code[pos - 1] != '.')))
        {
            size_t end = pos + 1;
            while (end < code.size() && isIdentifier(code[end]))
            {
                end++;
            }
            const std::string word = boost::algorithm::to_upper_copy(code.substr(pos, end - pos), std::locale::classic());
            if (word == "WHERE")
            {
                where = pos;
            }
            else if (word == "GROUP" || word == "HAVING" || word == "ORDER" || word == "LIMIT" || word == "OFFSET" ||
                     word == "FETCH" || word == "FOR" || word == "UNION" || word == "EXCEPT" || word == "INTERSECT" || word == "WINDOW")
            {
                tail = pos;
                break;
            }
            pos = end - 1;
        }
    }

    if (where == std::string::npos)
    {
        return sql.substr(0, tail) + "\n WHERE (" + filter + ")\n " + sql.substr(tail);
    }
    return sql.substr(0, where) + "WHERE (" + filter + ") AND (" + sql.substr(where + 5, tail - where - 5) + "\n)\n " + sql.substr(tail);
}

} // namespace Mantids30::DB::Common::SQLUtils
