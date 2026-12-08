#pragma once

#include <string>
#include <unordered_set>
#include <vector>
#include "oracle/ledger_repository.hpp"

namespace oracle
{
class CsvLedgerRepository : public ILedgerRepository
{
public:
    CsvLedgerRepository(std::string branchesCsvPath, std::string ledgerCsvPath);

    std::unordered_set<uint32_t> fetchValidBranchCodes() const override;
    std::vector<OracleLedgerRow> fetchExistingLedgerRows() const override;

private:
    std::string branchesCsvPath_;
    std::string ledgerCsvPath_;
};
} // namespace oracle
