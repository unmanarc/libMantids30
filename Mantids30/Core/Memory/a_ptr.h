#pragma once

#include "a_var.h"
#include <shared_mutex>
#include <string_view>

namespace Mantids30::Core::Memory::Abstract {

class PTR : public Var
{
public:
    PTR();
    PTR(void *value);
    PTR &operator=(void *value)
    {
        setValue(value);
        return *this;
    }

    /** @brief Return the raw pointer; owned text survives until this PTR is modified or destroyed. */
    void *getValue();
    /**
     * @brief Assign a borrowed pointer, releasing owned text when the address changes.
     * @param value Borrowed address; assigning the current address retains its ownership.
     * @return True after assigning the pointer.
     */
    bool setValue(void *value);
    /**
     * @brief Copy text into storage owned by this PTR, including a trailing null terminator.
     * @param value Text bytes to retain independently of their source.
     * @return True after storing the copy.
     * @note Polymorphic copies retain shared ownership of this storage.
     */
    bool setOwnedValue(std::string_view value);

    void *getDirectMemory() override { return m_value; }

    std::string toString() override;
    bool fromString(const std::string_view value) override;

    boost::json::value toJSON() override;
    bool fromJSON(const boost::json::value &value) override;

protected:
    std::shared_ptr<Var> protectedCopy() override;

private:
    void *m_value = nullptr;
    std::shared_ptr<std::string> m_ownedValue;
    std::shared_mutex m_mutex;
};
} // namespace Mantids30::Core::Memory::Abstract
