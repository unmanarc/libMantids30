#include "mime_sub_header.h"
#include <boost/algorithm/string.hpp>
#include <boost/algorithm/string/replace.hpp>
#include <boost/algorithm/string/split.hpp>
#include <boost/regex.hpp>

#include <Mantids30/Core/Helpers/random.h>
#include <memory>

using namespace boost;
using namespace boost::algorithm;
using namespace Mantids30::Protocol::MIME;
using namespace Mantids30;
using namespace std;

MIME_Sub_Header::MIME_Sub_Header()
{
    setParseStrategy(Mantids30::Core::Memory::Streams::SubParser::ParseStrategy::DELIMITER);
    setParseDelimiter("\r\n");
    setMaxOptionSize(16 * KB_MULT); // 16K per option
    m_subParserName = "MIME_Sub_Header";
}

bool MIME_Sub_Header::streamToUpstream()
{
    Mantids30::Core::Memory::Streams::WriteStatus cur;

    // Write out the header option values...
    for (std::multimap<std::string, std::shared_ptr<MIME_HeaderOption>>::reference &i : m_headers)
    {
        std::string x = i.second->toString() + std::string("\r\n");

        m_upStream->writeString(x);

        if (!m_upStream->writeStatus.succeed)
        {
            return false;
        }
    }
    m_upStream->writeString("\r\n");
    return m_upStream->writeStatus.succeed;
}

void MIME_Sub_Header::clear()
{
    m_headers.clear();
    m_lastOpt.reset();
    Mantids30::Core::Memory::Streams::SubParser::clear();
}

bool MIME_Sub_Header::exist(std::string_view optionName) const
{
    return getOptionByName(optionName) != nullptr;
}

void MIME_Sub_Header::remove(std::string_view optionName)
{
    const std::string upperName = boost::to_upper_copy(std::string(optionName));
    std::pair<std::multimap<std::string, std::shared_ptr<MIME_HeaderOption>>::iterator, std::multimap<std::string, std::shared_ptr<MIME_HeaderOption>>::iterator> range = m_headers.equal_range(upperName);

    for (std::multimap<std::string, std::shared_ptr<MIME_HeaderOption>>::iterator it = range.first; it != range.second;)
    {
        //delete it->second;
        it = m_headers.erase(it);
    }
}

void MIME_Sub_Header::replace(const std::string &optionName, const std::string &optionValue)
{
    remove(optionName);
    add(optionName, optionValue);
}

// TODO: sanitize inputs when client...
bool MIME_Sub_Header::add(const std::string &optionName, const std::string &optionValue, int state)
{
    std::shared_ptr<MIME_HeaderOption> optP;
    if (state == 0)
    {
        optP = std::make_shared<MIME_HeaderOption>();
        optP->setMaxSubOptions(m_maxSubOptionCount);
        optP->m_maxHeaderOptSize = m_maxSubOptionSize;
        if (m_headers.size() >= m_maxOptions)
        {
            return false; // Can't exceed.
        }

        optP->setOrigName(optionName);
        if (!parseSubValues(optP, optionValue))
        {
            return false;
        }

        if (!addHeaderOption(optP))
        {
            return false;
        }
        m_lastOpt = optP;
    }
    else if (state == 1 && m_lastOpt)
    {
        optP = m_lastOpt;
        if (!parseSubValues(optP, optionValue))
        {
            return false;
        }
    }
    return true;
}

size_t MIME_Sub_Header::getOptionsSize()
{
    return m_headers.size();
}

bool MIME_Sub_Header::addHeaderOption(const std::shared_ptr<MIME_HeaderOption> &opt)
{
    if (!opt || m_headers.size() >= m_maxOptions)
    {
        return false; // Can't exceed.
    }
    m_headers.insert(std::pair<std::string, std::shared_ptr<MIME_HeaderOption>>(opt->getUpperName(), opt));
    return true;
}

std::list<std::shared_ptr<MIME_HeaderOption>> MIME_Sub_Header::getOptionsByName(std::string_view varName) const
{
    std::list<std::shared_ptr<MIME_HeaderOption>> values;
    const std::string upperName = boost::to_upper_copy(std::string(varName));
    std::pair<std::multimap<std::string, std::shared_ptr<MIME_HeaderOption>>::const_iterator, std::multimap<std::string, std::shared_ptr<MIME_HeaderOption>>::const_iterator> range
        = m_headers.equal_range(upperName);
    for (std::multimap<std::string, std::shared_ptr<MIME_HeaderOption>>::const_iterator i = range.first; i != range.second; ++i)
    {
        values.push_back(i->second);
    }
    return values;
}

std::shared_ptr<MIME_HeaderOption> MIME_Sub_Header::getOptionByName(std::string_view varName) const
{
    const std::string upperName = boost::to_upper_copy(std::string(varName));
    if (m_headers.find(upperName) == m_headers.end())
    {
        return nullptr;
    }
    return m_headers.find(upperName)->second;
}

std::string MIME_Sub_Header::getOptionRawStringByName(std::string_view varName) const
{
    std::shared_ptr<MIME_HeaderOption> opt = getOptionByName(varName);
    return opt ? opt->getOrigValue() : "";
}

string MIME_Sub_Header::getOptionValueStringByName(std::string_view varName) const
{
    std::shared_ptr<MIME_HeaderOption> opt = getOptionByName(varName);
    return opt ? opt->getValue() : "";
}

uint64_t MIME_Sub_Header::getOptionAsUINT64(std::string_view varName, uint16_t base, bool *optExist) const
{
    uint64_t r = 0;
    bool lOptExist;
    if (!optExist)
    {
        optExist = &lOptExist;
    }
    std::shared_ptr<MIME_HeaderOption> opt = getOptionByName(varName);
    *optExist = opt != nullptr;
    if (*optExist)
    {
        r = strtoull(opt->getValue().c_str(), nullptr, base);
    }
    return r;
}

void MIME_Sub_Header::setMaxOptionSize(const size_t &value)
{
    setParseDataTargetSize(value);
}

void MIME_Sub_Header::setMaxOptions(const size_t &value)
{
    m_maxOptions = value;
}

Mantids30::Core::Memory::Streams::SubParser::ParseResult MIME_Sub_Header::parse()
{
    if (isStreamEnded())
    {
        return ParseResult::PARSE_ERROR;
    }
    if (!getParsedBuffer()->size())
    {
#ifdef DEBUG
        printf("Parsing MIME header lines (END).\n");
        fflush(stdout);
#endif
        return Mantids30::Core::Memory::Streams::SubParser::ParseResult::GOTO_NEXT_SUBPARSER;
    }
#ifdef DEBUG
    printf("Parsing MIME header (line).\n");
    fflush(stdout);
#endif
    if (!parseOptionValue(getParsedBuffer()->toStringEx()))
    {
        return ParseResult::PARSE_ERROR;
    }
    return Mantids30::Core::Memory::Streams::SubParser::ParseResult::GET_MORE_DATA;
}


bool MIME_Sub_Header::parseSubValues(const std::shared_ptr<MIME_HeaderOption> &opt, const std::string &strName)
{
    // hello weo; doaie; fa = "hello world;" hehe; asd=399; aik=""
    std::vector<std::string> vStaticTexts;
    std::string sVarValues = strName;
    // TODO: find a way to do this easier...
    const auto random = Mantids30::Core::Helpers::Random::createRandomString(16);
    if (!random)
    {
        return false;
    }
    const std::string &secureReplace = *random;
    opt->setOrigValue(sVarValues);

    boost::trim(sVarValues);

    boost::match_flag_type flags = boost::match_default;

    // PRECOMPILE _STATIC_TEXT
    boost::regex exStaticText("\"(?<STATIC_TEXT>[^\"]*)\"");
    boost::match_results<string::const_iterator> whatStaticText;
    for (string::const_iterator start = sVarValues.begin(), end = sVarValues.end(); boost::regex_search(start, end, whatStaticText, exStaticText, flags);
         start = sVarValues.begin(), end = sVarValues.end())
    {
        uint64_t pos = vStaticTexts.size();
        char _staticmsg[128];

#ifdef _WIN32
        snprintf(_staticmsg, sizeof(_staticmsg), "_STATIC_%s_%llu", secureReplace.c_str(), pos);
#else
        snprintf(_staticmsg, sizeof(_staticmsg), "_STATIC_%s_%lu", secureReplace.c_str(), pos);
#endif

        vStaticTexts.emplace_back(whatStaticText[1].first, whatStaticText[1].second);
        boost::replace_all(sVarValues, "\"" + string(whatStaticText[1].first, whatStaticText[1].second) + "\"", _staticmsg);
    }

    vector<string> vValues;
    split(vValues, sVarValues, is_any_of(";"), token_compress_on);

    bool first = true;

    for (const std::string &value : vValues)
    {
        if (boost::contains(value, "="))
        {
            std::string sVarName = value.substr(0, value.find('='));
            std::string sVarValue = value.substr(value.find('=') + 1);

            boost::trim(sVarName);
            boost::trim(sVarValue);

            // replace back...
            for (uint64_t i = 0; i < vStaticTexts.size(); i++)
            {
                char _staticmsg[128];
#ifdef _WIN32
                snprintf(_staticmsg, sizeof(_staticmsg), "_STATIC_%s_%llu", secureReplace.c_str(), i);
#else
                snprintf(_staticmsg, sizeof(_staticmsg), "_STATIC_%s_%lu", secureReplace.c_str(), i);
#endif
                boost::replace_all(sVarName, _staticmsg, vStaticTexts[i]);
                boost::replace_all(sVarValue, _staticmsg, vStaticTexts[i]);
            }

            opt->addSubVar(sVarName, sVarValue);
        }
        else
        {
            std::string sv = boost::trim_copy(value);

            // replace back...
            for (uint64_t i = 0; i < vStaticTexts.size(); i++)
            {
                char _staticmsg[128];
#ifdef _WIN32
                snprintf(_staticmsg, sizeof(_staticmsg), "_STATIC_%s_%llu", secureReplace.c_str(), i);
#else
                snprintf(_staticmsg, sizeof(_staticmsg), "_STATIC_%s_%lu", secureReplace.c_str(), i);
#endif
                boost::replace_all(sv, _staticmsg, vStaticTexts[i]);
            }

            opt->addSubVar(sv, "");
        }

        if (first)
        {
            std::string sv = boost::trim_copy(value);

            // replace back...
            for (uint64_t i = 0; i < vStaticTexts.size(); i++)
            {
                char _staticmsg[128];
#ifdef _WIN32
                snprintf(_staticmsg, sizeof(_staticmsg), "_STATIC_%s_%llu", secureReplace.c_str(), i);
#else
                snprintf(_staticmsg, sizeof(_staticmsg), "_STATIC_%s_%lu", secureReplace.c_str(), i);
#endif
                boost::replace_all(sv, _staticmsg, vStaticTexts[i]);
            }

            opt->setValue(sv);
            first = false;
        }
    }
    return true;
}

bool MIME_Sub_Header::parseOptionValue(const std::string& line)
{
    const auto colon = line.find(':');
    if (colon == std::string::npos || colon == 0)
    {
        return false;
    }
    const std::string name = line.substr(0, colon);
    static const boost::regex fieldNamePattern(R"([!#$%&'*+.^_`|~0-9A-Za-z-]+)");
    if (!boost::regex_match(name, fieldNamePattern))
    {
        return false;
    }
    std::string value = line.substr(colon + 1);
    static const boost::regex invalidValuePattern(R"([\x00-\x08\x0a-\x1f\x7f])");
    if (boost::regex_search(value, invalidValuePattern))
    {
        return false;
    }
    boost::trim(value);
    return add(name, value);
}

size_t MIME_Sub_Header::getMaxSubOptionSize() const
{
    return m_maxSubOptionSize;
}

void MIME_Sub_Header::setMaxSubOptionSize(const size_t &value)
{
    m_maxSubOptionSize = value;
}

size_t MIME_Sub_Header::getMaxSubOptionCount() const
{
    return m_maxSubOptionCount;
}

void MIME_Sub_Header::setMaxSubOptionCount(const size_t &value)
{
    m_maxSubOptionCount = value;
}

std::string MIME_HeaderOption::toString()
{
    std::string r;

    r = m_origName + ": " + m_origValue;

    return r;
}

bool MIME_HeaderOption::isPermited7bitCharset(const std::string &varX)
{
    // No strange chars on our vars...
    for (const unsigned char &i : varX)
    {
        if (i < 32 || i > 126)
        {
            return false;
        }
    }
    return true;
}

void MIME_HeaderOption::addSubVar(const std::string &varName, const std::string &varValue)
{
    if (varName.empty() && varValue.empty())
    {
        return;
    }
    if (m_subVar.size() >= m_maxSubOptionsCount)
    {
        return;
    }
    if (varName.size() + varValue.size() + m_curHeaderOptSize > m_maxHeaderOptSize)
    {
        return;
    }
    if (!isPermited7bitCharset(varName))
    {
        return;
    }
    if (!isPermited7bitCharset(varValue))
    {
        return;
    }

    m_curHeaderOptSize += varName.size() + varValue.size();

    // TODO: the subVar may be URL Encoded... (decode)
    m_subVar.insert(std::make_pair(varName, varValue));
}

std::string MIME_HeaderOption::getUpperName() const
{
    return boost::to_upper_copy(m_origName);
}

std::string MIME_HeaderOption::getOrigName() const
{
    return m_origName;
}

void MIME_HeaderOption::setOrigName(const std::string &value)
{
    m_origName = value;
}

std::string MIME_HeaderOption::getValue() const
{
    return m_value;
}

void MIME_HeaderOption::setValue(const std::string &value)
{
    this->m_value = value;
    boost::trim(this->m_value);
}

std::string MIME_HeaderOption::getOrigValue() const
{
    return m_origValue;
}

void MIME_HeaderOption::setOrigValue(const std::string &value)
{
    m_origValue = value;
}

uint64_t MIME_HeaderOption::getMaxSubOptions() const
{
    return m_maxSubOptionsCount;
}

void MIME_HeaderOption::setMaxSubOptions(const uint64_t &value)
{
    m_maxSubOptionsCount = value;
}

boost::json::object MIME_Sub_Header::toJSON() const
{
    boost::json::object result;
    for (const auto &entry : m_headers)
    {
        auto *existing = result.if_contains(entry.first);
        if (!existing)
        {
            result[entry.first] = entry.second->getOrigValue();
        }
        else
        {
            if (!existing->is_array())
            {
                *existing = boost::json::array{*existing};
            }
            existing->as_array().emplace_back(entry.second->getOrigValue());
        }
    }
    return result;
}
