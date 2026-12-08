#include <gtest/gtest.h>
#include <fstream>
#include <limits>
#include <ostream>
#include <string>
#include "oracle/migration_transformer.hpp"
#include "vsam/vsam_parser.hpp"

namespace
{
struct DecimalFormatCase
{
    std::string caseName;
    int64_t cents;
    std::string expected;
};

std::ostream& operator<<(std::ostream& os, const DecimalFormatCase& tc)
{
    return os << tc.caseName << " (cents=" << tc.cents << ")";
}

vsam::LedgerRecord makeValidActiveRecord()
{
    return vsam::LedgerRecord{
        .accountId = "ACC0000001",
        .custName = "JOHN COBOL",
        .balance = 123451,
        .currency = vsam::Currency::USD,
        .openDate = vsam::Date{1998, 2, 9},
        .closeDate = std::nullopt,
        .accountStatus = vsam::AccountStatus::Active,
        .branchCode = 101,
    };
}
} // namespace

class FormatOracleDecimalTest : public ::testing::TestWithParam<DecimalFormatCase>
{
};

TEST_P(FormatOracleDecimalTest, FormatsFixedPointCentsWithoutFloatDrift)
{
    const auto& tc = GetParam();
    EXPECT_EQ(oracle::formatOracleDecimal(tc.cents), tc.expected);
}

INSTANTIATE_TEST_SUITE_P(
    FixedPointFormatting,
    FormatOracleDecimalTest,
    ::testing::Values(
        DecimalFormatCase{"Zero",             0,                                  "0.00"},
        DecimalFormatCase{"PositiveSubUnit",  5,                                  "0.05"},
        DecimalFormatCase{"PositiveOneUnit",  100,                                "1.00"},
        DecimalFormatCase{"PositiveStandard", 123451,                             "1234.51"},
        DecimalFormatCase{"PositiveMax",      9999999999LL,                       "99999999.99"},
        DecimalFormatCase{"NegativeSubUnit",  -5,                                 "-0.05"},
        DecimalFormatCase{"NegativeOneUnit",  -100,                               "-1.00"},
        DecimalFormatCase{"NegativeStandard", -50000,                             "-500.00"},
        DecimalFormatCase{"NegativeMax",      -9999999999LL,                      "-99999999.99"},
        DecimalFormatCase{"Int64MinNoUB",     std::numeric_limits<int64_t>::min(), "-92233720368547758.08"}
    ),
    [](const ::testing::TestParamInfo<DecimalFormatCase>& info) {
        return info.param.caseName;
    }
);

TEST(MigrationTransformerTest, MapsValidActiveRecordToOracleRow)
{
    const auto rec = makeValidActiveRecord();
    const auto row = oracle::toOracleRow(rec);

    EXPECT_EQ(row.acctId, "ACC0000001");
    ASSERT_TRUE(row.custName.has_value());
    EXPECT_EQ(*row.custName, "JOHN COBOL");
    EXPECT_EQ(row.balanceCents, 123451);
    EXPECT_EQ(row.currency, "USD");
    EXPECT_EQ(row.openDate, (vsam::Date{1998, 2, 9}));
    EXPECT_FALSE(row.closeDate.has_value());
    EXPECT_EQ(row.status, "A");
    EXPECT_EQ(row.branchCode, 101u);
}

TEST(MigrationTransformerTest, MapsEmptyCustomerNameToNulloptForOracleQuirk)
{
    auto rec = makeValidActiveRecord();
    rec.custName = "";

    const auto row = oracle::toOracleRow(rec);
    EXPECT_FALSE(row.custName.has_value());
}

TEST(MigrationTransformerTest, MapsClosedAndSuspendedStatusesAndCurrencies)
{
    auto closed = makeValidActiveRecord();
    closed.currency = vsam::Currency::EUR;
    closed.accountStatus = vsam::AccountStatus::Closed;
    closed.closeDate = vsam::Date{2020, 6, 15};

    const auto closedRow = oracle::toOracleRow(closed);
    EXPECT_EQ(closedRow.currency, "EUR");
    EXPECT_EQ(closedRow.status, "C");
    ASSERT_TRUE(closedRow.closeDate.has_value());
    EXPECT_EQ(*closedRow.closeDate, (vsam::Date{2020, 6, 15}));

    auto suspended = makeValidActiveRecord();
    suspended.currency = vsam::Currency::GBP;
    suspended.accountStatus = vsam::AccountStatus::Suspended;

    const auto suspendedRow = oracle::toOracleRow(suspended);
    EXPECT_EQ(suspendedRow.currency, "GBP");
    EXPECT_EQ(suspendedRow.status, "S");
}

class BusinessRulesValidationTest : public ::testing::Test
{
protected:
    const std::unordered_set<uint32_t> validBranches_{101, 102, 105};
};

TEST_F(BusinessRulesValidationTest, AcceptsValidActiveAndSameDayClosedAccounts)
{
    const auto active = makeValidActiveRecord();
    EXPECT_TRUE(oracle::validateBusinessRules(active, validBranches_).empty());

    auto sameDayClosed = makeValidActiveRecord();
    sameDayClosed.accountStatus = vsam::AccountStatus::Closed;
    sameDayClosed.closeDate = sameDayClosed.openDate; // CHK_LEDGER_CLOSE_DATE allows >=
    EXPECT_TRUE(oracle::validateBusinessRules(sameDayClosed, validBranches_).empty());
}

TEST_F(BusinessRulesValidationTest, RejectsUnknownBranchForeignKey)
{
    auto rec = makeValidActiveRecord();
    rec.branchCode = 99999;

    const auto violations = oracle::validateBusinessRules(rec, validBranches_);
    ASSERT_EQ(violations.size(), 1u);
    EXPECT_EQ(violations[0].errorCode, oracle::ConstraintCode::FK_LEDGER_BRANCH);
}

TEST_F(BusinessRulesValidationTest, RejectsCloseDateBeforeOpenDate)
{
    auto rec = makeValidActiveRecord();
    rec.accountStatus = vsam::AccountStatus::Closed;
    rec.openDate = vsam::Date{2020, 5, 10};
    rec.closeDate = vsam::Date{2020, 5, 9};

    const auto violations = oracle::validateBusinessRules(rec, validBranches_);
    ASSERT_EQ(violations.size(), 1u);
    EXPECT_EQ(violations[0].errorCode, oracle::ConstraintCode::CHK_LEDGER_CLOSE_DATE);
}

TEST_F(BusinessRulesValidationTest, RejectsClosedAccountMissingCloseDate)
{
    auto rec = makeValidActiveRecord();
    rec.accountStatus = vsam::AccountStatus::Closed;
    rec.closeDate = std::nullopt;

    const auto violations = oracle::validateBusinessRules(rec, validBranches_);
    ASSERT_EQ(violations.size(), 1u);
    EXPECT_EQ(violations[0].errorCode, oracle::ConstraintCode::CHK_LEDGER_STATUS_CLOSE);
}

TEST_F(BusinessRulesValidationTest, RejectsActiveOrSuspendedAccountWithCloseDate)
{
    auto activeWithClose = makeValidActiveRecord();
    activeWithClose.closeDate = vsam::Date{2021, 1, 1};
    auto v1 = oracle::validateBusinessRules(activeWithClose, validBranches_);
    ASSERT_EQ(v1.size(), 1u);
    EXPECT_EQ(v1[0].errorCode, oracle::ConstraintCode::CHK_LEDGER_STATUS_CLOSE);

    auto suspendedWithClose = makeValidActiveRecord();
    suspendedWithClose.accountStatus = vsam::AccountStatus::Suspended;
    suspendedWithClose.closeDate = vsam::Date{2021, 1, 1};
    auto v2 = oracle::validateBusinessRules(suspendedWithClose, validBranches_);
    ASSERT_EQ(v2.size(), 1u);
    EXPECT_EQ(v2[0].errorCode, oracle::ConstraintCode::CHK_LEDGER_STATUS_CLOSE);
}

TEST_F(BusinessRulesValidationTest, ReportsAllViolationsOnSingleRecord)
{
    auto broken = makeValidActiveRecord();
    broken.branchCode = 777;
    broken.accountStatus = vsam::AccountStatus::Active;
    broken.openDate = vsam::Date{2022, 6, 1};
    broken.closeDate = vsam::Date{2021, 6, 1}; // violates both close>=open and status/close!

    const auto violations = oracle::validateBusinessRules(broken, validBranches_);
    ASSERT_EQ(violations.size(), 3u);
    EXPECT_EQ(violations[0].errorCode, oracle::ConstraintCode::FK_LEDGER_BRANCH);
    EXPECT_EQ(violations[1].errorCode, oracle::ConstraintCode::CHK_LEDGER_CLOSE_DATE);
    EXPECT_EQ(violations[2].errorCode, oracle::ConstraintCode::CHK_LEDGER_STATUS_CLOSE);
}

TEST_F(BusinessRulesValidationTest, AllSampleValidDatRecordsPassOracleConstraints)
{
    std::ifstream input(std::string(TEST_DATA_DIR) + "/customer_ledger_valid.dat");
    ASSERT_TRUE(input.is_open());

    const auto parsed = vsam::parseDataset(input);
    ASSERT_TRUE(parsed.errors.empty());
    ASSERT_EQ(parsed.records.size(), 6u);

    for (const auto& rec : parsed.records)
    {
        const auto violations = oracle::validateBusinessRules(rec, validBranches_);
        EXPECT_TRUE(violations.empty()) << "Unexpected violation for account " << rec.accountId;
    }
}
