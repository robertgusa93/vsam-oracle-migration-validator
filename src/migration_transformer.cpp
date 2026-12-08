#include "oracle/migration_transformer.hpp"

namespace oracle
{
std::string formatOracleDecimal(int64_t cents)
{
    const bool isNegative = cents < 0;
    const uint64_t absCents = isNegative ? 0ULL - static_cast<uint64_t>(cents) : static_cast<uint64_t>(cents);

    std::string result = std::to_string(absCents);

    while (result.length() < 3) 
    {
        result.insert(0, 1, '0');
    }
    result.insert(result.length() - 2, 1, '.');
    if (isNegative) 
    {
        result.insert(0, 1, '-');
    }
    return result;
}

OracleLedgerRow toOracleRow(const vsam::LedgerRecord& record)
{
    OracleLedgerRow row;
    row.acctId = record.accountId;
    row.custName = record.custName.empty() ? std::nullopt : std::optional<std::string>{record.custName};
    row.balanceCents = record.balance;
    row.currency = (record.currency == vsam::Currency::EUR) ? "EUR" :
                   (record.currency == vsam::Currency::USD) ? "USD" :
                   (record.currency == vsam::Currency::GBP) ? "GBP" : "UNKNOWN";
    row.openDate = record.openDate;
    row.closeDate = record.closeDate;
    row.status = (record.accountStatus == vsam::AccountStatus::Active) ? "A" :
                 (record.accountStatus == vsam::AccountStatus::Closed) ? "C" :
                 (record.accountStatus == vsam::AccountStatus::Suspended) ? "S" : "U";
    row.branchCode = record.branchCode;
    return row;
}

std::vector<ConstraintViolation> validateBusinessRules(const vsam::LedgerRecord& record, const std::unordered_set<uint32_t>& validBranches)
{
    std::vector<ConstraintViolation> violations;

    if (validBranches.find(record.branchCode) == validBranches.end())
    {
        violations.push_back(ConstraintViolation{ConstraintCode::FK_LEDGER_BRANCH, "Branch code is not in the list of valid branches."});
    }

    if (record.closeDate.has_value() && record.closeDate.value() < record.openDate)
    {
        violations.push_back(ConstraintViolation{ConstraintCode::CHK_LEDGER_CLOSE_DATE, "Close date is before open date."});
    }

    if (record.accountStatus == vsam::AccountStatus::Closed && !record.closeDate.has_value())
    {
        violations.push_back(ConstraintViolation{ConstraintCode::CHK_LEDGER_STATUS_CLOSE, "Account status is Closed but close date is not set."});
    }

    if (record.accountStatus != vsam::AccountStatus::Closed && record.closeDate.has_value())
    {
        violations.push_back(ConstraintViolation{ConstraintCode::CHK_LEDGER_STATUS_CLOSE, "Account status is not Closed but close date is set."});
    }

    return violations;
}
}
