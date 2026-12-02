#include "a_varchar.h"
#include <cstring>
#include <mutex>

using namespace Mantids30::Core::Memory::Abstract;

VARCHAR::VARCHAR(const size_t &varSize)
{
    setVarType(Type::VARCHAR);
    m_wasTruncated = false;
    this->m_varSize = varSize;
    // Start with an empty string, including when no initial value is supplied.
    this->m_value = static_cast<char *>(calloc(varSize + 1, 1));
    this->m_value[varSize] = 0;
}

VARCHAR::VARCHAR(const size_t &varSize, char *value)
{
    setVarType(Type::VARCHAR);
    m_wasTruncated = false;
    this->m_varSize = varSize;
    // Start with an empty string, including when no initial value is supplied.
    this->m_value = static_cast<char *>(calloc(varSize + 1, 1));
    this->m_value[varSize] = 0;
    setValue(value);
}

VARCHAR::VARCHAR(VARCHAR &var)
{
    setVarType(Type::VARCHAR);
    m_wasTruncated = false;
    this->m_varSize = var.getVarSize();
    // Start with an empty string, including when no initial value is supplied.
    this->m_value = static_cast<char *>(calloc(m_varSize + 1, 1));
    this->m_value[m_varSize] = 0;
    setValue(var.getValue());
}

VARCHAR::~VARCHAR()
{
    free(this->m_value);
}

std::string VARCHAR::toString()
{
    std::shared_lock<std::shared_mutex> lock(m_mutex);

    return m_value;
}

bool VARCHAR::fromString(std::string_view value)
{
    std::unique_lock<std::shared_mutex> lock(m_mutex);

    // Calculate the number of bytes to copy and detect truncation
    const size_t size = std::min(value.size(), m_varSize);
    m_wasTruncated = value.size() > m_varSize;

    // Copy the string and append the null terminator
    std::memmove(m_value, value.data(), size);
    m_value[size] = '\0';
    // Record the stored length after applying the capacity limit.
    m_fillSize = size;

    return !m_wasTruncated;
}

char *VARCHAR::getValue()
{
    std::shared_lock<std::shared_mutex> lock(m_mutex);

    return m_value;
}

bool VARCHAR::setValue(const char *value)
{
    std::unique_lock<std::shared_mutex> lock(m_mutex);

    bool r = true;

    size_t szVar = strnlen(value, m_varSize + 1);
    m_wasTruncated = false;

    if (szVar > m_varSize)
    {
        szVar = m_varSize;
        r = false;
        m_wasTruncated = true;
    }

    if (szVar > 0)
    {
        // The source may point into this value; copy before replacing its terminator.
        memmove(this->m_value, value, szVar);
        this->m_value[szVar] = 0;
    }
    else
    {
        this->m_value[0] = 0;
    }
    // Record the stored length, including replacement with an empty string.
    m_fillSize = szVar;
    return r;
}

size_t VARCHAR::getVarSize()
{
    std::shared_lock<std::shared_mutex> lock(m_mutex);

    return m_varSize;
}

bool VARCHAR::getWasTruncated()
{
    std::shared_lock<std::shared_mutex> lock(m_mutex);

    return m_wasTruncated;
}

unsigned long VARCHAR::getFillSize() const
{
    return m_fillSize;
}

boost::json::value VARCHAR::toJSON()
{
    if (isNull())
    {
        return boost::json::value{};
    }

    return boost::json::string(toString());
}

bool VARCHAR::fromJSON(const boost::json::value &value)
{
    return fromString(Mantids30::DataFormat::JSON::ASSTRING_D(value, ""));
}

std::shared_ptr<Var> VARCHAR::protectedCopy()
{
    std::shared_lock<std::shared_mutex> lock(this->m_mutex);
    std::shared_ptr<VARCHAR> var = std::make_shared<VARCHAR>(this->m_varSize, this->m_value);
    return var;
}
