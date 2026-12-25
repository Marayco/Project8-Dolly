#pragma once
// Film stocks: colour tables that Dolly works out itself, next to the .cube files somebody puts into its folder.
#include <string>
#include <vector>

#include "core/look.h"

namespace dolly {
const std::vector<const char*>& StockNames();
bool Stock(const std::string& name, Lut& out);  // false for a name that is not one of them
}  // namespace dolly
