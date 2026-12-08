#pragma once

#include <cstdint>
#include <istream>
#include <map>
#include <string>
#include <vector>
#include "oracle/ledger_repository.hpp"
#include "oracle/migration_transformer.hpp"
#include "vsam/vsam_parser.hpp"

namespace validator
{
struct FieldMismatch
{
    std::string acctId;
    std::string fieldName;
    std::string expected;
    std::string actual;
};

struct CurrencyControlTotal
{
    std::string currency;
    int64_t sourceBalanceCents = 0;
    int64_t targetBalanceCents = 0;
    std::size_t sourceCount = 0;
    std::size_t targetCount = 0;

    bool matches() const
    {
        return sourceBalanceCents == targetBalanceCents && sourceCount == targetCount;
    }
};

struct AccountConstraintViolation
{
    std::string acctId;
    oracle::ConstraintViolation violation;
};

struct MigrationReport
{
    std::size_t sourceRecordCount = 0;
    std::size_t targetRecordCount = 0;
    std::vector<vsam::LineError> parseErrors;
    std::vector<AccountConstraintViolation> constraintViolations;
    std::vector<std::string> missingInTarget;
    std::vector<std::string> extraInTarget;
    std::vector<FieldMismatch> fieldMismatches;
    std::map<std::string, CurrencyControlTotal> controlTotalsByCurrency;

    bool passed() const;
};

class MigrationValidator
{
public:
    explicit MigrationValidator(const oracle::ILedgerRepository& repo);

    MigrationReport validate(std::istream& vsamInput) const;

private:
    const oracle::ILedgerRepository& repository_;
};
} // namespace validator
