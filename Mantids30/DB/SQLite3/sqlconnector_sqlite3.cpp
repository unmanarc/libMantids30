#include "sqlconnector_sqlite3.h"
#include <Mantids30/DB/Common/sqlconnector.h>
#include <Mantids30/Core/Memory/a_string.h>
#include <unistd.h>

using namespace Mantids30::DB::Common;
using namespace Mantids30::DB::SQLite3;

SQLConnector_SQLite3::~SQLConnector_SQLite3()
{
    finalizeQueries();
    if (m_ppDb)
    {
        sqlite3_close(m_ppDb);
    }
}

bool SQLConnector_SQLite3::connectInMemory()
{
    return connect(":memory:");
}

bool SQLConnector_SQLite3::isOpen()
{
    return m_ppDb != nullptr && !m_rc;
}

bool SQLConnector_SQLite3::dbTableExist(const std::string &table)
{
    // Select Query:
    std::shared_ptr<Mantids30::DB::Common::Query> i = qSelect("select sql from sqlite_master where tbl_name=:tbl;", {{":tbl", std::make_shared<Mantids30::Core::Memory::Abstract::STRING>(table)}}, {});

    if (i && i->isSuccessful())
    {
        return i->step();
    }
    else
    {
        return false;
    }
}

void SQLConnector_SQLite3::putDatabaseConnectorIntoQuery(Query_SQLite3 *query)
{
    query->setDatabaseConnectionHandler(m_ppDb);
}

bool SQLConnector_SQLite3::setPragmaForeignKeys(bool on)
{
    if (on)
    {
        return qExecuteEx("PRAGMA foreign_keys = ON;");
    }
    else
    {
        return qExecuteEx("PRAGMA foreign_keys = OFF;");
    }
}

bool SQLConnector_SQLite3::setPragmaJournalMode(const PragmaJournalMode &mode)
{
    switch (mode)
    {
    case PragmaJournalMode::OFF:
        return qExecuteEx("PRAGMA journal_mode = OFF;");
    case PragmaJournalMode::WAL:
        return qExecuteEx("PRAGMA journal_mode = WAL;");
    case PragmaJournalMode::MEMORY:
        return qExecuteEx("PRAGMA journal_mode = MEMORY;");
    case PragmaJournalMode::PERSIST:
        return qExecuteEx("PRAGMA journal_mode = PERSIST;");
    case PragmaJournalMode::TRUNCATE:
        return qExecuteEx("PRAGMA journal_mode = TRUNCATE;");
    case PragmaJournalMode::DELETE_MODE:
        return qExecuteEx("PRAGMA journal_mode = DELETE;");
    }
    return false;
}

bool SQLConnector_SQLite3::setPragmaSynchronous(const PragmaSyncMode &mode)
{
    switch (mode)
    {
    case PragmaSyncMode::OFF:
        return qExecuteEx("PRAGMA synchronous = OFF;");
    case PragmaSyncMode::NORMAL:
        return qExecuteEx("PRAGMA synchronous = NORMAL;");
    case PragmaSyncMode::FULL:
        return qExecuteEx("PRAGMA synchronous = FULL;");
    case PragmaSyncMode::EXTRA:
        return qExecuteEx("PRAGMA synchronous = EXTRA;");
    }
    return false;
}

std::string SQLConnector_SQLite3::getEscaped(const std::string &v)
{
    char *cEscaped = sqlite3_mprintf("%Q", v.c_str());
    std::string sEscaped = cEscaped;
    sqlite3_free(cEscaped);
    return sEscaped;
}

bool SQLConnector_SQLite3::beginTransaction()
{
    return qExecuteEx("BEGIN TRANSACTION;");
}

bool SQLConnector_SQLite3::rollbackTransaction()
{
    return qExecuteEx("ROLLBACK;");
}

bool SQLConnector_SQLite3::commitTransaction()
{
    return qExecuteEx("COMMIT TRANSACTION");
}

bool SQLConnector_SQLite3::connect0()
{
    if (m_ppDb)
    {
        sqlite3_close(m_ppDb);
        m_ppDb = nullptr;
    }

    m_rc = sqlite3_open(m_dbFilePath.c_str(), &m_ppDb);
    if (m_rc)
    {
        m_lastSQLError = "Error openning the database file";
        return false;
    }
    setPragmaForeignKeys();
    return true;
}

bool SQLConnector_SQLite3::attach0(const std::string &dbFilePath, const std::string &schemeName)
{
    // SQLite accepts parameters for both the file name and the attached schema.
    return qExecuteEx("ATTACH DATABASE :path AS :schema;",
                      {{":path", std::make_shared<Mantids30::Core::Memory::Abstract::STRING>(dbFilePath)},
                       {":schema", std::make_shared<Mantids30::Core::Memory::Abstract::STRING>(schemeName)}});
}

bool SQLConnector_SQLite3::detach0(const std::string &schemeName)
{
    return qExecuteEx("DETACH DATABASE :schema;", {{":schema", std::make_shared<Mantids30::Core::Memory::Abstract::STRING>(schemeName)}});
}
