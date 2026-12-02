#include "a_map.h"
#include <mutex>
#include <memory>

using namespace Mantids30::Core::Memory::Abstract;

VariableMap::~VariableMap()
{
    m_variables.clear();
    m_submaps.clear();
}

void VariableMap::insertOrUpdateSubmap(const std::string &variableName, const std::shared_ptr<VariableMap> &vars)
{
    std::unique_lock<std::shared_mutex> lock(m_mutex);

    removeVariable(variableName, false);
    m_submaps[variableName] = vars;
}

void VariableMap::setVariableFromString(const std::string &variableName, Var::Type varType, const std::string &str)
{
    insertOrUpdateVariable(variableName, Var::makeAbstract(varType, str));
}

void VariableMap::insertOrUpdateVariable(const std::string &variableName, const std::shared_ptr<Var> &var)
{
    // Replacement modifies both maps and must exclude readers and other writers.
    std::unique_lock<std::shared_mutex> lock(m_mutex);

    removeVariable(variableName, false);
    m_variables[variableName] = var;
}

std::string VariableMap::getVariableAsString(const std::string &variableName)
{
    std::shared_lock<std::shared_mutex> lock(m_mutex);

    if (m_variables.find(variableName) == m_variables.end())
    {
        return "";
    }
    return m_variables[variableName]->toString();
}

void VariableMap::removeVariable(const std::string &variableName, bool lock)
{
    if (lock)
    {
        m_mutex.lock();
    }

    if (m_variables.find(variableName) != m_variables.end())
    {
        m_variables.erase(variableName);
    }
    if (m_submaps.find(variableName) != m_submaps.end())
    {
        m_submaps.erase(variableName);
    }

    if (lock)
    {
        m_mutex.unlock();
    }
}

std::shared_ptr<Var> VariableMap::getVariable(const std::string &variableName)
{
    std::shared_lock<std::shared_mutex> lock(m_mutex);

    if (m_variables.find(variableName) == m_variables.end())
    {
        return nullptr;
    }
    return m_variables[variableName];
}

std::shared_ptr<VariableMap> VariableMap::getSubmap(const std::string &variableName)
{
    std::shared_lock<std::shared_mutex> lock(m_mutex);

    if (m_submaps.find(variableName) == m_submaps.end())
    {
        return nullptr;
    }
    return m_submaps[variableName];
}

std::list<std::string> VariableMap::listVariableKeys()
{
    std::shared_lock<std::shared_mutex> lock(m_mutex);

    std::list<std::string> r;
    for (const auto &i : m_variables)
    {
        r.push_back(i.first);
    }
    return r;
}

std::list<std::string> VariableMap::listSubmapKeys()
{
    std::shared_lock<std::shared_mutex> lock(m_mutex);

    std::list<std::string> r;
    for (const auto &i : m_submaps)
    {
        r.push_back(i.first);
    }
    return r;
}
