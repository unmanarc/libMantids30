#include "a_ptr.h"
#include <boost/algorithm/string/predicate.hpp>
#include <cstdint>
#include <mutex>

using namespace Mantids30::Core::Memory::Abstract;

PTR::PTR()
{
    setVarType(Type::PTR);
}

PTR::PTR(void *value)
{
    setVarType(Type::PTR);
    this->m_value = value;
}

void *PTR::getValue()
{
    std::shared_lock<std::shared_mutex> lock(m_mutex);
    return m_value;
}

bool PTR::setValue(void *value)
{
    std::unique_lock<std::shared_mutex> lock(m_mutex);

    // Retain ownership when assigning the current address back to the same PTR.
    if (value != m_value)
    {
        m_ownedValue.reset();
    }
    this->m_value = value;
    return true;
}

bool PTR::setOwnedValue(std::string_view value)
{
    // Copy before replacing storage so a view into the current owned value is valid.
    auto ownedValue = std::make_shared<std::string>(value);
    std::unique_lock<std::shared_mutex> lock(m_mutex);
    m_ownedValue = std::move(ownedValue);
    m_value = m_ownedValue->data();
    return true;
}

std::string PTR::toString()
{
    std::shared_lock<std::shared_mutex> lock(m_mutex);

    char ovalue[256];
    const void *ptr = m_value;
    snprintf(ovalue, sizeof(ovalue), "%.8lX", reinterpret_cast<uintptr_t>(ptr));
    return ovalue;
}

bool PTR::fromString(std::string_view value)
{
    std::unique_lock<std::shared_mutex> lock(m_mutex);

    // Parse before releasing owned storage: value may refer to that storage.
    if (value.empty())
    {
        m_value = nullptr;
        m_ownedValue.reset();
        return true;
    }

    // Accept optional 0x / 0X prefix.
    if (boost::starts_with(value, "0x") || boost::starts_with(value, "0X"))
    {
        value.remove_prefix(2);
    }

    uintptr_t result = 0;

    const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), result, 16);

    const bool valid = ec == std::errc{} && ptr == value.data() + value.size();
    m_ownedValue.reset();
    if (!valid)
    {
        m_value = nullptr;
        return false;
    }

    m_value = reinterpret_cast<void *>(result);
    return true;
}
std::shared_ptr<Var> PTR::protectedCopy()
{
    std::shared_lock<std::shared_mutex> lock(m_mutex);

    std::shared_ptr<PTR> var = std::make_shared<PTR>();
    if (var)
    {
        var->m_ownedValue = m_ownedValue;
        var->m_value = m_value;
    }
    return var;
}

boost::json::value PTR::toJSON()
{
    if (isNull())
    {
        return boost::json::value{};
    }

    return boost::json::string{toString()};
}

bool PTR::fromJSON(const boost::json::value &value)
{
    return fromString(Mantids30::DataFormat::JSON::ASSTRING_D(value, "00000000"));
}
