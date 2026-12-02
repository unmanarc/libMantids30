#include "query.h"
#include "sqlconnector.h"
#include "sql_utils.h"
#include <algorithm>
#include <locale>
#include <memory>
#include <stdexcept>

using namespace Mantids30::DB::Common;

Query::~Query()
{
    m_inputVars.clear();

    clearDestroyableStringsForInput();
    clearDestroyableStringsForResults();

    if (m_databaseLockMutex)
    {
        m_databaseLockMutex->unlock();
    }

    // Detaching can release the connector destructor, so release its mutex first.
    if (m_pSQLConnector)
    {
        (static_cast<SQLConnector *>(m_pSQLConnector))->detachQuery(this);
    }
}

bool Query::setPreparedSQLQuery(const std::string &value, const std::map<std::string, std::shared_ptr<Mantids30::Core::Memory::Abstract::Var>> &vars)
{
    m_query = value;

    return bindInputVars(vars);
}

bool Query::bindInputVars(const std::map<std::string, std::shared_ptr<Mantids30::Core::Memory::Abstract::Var>> &vars)
{
    if (vars.empty())
    {
        return true;
    }
    if (m_bindInputVars)
    {
        throw std::runtime_error("Don't call bindInputVars twice.");
    }
    if (std::any_of(vars.begin(), vars.end(), [](const auto &var) { return var.first.empty() || !var.second; }))
    {
        m_lastSQLError = "Input variables require nonempty names and valid pointers";
        return false;
    }
    m_bindInputVars = true;
    m_inputVars = vars;
    return postBindInputVars();
}

bool Query::bindResultVars(const std::vector<Mantids30::Core::Memory::Abstract::Var *> &vars)
{
    if (vars.empty())
    {
        return true;
    }
    if (m_bindResultVars)
    {
        throw std::runtime_error("Don't call bindResultVars twice.");
    }

    if (std::any_of(vars.begin(), vars.end(), [](const auto *var) { return var == nullptr; }))
    {
        m_lastSQLError = "Result variables require valid pointers";
        return false;
    }

    m_bindResultVars = true;
    m_resultVars = vars;
    return postBindResultVars();
}

std::string Query::getLastSQLError() const
{
    return m_lastSQLError;
}

int Query::getLastSQLReturnValue() const
{
    return m_lastSQLReturnValue;
}

unsigned long long Query::getLastInsertRowID() const
{
    return m_lastInsertRowID;
}

bool Query::exec(const ExecType &execType)
{
    // A query that failed to acquire the connection lock must never use the driver.
    if (!m_pSQLConnector || !m_databaseLockMutex)
    {
        m_lastSQLError = "Query has no locked database connection";
        return false;
    }
    return exec0(execType, false);
}

bool Query::step()
{
    if (!m_databaseLockMutex || (error != Result::READY && error != Result::SUCCESS))
    {
        return false;
    }
    for (Mantids30::Core::Memory::Abstract::Var *var : m_resultVars)
    {
        // Reset null status.
        var->setIsNull(false);
    }

    clearDestroyableStringsForResults();
    m_fieldIsNull.clear();
    return step0();
}

bool Query::isNull(const size_t &column)
{
    if (column >= m_fieldIsNull.size())
    {
        return true;
    }
    return m_fieldIsNull[column];
}

bool Query::replaceFirstKey(std::string &sqlQuery, std::list<std::string> &keysIn, std::vector<std::string> &keysOutByPos, const std::string &replaceBy)
{
    const std::string driver = m_pSQLConnector ? static_cast<SQLConnector *>(m_pSQLConnector)->driverName() : std::string();
    const std::string code = SQLUtils::maskNonCode(sqlQuery, driver == "MARIADB", driver == "PGSQL");
    std::size_t firstKeyPos = std::string::npos;
    std::string firstKeyFound;

    for (const std::string &key : keysIn)
    {
        if (key.empty())
        {
            continue;
        }
        size_t pos = code.find(key);
        while (pos != std::string::npos)
        {
            const size_t end = pos + key.size();
            // Match complete names and avoid the second colon in PostgreSQL casts.
            const bool leftBoundary = pos == 0 || (!SQLUtils::isIdentifier(code[pos - 1]) && !(key.front() == ':' && code[pos - 1] == ':'));
            const bool rightBoundary = end == code.size() || !SQLUtils::isIdentifier(key.back()) || !SQLUtils::isIdentifier(code[end]);
            if (leftBoundary && rightBoundary)
            {
                if (pos < firstKeyPos || (pos == firstKeyPos && key.size() > firstKeyFound.size()))
                {
                    firstKeyPos = pos;
                    firstKeyFound = key;
                }
                break;
            }
            pos = code.find(key, pos + key.size());
        }
    }

    // If there is a key, replace.
    if (firstKeyPos != std::string::npos)
    {
        keysOutByPos.push_back(firstKeyFound);
        sqlQuery.replace(firstKeyPos, firstKeyFound.length(), replaceBy);
        if (firstKeyFound == replaceBy)
        {
            keysIn.remove(firstKeyFound);
        }
        return true;
    }
    return false;
}

std::shared_ptr<std::string> Query::createDestroyableStringForInput(const std::string &str)
{
    std::shared_ptr<std::string> i = std::make_shared<std::string>();
    *i = str;
    m_destroyableStringsForInput.push_back(i);
    return i;
}

void Query::clearDestroyableStringsForInput()
{
    // Destroy strings.
    m_destroyableStringsForInput.clear();
}

std::shared_ptr<std::string> Query::createDestroyableStringForResults(const std::string &str)
{
    std::shared_ptr<std::string> i = std::make_shared<std::string>();
    *i = str;
    m_destroyableStringsForResults.push_back(i);
    return i;
}

void Query::clearDestroyableStringsForResults()
{
    // Destroy strings.
    m_destroyableStringsForResults.clear();
}

Query::Result Query::getError() const
{
    return error;
}

void Query::setError(Result newError)
{
    error = newError;
}

uint64_t Query::getTotalRecordsCount() const
{
    return m_totalRecordsCount;
}

void Query::setTotalRecordsCount(uint64_t newTotalRecordsCount)
{
    m_totalRecordsCount = newTotalRecordsCount;
}

uint64_t Query::getFilteredRecordsCount() const
{
    return m_filteredRecordsCount;
}

void Query::setFilteredRecordsCount(uint64_t newFilteredRecordsCount)
{
    m_filteredRecordsCount = newFilteredRecordsCount;
}

bool Query::getFetchLastInsertRowID() const
{
    return m_fetchLastInsertRowID;
}

void Query::setFetchLastInsertRowID(bool newFetchLastInsertRowID)
{
    m_fetchLastInsertRowID = newFetchLastInsertRowID;
}

uint64_t Query::getAffectedRecords() const
{
    return m_affectedRecords;
}

uint64_t Query::getNumRecords() const
{
    return m_numRecords;
}

bool Query::setSqlConnector(void *value, std::timed_mutex *mtDatabaseLockMutex, const uint64_t &milliseconds)
{
    this->m_databaseLockMutex = mtDatabaseLockMutex;
    m_pSQLConnector = value;

    // Adquire the lock here (some DB's can only handle one query at time)
    if (milliseconds == 0)
    {
        mtDatabaseLockMutex->lock();
    }
    else
    {
        if (mtDatabaseLockMutex->try_lock_for(std::chrono::milliseconds(milliseconds)))
        {
            return true;
        }
        else
        {
            // No need to unlock at the end...
            this->m_databaseLockMutex = nullptr;
            return false;
        }
    }
    return true;
}
