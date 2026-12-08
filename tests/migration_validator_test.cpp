#include "mock_ledger_repository.hpp"
#include <fstream>
#include <sstream>

using ::testing::Return;

TEST(MigrationValidatorTest, PassesFullSampleDatasetEvenWhenOracleRowsAreUnordered)
{
    std::ifstream sampleFile(std::string(TEST_DATA_DIR) + "/customer_ledger_valid.dat");
    ASSERT_TRUE(sampleFile.is_open());

    // Expected Oracle rows for all 6 records in data/customer_ledger_valid.dat
    // Deliberately returned out of ACCT_ID order to verify sort-merge handling
    std::vector<oracle::OracleLedgerRow> oracleRows{
        {"ACC0000006", "JOHN WICK", 9999999999LL, "USD", {1970, 4, 20}, std::nullopt, "S", 102},
        {"ACC0000002", std::nullopt, -50000, "EUR", {1992, 12, 29}, std::nullopt, "A", 105},
        {"ACC0000004", "ALBUS PERCIVAL WULFRIC BR", 77777773LL, "EUR", {1992, 12, 29}, std::nullopt, "A", 101},
        {"ACC0000001", "JOHN COBOL", 123451, "USD", {1998, 2, 9}, std::nullopt, "A", 101},
        {"ACC0000005", "JOHN COBOL", 123000, "USD", {1972, 1, 3}, std::nullopt, "A", 102},
        {"ACC0000003", "STUART LITTLE", 0, "USD", {1993, 5, 5}, vsam::Date{1994, 2, 23}, "C", 102},
    };

    MockLedgerRepository mockRepo;
    EXPECT_CALL(mockRepo, fetchValidBranchCodes())
        .WillOnce(Return(std::unordered_set<uint32_t>{101, 102, 105}));
    EXPECT_CALL(mockRepo, fetchExistingLedgerRows())
        .WillOnce(Return(oracleRows));

    validator::MigrationValidator validator(mockRepo);
    const auto report = validator.validate(sampleFile);

    EXPECT_TRUE(report.passed());
    EXPECT_EQ(report.sourceRecordCount, 6u);
    EXPECT_EQ(report.targetRecordCount, 6u);
    EXPECT_TRUE(report.missingInTarget.empty());
    EXPECT_TRUE(report.extraInTarget.empty());
    EXPECT_TRUE(report.fieldMismatches.empty());

    // Control totals grouped per currency (never mixed!)
    ASSERT_TRUE(report.controlTotalsByCurrency.contains("EUR"));
    EXPECT_EQ(report.controlTotalsByCurrency.at("EUR").sourceCount, 2u);
    EXPECT_EQ(report.controlTotalsByCurrency.at("EUR").sourceBalanceCents, 77727773LL);
    EXPECT_TRUE(report.controlTotalsByCurrency.at("EUR").matches());

    ASSERT_TRUE(report.controlTotalsByCurrency.contains("USD"));
    EXPECT_EQ(report.controlTotalsByCurrency.at("USD").sourceCount, 4u);
    EXPECT_EQ(report.controlTotalsByCurrency.at("USD").sourceBalanceCents, 10000246450LL);
    EXPECT_TRUE(report.controlTotalsByCurrency.at("USD").matches());
}

TEST(MigrationValidatorTest, DetectsFlippedOverpunchSignInOracle)
{
    MockLedgerRepository mockRepo;
    EXPECT_CALL(mockRepo, fetchValidBranchCodes()).WillOnce(Return(std::unordered_set<uint32_t>{105}));

    // Simulate an ETL bug: VSAM had 000005000} (-500.00), Oracle got +500.00!
    oracle::OracleLedgerRow corruptedRow{
        .acctId = "ACC0000002",
        .custName = std::nullopt,   // Oracle NULL matches VSAM all-spaces
        .balanceCents = 50000,      // BUG: flipped sign!
        .currency = "EUR",
        .openDate = {1992, 12, 29},
        .closeDate = std::nullopt,
        .status = "A",
        .branchCode = 105,
    };

    EXPECT_CALL(mockRepo, fetchExistingLedgerRows())
        .WillOnce(Return(std::vector<oracle::OracleLedgerRow>{corruptedRow}));

    std::istringstream vsamInput(
        "ACC0000002                         000005000}EUR1992122900000000A00105\n");

    validator::MigrationValidator validator(mockRepo);
    const auto report = validator.validate(vsamInput);

    EXPECT_FALSE(report.passed());
    ASSERT_EQ(report.fieldMismatches.size(), 1u);
    EXPECT_EQ(report.fieldMismatches[0].fieldName, "BALANCE");
    EXPECT_EQ(report.fieldMismatches[0].expected, "-500.00");
    EXPECT_EQ(report.fieldMismatches[0].actual, "500.00");
    // Control totals also catch the 1,000.00 EUR swing:
    EXPECT_EQ(report.controlTotalsByCurrency.at("EUR").sourceBalanceCents, -50000);
    EXPECT_EQ(report.controlTotalsByCurrency.at("EUR").targetBalanceCents, 50000);
}

TEST(MigrationValidatorTest, DetectsMissingAndExtraTargetRows)
{
    // Source has ACC0000001, ACC0000002, ACC0000004
    // Target has ACC0000001, ACC0000003, ACC0000005
    // Expected: missing = [ACC0000002, ACC0000004], extra = [ACC0000003, ACC0000005]
    std::istringstream vsamInput(
        "ACC0000001JOHN COBOL               000012345AUSD1998020900000000A00101\n"
        "ACC0000002                         000005000}EUR1992122900000000A00105\n"
        "ACC0000004ALBUS PERCIVAL WULFRIC BR007777777CEUR1992122900000000A00101\n");

    std::vector<oracle::OracleLedgerRow> oracleRows{
        {"ACC0000001", "JOHN COBOL", 123451, "USD", {1998, 2, 9}, std::nullopt, "A", 101},
        {"ACC0000003", "GHOST ONE", 1000, "USD", {2000, 1, 1}, std::nullopt, "A", 101},
        {"ACC0000005", "GHOST TWO", 2000, "EUR", {2000, 1, 2}, std::nullopt, "A", 101},
    };

    MockLedgerRepository mockRepo;
    EXPECT_CALL(mockRepo, fetchValidBranchCodes())
        .WillOnce(Return(std::unordered_set<uint32_t>{101, 105}));
    EXPECT_CALL(mockRepo, fetchExistingLedgerRows())
        .WillOnce(Return(oracleRows));

    validator::MigrationValidator validator(mockRepo);
    const auto report = validator.validate(vsamInput);

    EXPECT_FALSE(report.passed());
    EXPECT_EQ(report.missingInTarget, (std::vector<std::string>{"ACC0000002", "ACC0000004"}));
    EXPECT_EQ(report.extraInTarget, (std::vector<std::string>{"ACC0000003", "ACC0000005"}));
    EXPECT_TRUE(report.fieldMismatches.empty());
}

TEST(MigrationValidatorTest, DetectsUntrimmedBlankStringInsteadOfOracleNull)
{
    std::istringstream vsamInput(
        "ACC0000002                         000005000}EUR1992122900000000A00105\n");

    // ETL loaded raw spaces instead of trimming -> Oracle stored spaces instead of NULL
    std::vector<oracle::OracleLedgerRow> oracleRows{
        {"ACC0000002", "   ", -50000, "EUR", {1992, 12, 29}, std::nullopt, "A", 105},
    };

    MockLedgerRepository mockRepo;
    EXPECT_CALL(mockRepo, fetchValidBranchCodes())
        .WillOnce(Return(std::unordered_set<uint32_t>{105}));
    EXPECT_CALL(mockRepo, fetchExistingLedgerRows())
        .WillOnce(Return(oracleRows));

    validator::MigrationValidator validator(mockRepo);
    const auto report = validator.validate(vsamInput);

    EXPECT_FALSE(report.passed());
    ASSERT_EQ(report.fieldMismatches.size(), 1u);
    EXPECT_EQ(report.fieldMismatches[0].fieldName, "CUST_NAME");
    EXPECT_EQ(report.fieldMismatches[0].expected, "NULL");
    EXPECT_EQ(report.fieldMismatches[0].actual, "   ");
}

TEST(MigrationValidatorTest, ReportsMultipleFieldMismatchesOnSameAccount)
{
    std::istringstream vsamInput(
        "ACC0000003STUART LITTLE            000000000{USD1993050519940223C00102\n");

    std::vector<oracle::OracleLedgerRow> oracleRows{
        {"ACC0000003", "STUART", 0, "EUR", {1993, 5, 6}, std::nullopt, "A", 101},
    };

    MockLedgerRepository mockRepo;
    EXPECT_CALL(mockRepo, fetchValidBranchCodes())
        .WillOnce(Return(std::unordered_set<uint32_t>{101, 102}));
    EXPECT_CALL(mockRepo, fetchExistingLedgerRows())
        .WillOnce(Return(oracleRows));

    validator::MigrationValidator validator(mockRepo);
    const auto report = validator.validate(vsamInput);

    EXPECT_FALSE(report.passed());
    ASSERT_EQ(report.fieldMismatches.size(), 6u);
    EXPECT_EQ(report.fieldMismatches[0].fieldName, "CUST_NAME");
    EXPECT_EQ(report.fieldMismatches[1].fieldName, "CURRENCY");
    EXPECT_EQ(report.fieldMismatches[2].fieldName, "OPEN_DATE");
    EXPECT_EQ(report.fieldMismatches[3].fieldName, "CLOSE_DATE");
    EXPECT_EQ(report.fieldMismatches[4].fieldName, "STATUS");
    EXPECT_EQ(report.fieldMismatches[5].fieldName, "BRANCH_CODE");
}

TEST(MigrationValidatorTest, ReportsParseErrorsAndConstraintViolationsTogether)
{
    std::istringstream vsamInput(
        "BAD_SHORT_LINE\n"
        "ACC0000001JOHN COBOL               000012345AUSD1998020900000000A00999\n");

    std::vector<oracle::OracleLedgerRow> oracleRows{
        {"ACC0000001", "JOHN COBOL", 123451, "USD", {1998, 2, 9}, std::nullopt, "A", 999},
    };

    MockLedgerRepository mockRepo;
    EXPECT_CALL(mockRepo, fetchValidBranchCodes())
        .WillOnce(Return(std::unordered_set<uint32_t>{101, 102}));
    EXPECT_CALL(mockRepo, fetchExistingLedgerRows())
        .WillOnce(Return(oracleRows));

    validator::MigrationValidator validator(mockRepo);
    const auto report = validator.validate(vsamInput);

    EXPECT_FALSE(report.passed());
    ASSERT_EQ(report.parseErrors.size(), 1u);
    EXPECT_EQ(report.parseErrors[0].lineNumber, 1u);
    ASSERT_EQ(report.constraintViolations.size(), 1u);
    EXPECT_EQ(report.constraintViolations[0].acctId, "ACC0000001");
    EXPECT_EQ(report.constraintViolations[0].violation.errorCode, oracle::ConstraintCode::FK_LEDGER_BRANCH);
}
