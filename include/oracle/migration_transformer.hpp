#pragma once
#include "oracle/oracle_ledger_row.hpp"
#include <vector>
#include <unordered_set>

namespace oracle
{
enum class ConstraintCode
{
    CHK_LEDGER_CLOSE_DATE,
    CHK_LEDGER_STATUS_CLOSE,
    FK_LEDGER_BRANCH
};

struct ConstraintViolation
{
    ConstraintCode errorCode;
    std::string detail;
};
OracleLedgerRow toOracleRow(const vsam::LedgerRecord& record);

std::string formatOracleDecimal(int64_t cents);

std::vector<ConstraintViolation> validateBusinessRules(const vsam::LedgerRecord& record, const std::unordered_set<uint32_t>& validBranches);
}
