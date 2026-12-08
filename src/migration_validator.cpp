#include "validator/migration_validator.hpp"

#include <algorithm>
#include <iomanip>
#include <sstream>

namespace validator
{
namespace
{
std::string formatDate(const vsam::Date& date)
{
    std::ostringstream oss;
    oss << std::setfill('0')
        << std::setw(4) << date.year << '-'
        << std::setw(2) << date.month << '-'
        << std::setw(2) << date.day;
    return oss.str();
}

std::string formatOptionalString(const std::optional<std::string>& value)
{
    return value.has_value() ? *value : "NULL";
}

std::string formatOptionalDate(const std::optional<vsam::Date>& value)
{
    return value.has_value() ? formatDate(*value) : "NULL";
}

void diffRows(const oracle::OracleLedgerRow& expected,
              const oracle::OracleLedgerRow& actual,
              std::vector<FieldMismatch>& mismatches)
{
    if (expected.custName != actual.custName)
    {
        mismatches.push_back(FieldMismatch{
            expected.acctId,
            "CUST_NAME",
            formatOptionalString(expected.custName),
            formatOptionalString(actual.custName),
        });
    }

    if (expected.balanceCents != actual.balanceCents)
    {
        mismatches.push_back(FieldMismatch{
            expected.acctId,
            "BALANCE",
            oracle::formatOracleDecimal(expected.balanceCents),
            oracle::formatOracleDecimal(actual.balanceCents),
        });
    }

    if (expected.currency != actual.currency)
    {
        mismatches.push_back(FieldMismatch{
            expected.acctId,
            "CURRENCY",
            expected.currency,
            actual.currency,
        });
    }

    if (expected.openDate != actual.openDate)
    {
        mismatches.push_back(FieldMismatch{
            expected.acctId,
            "OPEN_DATE",
            formatDate(expected.openDate),
            formatDate(actual.openDate),
        });
    }

    if (expected.closeDate != actual.closeDate)
    {
        mismatches.push_back(FieldMismatch{
            expected.acctId,
            "CLOSE_DATE",
            formatOptionalDate(expected.closeDate),
            formatOptionalDate(actual.closeDate),
        });
    }

    if (expected.status != actual.status)
    {
        mismatches.push_back(FieldMismatch{
            expected.acctId,
            "STATUS",
            expected.status,
            actual.status,
        });
    }

    if (expected.branchCode != actual.branchCode)
    {
        mismatches.push_back(FieldMismatch{
            expected.acctId,
            "BRANCH_CODE",
            std::to_string(expected.branchCode),
            std::to_string(actual.branchCode),
        });
    }
}
} // namespace

bool MigrationReport::passed() const
{
    if (!parseErrors.empty() ||
        !constraintViolations.empty() ||
        !missingInTarget.empty() ||
        !extraInTarget.empty() ||
        !fieldMismatches.empty())
    {
        return false; 
    }

    return std::all_of(
        controlTotalsByCurrency.begin(),
        controlTotalsByCurrency.end(),
        [](const auto& entry) { return entry.second.matches(); });
}

MigrationValidator::MigrationValidator(const oracle::ILedgerRepository& repo)
    : repository_(repo)
{
}

MigrationReport MigrationValidator::validate(std::istream& vsamInput) const
{
    MigrationReport report;

    // 1. Parse source VSAM KSDS stream
    const auto parsed = vsam::parseDataset(vsamInput);
    report.parseErrors = parsed.errors;
    report.sourceRecordCount = parsed.records.size();

    // 2. Validate Oracle business rules (CHECK / FK constraints) & transform to expected Oracle rows
    const auto validBranches = repository_.fetchValidBranchCodes();
    std::vector<oracle::OracleLedgerRow> expectedRows;
    expectedRows.reserve(parsed.records.size());

    for (const auto& record : parsed.records)
    {
        for (const auto& violation : oracle::validateBusinessRules(record, validBranches))
        {
            report.constraintViolations.push_back(AccountConstraintViolation{record.accountId, violation});
        }

        auto expectedRow = oracle::toOracleRow(record);
        auto& total = report.controlTotalsByCurrency[expectedRow.currency];
        total.currency = expectedRow.currency;
        total.sourceBalanceCents += expectedRow.balanceCents;
        total.sourceCount += 1;
        expectedRows.push_back(std::move(expectedRow));
    }

    // 3. Fetch actual target rows from Oracle repository and accumulate target control totals
    auto actualRows = repository_.fetchExistingLedgerRows();
    report.targetRecordCount = actualRows.size();

    for (const auto& row : actualRows)
    {
        auto& total = report.controlTotalsByCurrency[row.currency];
        total.currency = row.currency;
        total.targetBalanceCents += row.balanceCents;
        total.targetCount += 1;
    }

    // 4. Sort both sides by primary key (ACCT_ID) and run O(N + M) two-pointer merge-join
    auto byAcctId = [](const oracle::OracleLedgerRow& a, const oracle::OracleLedgerRow& b)
    {
        return a.acctId < b.acctId;
    };
    std::sort(expectedRows.begin(), expectedRows.end(), byAcctId);
    std::sort(actualRows.begin(), actualRows.end(), byAcctId);

    std::size_t i = 0;
    std::size_t j = 0;
    while (i < expectedRows.size() && j < actualRows.size())
    {
        if (expectedRows[i].acctId == actualRows[j].acctId)
        {
            diffRows(expectedRows[i], actualRows[j], report.fieldMismatches);
            ++i;
            ++j;
        }
        else if (expectedRows[i].acctId < actualRows[j].acctId)
        {
            report.missingInTarget.push_back(expectedRows[i].acctId);
            ++i;
        }
        else
        {
            report.extraInTarget.push_back(actualRows[j].acctId);
            ++j;
        }
    }

    while (i < expectedRows.size())
    {
        report.missingInTarget.push_back(expectedRows[i].acctId);
        ++i;
    }

    while (j < actualRows.size())
    {
        report.extraInTarget.push_back(actualRows[j].acctId);
        ++j;
    }

    return report;
}
} // namespace validator
