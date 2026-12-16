/** @file @brief Exercise the public DB API against SQLite and optional local PostgreSQL/MariaDB instances. */
#include <Mantids30/Core/Memory/a_allvars.h>
#include <Mantids30/DB/Common/transaction.h>
#if defined(DB_TEST_SQLite3)
#include <Mantids30/DB/SQLite3/sqlconnector_sqlite3.h>
#elif defined(DB_TEST_PostgreSQL)
#include <Mantids30/DB/PostgreSQL/sqlconnector_pgsql.h>
#else
#include <Mantids30/DB/MariaDB/sqlconnector_mariadb.h>
#endif

#include <chrono>
#include <cstdlib>
#include <future>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace Mantids30::DB::Common;
using namespace Mantids30::Core::Memory::Abstract;

namespace DBTests {

#if defined(DB_TEST_SQLite3)
using Connector = Mantids30::DB::SQLite3::SQLConnector_SQLite3;
#elif defined(DB_TEST_PostgreSQL)
using Connector = Mantids30::DB::PostgreSQL::SQLConnector_PostgreSQL;
#else
using Connector = Mantids30::DB::MariaDB::SQLConnector_MariaDB;
#endif

/** @brief Fail independently of NDEBUG when the public API breaks its contract. */
static void require(bool condition, const std::string &message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

/** @brief Require an executed query and preserve its driver's diagnostic on failure. */
static void requireQuery(const std::shared_ptr<Query> &query)
{
    require(query && query->isSuccessful(), query ? query->getResultString() + ": " + query->getLastSQLError() : "Query was not created");
}

/** @brief Read optional test connection settings without depending on installed database accounts. */
static std::string setting(const char *name, const char *fallback)
{
    const char *value = std::getenv(name);
    return value ? value : fallback;
}

/** @brief Open an in-memory database or an explicitly configured disposable server database. */
static bool connect(Connector &db)
{
#if defined(DB_TEST_SQLite3)
    return db.connectInMemory();
#else
#if defined(DB_TEST_PostgreSQL)
    const std::string port = setting("MANTIDS30_TEST_POSTGRESQL_PORT", "");
    DatabaseCredentials credentials{setting("MANTIDS30_TEST_POSTGRESQL_USER", "mantids_db_test"), setting("MANTIDS30_TEST_POSTGRESQL_PASSWORD", "")};
    const std::string name = setting("MANTIDS30_TEST_POSTGRESQL_DATABASE", "mantids_db_test");
    const std::string host = setting("MANTIDS30_TEST_POSTGRESQL_HOST", "127.0.0.1");
#else
    const std::string port = setting("MANTIDS30_TEST_MARIADB_PORT", "");
    DatabaseCredentials credentials{setting("MANTIDS30_TEST_MARIADB_USER", "mantids_db_test"), setting("MANTIDS30_TEST_MARIADB_PASSWORD", "")};
    const std::string name = setting("MANTIDS30_TEST_MARIADB_DATABASE", "mantids_db_test");
    const std::string host = setting("MANTIDS30_TEST_MARIADB_HOST", "127.0.0.1");
#endif
    return db.connect(host, static_cast<uint16_t>(std::stoul(port)), credentials, name);
#endif
}

/** @brief Model query allocation failure and transaction failures without a database server. */
class FailingConnector : public SQLConnector
{
public:
    bool commitResult = false;
    bool rollbackResult = true;
    int rollbacks = 0;
    /** @brief Supply the required connector interface for common-layer tests. */
    bool isOpen() override { return true; }
    /** @brief Report no tables in this stub. */
    bool dbTableExist(const std::string &) override { return false; }
    /** @brief Identify the stub. */
    std::string driverName() override { return "TEST"; }
    /** @brief Return text unchanged for tests that never execute SQL. */
    std::string getEscaped(const std::string &value) override { return value; }
    /** @brief Start the modeled transaction. */
    bool beginTransaction() override { return true; }
    /** @brief Return the configured commit result. */
    bool commitTransaction() override { return commitResult; }
    /** @brief Count rollback attempts and return the configured result. */
    bool rollbackTransaction() override { rollbacks++; return rollbackResult; }
};

/** @brief Cover null query factories and transaction cleanup after unsuccessful finalization. */
static void testCommon()
{
    FailingConnector db;
    require(!db.qSelect("SELECT 1", {}, {}), "Null query factory must propagate through qSelect");
    require(!db.qExecute("SELECT 1"), "Null query factory must propagate through qExecute");
    require(!db.qExecuteEx("SELECT 1"), "Null query factory must fail qExecuteEx");
    {
        Transaction transaction(db);
        require(!transaction.finalize(), "Failed commit must be reported");
        require(!transaction.finalize(), "Transaction cannot be finalized twice");
    }
    require(db.rollbacks == 1, "Failed commit must retain destructor rollback");
    db.commitResult = true;
    {
        Transaction transaction(db);
        require(transaction.finalize() && !transaction.isValid(), "Successful commit must deactivate transaction");
    }
    require(db.rollbacks == 1, "Successful commit must not roll back");
    db.rollbackResult = false;
    {
        Transaction transaction(db);
        require(!transaction.finalize(false), "Explicit rollback returns false");
        db.rollbackResult = true;
    }
    require(db.rollbacks == 3, "Failed rollback must be retried during destruction");
}

/** @brief Check typed input/output values, binary locks, and repeated named parameters. */
static void testValues(Connector &db)
{
    std::vector<std::shared_ptr<Var>> values{
        std::make_shared<BOOL>(true), std::make_shared<INT8>(-127), std::make_shared<INT16>(-32760),
        std::make_shared<INT32>(-2147483647), std::make_shared<INT64>(-9223372036854775807LL),
        std::make_shared<UINT8>(255), std::make_shared<UINT16>(65535), std::make_shared<UINT32>(4294967295U),
        std::make_shared<DOUBLE>(1.25), std::make_shared<STRING>("O'Brien")};
#if !defined(DB_TEST_PostgreSQL)
    values.push_back(std::make_shared<STRING>(std::string("a\0b", 3)));
#endif
#if !defined(DB_TEST_SQLite3)
    values.push_back(std::make_shared<UINT64>(std::numeric_limits<uint64_t>::max()));
#endif
    auto varchar = std::make_shared<VARCHAR>(20);
    varchar->setValue("fixed text");
    values.push_back(varchar);
    for (const auto &value : values)
    {
        auto result = value->copy();
        std::string sql = "SELECT :value";
#if defined(DB_TEST_PostgreSQL)
        // libpq defaults unconstrained parameters to text, preserving numeric extremes.
        if (value->getVarType() == Var::Type::BIN)
        {
            sql += "::bytea";
        }
#endif
        auto query = db.qSelect(sql, {{":value", value}}, {result.get()});
        requireQuery(query);
        require(query->step(), "Bound scalar must return one row");
        require(!query->isNull(0) && !result->isNull(), "Bound scalar must be non-null");
        require(result->toString() == value->toString(), "Scalar round trip mismatch");
        require(!query->step() && !query->step(), "Exhausted result must remain exhausted");
    }

    {
        STRING result;
        auto query = db.qSelect("SELECT :value", {{":value", varchar}}, {&result});
        requireQuery(query);
        require(query->step() && result.getValue() == "fixed text", "VARCHAR input must bind its content length");
    }

    auto binary = std::make_shared<BINARY>();
    BINARY binaryResult;
    for (const std::string bytes : {std::string("a\0b\xff", 4), std::string(), std::string(200, 'z')})
    {
        require(binary->fromString(bytes), "Set binary input");
        // Reusing the same BINARY in separate queries detects unreleased binding locks.
        for (int pass = 0; pass < 2; pass++)
        {
#if defined(DB_TEST_PostgreSQL)
            auto query = db.qSelect("SELECT :value::bytea", {{":value", binary}}, {&binaryResult});
#else
            auto query = db.qSelect("SELECT :value", {{":value", binary}}, {&binaryResult});
#endif
            requireQuery(query);
            require(query->step() && !query->isNull(0), "Binary result must be present and non-null");
            require(binaryResult.toString() == bytes && binary->toString() == bytes, "Binary bytes/lock round trip mismatch");
        }
    }

    STRING literal;
    INT32 first, second;
    auto query = db.qSelect("SELECT ':value', :value, :valueLong /* :value */ -- :value\n",
                           {{":value", std::make_shared<INT32>(7)}, {":valueLong", std::make_shared<INT32>(9)}}, {&literal, &first, &second});
    requireQuery(query);
    require(query->step() && literal.getValue() == ":value" && first.getValue() == 7 && second.getValue() == 9,
            "Names inside literals/comments or longer parameter names must not be replaced");
    query.reset();
    query = db.qSelect("SELECT CAST(:value AS INTEGER) + CAST(:value AS INTEGER)", {{":value", std::make_shared<INT32>(4)}}, {&first});
    requireQuery(query);
    require(query->step() && first.getValue() == 8, "Repeated parameters must preserve positional binding");
    query.reset();
    for (const auto &nullValue : std::vector<std::shared_ptr<Var>>{std::make_shared<Var>(), std::make_shared<PTR>(nullptr)})
    {
        BOOL isNull;
        query = db.qSelect("SELECT CAST(:value AS CHAR) IS NULL", {{":value", nullValue}}, {&isNull});
        requireQuery(query);
        require(query->step() && isNull.getValue(), "VOID and null PTR inputs must bind SQL NULL");
        query.reset();
    }
}

/** @brief Clear seeded and preceding-row values on first, middle, consecutive and final NULL rows. */
static void testNullResults(Connector &db)
{
    const std::vector<std::pair<Var::Type, std::string>> cases{
        {Var::Type::BOOL, "1"}, {Var::Type::INT8, "7"}, {Var::Type::INT16, "7"},
        {Var::Type::INT32, "7"}, {Var::Type::INT64, "7"}, {Var::Type::UINT8, "7"},
        {Var::Type::UINT16, "7"}, {Var::Type::UINT32, "7"},
#if !defined(DB_TEST_SQLite3)
        {Var::Type::UINT64, "7"},
#endif
        {Var::Type::DOUBLE, "1.25"}, {Var::Type::STRING, "2026-12-16"},
        {Var::Type::VARCHAR, "2026-12-16"}, {Var::Type::DATETIME, "2026-12-16T12:00:00Z"},
        {Var::Type::BIN, "seed"}, {Var::Type::STRINGLIST, "first,second"},
        {Var::Type::IPV4, "192.0.2.1/24"}, {Var::Type::IPV6, "2001:db8::1"},
        {Var::Type::MACADDR, "01:02:03:04:05:06"}, {Var::Type::PTR, "seed"}};
    for (const auto &testCase : cases)
    {
        const auto type = testCase.first;
        const auto &seed = testCase.second;
        auto value = Var::makeAbstract(type);
        auto empty = Var::makeAbstract(type);
        if (type == Var::Type::PTR)
        {
            ABSTRACT_PTR_AS(PTR, value.get())->setValue(const_cast<char *>(seed.c_str()));
        }
        else
        {
            require(value->fromString(seed), "Seed output before first NULL row");
        }
        const std::string populated = value->toString();
        const std::string diagnostic = " for type " + std::to_string(static_cast<int>(type));
        // Explicit ordering makes the first and middle NULL transitions deterministic on every backend.
        const std::string sql = "SELECT value FROM (SELECT 0 AS id, NULL AS value UNION ALL SELECT 1, '" + seed
                                + "' UNION ALL SELECT 2, NULL UNION ALL SELECT 3, NULL UNION ALL SELECT 4, '" + seed
                                + "' UNION ALL SELECT 5, NULL) AS null_rows ORDER BY id";
        auto query = db.qSelect(sql, {}, {value.get()});
        requireQuery(query);
        for (int row = 0; row < 6; ++row)
        {
            require(query->step(), "Expected NULL regression row" + diagnostic);
            const bool isNull = row != 1 && row != 4;
            require(value->isNull() == isNull && query->isNull(0) == isNull, "Preserve both NULL flags" + diagnostic);
            if (type == Var::Type::PTR)
            {
                const auto ptr = ABSTRACT_PTR_AS(PTR, value.get())->getValue();
                require(isNull ? ptr == nullptr : ptr && std::string(static_cast<char *>(ptr)) == seed,
                        "PTR must clear stale row storage" + diagnostic);
            }
            else
            {
                require(value->toString() == (isNull ? empty->toString() : populated), "Clear stale output content" + diagnostic);
            }
            if (isNull)
            {
                // Exercise getValue() directly for the reported date-string bug and typed storage.
                if (type == Var::Type::STRING)
                {
                    require(ABSTRACT_PTR_AS(STRING, value.get())->getValue().empty(), "NULL STRING getValue must be empty");
                }
                else if (type == Var::Type::DATETIME)
                {
                    require(ABSTRACT_PTR_AS(DATETIME, value.get())->getValue() == 0, "NULL DATETIME timestamp must be zero");
                }
                else if (type == Var::Type::BIN)
                {
                    auto *bytes = ABSTRACT_PTR_AS(BINARY, value.get())->getValue();
                    std::unique_lock<std::shared_mutex> lock(bytes->mutex, std::adopt_lock);
                    require(bytes->dataSize == 0, "NULL binary length must be zero");
                }
                else if (type == Var::Type::VARCHAR)
                {
                    require(ABSTRACT_PTR_AS(VARCHAR, value.get())->getFillSize() == 0, "NULL VARCHAR length must be zero");
                }
            }
        }
        require(!query->step(), "NULL regression query must finish");
    }
}

/** @brief Honor typed NULL input flags, including repeated parameters and outputs reused as inputs. */
static void testNullableInputs(Connector &db)
{
    std::vector<std::shared_ptr<Var>> inputs{
        std::make_shared<BOOL>(true), std::make_shared<INT8>(7), std::make_shared<INT16>(7),
        std::make_shared<INT32>(7), std::make_shared<INT64>(7), std::make_shared<UINT8>(7),
        std::make_shared<UINT16>(7), std::make_shared<UINT32>(7), std::make_shared<DOUBLE>(1.25),
        Var::makeAbstract(Var::Type::STRING, "old value"), Var::makeAbstract(Var::Type::VARCHAR, "old value"),
        Var::makeAbstract(Var::Type::DATETIME, "2026-12-16T12:00:00Z"),
        Var::makeAbstract(Var::Type::BIN, "bytes"), Var::makeAbstract(Var::Type::STRINGLIST, "first,second"),
        Var::makeAbstract(Var::Type::IPV4, "192.0.2.1"), Var::makeAbstract(Var::Type::IPV6, "2001:db8::1"),
        Var::makeAbstract(Var::Type::MACADDR, "01:02:03:04:05:06")};
    auto pointer = std::make_shared<PTR>();
    pointer->setOwnedValue("pointer text");
    inputs.push_back(pointer);
#if !defined(DB_TEST_SQLite3)
    inputs.push_back(std::make_shared<UINT64>(7));
#endif
    for (const auto &input : inputs)
    {
        const std::string stored = input->toString();
        std::string expression = "CAST(:value AS CHAR) IS NULL";
#if defined(DB_TEST_PostgreSQL)
        if (input->getVarType() == Var::Type::BIN)
        {
            expression = "CAST(:value AS BYTEA) IS NULL";
        }
#endif
        const std::string sql = "SELECT " + expression + ", " + expression;
        for (const bool nullFlag : {true, false})
        {
            input->setIsNull(nullFlag);
            BOOL first, second;
            require(db.qSelectSingleRow(sql, {{":value", input}}, {&first, &second}), "Fetch repeated nullable input");
            require(first.getValue() == nullFlag && second.getValue() == nullFlag, "SQL NULL must follow the typed input flag");
            require(input->isNull() == nullFlag && input->toString() == stored, "Binding must preserve input storage and null state");
        }
    }
    // A nullable result can be sent directly back to the database without changing SQL NULL to empty text.
    auto nullable = std::make_shared<STRING>("old date");
    require(db.qSelectSingleRow("SELECT NULL", {}, {nullable.get()}) && nullable->isNull(), "Fetch nullable string for reuse");
    BOOL isNull;
    require(db.qSelectSingleRow("SELECT CAST(:value AS CHAR) IS NULL", {{":value", nullable}}, {&isNull}) && isNull.getValue(),
            "Rebinding a NULL output must preserve SQL NULL");
}

/** @brief PTR results and their copies own text after query and connection destruction. */
static void testPointerResults(Connector &db)
{
    PTR result;
    const std::string expected(300, 'p');
    {
        Connector temporary;
        require(connect(temporary), temporary.getLastSQLError());
        require(temporary.qSelectSingleRow("SELECT :value", {{":value", std::make_shared<STRING>(expected)}}, {&result}),
                "Fetch pointer through single-row helper");
    }
    require(result.getValue() && std::string(static_cast<char *>(result.getValue())) == expected,
            "PTR must survive query and connection destruction");
    auto copy = std::dynamic_pointer_cast<PTR>(result.copy());
    require(db.qSelectSingleRow("SELECT 'replacement'", {}, {&result}), "Replace owned PTR result");
    require(std::string(static_cast<char *>(result.getValue())) == "replacement", "PTR replacement must expose new text");
    result.setValue(nullptr);
    require(std::string(static_cast<char *>(copy->getValue())) == expected, "PTR copies must retain ownership independently");
    require(db.qSelectSingleRow("SELECT ''", {}, {&result}), "Fetch empty PTR result");
    require(result.getValue() && *static_cast<char *>(result.getValue()) == '\0' && !result.isNull(),
            "Empty PTR text must remain distinct from SQL NULL");
    auto query = db.qSelect("SELECT 'retained'", {}, {&result});
    requireQuery(query);
    require(query->step() && !query->step(), "Exhaust pointer query");
    query.reset();
    require(std::string(static_cast<char *>(result.getValue())) == "retained", "PTR must survive result exhaustion");
}

/** @brief Malformed CSV clears the bound list and produces a terminal query error. */
static void testMalformedLists(Connector &db)
{
    for (const bool firstRowInvalid : {true, false})
    {
        STRINGLIST result({"seed"});
        const std::string sql = firstRowInvalid ? "SELECT '\"unterminated'"
            : "SELECT value FROM (SELECT 0 AS id, 'first,second' AS value UNION ALL SELECT 1, '\"unterminated' UNION ALL SELECT 2, 'after') AS list_rows ORDER BY id";
        auto query = db.qSelect(sql, {}, {&result});
        requireQuery(query);
        if (!firstRowInvalid)
        {
            require(query->step() && result.toString() == "first,second", "Read valid list before malformed row");
        }
        require(!query->step(), "Malformed list must fail the fetch");
        require(result.getValue().empty() && !result.isNull(), "Failed list conversion must clear stale content without claiming SQL NULL");
        require(query->getError() == Query::Result::RESULTS_FAILED && !query->isSuccessful(), "List parse error must set query failure");
        require(query->getLastSQLError().find("STRINGLIST") != std::string::npos
                    && query->getLastSQLError().find("column 0") != std::string::npos, "List error must identify the column and type");
        require(!query->step(), "Failed list query must not resume fetching");
    }
}

/** @brief Verify empty values replace previous values, VARCHAR truncation, and null metadata without bindings. */
static void testRows(Connector &db)
{
#if defined(DB_TEST_SQLite3)
    require(db.qExecuteEx("CREATE TABLE db_review_rows (id INTEGER, value TEXT)"), db.getLastSQLError());
#else
    require(db.qExecuteEx("CREATE TEMPORARY TABLE db_review_rows (id INTEGER, value TEXT)"), db.getLastSQLError());
#endif
    for (int id = 0; id < 4; id++)
    {
        const std::string text = id == 0 ? std::string(180, 'a') : id == 1 ? "xy" : "";
        require(db.qExecuteEx("INSERT INTO db_review_rows VALUES (:id, :value)",
                             {{":id", std::make_shared<INT32>(id)}, {":value", id == 3 ? std::make_shared<Var>() : std::make_shared<STRING>(text)}}), db.getLastSQLError());
    }
    {
        STRING value;
        auto query = db.qSelect("SELECT value FROM db_review_rows ORDER BY id", {}, {&value});
        requireQuery(query);
        require(query->step() && value.getValue() == std::string(180, 'a'), "Long string must be complete");
        require(query->step() && value.getValue() == "xy", "Short string must replace long string");
        require(query->step() && value.getValue().empty() && !value.isNull(), "Empty string must replace previous value");
        require(query->step() && value.isNull() && query->isNull(0), "NULL output must set both null flags");
        require(!query->step() && !query->step(), "Repeated end-of-results must remain false");
    }
    {
        VARCHAR value(4);
        auto query = db.qSelect("SELECT value FROM db_review_rows ORDER BY id", {}, {&value});
        requireQuery(query);
        require(query->step() && value.toString() == "aaaa" && value.getWasTruncated(), "VARCHAR must truncate without corrupting its pointer");
        require(query->step() && value.toString() == "xy" && !value.getWasTruncated() && value.getFillSize() == 2, "VARCHAR shortening must update its terminator and size");
        require(query->step() && value.toString().empty() && value.getFillSize() == 0, "Empty VARCHAR must clear its previous content");
    }
    {
        auto query = db.qSelect("SELECT NULL, 1", {}, {});
        requireQuery(query);
        require(query->step() && query->isNull(0) && !query->isNull(1), "Unbound columns must retain null metadata");
        require(query->isNull(std::numeric_limits<size_t>::max()), "Out-of-range null check must not overflow");
    }
    require(!db.dbTableExist("db_review_missing"), "Missing table must not be reported as present");
    // MariaDB information_schema excludes connection-local temporary tables.
#if defined(DB_TEST_SQLite3)
    require(db.dbTableExist("db_review_rows"), "Existing table must be reported as present");
#elif defined(DB_TEST_PostgreSQL)
    require(db.dbTableExist("pg_catalog.pg_class"), "Existing table must be reported as present");
#endif
}

/** @brief Verify row counts and filters across whitespace, nested queries, OR conditions and trailing ordering. */
static void testCounts(Connector &db)
{
    {
        auto query = db.qExecute("UPDATE db_review_rows SET value='changed' WHERE id < 2");
        requireQuery(query);
        require(query->getAffectedRecords() == 2, "UPDATE must report affected rows");
    }
    {
        auto query = db.qExecute("DELETE FROM db_review_rows WHERE id=3");
        requireQuery(query);
        require(query->getAffectedRecords() == 1, "DELETE must report affected rows");
    }
    for (const std::string sql : {
             "SELECT id FROM db_review_rows WHERE\nid=0 OR id=1",
             "SELECT id FROM (SELECT id FROM db_review_rows WHERE id < 2) AS nested",
             "SELECT id FROM db_review_rows WHERE id < 2 ORDER BY id",
             "SELECT id FROM db_review_rows WHERE id < 2 AND 'WHERE'='WHERE'"})
    {
        INT32 id;
        auto query = db.qSelectWithFilters(sql, "id=1", {}, {&id}, "", 1, 0);
        requireQuery(query);
        require(query->getTotalRecordsCount() == 2 && query->getFilteredRecordsCount() == 1, "Filtered and unfiltered counts must match predicates");
        require(query->step() && id.getValue() == 1 && !query->step(), "Filter must apply to the outer query and the entire OR expression");
    }
}

/** @brief Check invalid bindings, SQL errors, and lock timeouts without executing a query that lacks the lock. */
static void testFailures(Connector &db)
{
    {
        auto query = db.qSelect("SELECT 1", {}, {nullptr});
        require(query && query->getError() == Query::Result::ERROR_BINDING_RESULT_VARS && !query->step(), "Null output binding must fail cleanly");
    }
    for (const std::string key : {std::string(":value"), std::string()})
    {
        auto query = db.qSelect("SELECT :value", {{key, nullptr}}, {});
        require(query && query->getError() == Query::Result::ERROR_BINDING_INPUT_VARS, "Invalid input binding must fail cleanly");
    }
    {
        INT32 first, second;
        auto query = db.qSelect("SELECT 1", {}, {&first, &second});
        require(query && !query->isSuccessful() && !query->step(), "Too many result variables must fail cleanly");
    }
    {
        auto query = db.qSelect("SELECT db_review_nonexistent_column", {}, {});
        require(query && !query->isSuccessful() && !query->getLastSQLError().empty() && !query->step(), "SQL errors must carry a diagnostic");
    }
    db.setMaxQueryLockMilliseconds(20);
    auto held = db.qSelect("SELECT 1", {}, {});
    requireQuery(held);
    auto pending = std::async(std::launch::async, [&db]() { return db.qExecute("DELETE FROM db_review_rows"); });
    auto failed = pending.get();
    require(failed && failed->getError() == Query::Result::UNABLE_TO_ADQUIRE_LOCK, "Competing query must report lock timeout");
    require(!failed->exec(Query::ExecType::INSERT) && !failed->step(), "Timed-out queries cannot execute or fetch");
    held.reset();
    failed.reset();
    db.setMaxQueryLockMilliseconds(10000);
    INT32 count;
    require(db.qSelectSingleRow("SELECT COUNT(*) FROM db_review_rows", {}, {&count}) && count.getValue() == 3,
            "Failed lock acquisition must preserve data and the connection lock");
}

/** @brief Signal destructor entry before the driver's destructor waits for its active query. */
class ClosingConnector : public Connector
{
public:
    std::promise<void> closing;
    /** @brief Notify the test before the connector destructor performs driver cleanup. */
    ~ClosingConnector() override { closing.set_value(); }
};

/** @brief Keep the driver alive until query cleanup releases its database lock and detaches. */
static void testLifetime()
{
    auto *db = new ClosingConnector;
    require(connect(*db), db->getLastSQLError());
    auto query = db->qSelect("SELECT 1", {}, {});
    requireQuery(query);
    auto closing = db->closing.get_future();
    auto destroyed = std::async(std::launch::async, [db]() { delete db; });
    closing.wait();
    const bool waited = destroyed.wait_for(std::chrono::milliseconds(30)) == std::future_status::timeout;
    const bool fetched = query->step();
    query.reset();
    destroyed.get();
    require(waited && fetched, "Connector must wait for active queries before closing driver resources");
}

/** @brief Cover SQLite-only pragmas, quoted attached schemas, terminal statements and failed commit cleanup. */
static void testDriver(Connector &db)
{
#if defined(DB_TEST_SQLite3)
    {
        auto query = db.qExecute("CREATE TABLE db_review_counts(id INTEGER PRIMARY KEY)");
        requireQuery(query);
        require(query->getAffectedRecords() == 0, "DDL must not inherit a previous DML affected count");
    }
    require(db.qExecuteEx("INSERT INTO db_review_counts VALUES(1)"), db.getLastSQLError());
    {
        auto query = db.qExecute("INSERT INTO db_review_counts VALUES(1)");
        require(query && !query->isSuccessful() && query->getAffectedRecords() == 0 && query->getLastInsertRowID() == 0,
                "Failed writes must not inherit previous affected rows or inserted IDs");
    }
    require(db.setPragmaJournalMode(Connector::PragmaJournalMode::MEMORY), "A pragma returning a row must succeed");
    require(db.attach(":memory:", "schema's name"), "Attached schema must accept quoted names");
    require(db.detach("schema's name"), "Detached schema must accept quoted names");
    require(!db.qExecuteEx(" -- empty statement"), "Empty SQL must fail without dereferencing a null statement");
    {
        auto query = db.qSelect("SELECT abs(-9223372036854775808)", {}, {});
        requireQuery(query);
        require(!query->step() && !query->isSuccessful() && !query->getLastSQLError().empty(), "Fetch errors must update query status and diagnostics");
    }
    require(db.qExecuteEx("CREATE TABLE db_review_parent (id INTEGER PRIMARY KEY)"), db.getLastSQLError());
    require(db.qExecuteEx("CREATE TABLE db_review_child (id INTEGER REFERENCES db_review_parent(id) DEFERRABLE INITIALLY DEFERRED)"), db.getLastSQLError());
    {
        Transaction transaction(db);
        require(transaction.isValid(), "Transaction must start");
        require(db.qExecuteEx("INSERT INTO db_review_child VALUES(1)"), db.getLastSQLError());
        require(!transaction.finalize(), "Deferred constraint must fail commit");
    }
    INT32 count;
    require(db.qSelectSingleRow("SELECT COUNT(*) FROM db_review_child", {}, {&count}) && count.getValue() == 0, "Failed commit must roll back inserted data");
#elif defined(DB_TEST_PostgreSQL)
    STRING first, second;
    INT32 value;
    auto query = db.qSelect("SELECT $$:value$$, $tag$:value$tag$, :value::integer", {{":value", std::make_shared<INT32>(6)}}, {&first, &second, &value});
    requireQuery(query);
    require(query->step() && first.toString() == ":value" && second.toString() == ":value" && value.getValue() == 6,
            "Dollar-quoted strings and PostgreSQL casts must preserve parameter boundaries");
    query.reset();
    require(db.getEscaped("O'Brien") == "O''Brien" && db.getPsqlEscapeError() == 0, "PostgreSQL string escaping must use the actual escaped size");
#else
    require(db.qExecuteEx("CREATE TEMPORARY TABLE db_review_ids (id INTEGER PRIMARY KEY AUTO_INCREMENT, value INTEGER)"), db.getLastSQLError());
    auto query = db.createQuery();
    query->setFetchLastInsertRowID(false);
    require(query->setPreparedSQLQuery("INSERT INTO db_review_ids(value) VALUES(1)"), "Prepare insert");
    auto typed = std::dynamic_pointer_cast<Mantids30::DB::MariaDB::Query_MariaDB>(query);
    require(typed->exec(Query::ExecType::INSERT) && typed->getLastInsertRowID() == 0, "Derived entry points must link and honor disabled ID fetching");
    query.reset();
    typed.reset();
    query = db.qExecute("INSERT INTO db_review_ids(value) VALUES(2)");
    requireQuery(query);
    require(query->getLastInsertRowID() == 2 && query->getAffectedRecords() == 1, "INSERT must report its ID and affected count");
#endif
}

/** @brief Drop a server session from a second connection and verify query reconnection preserves its bindings. */
static void testReconnect(Connector &db)
{
#if !defined(DB_TEST_SQLite3)
    Connector killer;
    require(connect(killer), killer.getLastSQLError());
    db.setMaxReconnectionAttempts(1);
    db.setReconnectIntervalSeconds(0);
    INT64 id;
#if defined(DB_TEST_PostgreSQL)
    require(db.qSelectSingleRow("SELECT pg_backend_pid()", {}, {&id}), "Get PostgreSQL session ID");
    BOOL terminated;
    require(killer.qSelectSingleRow("SELECT pg_terminate_backend(CAST(:pid AS INTEGER))", {{":pid", std::make_shared<INT64>(id.getValue())}}, {&terminated}) && terminated.getValue(), "Terminate isolated PostgreSQL test session");
#else
    require(db.qSelectSingleRow("SELECT CONNECTION_ID()", {}, {&id}), "Get MariaDB session ID");
    require(killer.qExecuteEx("KILL CONNECTION " + std::to_string(id.getValue())), killer.getLastSQLError());
#endif
    INT32 result;
    require(db.qSelectSingleRow("SELECT CAST(:value AS INTEGER)", {{":value", std::make_shared<INT32>(17)}}, {&result}) && result.getValue() == 17,
            "Query must reconnect and preserve its input bindings after session termination");
#endif
}

} // namespace DBTests

/** @brief Run deterministic DB regressions; server tests require their MANTIDS30_TEST_*_PORT setting. */
int main()
{
    using namespace DBTests;
#if defined(DB_TEST_PostgreSQL)
    if (setting("MANTIDS30_TEST_POSTGRESQL_PORT", "").empty())
    {
        std::cout << "Set MANTIDS30_TEST_POSTGRESQL_PORT to test a disposable local database\n";
        return 77;
    }
#elif defined(DB_TEST_MariaDB)
    if (setting("MANTIDS30_TEST_MARIADB_PORT", "").empty())
    {
        std::cout << "Set MANTIDS30_TEST_MARIADB_PORT to test a disposable local database\n";
        return 77;
    }
#endif
    try
    {
        testCommon();
        Connector db;
        require(!db.isOpen(), "Unconnected connector must report closed");
        require(connect(db), db.getLastSQLError());
        require(db.isOpen(), "Connected connector must report open");
        testValues(db);
        testNullResults(db);
        testNullableInputs(db);
        testPointerResults(db);
        testMalformedLists(db);
        testRows(db);
        testCounts(db);
        testFailures(db);
        testDriver(db);
        testReconnect(db);
        testLifetime();
        std::cout << db.driverName() << " regression tests passed\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
