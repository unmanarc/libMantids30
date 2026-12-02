#pragma once

#include <Mantids30/DataFormat/JSON/json.h>
#include <Mantids30/Core/Memory/subparser.h>

#include <list>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <algorithm>
#include <boost/algorithm/string/predicate.hpp>

/*
 * TODO: Security: check if other servers can handle the MIME properly...
 */

namespace Mantids30::Protocol::MIME {
// ??
/**
 * @brief The HeaderOption struct
 */
class MIME_HeaderOption
{
public:
    MIME_HeaderOption()
    {
        m_maxHeaderOptSize = 8 * KB_MULT;
        m_curHeaderOptSize = 0;
        m_maxSubOptionsCount = 16;
    }

    /** @brief Return the first parameter matching a case-insensitive MIME name. */
    std::string getSubVar(std::string_view subVarName)
    {
        const auto parameter = std::find_if(m_subVar.begin(), m_subVar.end(), [&](const auto &entry)
                                            { return boost::iequals(entry.first, subVarName); });
        if (parameter == m_subVar.end())
        {
            return "";
        }
        return parameter->second;
    }

    /** @brief Return all parameters matching a case-insensitive MIME name. */
    std::list<std::string> getSubVars(std::string_view subVarName)
    {
        std::list<std::string> r;
        for (const auto &parameter : m_subVar)
        {
            if (boost::iequals(parameter.first, subVarName))
            {
                r.push_back(parameter.second);
            }
        }
        return r;
    }

    std::multimap<std::string, std::string> getAllSubVars() { return m_subVar; }

    std::string toString();

    void addSubVar(const std::string &varName, const std::string &varValue);

    [[nodiscard]] std::string getUpperName() const;

    [[nodiscard]] std::string getOrigName() const;
    void setOrigName(const std::string &value);

    [[nodiscard]] std::string getValue() const;
    void setValue(const std::string &value);

    [[nodiscard]] std::string getOrigValue() const;
    void setOrigValue(const std::string &value);

    [[nodiscard]] uint64_t getMaxSubOptions() const;
    void setMaxSubOptions(const uint64_t &value);

private:
    friend class MIME_Sub_Header;
    bool isPermited7bitCharset(const std::string &varX);

    uint64_t m_maxSubOptionsCount;
    uint64_t m_maxHeaderOptSize;
    uint64_t m_curHeaderOptSize;

    std::string m_origName;
    std::string m_origValue;
    std::string m_value;
    std::multimap<std::string, std::string> m_subVar;
};

class MIME_Sub_Header : public Mantids30::Core::Memory::Streams::SubParser
{
public:
    MIME_Sub_Header();

    bool streamToUpstream() override;

    /** @brief Remove headers and reset pending parse state for reuse. */
    void clear();

    /**
     * @brief exist exist option.
     * @param optionName
     * @return
     */
    bool exist(std::string_view optionName) const;
    /**
     * @brief remove Remove option from MIME Structure.
     * @param optionName option Name.
     */
    void remove(std::string_view optionName);
    /**
     * @brief replace Remove the option (if exist), and add you own.
     * @param optionName option Name.
     * @param optionValue option value.
     */
    void replace(const std::string &optionName, const std::string &optionValue);
    /**
     * @brief add Add Header Option.
     * @param optionName option Name.
     * @param optionValue option value.
     * @param state 1: continue with the last option. 0: new option.
     */
    bool add(const std::string &optionName, const std::string &optionValue, int state = 0);
    /**
     * @brief getOptionsSize Get Number of Options (headers)
     * @return number of options/headers
     */
    size_t getOptionsSize();

    /**
     * @brief Converts headers to JSON using uppercase names.
     * @return Header values by name, with arrays for repeated headers.
     */
    [[nodiscard]] boost::json::object toJSON() const;
    /**
     * @brief getOptionsByName Get option list by name (multiple options with the same name (eg. set-cookie)
     * @param varName value name.
     * @return list of HeaderOption's
     */
    std::list<std::shared_ptr<MIME_HeaderOption>> getOptionsByName(std::string_view varName) const;
    /**
     * @brief getOptionByName Get the first value
     * @param varName
     * @return nullptr if not exist.
     */
    std::shared_ptr<MIME_HeaderOption> getOptionByName(std::string_view varName) const;
    /**
     * @brief getOptionRawStringByName Get Option STD String By Name (raw, as came from the input)
     * @param varName variable name.
     * @return "" if nothing found, or the original option value.
     */
    std::string getOptionRawStringByName(std::string_view varName) const;
    /**
     * @brief getOptionValueStringByName
     * @param varName
     * @return
     */
    std::string getOptionValueStringByName(std::string_view varName) const;

    /**
     * @brief getOptionAsUINT64
     * @param varName
     * @param optExist
     * @return
     */
    uint64_t getOptionAsUINT64(std::string_view varName, uint16_t base = 10, bool *optExist = nullptr) const;
    //////////////////////////////////////////////////

    bool addHeaderOption(const std::shared_ptr<MIME_HeaderOption> &opt);

    //////////////////////////////////////////////////
    // Security:
    void setMaxOptionSize(const size_t &value);
    void setMaxOptions(const size_t &value);

    size_t getMaxSubOptionCount() const;
    void setMaxSubOptionCount(const size_t &value);

    size_t getMaxSubOptionSize() const;
    void setMaxSubOptionSize(const size_t &value);

protected:
    Mantids30::Core::Memory::Streams::SubParser::ParseResult parse() override;

private:
    /** @brief Parse subvalues, returning false if marker generation fails. */
    bool parseSubValues(const std::shared_ptr<MIME_HeaderOption> &opt, const std::string &strName);

    std::shared_ptr<MIME_HeaderOption> m_lastOpt;
    bool parseOptionValue(const std::string& optionValue);

    std::multimap<std::string, std::shared_ptr<MIME_HeaderOption>> m_headers;
    size_t m_maxOptions = 32; // 32 Max options
    size_t m_maxSubOptionCount = 100, m_maxSubOptionSize = 2 * KB_MULT;
};

} // namespace Mantids30::Protocol::MIME
