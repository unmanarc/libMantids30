#include "transaction.h"

using namespace Mantids30::DB::Common;

Transaction::Transaction(Mantids30::DB::Common::SQLConnector &connector)
    : m_sqlConnector(connector)
    , m_transactionActive(connector.beginTransaction())
{}

bool Transaction::finalize(bool success)
{
    if (!m_transactionActive || m_finalized)
    {
        return false;
    }
    m_finalized = true;

    if (success)
    {
        const bool committed = m_sqlConnector.commitTransaction();
        // Failed commits may leave the transaction open; retain destructor rollback.
        m_transactionActive = !committed;
        return committed;
    }
    else
    {
        m_transactionActive = !m_sqlConnector.rollbackTransaction();
        return false;
    }
}

Transaction::~Transaction()
{
    if (m_transactionActive)
    {
        m_sqlConnector.rollbackTransaction();
    }
}
