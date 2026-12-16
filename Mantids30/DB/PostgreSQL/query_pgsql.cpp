#include "query_pgsql.h"
#include "sqlconnector_pgsql.h"
#include <Mantids30/Core/Memory/a_allvars.h>
#include <cstring>
#include <memory>
#include <stdexcept>


using namespace Mantids30::DB::Common;
using namespace Mantids30::DB::PostgreSQL;

Query_PostgreSQL::Query_PostgreSQL()
{
    m_results = nullptr;
    m_paramCount = 0;
    m_currentRow = 0;
    m_execStatus = PGRES_EMPTY_QUERY;

    m_paramValues = nullptr;
    m_paramLengths = nullptr;
    m_paramFormats = nullptr;

    m_databaseConnectionHandler = nullptr;
    m_results = nullptr;
}

Query_PostgreSQL::~Query_PostgreSQL()
{
    if (m_results)
    {
        PQclear(m_results);
    }
    m_results = nullptr;

    free(m_paramValues);
    free(m_paramLengths);
    free(m_paramFormats);
}

bool Query_PostgreSQL::exec(const ExecType &execType)
{
    return Query::exec(execType);
}

bool Query_PostgreSQL::step0()
{
    //  :)
    if (!m_results)
    {
        return false;
    }
    if (m_execStatus != PGRES_TUPLES_OK)
    {
        return false;
    }

    int i = m_currentRow;

    if (m_currentRow >= PQntuples(m_results))
    {
        return false;
    }

    // Null information is available even when callers do not bind output variables.
    for (int column = 0; column < PQnfields(m_results); column++)
    {
        m_fieldIsNull.push_back(PQgetisnull(m_results, i, column));
    }

    int columnpos = 0;
    for (Mantids30::Core::Memory::Abstract::Var *outputVar : m_resultVars)
    {
        bool isNull = PQgetisnull(m_results, i, columnpos);

        if (isNull)
        {
            outputVar->setIsNull(true);
        }
        else
        {
            switch (outputVar->getVarType())
            {
            case Mantids30::Core::Memory::Abstract::Var::Type::BOOL:
                ABSTRACT_PTR_AS(BOOL, outputVar)->fromString(PQgetvalue(m_results, i, columnpos));
                break;
            case Mantids30::Core::Memory::Abstract::Var::Type::INT8:
                ABSTRACT_PTR_AS(INT8, outputVar)->fromString(PQgetvalue(m_results, i, columnpos));
                break;
            case Mantids30::Core::Memory::Abstract::Var::Type::INT16:
                ABSTRACT_PTR_AS(INT16, outputVar)->fromString(PQgetvalue(m_results, i, columnpos));
                break;
            case Mantids30::Core::Memory::Abstract::Var::Type::INT32:
                ABSTRACT_PTR_AS(INT32, outputVar)->fromString(PQgetvalue(m_results, i, columnpos));
                break;
            case Mantids30::Core::Memory::Abstract::Var::Type::INT64:
                ABSTRACT_PTR_AS(INT64, outputVar)->fromString(PQgetvalue(m_results, i, columnpos));
                break;
            case Mantids30::Core::Memory::Abstract::Var::Type::UINT8:
                ABSTRACT_PTR_AS(UINT8, outputVar)->fromString(PQgetvalue(m_results, i, columnpos));
                break;
            case Mantids30::Core::Memory::Abstract::Var::Type::UINT16:
                ABSTRACT_PTR_AS(UINT16, outputVar)->fromString(PQgetvalue(m_results, i, columnpos));
                break;
            case Mantids30::Core::Memory::Abstract::Var::Type::UINT32:
                ABSTRACT_PTR_AS(UINT32, outputVar)->fromString(PQgetvalue(m_results, i, columnpos));
                break;
            case Mantids30::Core::Memory::Abstract::Var::Type::UINT64:
                ABSTRACT_PTR_AS(UINT64, outputVar)->fromString(PQgetvalue(m_results, i, columnpos));
                break;
            case Mantids30::Core::Memory::Abstract::Var::Type::DOUBLE:
                ABSTRACT_PTR_AS(DOUBLE, outputVar)->fromString(PQgetvalue(m_results, i, columnpos));
                break;
            case Mantids30::Core::Memory::Abstract::Var::Type::BIN:
            {
                // libpq returns bytea as escaped text when resultFormat is zero.
                size_t length = 0;
                unsigned char *data = PQunescapeBytea(reinterpret_cast<const unsigned char *>(PQgetvalue(m_results, i, columnpos)), &length);
                if (!data)
                {
                    m_lastSQLError = "Unable to decode binary result";
                    setError(Result::RESULTS_FAILED);
                    return false;
                }
                Mantids30::Core::Memory::Abstract::BINARY::ByteArray binContainer;
                binContainer.ptr = reinterpret_cast<char *>(data);
                binContainer.dataSize = length;
                ABSTRACT_PTR_AS(BINARY, outputVar)->setValue(&binContainer);
                binContainer.ptr = nullptr;
                PQfreemem(data);
            }
            break;
            case Mantids30::Core::Memory::Abstract::Var::Type::VARCHAR:
            {
                // This will copy the memory.
                ABSTRACT_PTR_AS(VARCHAR, outputVar)->setValue(PQgetvalue(m_results, i, columnpos));
            }
            break;
            case Mantids30::Core::Memory::Abstract::Var::Type::STRING:
            {
                ABSTRACT_PTR_AS(STRING, outputVar)->setValue(PQgetvalue(m_results, i, columnpos));
            }
            break;
            case Mantids30::Core::Memory::Abstract::Var::Type::STRINGLIST:
            {
                if (!setStringListResult(outputVar, std::string_view(PQgetvalue(m_results, i, columnpos), PQgetlength(m_results, i, columnpos)), columnpos))
                {
                    return false;
                }
            }
            break;
            case Mantids30::Core::Memory::Abstract::Var::Type::DATETIME:
            {
                ABSTRACT_PTR_AS(DATETIME, outputVar)->fromString(PQgetvalue(m_results, i, columnpos));
            }
            break;
            case Mantids30::Core::Memory::Abstract::Var::Type::IPV4:
            {
                ABSTRACT_PTR_AS(IPV4, outputVar)->fromString(PQgetvalue(m_results, i, columnpos));
            }
            break;
            case Mantids30::Core::Memory::Abstract::Var::Type::MACADDR:
            {
                ABSTRACT_PTR_AS(MACADDR, outputVar)->fromString(PQgetvalue(m_results, i, columnpos));
            }
            break;
            case Mantids30::Core::Memory::Abstract::Var::Type::IPV6:
            {
                ABSTRACT_PTR_AS(IPV6, outputVar)->fromString(PQgetvalue(m_results, i, columnpos));
            }
            break;
            case Mantids30::Core::Memory::Abstract::Var::Type::PTR:
            {
                // Retain text independently of the PGresult lifetime.
                ABSTRACT_PTR_AS(PTR, outputVar)->setOwnedValue(std::string_view(PQgetvalue(m_results, i, columnpos), PQgetlength(m_results, i, columnpos)));
            }
            break;
            case Mantids30::Core::Memory::Abstract::Var::Type::VOID_VALUE:
                // Don't copy the value (not needed).
                outputVar->setIsNull(true);
                break;
            }
        }

        columnpos++;
    }

    m_currentRow++;

    return true;
}

void Query_PostgreSQL::psqlSetDatabaseConnector(PGconn *conn)
{
    this->m_databaseConnectionHandler = conn;
}

ExecStatusType Query_PostgreSQL::psqlGetExecStatus() const
{
    return m_execStatus;
}

bool Query_PostgreSQL::postBindInputVars()
{
    m_paramCount = 0;

    std::list<std::string> keysIn;
    for (const auto &i : m_inputVars)
    {
        keysIn.push_back(i.first);
    }

    // PostgreSQL parameter positions start at one.
    while (replaceFirstKey(m_query, keysIn, m_keysByPos, std::string("$") + std::to_string(m_paramCount + 1)))
    {
        m_paramCount++;
    }

    if (m_paramCount != m_keysByPos.size())
    {
        throw std::runtime_error("Param count is not the same size of keys by pos (please report).");
    }

    if (m_paramValues)
    {
        throw std::runtime_error("Can't bind input variables twice (please report).");
    }

    m_paramValues = static_cast<char **>(malloc(m_paramCount * sizeof(char *)));
    m_paramLengths = static_cast<int *>(malloc(m_paramCount * sizeof(int)));
    m_paramFormats = static_cast<int *>(malloc(m_paramCount * sizeof(int)));

    for (size_t pos = 0; pos < m_keysByPos.size(); pos++)
    {
        std::shared_ptr<std::string> str = nullptr;
        m_paramFormats[pos] = 0;
        std::string key = m_keysByPos[pos];
        // libpq represents SQL NULL with a null parameter pointer.
        if (m_inputVars[key]->isNull())
        {
            m_paramValues[pos] = nullptr;
            m_paramLengths[pos] = 0;
            continue;
        }

        /*
        Bind params here.
        */
        switch (m_inputVars[key]->getVarType())
        {
        case Mantids30::Core::Memory::Abstract::Var::Type::BOOL:
        {
            str = createDestroyableStringForInput(ABSTRACT_SPTR_AS(BOOL, m_inputVars[key])->toString());
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::INT8:
        {
            str = createDestroyableStringForInput(ABSTRACT_SPTR_AS(INT8, m_inputVars[key])->toString());
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::INT16:
        {
            str = createDestroyableStringForInput(ABSTRACT_SPTR_AS(INT16, m_inputVars[key])->toString());
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::INT32:
        {
            str = createDestroyableStringForInput(ABSTRACT_SPTR_AS(INT32, m_inputVars[key])->toString());
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::INT64:
        {
            str = createDestroyableStringForInput(ABSTRACT_SPTR_AS(INT64, m_inputVars[key])->toString());
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::UINT8:
        {
            str = createDestroyableStringForInput(ABSTRACT_SPTR_AS(UINT8, m_inputVars[key])->toString());
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::UINT16:
        {
            str = createDestroyableStringForInput(ABSTRACT_SPTR_AS(UINT16, m_inputVars[key])->toString());
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::UINT32:
        {
            str = createDestroyableStringForInput(ABSTRACT_SPTR_AS(UINT32, m_inputVars[key])->toString());
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::UINT64:
        {
            str = createDestroyableStringForInput(ABSTRACT_SPTR_AS(UINT64, m_inputVars[key])->toString());
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::DATETIME:
        {
            str = createDestroyableStringForInput(ABSTRACT_SPTR_AS(DATETIME, m_inputVars[key])->toString());
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::DOUBLE:
        {
            str = createDestroyableStringForInput(ABSTRACT_SPTR_AS(DOUBLE, m_inputVars[key])->toString());
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::BIN:
        {
            Mantids30::Core::Memory::Abstract::BINARY::ByteArray *i = ABSTRACT_SPTR_AS(BINARY, m_inputVars[key])->getValue();
            std::unique_lock<std::shared_mutex> lock(i->mutex, std::adopt_lock);
            // Retain a snapshot and release the binary value's lock after binding.
            str = createDestroyableStringForInput(i->dataSize ? std::string(i->ptr, i->dataSize) : std::string());
            m_paramFormats[pos] = 1;
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::VARCHAR:
        {
            m_paramValues[pos] = ABSTRACT_SPTR_AS(VARCHAR, m_inputVars[key])->getValue();
            m_paramLengths[pos] = strnlen(ABSTRACT_SPTR_AS(VARCHAR, m_inputVars[key])->getValue(), ABSTRACT_SPTR_AS(VARCHAR, m_inputVars[key])->getVarSize());
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::PTR:
        {
            void *ptr = ABSTRACT_SPTR_AS(PTR, m_inputVars[key])->getValue();
            // Threat PTR as char * (be careful, we should receive strlen compatible string, without null termination will result in an undefined behaviour)
            m_paramLengths[pos] = ptr ? strnlen(static_cast<char *>(ptr), (0xFFFFFFFF / 2) - 1) : 0;
            m_paramValues[pos] = static_cast<char *>(ptr);
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::STRING:
        {
            str = createDestroyableStringForInput(ABSTRACT_SPTR_AS(STRING, m_inputVars[key])->toString());
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::STRINGLIST:
            str = createDestroyableStringForInput(ABSTRACT_SPTR_AS(STRINGLIST, m_inputVars[key])->toString());
            break;
        case Mantids30::Core::Memory::Abstract::Var::Type::IPV4:
            str = createDestroyableStringForInput(ABSTRACT_SPTR_AS(IPV4, m_inputVars[key])->toString());
            break;
        case Mantids30::Core::Memory::Abstract::Var::Type::MACADDR:
            str = createDestroyableStringForInput(ABSTRACT_SPTR_AS(MACADDR, m_inputVars[key])->toString());
            break;
        case Mantids30::Core::Memory::Abstract::Var::Type::IPV6:
            str = createDestroyableStringForInput(ABSTRACT_SPTR_AS(IPV6, m_inputVars[key])->toString());
            break;
        case Mantids30::Core::Memory::Abstract::Var::Type::VOID_VALUE:
            m_paramValues[pos] = nullptr;
            m_paramLengths[pos] = 0;
            break;
        }

        if (str)
        {
            m_paramValues[pos] = const_cast<char *>(str->c_str());
            m_paramLengths[pos] = str->size();
        }
    }
    return true;
}

bool Query_PostgreSQL::exec0(const ExecType &execType, bool recursion)
{
    if (m_results)
    {
        throw std::runtime_error("Re-using queries is not supported.");
        return false;
    }

    // Prepare the query (will lock the db while using ppDb):
    static_cast<SQLConnector_PostgreSQL *>(m_pSQLConnector)->getDatabaseConnector(this);

    if (!m_databaseConnectionHandler)
    {
        return false;
    }

    // Execute SQL with parameters; PQexecPrepared expects the name of an existing statement.
    m_results = PQexecParams(m_databaseConnectionHandler, m_query.c_str(), m_paramCount, nullptr, m_paramValues, m_paramLengths, m_paramFormats, 0);

    // Maybe is not connected or something failed very hard here.
    if (PQstatus(m_databaseConnectionHandler) != CONNECTION_OK && !recursion)
    {
        if (m_results)
        {
            PQclear(m_results);
            m_results = nullptr;
        }
        if ((static_cast<SQLConnector_PostgreSQL *>(m_pSQLConnector))->reconnect(0xFFFFABCD))
        {
            return exec0(execType, true);
        }
        m_lastSQLError = "reconnection failed.";
        return false;
    }
    if (!m_results)
    {
        m_lastSQLError = PQerrorMessage(m_databaseConnectionHandler);
        return false;
    }

    m_execStatus = PQresultStatus(m_results);

    m_numRecords = 0;
    m_affectedRecords = 0;

    if (m_execStatus == PGRES_BAD_RESPONSE || m_execStatus == PGRES_FATAL_ERROR)
    {
        m_lastSQLError = PQresultErrorMessage(m_results);
        PQclear(m_results);
        m_results = nullptr;
        return false;
    }

    if (execType == ExecType::SELECT)
    {
        if (m_resultVars.size() > static_cast<size_t>(PQnfields(m_results)))
        {
            m_lastSQLError = "More result variables than query columns";
            return false;
        }
        m_numRecords = PQntuples(m_results);
        return m_execStatus == PGRES_TUPLES_OK;
    }
    else
    {
        m_affectedRecords = strtoull(PQcmdTuples(m_results), nullptr, 10);
        if (m_fetchLastInsertRowID)
        {
            m_lastInsertRowID = PQoidValue(m_results);
        }
        return m_execStatus == PGRES_COMMAND_OK;
    }
}
