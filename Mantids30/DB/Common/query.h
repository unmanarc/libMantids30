#pragma once

#include <Mantids30/Core/Memory/a_var.h>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

/**
 * @namespace Mantids30::DB::Common
 * @brief Namespace containing database-related classes and functionality.
 */
namespace Mantids30::DB::Common {

/**
 * @class Query
 * @brief Represents a database query with support for prepared statements and binding input/output variables.
 *
 * The Query class provides an interface for executing database queries with support for
 * prepared statements and binding input/output variables. It also handles error management
 * and provides access to the results of executed queries.
 */
class Query
{
public:
    enum class Result : uint8_t
    {
        READY = 0,
        UNINITIALIZED = 1,
        FINISHED = 2,
        UNABLE_TO_ADQUIRE_LOCK = 3,
        SQL_CONNECTOR_FINISHED = 4,
        ERROR_BINDING_INPUT_VARS = 5,
        ERROR_BINDING_RESULT_VARS = 6,
        RESULTS_FAILED = 7,
        SELECTCOUNT_FAILED = 8,
        SUCCESS = 100
    };

    std::string getResultString()
    {
        switch (error)
        {
        case Query::Result::READY:
            return "Ready to execute query";
        case Query::Result::UNINITIALIZED:
            return "Query uninitialized";
        case Query::Result::FINISHED:
            return "Query instance finished (should not happen)";
        case Query::Result::UNABLE_TO_ADQUIRE_LOCK:
            return "Unable to acquire lock";
        case Query::Result::SQL_CONNECTOR_FINISHED:
            return "SQL Connector finished";
        case Query::Result::ERROR_BINDING_INPUT_VARS:
            return "Error binding input variables";
        case Query::Result::ERROR_BINDING_RESULT_VARS:
            return "Error binding result variables";
        case Query::Result::SELECTCOUNT_FAILED:
            return "Error determining the number of records in the SELECT statement";
        case Query::Result::RESULTS_FAILED:
            return getLastSQLError();
        case Query::Result::SUCCESS:
            return "Query executed successfully";
        }
        return "";
    }

    bool isSuccessful() { return error == Query::Result::SUCCESS; }

    /**
     * @enum ExecType
     * @brief Specifies the type of query execution: SELECT or INSERT (incl. UPDATE).
     */
    enum class ExecType : uint8_t
    {
        SELECT,
        INSERT
    };

    /**
     * @brief Default constructor.
     */
    Query() = default;
    /**
     * @brief Destructor.
     */
    virtual ~Query();

    /**
     * @brief (Internal use) Sets the SQL connector, database lock mutex, and timeout.
     * @param value A pointer to the SQL connector object.
     * @param mtDatabaseLockMutex A pointer to the timed mutex used for database locking.
     * @param milliseconds The number of milliseconds for the lock timeout.
     * @return True if successful, false otherwise.
     */
    bool setSqlConnector(void *value, std::timed_mutex *mtDatabaseLockMutex, const uint64_t &milliseconds);

    // Query Prepare:
    /**
     * @brief Prepares the SQL query.
     * @param value The prepared SQL query string.
     * @param vars Optional input variables to bind.
     * @return True if successful, false otherwise.
     */
    bool setPreparedSQLQuery(const std::string &value, const std::map<std::string, std::shared_ptr<Mantids30::Core::Memory::Abstract::Var>> &vars = {});
    /**
     * @brief Binds input variables to the prepared SQL query.
     * @details Variables marked with isNull() bind SQL NULL regardless of their stored value.
     * @param vars The map of input variables to bind.
     * @return True if successful, false otherwise.
     */
    bool bindInputVars(const std::map<std::string, std::shared_ptr<Mantids30::Core::Memory::Abstract::Var>> &vars);
    /**
     * @brief Binds result variables to the prepared SQL query.
     * @param vars The vector of result variables to bind.
     * @return True if successful, false otherwise.
     */
    bool bindResultVars(const std::vector<Mantids30::Core::Memory::Abstract::Var *> &vars);

    // TODO:
    // bool enqueue( void (*_callback)(std::shared_ptr<Query>) = nullptr );

    // Query Execution:
    /**
     * @brief Executes the prepared SQL query.
     * @param execType The type of query execution (SELECT or INSERT).
     * @return True if successful, false otherwise.
     */
    bool exec(const ExecType &execType);

    // GET ROW FROM SELECT Results:
    /**
     * @brief Retrieves the next row from SELECT results.
     * @details On a successful fetch, NULL outputs contain empty strings, lists and binary data,
     * zero numeric values (including DATETIME timestamps), false booleans, null pointers,
     * or zero addresses. Both variable and column NULL flags retain their usual meaning.
     * PTR text results own their storage and remain valid after query destruction.
     * Malformed STRINGLIST results are cleared and fail the fetch with RESULTS_FAILED.
     * @return True if successful, false otherwise.
     */
    bool step();

    /**
     * @brief Checks if the specified column value is NULL.
     * @param column The index of the column.
     * @return True if NULL, false otherwise.
     */
    bool isNull(const size_t &column);

    /**
    * @brief Retrieves the last inserted row ID.
    * @return The last inserted row ID.
    */
    [[nodiscard]] unsigned long long getLastInsertRowID() const;

    // Error Management:
    /**
    * @brief Retrieves the last SQL error message.
    * @return The last SQL error message as a string.
    */
    [[nodiscard]] std::string getLastSQLError() const;
    /**
    * @brief Retrieves the last SQL return value.
    * @return The last SQL return value as an integer.
    */
    [[nodiscard]] int getLastSQLReturnValue() const;
    /**
     * @brief getNumRecords Get the retrieved records count on SELECT statement
     * warning: does not apply to sqlite3
     * @return number of records retrieved by the select statement
     */
    [[nodiscard]] uint64_t getNumRecords() const;
    /**
     * @brief getAffectedRecords Get Affected Records by INSERT/UPDATE/DELETE commands
     * @return number of affected rows.
     */
    [[nodiscard]] uint64_t getAffectedRecords() const;

    [[nodiscard]] bool getFetchLastInsertRowID() const;
    void setFetchLastInsertRowID(bool newFetchLastInsertRowID);

    [[nodiscard]] uint64_t getTotalRecordsCount() const;
    void setTotalRecordsCount(uint64_t newTotalRecordsCount);

    [[nodiscard]] uint64_t getFilteredRecordsCount() const;
    void setFilteredRecordsCount(uint64_t newFilteredRecordsCount);

    void setError(Result newError);

    [[nodiscard]] Result getError() const;

protected:
    /**
    * @brief (Internal use) Executes the prepared SQL query.
    * @param execType The type of query execution (SELECT or INSERT).
    * @param recursion A boolean value representing whether the call is recursive.
    * @return True if successful, false otherwise.
    */
    virtual bool exec0(const ExecType &execType, bool recursion) = 0;
    /**
    * @brief (Internal use) Retrieves the next row from SELECT results.
    * @return True if successful, false otherwise.
    */
    virtual bool step0() = 0;

    /**
    * @brief (Internal use) Handles post-binding of input variables.
    * @return True if successful, false otherwise.
    */
    virtual bool postBindInputVars() { return true; }
    /**
    * @brief (Internal use) Handles post-binding of result variables.
    * @return True if successful, false otherwise.
    */
    virtual bool postBindResultVars() { return true; }

    /**
     * @brief Parse a list result, clearing stale data and reporting a query error on malformed input.
     * @param var Bound STRINGLIST result variable.
     * @param value Column text to parse.
     * @param column Zero-based column index for diagnostics.
     * @return True if the list was parsed successfully.
     */
    bool setStringListResult(Mantids30::Core::Memory::Abstract::Var *var, std::string_view value, size_t column);

    bool replaceFirstKey(std::string &sqlQuery, std::list<std::string> &keysIn, std::vector<std::string> &keysOutByPos, const std::string &replaceBy);

    std::shared_ptr<std::string> createDestroyableStringForInput(const std::string &str);
    void clearDestroyableStringsForInput();

    std::shared_ptr<std::string> createDestroyableStringForResults(const std::string &str);
    void clearDestroyableStringsForResults();

    // Query:
    bool m_bindInputVars = false;
    bool m_bindResultVars = false;
    std::map<std::string, std::shared_ptr<Mantids30::Core::Memory::Abstract::Var>> m_inputVars;
    std::string m_query;

    // Internals:
    void *m_pSQLConnector = nullptr;

    // Errors:
    std::string m_lastSQLError;
    int m_lastSQLErrno = 0;
    int m_lastSQLReturnValue = 0;

    // Results:
    std::vector<bool> m_fieldIsNull;
    std::vector<Mantids30::Core::Memory::Abstract::Var *> m_resultVars;
    unsigned long long m_lastInsertRowID = 0;
    uint64_t m_numRecords = 0;
    uint64_t m_affectedRecords = 0;
    uint64_t m_totalRecordsCount = std::numeric_limits<uint64_t>::max();
    uint64_t m_filteredRecordsCount = std::numeric_limits<uint64_t>::max();
    std::timed_mutex *m_databaseLockMutex = nullptr;

    /**
     * @brief m_fetchLastInsertRowID if true, the query will retrieve/update the last inserted RowID. (modify before the query)
     */
    bool m_fetchLastInsertRowID = true;
    bool m_throwCPPErrorOnQueryFailure = false;
    bool m_throwCPPErrorOnUniqueFailure = false;

private:
    // Memory cleaning:
    std::list<std::shared_ptr<std::string>> m_destroyableStringsForInput, m_destroyableStringsForResults;
    Result error = Query::Result::UNINITIALIZED;

    friend class SQLConnector;
};

} // namespace Mantids30::DB::Common
