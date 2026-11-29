#pragma once

#include "json.h"

namespace Mantids30::DataFormat::JSON {

class DataTables
{
public:
    static std::string getOrderByStatement(const boost::json::value &dataTablesFilters);
private:
    static std::string_view getColumnNameFromColumnPos(const boost::json::value &dataTablesFilters, const uint32_t &pos);
};

} // namespace Mantids30::DataFormat::JSON
