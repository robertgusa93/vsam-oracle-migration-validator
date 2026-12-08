#pragma once
#include <gmock/gmock.h>
#include "validator/migration_validator.hpp"

class MockLedgerRepository : public oracle::ILedgerRepository
{
public:
    MOCK_METHOD(std::unordered_set<uint32_t>, fetchValidBranchCodes, (), (const, override));
    MOCK_METHOD(std::vector<oracle::OracleLedgerRow>, fetchExistingLedgerRows, (), (const, override));
};
