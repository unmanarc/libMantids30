#include "sqlconnector_pgsql.h"
#include <Mantids30/Core/Memory/a_string.h>
#include <cstring>
#include <string>
#include <unistd.h>
using namespace Mantids30::DB::Common;
using namespace Mantids30::DB::PostgreSQL;

SQLConnector_PostgreSQL::SQLConnector_PostgreSQL()
{
    m_port = 5432;
}

SQLConnector_PostgreSQL::~SQLConnector_PostgreSQL()
{
    finalizeQueries();
    if (m_databaseConnectionHandler)
    {
        PQfinish(m_databaseConnectionHandler);
    }
}

bool SQLConnector_PostgreSQL::isOpen()
{
    if (!m_databaseConnectionHandler)
    {
        return false;
    }
    std::shared_ptr<Mantids30::DB::Common::Query> i = qSelect("SELECT 1;", {}, {});
    if (i && i->isSuccessful())
    {
        return i->step();
    }
    return false;
}

void SQLConnector_PostgreSQL::getDatabaseConnector(Query_PostgreSQL *query)
{
    query->psqlSetDatabaseConnector(m_databaseConnectionHandler);
}

bool SQLConnector_PostgreSQL::dbTableExist(const std::string &table)
{
    std::string realTableName;

    if (memchr(table.c_str(), '.', table.size()))
    {
        realTableName = table;
    }
    else
    {
        realTableName = "public." + table;
    }

    // Select Query:
    std::shared_ptr<Mantids30::DB::Common::Query> i = qSelect("SELECT to_regclass(:table);", {{":table", std::make_shared<Mantids30::Core::Memory::Abstract::STRING>(realTableName)}}, {});

    if (i && i->isSuccessful())
    {
        if (i->step())
        {
            return !i->isNull(0);
        }
    }
    return false;
}

std::string SQLConnector_PostgreSQL::getEscaped(const std::string &v)
{
    if (!m_databaseConnectionHandler)
    {
        return "";
    }
    std::vector<char> buffer((2 * v.size()) + 1);
    const size_t length = PQescapeStringConn(m_databaseConnectionHandler, buffer.data(), v.c_str(), v.size(), &m_psqlEscapeError);
    return {buffer.data(), length};
}

bool SQLConnector_PostgreSQL::connect0()
{
    if (m_databaseConnectionHandler)
    {
        PQfinish(m_databaseConnectionHandler);
        m_databaseConnectionHandler = nullptr;
    }

    fillConnectionArray();

    char **ccKeys = getConnectionKeys();
    char **ccValues = getConnectionValues();

    m_databaseConnectionHandler = PQconnectdbParams(ccKeys, ccValues, 0);

    destroyArray(ccKeys);
    destroyArray(ccValues);

    if (!m_databaseConnectionHandler)
    {
        return false;
    }

    if (m_databaseConnectionHandler)
    {
        if (PQstatus(m_databaseConnectionHandler) == CONNECTION_OK)
        {
            return true;
        }
        else
        {
            m_lastSQLError = PQerrorMessage(m_databaseConnectionHandler);
            PQfinish(m_databaseConnectionHandler);
            m_databaseConnectionHandler = nullptr;
        }
    }

    return false;
}

void SQLConnector_PostgreSQL::fillConnectionArray()
{
    m_connectionValues.clear();

    if (!m_dbName.empty())
    {
        m_connectionValues["dbname"] = m_dbName;
    }
    if (!m_host.empty())
    {
        m_connectionValues["host"] = m_host;
    }

    if (m_port != 5432)
    {
        m_connectionValues["port"] = std::to_string(m_port);
    }

    if (!m_credentials.userName.empty())
    {
        m_connectionValues["user"] = m_credentials.userName;
        m_connectionValues["password"] = m_credentials.userPassword;
    }

    m_connectionValues["connect_timeout"] = std::to_string(m_connectionTimeout);

    if (!m_connectionOptions.empty())
    {
        m_connectionValues["options"] = m_connectionOptions;
    }
    if (!m_connectionSSLMode.empty())
    {
        m_connectionValues["sslmode"] = m_connectionSSLMode;
    }
}

char **SQLConnector_PostgreSQL::getConnectionKeys()
{
    char **values = static_cast<char **>(malloc((m_connectionValues.size() + 1) * sizeof(char *)));

    size_t pos = 0;
    for (const auto &i : m_connectionValues)
    {
        values[pos++] = strdup(i.first.c_str());
    }
    values[pos] = nullptr;

    return values;
}

char **SQLConnector_PostgreSQL::getConnectionValues()
{
    char **values = static_cast<char **>(malloc((m_connectionValues.size() + 1) * sizeof(char *)));

    size_t pos = 0;
    for (const auto &i : m_connectionValues)
    {
        values[pos++] = strdup(i.second.c_str());
    }
    values[pos] = nullptr;

    return values;
}

void SQLConnector_PostgreSQL::destroyArray(char **values)
{
    for (size_t pos = 0; values[pos] != nullptr; pos++)
    {
        free(values[pos]);
    }
    free(values);
}

int SQLConnector_PostgreSQL::getPsqlEscapeError() const
{
    return m_psqlEscapeError;
}

void SQLConnector_PostgreSQL::psqlSetConnectionTimeout(const uint32_t &value)
{
    m_connectionTimeout = value;
}

void SQLConnector_PostgreSQL::psqlSetConnectionOptions(const std::string &value)
{
    m_connectionOptions = value;
}

void SQLConnector_PostgreSQL::psqlSetConnectionSSLMode(const std::string &value)
{
    m_connectionSSLMode = value;
}
