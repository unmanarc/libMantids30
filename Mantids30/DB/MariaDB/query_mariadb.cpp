#include "query_mariadb.h"
#include "sqlconnector_mariadb.h"
#include <Mantids30/Core/Helpers/mem.h>
#include <Mantids30/Core/Memory/a_allvars.h>
#include <algorithm>
#include <cstring>
#include <limits>
#include <memory>

#include <errmsg.h>

#include <stdexcept>

// From: https://bugs.mysql.com/?id=87337
#if !defined(MARIADB_BASE_VERSION) && !defined(MARIADB_VERSION_ID) && MYSQL_VERSION_ID >= 80001 && MYSQL_VERSION_ID != 80002
typedef bool my_bool;
#endif

using namespace Mantids30::DB::Common;
using namespace Mantids30::DB::MariaDB;

Query_MariaDB::~Query_MariaDB()
{
    // Destroy binded values.
    for (size_t pos = 0; pos < m_keysByPos.size(); pos++)
    {
        if (m_bindedInputParams[pos].buffer)
        {
            if (m_bindedInputParams[pos].buffer_type == MYSQL_TYPE_LONGLONG)
            {
                if (m_bindedInputParams[pos].is_unsigned)
                {
                    unsigned long long *buffer = static_cast<unsigned long long *>(m_bindedInputParams[pos].buffer);
                    delete buffer;
                }
                else
                {
                    long long *buffer = static_cast<long long *>(m_bindedInputParams[pos].buffer);
                    delete buffer;
                }
            }
            else if (m_bindedInputParams[pos].buffer_type == MYSQL_TYPE_DOUBLE)
            {
                double *buffer = static_cast<double *>(m_bindedInputParams[pos].buffer);
                delete buffer;
            }
            else if (m_bindedInputParams[pos].buffer_type == MYSQL_TYPE_LONG)
            {
                if (m_bindedInputParams[pos].is_unsigned)
                {
                    uint32_t *buffer = static_cast<uint32_t *>(m_bindedInputParams[pos].buffer);
                    delete buffer;
                }
                else
                {
                    int32_t *buffer = static_cast<int32_t *>(m_bindedInputParams[pos].buffer);
                    delete buffer;
                }
            }
            else if (m_bindedInputParams[pos].buffer_type == MYSQL_TYPE_TINY)
            {
                if (m_bindedInputParams[pos].is_unsigned)
                {
                    unsigned char *buffer = static_cast<unsigned char *>(m_bindedInputParams[pos].buffer);
                    delete buffer;
                }
                else
                {
                    char *buffer = static_cast<char *>(m_bindedInputParams[pos].buffer);
                    delete buffer;
                }
            }
            else if (m_bindedInputParams[pos].buffer_type == MYSQL_TYPE_SHORT)
            {
                if (m_bindedInputParams[pos].is_unsigned)
                {
                    unsigned short *buffer = static_cast<unsigned short *>(m_bindedInputParams[pos].buffer);
                    delete buffer;
                }
                else
                {
                    short *buffer = static_cast<short *>(m_bindedInputParams[pos].buffer);
                    delete buffer;
                }
            }
        }
    }

    // Destroy main items:

    delete[] m_bindedInputParams;
    delete[] m_bindedResultsParams;

    // Destroy the statement
    if (m_stmt)
    {
        mysql_stmt_free_result(m_stmt);
        mysql_stmt_close(m_stmt);
        m_stmt = nullptr;
    }
}
bool Query_MariaDB::step0()
{
    if (!m_stmt)
    {
        return false;
    }
    m_lastSQLReturnValue = mysql_stmt_fetch(m_stmt);
    if (m_lastSQLReturnValue == MYSQL_NO_DATA)
    {
        return false;
    }
    if (m_lastSQLReturnValue != 0 && m_lastSQLReturnValue != MYSQL_DATA_TRUNCATED)
    {
        m_lastSQLError = mysql_stmt_error(m_stmt);
        setError(Result::RESULTS_FAILED);
        return false;
    }

    // Now bind each variable.
    for (size_t col = 0; col < m_resultVars.size(); col++)
    {
        Mantids30::Core::Memory::Abstract::Var *outputVar = m_resultVars[col];

        std::shared_ptr<Mantids30::Core::Memory::Abstract::BINARY::ByteArray> sBin = nullptr;

        unsigned char cRetBoolean = 0;
        MYSQL_BIND result = {};
        my_bool bIsNull = 0;
        result.is_null = &bIsNull;

        switch (outputVar->getVarType())
        {
        case Mantids30::Core::Memory::Abstract::Var::Type::BOOL:
            result.buffer_type = MYSQL_TYPE_TINY;
            result.is_unsigned = 0;
            result.buffer = &(cRetBoolean);
            break;
        case Mantids30::Core::Memory::Abstract::Var::Type::INT8:
            result.buffer_type = MYSQL_TYPE_TINY;
            result.is_unsigned = 0;
            result.buffer = outputVar->getDirectMemory();
            break;
        case Mantids30::Core::Memory::Abstract::Var::Type::INT16:
            result.buffer_type = MYSQL_TYPE_SHORT;
            result.is_unsigned = 0;
            result.buffer = outputVar->getDirectMemory();
            break;
        case Mantids30::Core::Memory::Abstract::Var::Type::INT32:
            result.buffer_type = MYSQL_TYPE_LONG;
            result.buffer = outputVar->getDirectMemory();
            break;
        case Mantids30::Core::Memory::Abstract::Var::Type::INT64:
            result.buffer_type = MYSQL_TYPE_LONGLONG;
            result.buffer = outputVar->getDirectMemory();
            break;
        case Mantids30::Core::Memory::Abstract::Var::Type::UINT8:
            result.buffer_type = MYSQL_TYPE_TINY;
            result.is_unsigned = 1;
            result.buffer = outputVar->getDirectMemory();
            break;
        case Mantids30::Core::Memory::Abstract::Var::Type::UINT16:
            result.buffer_type = MYSQL_TYPE_SHORT;
            result.is_unsigned = 1;
            result.buffer = outputVar->getDirectMemory();
            break;
        case Mantids30::Core::Memory::Abstract::Var::Type::UINT32:
            result.buffer_type = MYSQL_TYPE_LONG;
            result.is_unsigned = 1;
            result.buffer = outputVar->getDirectMemory();
            break;
        case Mantids30::Core::Memory::Abstract::Var::Type::UINT64:
            result.buffer_type = MYSQL_TYPE_LONGLONG;
            result.is_unsigned = 1;
            result.buffer = outputVar->getDirectMemory();
            break;
        case Mantids30::Core::Memory::Abstract::Var::Type::DOUBLE:
            result.buffer_type = MYSQL_TYPE_DOUBLE;
            result.is_unsigned = 0;
            result.buffer = outputVar->getDirectMemory();
            break;
        case Mantids30::Core::Memory::Abstract::Var::Type::BIN:
        {
            unsigned long varSize = mariaDBfetchVarSize(col, MYSQL_TYPE_BLOB);
            // Allocate a terminator even for an empty non-null value.
            sBin = std::make_shared<Mantids30::Core::Memory::Abstract::BINARY::ByteArray>(varSize + 1);
            sBin->dataSize = varSize;
            result.buffer_type = MYSQL_TYPE_BLOB;
            result.buffer = sBin->ptr;
            result.buffer_length = sBin->dataSize;
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::VARCHAR:
        case Mantids30::Core::Memory::Abstract::Var::Type::STRING:
        case Mantids30::Core::Memory::Abstract::Var::Type::STRINGLIST:
        case Mantids30::Core::Memory::Abstract::Var::Type::DATETIME:
        case Mantids30::Core::Memory::Abstract::Var::Type::IPV4:
        case Mantids30::Core::Memory::Abstract::Var::Type::MACADDR:
        case Mantids30::Core::Memory::Abstract::Var::Type::IPV6:
        case Mantids30::Core::Memory::Abstract::Var::Type::PTR:
        {
            unsigned long varSize = mariaDBfetchVarSize(col, MYSQL_TYPE_STRING);
            // Allocate a terminator even for an empty non-null value.
            sBin = std::make_shared<Mantids30::Core::Memory::Abstract::BINARY::ByteArray>(varSize + 1);
            sBin->dataSize = varSize;
            result.buffer_type = MYSQL_TYPE_STRING;
            result.buffer = sBin->ptr;
            result.buffer_length = sBin->dataSize;
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::VOID_VALUE:
            // Don't copy the value (not needed).
            outputVar->setIsNull(true);
            break;
        }

        // fetch the column:
        if (mysql_stmt_fetch_column(m_stmt, &result, col, 0) != 0)
        {
            m_lastSQLError = mysql_stmt_error(m_stmt);
            setError(Result::RESULTS_FAILED);
            return false;
        }

        if (bIsNull)
        {
            outputVar->setIsNull(true);
        }
        else
        {
            if (outputVar->getVarType() == Mantids30::Core::Memory::Abstract::Var::Type::BOOL)
            {
                ABSTRACT_PTR_AS(BOOL, outputVar)->setValue(cRetBoolean);
            }

            if (sBin)
            {
                switch (outputVar->getVarType())
                {
                case Mantids30::Core::Memory::Abstract::Var::Type::BIN:
                {
                    ABSTRACT_PTR_AS(BINARY, outputVar)->setValue(sBin.get());
                }
                break;
                case Mantids30::Core::Memory::Abstract::Var::Type::VARCHAR:
                {
                    ABSTRACT_PTR_AS(VARCHAR, outputVar)->fromString(std::string_view(sBin->ptr, sBin->dataSize));
                }
                break;
                case Mantids30::Core::Memory::Abstract::Var::Type::STRING:
                {
                    ABSTRACT_PTR_AS(STRING, outputVar)->setValue(std::string(sBin->ptr, sBin->dataSize));
                }
                break;
                case Mantids30::Core::Memory::Abstract::Var::Type::STRINGLIST:
                {
                    if (!setStringListResult(outputVar, std::string_view(sBin->ptr, sBin->dataSize), col))
                    {
                        return false;
                    }
                }
                break;
                case Mantids30::Core::Memory::Abstract::Var::Type::DATETIME:
                {
                    ABSTRACT_PTR_AS(DATETIME, outputVar)->fromString(sBin->ptr);
                }
                break;
                case Mantids30::Core::Memory::Abstract::Var::Type::IPV4:
                {
                    ABSTRACT_PTR_AS(IPV4, outputVar)->fromString(sBin->ptr);
                }
                break;
                case Mantids30::Core::Memory::Abstract::Var::Type::MACADDR:
                {
                    ABSTRACT_PTR_AS(MACADDR, outputVar)->fromString(sBin->ptr);
                }
                break;
                case Mantids30::Core::Memory::Abstract::Var::Type::IPV6:
                {
                    ABSTRACT_PTR_AS(IPV6, outputVar)->fromString(sBin->ptr);
                }
                break;
                case Mantids30::Core::Memory::Abstract::Var::Type::PTR:
                {
                    ABSTRACT_PTR_AS(PTR, outputVar)->setOwnedValue(std::string_view(sBin->ptr, sBin->dataSize));
                }
                break;
                default:
                    break;
                }
            }
        }

        m_fieldIsNull.push_back(bIsNull);
    }

    for (size_t col = m_resultVars.size(); col < mysql_stmt_field_count(m_stmt); col++)
    {
        MYSQL_BIND result = {};
        my_bool isNull = 0;
        result.buffer_type = MYSQL_TYPE_STRING;
        result.is_null = &isNull;
        if (mysql_stmt_fetch_column(m_stmt, &result, col, 0) != 0)
        {
            m_lastSQLError = mysql_stmt_error(m_stmt);
            setError(Result::RESULTS_FAILED);
            return false;
        }
        m_fieldIsNull.push_back(isNull);
    }

    return true;
}

void Query_MariaDB::mariaDBSetDatabaseConnector(MYSQL *dbCnt)
{
    this->m_databaseConnectionHandler = dbCnt;
}

bool Query_MariaDB::postBindInputVars()
{
    // Load Keys:
    std::list<std::string> keysIn;
    for (const auto &i : m_inputVars)
    {
        keysIn.push_back(i.first);
    }

    // Replace the keys for ?:
    while (replaceFirstKey(m_query, keysIn, m_keysByPos, "?"))
    {
    }

    if (m_keysByPos.empty())
    {
        return true;
    }

    // Create the bind struct...
    m_bindedInputParams = new MYSQL_BIND[m_keysByPos.size()]{};

    for (size_t pos = 0; pos < m_keysByPos.size(); pos++)
    {
        m_bindedInputParams[pos].is_unsigned = 0;
        m_bindedInputParams[pos].length = nullptr;
        // Mark nullable typed inputs before allocating or converting their stored values.
        if (m_inputVars[m_keysByPos[pos]]->isNull())
        {
            m_bindedInputParams[pos].buffer_type = MYSQL_TYPE_NULL;
            m_bindedInputParams[pos].is_null_value = 1;
            continue;
        }

        /*
        Bind params here.
        */
        switch (m_inputVars[m_keysByPos[pos]]->getVarType())
        {
        case Mantids30::Core::Memory::Abstract::Var::Type::BOOL:
        {
            unsigned char *buffer = new unsigned char;
            buffer[0] = ABSTRACT_SPTR_AS(BOOL, m_inputVars[m_keysByPos[pos]])->getValue() ? 1 : 0;

            m_bindedInputParams[pos].buffer_type = MYSQL_TYPE_TINY;
            m_bindedInputParams[pos].buffer = buffer;
            m_bindedInputParams[pos].is_unsigned = 1;
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::INT8:
        {
            char *buffer = new char;
            (*buffer) = ABSTRACT_SPTR_AS(INT8, m_inputVars[m_keysByPos[pos]])->getValue();

            m_bindedInputParams[pos].buffer_type = MYSQL_TYPE_TINY;
            m_bindedInputParams[pos].buffer = buffer;
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::INT16:
        {
            short *buffer = new short;
            (*buffer) = ABSTRACT_SPTR_AS(INT16, m_inputVars[m_keysByPos[pos]])->getValue();

            m_bindedInputParams[pos].buffer_type = MYSQL_TYPE_SHORT;
            m_bindedInputParams[pos].buffer = buffer;
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::INT32:
        {
            int32_t *buffer = new int32_t;
            (*buffer) = ABSTRACT_SPTR_AS(INT32, m_inputVars[m_keysByPos[pos]])->getValue();

            m_bindedInputParams[pos].buffer_type = MYSQL_TYPE_LONG;
            m_bindedInputParams[pos].buffer = buffer;
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::INT64:
        {
            long long *buffer = new long long;
            (*buffer) = ABSTRACT_SPTR_AS(INT64, m_inputVars[m_keysByPos[pos]])->getValue();

            m_bindedInputParams[pos].buffer_type = MYSQL_TYPE_LONGLONG;
            m_bindedInputParams[pos].buffer = buffer;
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::UINT8:
        {
            unsigned char *buffer = new unsigned char;
            (*buffer) = ABSTRACT_SPTR_AS(UINT8, m_inputVars[m_keysByPos[pos]])->getValue();

            m_bindedInputParams[pos].buffer_type = MYSQL_TYPE_TINY;
            m_bindedInputParams[pos].buffer = buffer;
            m_bindedInputParams[pos].is_unsigned = 1;
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::UINT16:
        {
            unsigned short *buffer = new unsigned short;
            (*buffer) = ABSTRACT_SPTR_AS(UINT16, m_inputVars[m_keysByPos[pos]])->getValue();

            m_bindedInputParams[pos].buffer_type = MYSQL_TYPE_SHORT;
            m_bindedInputParams[pos].buffer = buffer;
            m_bindedInputParams[pos].is_unsigned = 1;
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::UINT32:
        {
            uint32_t *buffer = new uint32_t;
            (*buffer) = ABSTRACT_SPTR_AS(UINT32, m_inputVars[m_keysByPos[pos]])->getValue();

            m_bindedInputParams[pos].buffer_type = MYSQL_TYPE_LONG;
            m_bindedInputParams[pos].buffer = buffer;
            m_bindedInputParams[pos].is_unsigned = 1;
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::UINT64:
        {
            unsigned long long *buffer = new unsigned long long;
            (*buffer) = ABSTRACT_SPTR_AS(UINT64, m_inputVars[m_keysByPos[pos]])->getValue();

            m_bindedInputParams[pos].buffer_type = MYSQL_TYPE_LONGLONG;
            m_bindedInputParams[pos].buffer = buffer;
            m_bindedInputParams[pos].is_unsigned = 1;
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::DOUBLE:
        {
            double *buffer = new double;
            (*buffer) = ABSTRACT_SPTR_AS(DOUBLE, m_inputVars[m_keysByPos[pos]])->getValue();

            m_bindedInputParams[pos].buffer_type = MYSQL_TYPE_DOUBLE;
            m_bindedInputParams[pos].buffer = buffer;
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::BIN:
        {
            Mantids30::Core::Memory::Abstract::BINARY::ByteArray *i = ABSTRACT_SPTR_AS(BINARY, m_inputVars[m_keysByPos[pos]])->getValue();
            m_bindedInputParams[pos].buffer_type = MYSQL_TYPE_BLOB;
            std::unique_lock<std::shared_mutex> lock(i->mutex, std::adopt_lock);
            auto data = createDestroyableStringForInput(i->dataSize ? std::string(i->ptr, i->dataSize) : std::string());
            m_bindedInputParams[pos].buffer_length = data->size();
            m_bindedInputParams[pos].buffer = data->data();
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::VARCHAR:
        {
            m_bindedInputParams[pos].buffer_type = MYSQL_TYPE_STRING;
            m_bindedInputParams[pos].buffer_length = strnlen(ABSTRACT_SPTR_AS(VARCHAR, m_inputVars[m_keysByPos[pos]])->getValue(),
                                                             ABSTRACT_SPTR_AS(VARCHAR, m_inputVars[m_keysByPos[pos]])->getVarSize());
            m_bindedInputParams[pos].buffer = ABSTRACT_SPTR_AS(VARCHAR, m_inputVars[m_keysByPos[pos]])->getValue();
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::PTR:
        {
            void *ptr = ABSTRACT_SPTR_AS(PTR, m_inputVars[m_keysByPos[pos]])->getValue();
            // Threat PTR as char * (be careful, we should receive strlen compatible string, without null termination will result in an undefined behaviour)
            m_bindedInputParams[pos].buffer_type = ptr ? MYSQL_TYPE_STRING : MYSQL_TYPE_NULL;
            m_bindedInputParams[pos].buffer_length = ptr ? strnlen(static_cast<char *>(ptr), std::numeric_limits<uint32_t>::max()) : 0;
            m_bindedInputParams[pos].buffer = static_cast<char *>(ptr);
        }
        break;

        case Mantids30::Core::Memory::Abstract::Var::Type::STRING:
        case Mantids30::Core::Memory::Abstract::Var::Type::STRINGLIST:
        case Mantids30::Core::Memory::Abstract::Var::Type::DATETIME:
        case Mantids30::Core::Memory::Abstract::Var::Type::MACADDR:
        case Mantids30::Core::Memory::Abstract::Var::Type::IPV4:
        case Mantids30::Core::Memory::Abstract::Var::Type::IPV6:
        {
            std::shared_ptr<std::string> str = nullptr;

            switch (m_inputVars[m_keysByPos[pos]]->getVarType())
            {
            case Mantids30::Core::Memory::Abstract::Var::Type::STRING:
            {
                str = createDestroyableStringForInput(ABSTRACT_SPTR_AS(STRING, m_inputVars[m_keysByPos[pos]])->getValue());
            }
            break;
            case Mantids30::Core::Memory::Abstract::Var::Type::STRINGLIST:
            {
                str = createDestroyableStringForInput(ABSTRACT_SPTR_AS(STRINGLIST, m_inputVars[m_keysByPos[pos]])->toString());
            }
            break;
            case Mantids30::Core::Memory::Abstract::Var::Type::DATETIME:
            {
                str = createDestroyableStringForInput(ABSTRACT_SPTR_AS(DATETIME, m_inputVars[m_keysByPos[pos]])->toString());
            }
            break;
            case Mantids30::Core::Memory::Abstract::Var::Type::IPV4:
                str = createDestroyableStringForInput(ABSTRACT_SPTR_AS(IPV4, m_inputVars[m_keysByPos[pos]])->toString());
                break;
            case Mantids30::Core::Memory::Abstract::Var::Type::MACADDR:
                str = createDestroyableStringForInput(ABSTRACT_SPTR_AS(MACADDR, m_inputVars[m_keysByPos[pos]])->toString());
                break;
            case Mantids30::Core::Memory::Abstract::Var::Type::IPV6:
                str = createDestroyableStringForInput(ABSTRACT_SPTR_AS(IPV6, m_inputVars[m_keysByPos[pos]])->toString());
                break;
            default:
                break;
            }

            m_bindedInputParams[pos].buffer_type = MYSQL_TYPE_STRING;

            if (str)
            {
                m_bindedInputParams[pos].buffer_length = str->size();
                m_bindedInputParams[pos].buffer = const_cast<char *>(str->c_str());
            }
            else
            {
                m_bindedInputParams[pos].buffer_length = 0;
                m_bindedInputParams[pos].buffer = nullptr;
            }
        }
        break;
        case Mantids30::Core::Memory::Abstract::Var::Type::VOID_VALUE:
            m_bindedInputParams[pos].buffer_type = MYSQL_TYPE_NULL;
            m_bindedInputParams[pos].is_null_value = 1;
            break;
        }
    }

    return true;
}

int Query_MariaDB::reconnection(const ExecType &execType, bool recursion)
{
    // Reconnection:
    while (connectionError() && !recursion)
    {
        // Close the statement before reconnecting: mysql_close invalidates its statements.
        if (m_stmt)
        {
            mysql_stmt_free_result(m_stmt);
            mysql_stmt_close(m_stmt);
            m_stmt = nullptr;
        }
        if ((static_cast<SQLConnector_MariaDB *>(m_pSQLConnector))->reconnect(0xFFFFABCD))
        {
            // Reconnected... executing the query again...
            bool result2 = exec0(execType, true);

            // if Resulted in another error or success
            if (!connectionError())
            {
                return result2 ? 1 : 0;
            }

            // Otherwise, keep reconnecting...

            // ...
            if (result2)
            {
                throw std::runtime_error("how this can be true?.");
            }
        }
        else
        {
            // Not reconnected, timed out...
            m_lastSQLError = "reconnection failed.";
            return 0;
        }
    }
    return -1;
}

bool Query_MariaDB::connectionError()
{
    return (m_lastSQLErrno == CR_CONN_HOST_ERROR || m_lastSQLErrno == CR_SERVER_GONE_ERROR || m_lastSQLErrno == CR_CONNECTION_ERROR || m_lastSQLErrno == CR_SERVER_LOST
            || m_lastSQLErrno == CR_UNKNOWN_HOST || m_lastSQLErrno == 1927);
}

bool Query_MariaDB::exec0(const ExecType &execType, bool recursion)
{
    m_lastSQLReturnValue = 0;
    m_lastSQLErrno = 0;

    if (m_stmt)
    {
        throw std::runtime_error("Re-using queries is not supported.");
        return false;
    }

    (static_cast<SQLConnector_MariaDB *>(m_pSQLConnector))->getDatabaseConnector(this);

    if (!m_databaseConnectionHandler)
    {
        return false;
    }

    // Prepare the query (will lock the db while using ppDb):
    m_stmt = mysql_stmt_init(m_databaseConnectionHandler);
    if (m_stmt == nullptr)
    {
        return false;
    }

    /////////////////
    // Prepare the statement
    if ((m_lastSQLReturnValue = mysql_stmt_prepare(m_stmt, m_query.c_str(), m_query.size())) != 0)
    {
        m_lastSQLErrno = mysql_stmt_errno(m_stmt);
        int i = 0;
        if ((i = reconnection(execType, recursion)) >= 0)
        {
            return i == 1;
        }

        m_lastSQLError = mysql_stmt_error(m_stmt);

        if (m_throwCPPErrorOnQueryFailure)
        {
            throw std::runtime_error("Error preparing the statement: " + m_lastSQLError);
        }

        return false;
    }

    ////////////////
    // Count/convert the parameters into "?"
    // Now we have an ordered array with the keys:
    if (mysql_stmt_param_count(m_stmt) != m_keysByPos.size())
    {
        m_lastSQLError = "Input variable count does not match query parameters";
        return false;
    }
    if (!m_keysByPos.empty() && mysql_stmt_bind_param(m_stmt, m_bindedInputParams))
    {
        m_lastSQLError = mysql_stmt_error(m_stmt);
        if (m_throwCPPErrorOnQueryFailure)
        {
            throw std::runtime_error("Error binding the parameters: " + m_lastSQLError);
        }
        return false;
    }

    ///////////////
    // Execute!!
    if ((m_lastSQLReturnValue = mysql_stmt_execute(m_stmt)) != 0)
    {
        m_lastSQLErrno = mysql_stmt_errno(m_stmt);
        int i = 0;
        if ((i = reconnection(execType, recursion)) >= 0)
        {
            return i == 1;
        }

        // When failed with another error:
        m_lastSQLError = mysql_stmt_error(m_stmt);
        if (m_throwCPPErrorOnQueryFailure)
        {
            throw std::runtime_error("Error executing the query: " + m_lastSQLError);
        }
        return false;
    }

    m_numRecords = 0;
    m_affectedRecords = 0;

    if (mysql_stmt_store_result(m_stmt) != 0)
    {
        m_lastSQLError = mysql_stmt_error(m_stmt);
        if (m_throwCPPErrorOnQueryFailure)
        {
            throw std::runtime_error("Error storing the results: " + m_lastSQLError);
        }
        return false;
    }

    if (m_resultVars.size() > mysql_stmt_field_count(m_stmt))
    {
        m_lastSQLError = "More result variables than query columns";
        return false;
    }

    ///////////////
    if (execType != ExecType::SELECT)
    {
        if (Query::m_fetchLastInsertRowID)
        {
            m_lastInsertRowID = mysql_stmt_insert_id(m_stmt);
        }
        m_affectedRecords = mysql_stmt_affected_rows(m_stmt);
    }
    else
    {
        m_numRecords = mysql_stmt_num_rows(m_stmt);
    }

    return true;
}

unsigned long Query_MariaDB::mariaDBfetchVarSize(const size_t &col, const enum_field_types &fieldType)
{
    unsigned long r = 0;

    my_bool isTruncated = 0;
    char aBuffer[64];

    MYSQL_BIND bind = {};
    bind.buffer_type = fieldType;
    bind.buffer = aBuffer;
    bind.buffer_length = 64;
    bind.is_null = nullptr;
    bind.length = &r;
    bind.error = &isTruncated;

    if (mysql_stmt_fetch_column(m_stmt, &bind, col, 0) == 0)
    {
        return r;
    }
    else
    {
        return 0;
    }
}

bool Query_MariaDB::exec(const ExecType &execType)
{
    return Query::exec(execType);
}

my_ulonglong Query_MariaDB::getLastInsertRowID() const
{
    return Query::getLastInsertRowID();
}
