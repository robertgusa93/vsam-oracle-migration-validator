#include <gtest/gtest.h>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include "oracle/csv_ledger_repository.hpp"
#include "validator/migration_validator.hpp"

namespace
{
class TempCsvFile
{
public:
    TempCsvFile(const std::string& name, const std::string& content)
        : path_(std::filesystem::temp_directory_path() / ("vsam_test_" + name))
    {
        std::ofstream out(path_, std::ios::binary);
        out << content;
    }

    ~TempCsvFile()
    {
        std::error_code ec;
        std::filesystem::remove(path_, ec);
    }

    std::string path() const { return path_.string(); }

private:
    std::filesystem::path path_;
};
} // namespace

TEST(CsvLedgerRepositoryTest, ReconcilesCleanOracleSnapshotEndToEnd)
{
    const std::string dataDir = TEST_DATA_DIR;
    oracle::CsvLedgerRepository repo(
        dataDir + "/oracle_branches.csv",
        dataDir + "/oracle_ledger_valid.csv");

    std::ifstream vsamFile(dataDir + "/customer_ledger_valid.dat");
    ASSERT_TRUE(vsamFile.is_open());

    validator::MigrationValidator validator(repo);
    const auto report = validator.validate(vsamFile);

    EXPECT_TRUE(report.passed());
    EXPECT_EQ(report.sourceRecordCount, 6u);
    EXPECT_EQ(report.targetRecordCount, 6u);
    EXPECT_TRUE(report.controlTotalsByCurrency.at("EUR").matches());
    EXPECT_TRUE(report.controlTotalsByCurrency.at("USD").matches());
}

TEST(CsvLedgerRepositoryTest, DetectsAllSeededDiscrepanciesInCorruptedSnapshot)
{
    const std::string dataDir = TEST_DATA_DIR;
    oracle::CsvLedgerRepository repo(
        dataDir + "/oracle_branches.csv",
        dataDir + "/oracle_ledger_corrupted.csv");

    std::ifstream vsamFile(dataDir + "/customer_ledger_valid.dat");
    ASSERT_TRUE(vsamFile.is_open());

    validator::MigrationValidator validator(repo);
    const auto report = validator.validate(vsamFile);

    EXPECT_FALSE(report.passed());
    EXPECT_EQ(report.missingInTarget, (std::vector<std::string>{"ACC0000004"}));
    EXPECT_EQ(report.extraInTarget, (std::vector<std::string>{"ACC0000099"}));
    ASSERT_EQ(report.fieldMismatches.size(), 3u);
    // ACC0000002: untrimmed spaces + flipped sign; ACC0000005: 10x balance loss
    EXPECT_EQ(report.fieldMismatches[0].acctId, "ACC0000002");
    EXPECT_EQ(report.fieldMismatches[0].fieldName, "CUST_NAME");
    EXPECT_EQ(report.fieldMismatches[1].acctId, "ACC0000002");
    EXPECT_EQ(report.fieldMismatches[1].fieldName, "BALANCE");
    EXPECT_EQ(report.fieldMismatches[2].acctId, "ACC0000005");
    EXPECT_EQ(report.fieldMismatches[2].fieldName, "BALANCE");
    EXPECT_FALSE(report.controlTotalsByCurrency.at("EUR").matches());
    EXPECT_FALSE(report.controlTotalsByCurrency.at("USD").matches());
}

TEST(CsvLedgerRepositoryTest, ThrowsWhenCsvFileDoesNotExist)
{
    oracle::CsvLedgerRepository repo("/nonexistent/branches.csv", "/nonexistent/ledger.csv");
    EXPECT_THROW(repo.fetchValidBranchCodes(), std::runtime_error);
    EXPECT_THROW(repo.fetchExistingLedgerRows(), std::runtime_error);
}

TEST(CsvLedgerRepositoryTest, ParsesDecimalVariationsAndCrlfLineEndings)
{
    TempCsvFile branches("branches_crlf.csv",
        "BRANCH_CODE,BRANCH_NAME,COUNTRY_CODE\r\n"
        "101,Paris Branch,FR\r\n"
        "\r\n");

    // Oracle exports can drop trailing decimal zeros ("42", "10.5") or emit sub-unit negatives ("-0.05")
    TempCsvFile ledger("ledger_decimals.csv",
        "ACCT_ID,CUST_NAME,BALANCE,CURRENCY,OPEN_DATE,CLOSE_DATE,STATUS,BRANCH_CODE\r\n"
        "ACC0000001,INTEGER BAL,42,EUR,2022-01-01,,A,101\r\n"
        "ACC0000002,ONE DECIMAL,10.5,USD,2022-01-02,,A,101\r\n"
        "ACC0000003,SUB UNIT NEG,-0.05,GBP,2022-01-03,,A,101\r\n"
        "ACC0000004,EXPLICIT PLUS,+0.01,EUR,2022-01-04,,A,101\r\n"
        "\r\n");

    oracle::CsvLedgerRepository repo(branches.path(), ledger.path());

    const auto branchCodes = repo.fetchValidBranchCodes();
    EXPECT_EQ(branchCodes, (std::unordered_set<uint32_t>{101}));

    const auto rows = repo.fetchExistingLedgerRows();
    ASSERT_EQ(rows.size(), 4u);
    EXPECT_EQ(rows[0].balanceCents, 4200);
    EXPECT_EQ(rows[1].balanceCents, 1050);
    EXPECT_EQ(rows[2].balanceCents, -5);
    EXPECT_EQ(rows[3].balanceCents, 1);
}

TEST(CsvLedgerRepositoryTest, HandlesHeaderOnlyEmptyCsvFiles)
{
    TempCsvFile branches("branches_empty.csv", "BRANCH_CODE,BRANCH_NAME,COUNTRY_CODE\n");
    TempCsvFile ledger("ledger_empty.csv", "ACCT_ID,CUST_NAME,BALANCE,CURRENCY,OPEN_DATE,CLOSE_DATE,STATUS,BRANCH_CODE\n");

    oracle::CsvLedgerRepository repo(branches.path(), ledger.path());
    EXPECT_TRUE(repo.fetchValidBranchCodes().empty());
    EXPECT_TRUE(repo.fetchExistingLedgerRows().empty());
}

TEST(CsvLedgerRepositoryTest, RejectsMalformedCsvRows)
{
    TempCsvFile validBranches("branches_ok.csv", "BRANCH_CODE,BRANCH_NAME,COUNTRY_CODE\n101,Paris,FR\n");

    // 1. Wrong column count (only 7 columns)
    TempCsvFile badColCount("ledger_bad_cols.csv",
        "ACCT_ID,CUST_NAME,BALANCE,CURRENCY,OPEN_DATE,CLOSE_DATE,STATUS,BRANCH_CODE\n"
        "ACC0000001,JOHN,10.00,EUR,2022-01-01,,A\n");
    EXPECT_THROW(
        oracle::CsvLedgerRepository(validBranches.path(), badColCount.path()).fetchExistingLedgerRows(),
        std::runtime_error);

    // 2. Excess decimal precision (>2 decimal places violates NUMBER(10,2))
    TempCsvFile badPrecision("ledger_bad_prec.csv",
        "ACCT_ID,CUST_NAME,BALANCE,CURRENCY,OPEN_DATE,CLOSE_DATE,STATUS,BRANCH_CODE\n"
        "ACC0000001,JOHN,12.345,EUR,2022-01-01,,A,101\n");
    EXPECT_THROW(
        oracle::CsvLedgerRepository(validBranches.path(), badPrecision.path()).fetchExistingLedgerRows(),
        std::runtime_error);

    // 3. Non-ISO Oracle date format (e.g. DD/MM/YYYY or slashes)
    TempCsvFile badDate("ledger_bad_date.csv",
        "ACCT_ID,CUST_NAME,BALANCE,CURRENCY,OPEN_DATE,CLOSE_DATE,STATUS,BRANCH_CODE\n"
        "ACC0000001,JOHN,12.34,EUR,1998/02/09,,A,101\n");
    EXPECT_THROW(
        oracle::CsvLedgerRepository(validBranches.path(), badDate.path()).fetchExistingLedgerRows(),
        std::runtime_error);

    // 4. Non-numeric branch code in BRANCHES CSV
    TempCsvFile badBranch("branches_bad.csv",
        "BRANCH_CODE,BRANCH_NAME,COUNTRY_CODE\n"
        "ABC,Broken Branch,FR\n");
    EXPECT_THROW(
        oracle::CsvLedgerRepository(badBranch.path(), badColCount.path()).fetchValidBranchCodes(),
        std::runtime_error);

    // 5. Adversarial oversized balance that would overflow int64_t cents
    TempCsvFile overflowBal("ledger_overflow.csv",
        "ACCT_ID,CUST_NAME,BALANCE,CURRENCY,OPEN_DATE,CLOSE_DATE,STATUS,BRANCH_CODE\n"
        "ACC0000001,JOHN,99999999999999999.99,EUR,2022-01-01,,A,101\n");
    EXPECT_THROW(
        oracle::CsvLedgerRepository(validBranches.path(), overflowBal.path()).fetchExistingLedgerRows(),
        std::runtime_error);
}

