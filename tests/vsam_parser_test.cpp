#include <gtest/gtest.h>
#include <fstream>
#include <ostream>
#include <sstream>
#include <string>
#include "vsam/vsam_parser.hpp"

namespace
{
struct OverpunchTestCase
{
    std::string caseName;
    std::string rawBalance; // 10-byte PIC S9(8)V99 field
    int64_t expectedCents;
};

std::ostream& operator<<(std::ostream& os, const OverpunchTestCase& tc)
{
    return os << tc.caseName << " (rawBalance=\"" << tc.rawBalance << "\")";
}

struct InvalidRecordTestCase
{
    std::string caseName;
    std::string rawRecord;
    vsam::ParseErrorCode expectedCode;
};

std::ostream& operator<<(std::ostream& os, const InvalidRecordTestCase& tc)
{
    return os << tc.caseName << " (len=" << tc.rawRecord.size() << ")";
}
} // namespace

class VsamOverpunchParserTest : public ::testing::TestWithParam<OverpunchTestCase>
{
};

TEST_P(VsamOverpunchParserTest, DecodesSignedZonedDecimalBalance)
{
    const auto& tc = GetParam();
    const std::string raw =
        "ACC0000005John Doe                 " + tc.rawBalance + "USD1972010300000000A00102";
    const auto result = vsam::parseRecord(raw);
    ASSERT_TRUE(std::holds_alternative<vsam::LedgerRecord>(result));
    EXPECT_EQ(std::get<vsam::LedgerRecord>(result).balance, tc.expectedCents);
}

INSTANTIATE_TEST_SUITE_P(
    OverpunchBoundaryCases,
    VsamOverpunchParserTest,
    ::testing::Values(
        OverpunchTestCase{"PlainDigits",        "0000012345",       12345LL},
        OverpunchTestCase{"PositiveZero",       "000012300{",      123000LL},
        OverpunchTestCase{"NegativeZero",       "000012300}",     -123000LL},
        OverpunchTestCase{"NegativeZeroValue",  "000000000}",           0LL},
        OverpunchTestCase{"PositiveZeroValue",  "000000000{",           0LL},
        OverpunchTestCase{"PositiveA_Plus1",    "000012345A",      123451LL},
        OverpunchTestCase{"PositiveE_Plus5",    "000012345E",      123455LL},
        OverpunchTestCase{"NegativeJ_Minus1",   "000012345J",     -123451LL},
        OverpunchTestCase{"NegativeN_Minus5",   "000012345N",     -123455LL},
        OverpunchTestCase{"MaxPositiveI",       "999999999I",  9999999999LL},
        OverpunchTestCase{"MaxNegativeR",       "999999999R", -9999999999LL}
    ),
    [](const ::testing::TestParamInfo<OverpunchTestCase>& info) {
        return info.param.caseName;
    }
);

class VsamInvalidRecordTest : public ::testing::TestWithParam<InvalidRecordTestCase>
{
};

TEST_P(VsamInvalidRecordTest, RejectsMalformedRecordWithExpectedErrorCode)
{
    const auto& tc = GetParam();
    const auto result = vsam::parseRecord(tc.rawRecord);
    ASSERT_TRUE(std::holds_alternative<vsam::ParseError>(result))
        << "Expected ParseError for case " << tc.caseName << ", but record parsed successfully.";
    const auto& error = std::get<vsam::ParseError>(result);
    EXPECT_EQ(error.errorCode, tc.expectedCode) << "Detail: " << error.desc;
}

INSTANTIATE_TEST_SUITE_P(
    MalformedRecords,
    VsamInvalidRecordTest,
    ::testing::Values(
        InvalidRecordTestCase{
            "LengthShort69",
            "ACC4567890John Doe                0000012345EUR2022010100000000A00001",
            vsam::ParseErrorCode::InvalidRecordLength},
        InvalidRecordTestCase{
            "LengthLong71",
            "ACC4567890John Doe                  0000012345EUR2022010100000000A00001",
            vsam::ParseErrorCode::InvalidRecordLength},
        InvalidRecordTestCase{
            "BlankAccountId",
            "          John Doe                 0000012345EUR2022010100000000A00001",
            vsam::ParseErrorCode::EmptyKey},
        InvalidRecordTestCase{
            "BadOverpunchCharZ",
            "ACC4567890John Doe                 000001234ZEUR2022010100000000A00002",
            vsam::ParseErrorCode::InvalidOverpunch},
        InvalidRecordTestCase{
            "LetterInMiddleOfBalance",
            "ACC4567890John Doe                 0000001A23EUR2022010100000000A00002",
            vsam::ParseErrorCode::NonNumericField},
        InvalidRecordTestCase{
            "HighBitByteInBalance",
            "ACC4567890John Doe                 00000\xF1" "2345EUR2022010100000000A00002",
            vsam::ParseErrorCode::NonNumericField},
        InvalidRecordTestCase{
            "UnsupportedCurrencyJPY",
            "ACC4567890John Doe                 0000012345JPY2022010100000000A00002",
            vsam::ParseErrorCode::InvalidCurrency},
        InvalidRecordTestCase{
            "ZeroOpenDate",
            "ACC4567890John Doe                 0000012345EUR0000000000000000A00002",
            vsam::ParseErrorCode::InvalidDate},
        InvalidRecordTestCase{
            "ZeroYearOpenDate",
            "ACC4567890John Doe                 0000012345EUR0000010100000000A00002",
            vsam::ParseErrorCode::InvalidDate},
        InvalidRecordTestCase{
            "NonNumericYear",
            "ACC4567890John Doe                 0000012345EURABCD010100000000A00002",
            vsam::ParseErrorCode::InvalidDate},
        InvalidRecordTestCase{
            "NegativeYearSign",
            "ACC4567890John Doe                 0000012345EUR-022010100000000A00002",
            vsam::ParseErrorCode::InvalidDate},
        InvalidRecordTestCase{
            "InvalidOpenDateMonth13",
            "ACC4567890John Doe                 0000012345EUR2022130100000000A00002",
            vsam::ParseErrorCode::InvalidDate},
        InvalidRecordTestCase{
            "InvalidOpenDateDay32",
            "ACC4567890John Doe                 0000012345EUR2022013200000000A00002",
            vsam::ParseErrorCode::InvalidDate},
        InvalidRecordTestCase{
            "InvalidFeb30LeapYear",
            "ACC4567890John Doe                 0000012345EUR2024023000000000A00002",
            vsam::ParseErrorCode::InvalidDate},
        InvalidRecordTestCase{
            "InvalidFeb29NonLeapYear",
            "ACC4567890John Doe                 0000012345EUR2026022900000000A00002",
            vsam::ParseErrorCode::InvalidDate},
        InvalidRecordTestCase{
            "InvalidCloseDateFeb29NonLeapYear",
            "ACC4567890John Doe                 0000012345EUR2022010120230229C00002",
            vsam::ParseErrorCode::InvalidDate},
        InvalidRecordTestCase{
            "InvalidStatusX",
            "ACC4567890John Doe                 0000012345EUR2022010100000000X00002",
            vsam::ParseErrorCode::InvalidStatus},
        InvalidRecordTestCase{
            "NonNumericBranchCode",
            "ACC4567890John Doe                 0000012345EUR2022010100000000A00X02",
            vsam::ParseErrorCode::NonNumericField}
    ),
    [](const ::testing::TestParamInfo<InvalidRecordTestCase>& info) {
        return info.param.caseName;
    }
);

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
    EXPECT_EQ(result.records.size(), 3u);
    EXPECT_TRUE(result.errors.empty());
}

TEST(VsamDatasetParserTest, HandlesWindowsCrlfEndings)
{
    auto input = std::istringstream("ACC0000001John Doe                 0000012345EUR2022010100000000A00001\r\n"
                                    "ACC0000002Jane Smith               0000023456USD2022010200000000A00002\r\n"
                                    "ACC0000003Alice Johnson            0000034567GBP2022010300000000A00003\r\n");
    auto result = vsam::parseDataset(input);
    EXPECT_EQ(result.records.size(), 3u);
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
