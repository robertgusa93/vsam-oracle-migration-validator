#pragma once

#include <unordered_set>
#include <vector>
#include "oracle/oracle_ledger_row.hpp"

namespace oracle
{
class ILedgerRepository
{
public:
    virtual ~ILedgerRepository() = default;
    
    virtual std::unordered_set<uint32_t> fetchValidBranchCodes() const = 0;
    virtual std::vector<OracleLedgerRow> fetchExistingLedgerRows() const = 0;
};
}

