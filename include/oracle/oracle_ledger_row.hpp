#pragma once
#include "vsam/ledger_record.hpp"

namespace oracle
{
struct OracleLedgerRow
{
    std::string acctId;
    std::optional<std::string> custName;
    int64_t balanceCents;
    std::string currency;
    vsam::Date openDate;
    std::optional<vsam::Date> closeDate;
    std::string status;
    uint32_t branchCode;
    bool operator==(const OracleLedgerRow&) const = default;
};
}
