#include <gtest/gtest.h>
#include "vsam/vsam_parser.hpp"
#include <sstream>
#include <fstream>

namespace
{
void expectParseError(std::string_view raw, vsam::ParseErrorCode expectedCode)
{
    auto result = vsam::parseRecord(raw);
    ASSERT_TRUE(std::holds_alternative<vsam::ParseError>(result))
        << "Expected ParseError, but record parsed successfully.";
    const auto& error = std::get<vsam::ParseError>(result);
    EXPECT_EQ(error.errorCode, expectedCode) << "Detail: " << error.desc;
}
} // namespace

TEST(VsamParserTest, ParseValidRecordActiveAccount)
{
    std::string validRecord = "ACC4567890John Doe                 0000012345EUR2022010100000000A00001";
    auto result = vsam::parseRecord(validRecord);
    ASSERT_TRUE(std::holds_alternative<vsam::LedgerRecord>(result));
    const auto& record = std::get<vsam::LedgerRecord>(result);
    EXPECT_EQ(record.accountId, "ACC4567890");
    EXPECT_EQ(record.custName, "John Doe");
    EXPECT_EQ(record.balance, 12345);
    EXPECT_EQ(record.currency, vsam::Currency::EUR);
    EXPECT_EQ(record.openDate, (vsam::Date{2022, 1, 1}));
    EXPECT_FALSE(record.closeDate.has_value());
    EXPECT_EQ(record.accountStatus, vsam::AccountStatus::Active);
    EXPECT_EQ(record.branchCode, 1u);
}

TEST(VsamParserTest, ParseValidRecordClosedAccount)
{
    std::string validRecord = "ACC4567890John Doe                 0000012345EUR2022010120221231C00001";
    auto result = vsam::parseRecord(validRecord);
    ASSERT_TRUE(std::holds_alternative<vsam::LedgerRecord>(result));
    const auto& record = std::get<vsam::LedgerRecord>(result);
    EXPECT_EQ(record.openDate, (vsam::Date{2022, 1, 1}));
    ASSERT_TRUE(record.closeDate.has_value());
    EXPECT_EQ(*record.closeDate, (vsam::Date{2022, 12, 31}));
    EXPECT_EQ(record.accountStatus, vsam::AccountStatus::Closed);
}

TEST(VsamParserTest, ParseValidRecordSuspendedAccount)
{
    std::string validRecord = "ACC4567890John Doe                 0000012345GBP2022010100000000S99999";
    auto result = vsam::parseRecord(validRecord);
    ASSERT_TRUE(std::holds_alternative<vsam::LedgerRecord>(result));
    const auto& record = std::get<vsam::LedgerRecord>(result);
    EXPECT_EQ(record.currency, vsam::Currency::GBP);
    EXPECT_FALSE(record.closeDate.has_value());
    EXPECT_EQ(record.accountStatus, vsam::AccountStatus::Suspended);
    EXPECT_EQ(record.branchCode, 99999u);
}

TEST(VsamParserTest, ParseValidRecordPositiveZeroOverpunch)
{
    // 000012300{ -> last char '{' is +0, so 123000 cents (+1230.00)
    std::string validRecord = "ACC0000005John Doe                 000012300{USD1972010300000000A00102";
    auto result = vsam::parseRecord(validRecord);
    ASSERT_TRUE(std::holds_alternative<vsam::LedgerRecord>(result));
    EXPECT_EQ(std::get<vsam::LedgerRecord>(result).balance, 123000);
}

TEST(VsamParserTest, ParseValidRecordNegativeZeroOverpunch)
{
    // 000012300} -> last char '}' is -0, so -123000 cents (-1230.00)
    std::string validRecord = "ACC0000005John Doe                 000012300}USD1972010300000000A00102";
    auto result = vsam::parseRecord(validRecord);
    ASSERT_TRUE(std::holds_alternative<vsam::LedgerRecord>(result));
    EXPECT_EQ(std::get<vsam::LedgerRecord>(result).balance, -123000);
}

TEST(VsamParserTest, ParseValidRecordPositiveLetterOverpunch)
{
    // 000012345A -> last char 'A' is +1, so 123451 cents (+1234.51)
    std::string validRecord = "ACC0000005John Doe                 000012345AUSD1972010300000000A00102";
    auto result = vsam::parseRecord(validRecord);
    ASSERT_TRUE(std::holds_alternative<vsam::LedgerRecord>(result));
    EXPECT_EQ(std::get<vsam::LedgerRecord>(result).balance, 123451);
}

TEST(VsamParserTest, ParseValidRecordNegativeLetterOverpunch)
{
    // 000012345J -> last char 'J' is -1, so -123451 cents (-1234.51)
    std::string validRecord = "ACC0000005John Doe                 000012345JUSD1972010300000000A00102";
    auto result = vsam::parseRecord(validRecord);
    ASSERT_TRUE(std::holds_alternative<vsam::LedgerRecord>(result));
    EXPECT_EQ(std::get<vsam::LedgerRecord>(result).balance, -123451);
}

TEST(VsamParserTest, ParseValidRecordWithNegativeZeroBalance)
{
    std::string validRecord = "ACC0000005John Doe                 000000000}USD1972010300000000A00102";
    auto result = vsam::parseRecord(validRecord);
    ASSERT_TRUE(std::holds_alternative<vsam::LedgerRecord>(result));
    EXPECT_EQ(std::get<vsam::LedgerRecord>(result).balance, 0);
}

TEST(VsamParserTest, ParseValidRecordMaximumPositiveOverpunch)
{
    std::string validRecord = "ACC0000005John Doe                 999999999IUSD1972010300000000A00102";
    auto result = vsam::parseRecord(validRecord);
    ASSERT_TRUE(std::holds_alternative<vsam::LedgerRecord>(result));
    EXPECT_EQ(std::get<vsam::LedgerRecord>(result).balance, 9999999999LL);
}

TEST(VsamParserTest, ParseValidRecordMaximumNegativeOverpunch)
{
    std::string validRecord = "ACC0000005John Doe                 999999999RUSD1972010300000000A00102";
    auto result = vsam::parseRecord(validRecord);
    ASSERT_TRUE(std::holds_alternative<vsam::LedgerRecord>(result));
    EXPECT_EQ(std::get<vsam::LedgerRecord>(result).balance, -9999999999LL);
}

TEST(VsamParserTest, ParseValidRecordWithEmptyCustomerName)
{
    std::string validRecord = "ACC4567890                         0000012345EUR2022010100000000A00001";
    auto result = vsam::parseRecord(validRecord);
    ASSERT_TRUE(std::holds_alternative<vsam::LedgerRecord>(result));
    EXPECT_EQ(std::get<vsam::LedgerRecord>(result).custName, "");
}

TEST(VsamParserTest, ParseValidRecordWithFullCustomerName)
{
    std::string validRecord = "ACC4567890ABCDEFGHIJKLMNOPQRSTUVWXY0000012345EUR2022010100000000A00001";
    auto result = vsam::parseRecord(validRecord);
    ASSERT_TRUE(std::holds_alternative<vsam::LedgerRecord>(result));
    EXPECT_EQ(std::get<vsam::LedgerRecord>(result).custName, "ABCDEFGHIJKLMNOPQRSTUVWXY");
}

TEST(VsamParserTest, ParseValidRecordFebruaryLeapYear)
{
    std::string validRecord = "ACC4567890John Doe                 0000012345EUR2024022900000000A00002";
    auto result = vsam::parseRecord(validRecord);
    ASSERT_TRUE(std::holds_alternative<vsam::LedgerRecord>(result));
    EXPECT_EQ(std::get<vsam::LedgerRecord>(result).openDate, (vsam::Date{2024, 2, 29}));
}

TEST(VsamParserTest, ParseInvalidRecordLengthShort)
{
    std::string invalidRecord = "ACC4567890John Doe                0000012345EUR2022010100000000A00001"; // 69 chars
    expectParseError(invalidRecord, vsam::ParseErrorCode::InvalidRecordLength);
}

TEST(VsamParserTest, ParseInvalidRecordLengthLong)
{
    std::string invalidRecord = "ACC4567890John Doe                  0000012345EUR2022010100000000A00001"; // 71 chars
    expectParseError(invalidRecord, vsam::ParseErrorCode::InvalidRecordLength);
}

TEST(VsamParserTest, ParseInvalidRecordBlankAccountId)
{
    std::string invalidRecord = "          John Doe                 0000012345EUR2022010100000000A00001";
    expectParseError(invalidRecord, vsam::ParseErrorCode::EmptyKey);
}

TEST(VsamParserTest, ParseInvalidRecordBadOverpunch)
{
    std::string invalidRecord = "ACC4567890John Doe                 000001234ZEUR2022010100000000A00002";
    expectParseError(invalidRecord, vsam::ParseErrorCode::InvalidOverpunch);
}

TEST(VsamParserTest, ParseInvalidRecordLetterInMiddleOfBalance)
{
    std::string invalidRecord = "ACC4567890John Doe                 0000001A23EUR2022010100000000A00002";
    expectParseError(invalidRecord, vsam::ParseErrorCode::NonNumericField);
}

TEST(VsamParserTest, ParseInvalidRecordHighBitByteInBalance)
{
    std::string invalidRecord = "ACC4567890John Doe                 00000\xF1" "2345EUR2022010100000000A00002";
    expectParseError(invalidRecord, vsam::ParseErrorCode::NonNumericField);
}

TEST(VsamParserTest, ParseInvalidRecordBadCurrency)
{
    std::string invalidRecord = "ACC4567890John Doe                 0000012345JPY2022010100000000A00002";
    expectParseError(invalidRecord, vsam::ParseErrorCode::InvalidCurrency);
}

TEST(VsamParserTest, ParseInvalidRecordZeroOpenDate)
{
    std::string invalidRecord = "ACC4567890John Doe                 0000012345EUR0000000000000000A00002";
    expectParseError(invalidRecord, vsam::ParseErrorCode::InvalidDate);
}

TEST(VsamParserTest, ParseInvalidRecordZeroYearOpenDate)
{
    std::string invalidRecord = "ACC4567890John Doe                 0000012345EUR0000010100000000A00002";
    expectParseError(invalidRecord, vsam::ParseErrorCode::InvalidDate);
}

TEST(VsamParserTest, ParseInvalidRecordNonNumericYear)
{
    std::string invalidRecord = "ACC4567890John Doe                 0000012345EURABCD010100000000A00002";
    expectParseError(invalidRecord, vsam::ParseErrorCode::InvalidDate);
}

TEST(VsamParserTest, ParseInvalidRecordNegativeYearSign)
{
    std::string invalidRecord = "ACC4567890John Doe                 0000012345EUR-022010100000000A00002";
    expectParseError(invalidRecord, vsam::ParseErrorCode::InvalidDate);
}

TEST(VsamParserTest, ParseInvalidRecordBadOpenDateMonth)
{
    std::string invalidRecord = "ACC4567890John Doe                 0000012345EUR2022130100000000A00002";
    expectParseError(invalidRecord, vsam::ParseErrorCode::InvalidDate);
}

TEST(VsamParserTest, ParseInvalidRecordBadOpenDateDay)
{
    std::string invalidRecord = "ACC4567890John Doe                 0000012345EUR2022013200000000A00002";
    expectParseError(invalidRecord, vsam::ParseErrorCode::InvalidDate);
}

TEST(VsamParserTest, ParseInvalidRecordBadFebruaryDateLeapYear)
{
    std::string invalidRecord = "ACC4567890John Doe                 0000012345EUR2024023000000000A00002";
    expectParseError(invalidRecord, vsam::ParseErrorCode::InvalidDate);
}

TEST(VsamParserTest, ParseInvalidRecordBadFebruaryDateNonLeapYear)
{
    std::string invalidRecord = "ACC4567890John Doe                 0000012345EUR2026022900000000A00002";
    expectParseError(invalidRecord, vsam::ParseErrorCode::InvalidDate);
}

TEST(VsamParserTest, ParseInvalidRecordBadCloseDate)
{
    std::string invalidRecord = "ACC4567890John Doe                 0000012345EUR2022010120230229C00002";
    expectParseError(invalidRecord, vsam::ParseErrorCode::InvalidDate);
}

TEST(VsamParserTest, ParseInvalidRecordInvalidStatus)
{
    std::string invalidRecord = "ACC4567890John Doe                 0000012345EUR2022010100000000X00002";
    expectParseError(invalidRecord, vsam::ParseErrorCode::InvalidStatus);
}

TEST(VsamParserTest, ParseInvalidRecordNonNumericBranchCode)
{
    std::string invalidRecord = "ACC4567890John Doe                 0000012345EUR2022010100000000A00X02";
    expectParseError(invalidRecord, vsam::ParseErrorCode::NonNumericField);
}




TEST(VsamDatasetParserTest, EmptyInput)
{
    std::istringstream input("");
    auto result = vsam::parseDataset(input);
    EXPECT_TRUE(result.records.empty());
    EXPECT_TRUE(result.errors.empty());
}

TEST(VsamDatasetParserTest, LoadSampleValidDatFile)
{
    auto input = std::ifstream(std::string(TEST_DATA_DIR) + "/customer_ledger_valid.dat");
    ASSERT_TRUE(input.is_open());
    auto result = vsam::parseDataset(input);
    ASSERT_EQ(result.records.size(), 6u);
    EXPECT_TRUE(result.errors.empty());
    EXPECT_EQ(result.records[0].accountId, "ACC0000001");
    EXPECT_EQ(result.records[0].balance, 123451);
    EXPECT_EQ(result.records[1].custName, "");
    EXPECT_EQ(result.records[1].balance, -50000);
    EXPECT_EQ(result.records[2].currency, vsam::Currency::USD);
    EXPECT_EQ(result.records[3].openDate, (vsam::Date{1992, 12, 29}));
    EXPECT_EQ(result.records[4].closeDate, std::nullopt);
    EXPECT_EQ(result.records[5].accountStatus, vsam::AccountStatus::Suspended);
    EXPECT_EQ(result.records[5].balance, 9999999999LL);
    EXPECT_EQ(result.records[5].branchCode, 102u);
}

TEST(VsamDatasetParserTest, MultipleValidSortedRecords)
{
    auto input = std::istringstream("ACC0000001John Doe                 0000012345EUR2022010100000000A00001\n"
                                    "ACC0000002Jane Smith               0000023456USD2022010200000000A00002\n"
                                    "ACC0000003Alice Johnson            0000034567GBP2022010300000000A00003\n");
    auto result = vsam::parseDataset(input);
    EXPECT_EQ(result.records.size(), 3);
    EXPECT_TRUE(result.errors.empty());
}

TEST(VsamDatasetParserTest, HandlesWindowsCrlfEndings)
{
    auto input = std::istringstream("ACC0000001John Doe                 0000012345EUR2022010100000000A00001\r\n"
                                    "ACC0000002Jane Smith               0000023456USD2022010200000000A00002\r\n"
                                    "ACC0000003Alice Johnson            0000034567GBP2022010300000000A00003\r\n");
    auto result = vsam::parseDataset(input);
    EXPECT_EQ(result.records.size(), 3);
    EXPECT_TRUE(result.errors.empty());
}

TEST(VsamDatasetParserTest, RejectsDuplicateKey)
{
    auto input = std::istringstream("ACC0000001John Doe                 0000012345EUR2022010100000000A00001\n"
                                    "ACC0000001Jane Smith               0000023456USD2022010200000000A00002\n"
                                    "ACC0000002Alice Johnson            0000034567GBP2022010300000000A00003\n");
    auto result = vsam::parseDataset(input);
    ASSERT_EQ(result.records.size(), 2u);
    ASSERT_EQ(result.errors.size(), 1u);
    EXPECT_EQ(result.errors[0].error.errorCode, vsam::ParseErrorCode::DuplicateKey);
    EXPECT_EQ(result.errors[0].lineNumber, 2u);
}

TEST(VsamDatasetParserTest, RejectsUnsortedKeys)
{
    auto input = std::istringstream("ACC0000002Jane Smith               0000023456USD2022010200000000A00002\n"
                                    "ACC0000001John Doe                 0000012345EUR2022010100000000A00001\n"
                                    "ACC0000003Alice Johnson            0000034567GBP2022010300000000A00003\n");
    auto result = vsam::parseDataset(input);
    ASSERT_EQ(result.records.size(), 2u);
    EXPECT_EQ(result.records[0].accountId, "ACC0000002");
    EXPECT_EQ(result.records[1].accountId, "ACC0000003");
    ASSERT_EQ(result.errors.size(), 1u);
    EXPECT_EQ(result.errors[0].error.errorCode, vsam::ParseErrorCode::UnsortedKey);
    EXPECT_EQ(result.errors[0].lineNumber, 2u);
}

TEST(VsamDatasetParserTest, ContinuesAfterBadLinesAndReportsLineNumbers)
{
    auto input = std::istringstream("ACC0000001John Doe                 0000012345EUR2022010100000000A00001\n"
                                    "TOO_SHORT_RECORD\n"
                                    "ACC0000002Jane Smith               0000023456USD2022010200000000A00002\n"
                                    "ACC0000003Alice Johnson            0000034567JPY2022010300000000A00003\n");
    auto result = vsam::parseDataset(input);
    ASSERT_EQ(result.records.size(), 2u);
    EXPECT_EQ(result.records[0].accountId, "ACC0000001");
    EXPECT_EQ(result.records[1].accountId, "ACC0000002");
    ASSERT_EQ(result.errors.size(), 2u);
    EXPECT_EQ(result.errors[0].lineNumber, 2u);
    EXPECT_EQ(result.errors[0].error.errorCode, vsam::ParseErrorCode::InvalidRecordLength);
    EXPECT_EQ(result.errors[1].lineNumber, 4u);
    EXPECT_EQ(result.errors[1].error.errorCode, vsam::ParseErrorCode::InvalidCurrency);
}
