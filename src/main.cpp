#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>

#include "oracle/csv_ledger_repository.hpp"
#include "oracle/migration_transformer.hpp"
#include "validator/migration_validator.hpp"
#include "vsam/vsam_parser.hpp"

namespace
{
std::string escapeJson(std::string_view input)
{
    std::string out;
    out.reserve(input.size() + 8);
    for (unsigned char c : input)
    {
        switch (c)
        {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20)
                {
                    std::ostringstream hex;
                    hex << "\\u" << std::hex << std::setw(4) << std::setfill('0') << static_cast<int>(c);
                    out += hex.str();
                }
                else
                {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

std::string jsonString(std::string_view value)
{
    return "\"" + escapeJson(value) + "\"";
}

std::string formatIsoDate(const vsam::Date& d)
{
    std::ostringstream oss;
    oss << std::setfill('0')
        << std::setw(4) << d.year << '-'
        << std::setw(2) << d.month << '-'
        << std::setw(2) << d.day;
    return oss.str();
}

std::string_view parseErrorCodeName(vsam::ParseErrorCode code)
{
    switch (code)
    {
        case vsam::ParseErrorCode::InvalidRecordLength: return "InvalidRecordLength";
        case vsam::ParseErrorCode::InvalidOverpunch:    return "InvalidOverpunch";
        case vsam::ParseErrorCode::NonNumericField:     return "NonNumericField";
        case vsam::ParseErrorCode::InvalidDate:         return "InvalidDate";
        case vsam::ParseErrorCode::InvalidStatus:       return "InvalidStatus";
        case vsam::ParseErrorCode::InvalidCurrency:     return "InvalidCurrency";
        case vsam::ParseErrorCode::DuplicateKey:        return "DuplicateKey";
        case vsam::ParseErrorCode::UnsortedKey:         return "UnsortedKey";
        case vsam::ParseErrorCode::EmptyKey:            return "EmptyKey";
    }
    return "Unknown";
}

std::string_view constraintCodeName(oracle::ConstraintCode code)
{
    switch (code)
    {
        case oracle::ConstraintCode::CHK_LEDGER_CLOSE_DATE:   return "CHK_LEDGER_CLOSE_DATE";
        case oracle::ConstraintCode::CHK_LEDGER_STATUS_CLOSE: return "CHK_LEDGER_STATUS_CLOSE";
        case oracle::ConstraintCode::FK_LEDGER_BRANCH:        return "FK_LEDGER_BRANCH";
    }
    return "UNKNOWN_CONSTRAINT";
}

std::string_view currencyName(vsam::Currency c)
{
    switch (c)
    {
        case vsam::Currency::EUR: return "EUR";
        case vsam::Currency::USD: return "USD";
        case vsam::Currency::GBP: return "GBP";
    }
    return "UNKNOWN";
}

std::string_view statusName(vsam::AccountStatus s)
{
    switch (s)
    {
        case vsam::AccountStatus::Active:    return "Active";
        case vsam::AccountStatus::Closed:    return "Closed";
        case vsam::AccountStatus::Suspended: return "Suspended";
    }
    return "Unknown";
}

void printParseResultJson(const vsam::ParseResult& result)
{
    if (const auto* record = std::get_if<vsam::LedgerRecord>(&result))
    {
        const auto oracleRow = oracle::toOracleRow(*record);
        std::cout << "{\n"
                  << "  \"ok\": true,\n"
                  << "  \"record\": {\n"
                  << "    \"accountId\": " << jsonString(record->accountId) << ",\n"
                  << "    \"custName\": " << jsonString(record->custName) << ",\n"
                  << "    \"oracleCustName\": "
                  << (oracleRow.custName.has_value() ? jsonString(*oracleRow.custName) : "null") << ",\n"
                  << "    \"balanceCents\": " << record->balance << ",\n"
                  << "    \"balanceDecimal\": " << jsonString(oracle::formatOracleDecimal(record->balance)) << ",\n"
                  << "    \"currency\": " << jsonString(currencyName(record->currency)) << ",\n"
                  << "    \"openDate\": " << jsonString(formatIsoDate(record->openDate)) << ",\n"
                  << "    \"closeDate\": "
                  << (record->closeDate.has_value() ? jsonString(formatIsoDate(*record->closeDate)) : "null") << ",\n"
                  << "    \"status\": " << jsonString(statusName(record->accountStatus)) << ",\n"
                  << "    \"oracleStatus\": " << jsonString(oracleRow.status) << ",\n"
                  << "    \"branchCode\": " << record->branchCode << "\n"
                  << "  }\n"
                  << "}\n";
    }
    else
    {
        const auto& error = std::get<vsam::ParseError>(result);
        std::cout << "{\n"
                  << "  \"ok\": false,\n"
                  << "  \"error\": {\n"
                  << "    \"code\": " << jsonString(parseErrorCodeName(error.errorCode)) << ",\n"
                  << "    \"detail\": " << jsonString(error.desc) << "\n"
                  << "  }\n"
                  << "}\n";
    }
}

void printMigrationReportJson(const validator::MigrationReport& report)
{
    std::cout << "{\n"
              << "  \"passed\": " << (report.passed() ? "true" : "false") << ",\n"
              << "  \"sourceRecordCount\": " << report.sourceRecordCount << ",\n"
              << "  \"targetRecordCount\": " << report.targetRecordCount << ",\n";

    // parseErrors
    std::cout << "  \"parseErrors\": [";
    for (std::size_t i = 0; i < report.parseErrors.size(); ++i)
    {
        const auto& e = report.parseErrors[i];
        std::cout << (i == 0 ? "\n" : ",\n")
                  << "    {\"line\": " << e.lineNumber
                  << ", \"code\": " << jsonString(parseErrorCodeName(e.error.errorCode))
                  << ", \"detail\": " << jsonString(e.error.desc) << "}";
    }
    std::cout << (report.parseErrors.empty() ? "],\n" : "\n  ],\n");

    // constraintViolations
    std::cout << "  \"constraintViolations\": [";
    for (std::size_t i = 0; i < report.constraintViolations.size(); ++i)
    {
        const auto& v = report.constraintViolations[i];
        std::cout << (i == 0 ? "\n" : ",\n")
                  << "    {\"acctId\": " << jsonString(v.acctId)
                  << ", \"constraint\": " << jsonString(constraintCodeName(v.violation.errorCode))
                  << ", \"detail\": " << jsonString(v.violation.detail) << "}";
    }
    std::cout << (report.constraintViolations.empty() ? "],\n" : "\n  ],\n");

    // missingInTarget
    std::cout << "  \"missingInTarget\": [";
    for (std::size_t i = 0; i < report.missingInTarget.size(); ++i)
    {
        std::cout << (i == 0 ? "" : ", ") << jsonString(report.missingInTarget[i]);
    }
    std::cout << "],\n";

    // extraInTarget
    std::cout << "  \"extraInTarget\": [";
    for (std::size_t i = 0; i < report.extraInTarget.size(); ++i)
    {
        std::cout << (i == 0 ? "" : ", ") << jsonString(report.extraInTarget[i]);
    }
    std::cout << "],\n";

    // fieldMismatches
    std::cout << "  \"fieldMismatches\": [";
    for (std::size_t i = 0; i < report.fieldMismatches.size(); ++i)
    {
        const auto& m = report.fieldMismatches[i];
        std::cout << (i == 0 ? "\n" : ",\n")
                  << "    {\"acctId\": " << jsonString(m.acctId)
                  << ", \"field\": " << jsonString(m.fieldName)
                  << ", \"expected\": " << jsonString(m.expected)
                  << ", \"actual\": " << jsonString(m.actual) << "}";
    }
    std::cout << (report.fieldMismatches.empty() ? "],\n" : "\n  ],\n");

    // controlTotalsByCurrency
    std::cout << "  \"controlTotalsByCurrency\": {";
    bool firstCurrency = true;
    for (const auto& [currency, total] : report.controlTotalsByCurrency)
    {
        std::cout << (firstCurrency ? "\n" : ",\n")
                  << "    " << jsonString(currency) << ": {"
                  << "\"sourceCount\": " << total.sourceCount
                  << ", \"targetCount\": " << total.targetCount
                  << ", \"sourceBalance\": " << jsonString(oracle::formatOracleDecimal(total.sourceBalanceCents))
                  << ", \"targetBalance\": " << jsonString(oracle::formatOracleDecimal(total.targetBalanceCents))
                  << ", \"matches\": " << (total.matches() ? "true" : "false")
                  << "}";
        firstCurrency = false;
    }
    std::cout << (report.controlTotalsByCurrency.empty() ? "}\n" : "\n  }\n");
    std::cout << "}\n";
}

void printUsage(std::ostream& os)
{
    os << "Usage:\n"
       << "  vsam_validator --parse-line <70-byte-record>\n"
       << "  vsam_validator --vsam <file.dat> --branches <branches.csv> --oracle <ledger.csv>\n";
}
} // namespace

int main(int argc, char** argv)
{
    bool hasParseLine = false;
    std::string_view parseLine;
    std::string vsamPath;
    std::string branchesPath;
    std::string oraclePath;

    for (int i = 1; i < argc; ++i)
    {
        std::string_view arg = argv[i];
        if (arg == "--parse-line" && i + 1 < argc)
        {
            hasParseLine = true;
            parseLine = argv[++i];
        }
        else if (arg == "--vsam" && i + 1 < argc)
        {
            vsamPath = argv[++i];
        }
        else if (arg == "--branches" && i + 1 < argc)
        {
            branchesPath = argv[++i];
        }
        else if (arg == "--oracle" && i + 1 < argc)
        {
            oraclePath = argv[++i];
        }
        else if (arg == "--help" || arg == "-h")
        {
            printUsage(std::cout);
            return 0;
        }
        else
        {
            std::cerr << "Unknown or incomplete argument: " << arg << '\n';
            printUsage(std::cerr);
            return 2;
        }
    }

    if (hasParseLine)
    {
        const auto result = vsam::parseRecord(parseLine);
        printParseResultJson(result);
        return std::holds_alternative<vsam::LedgerRecord>(result) ? 0 : 1;
    }

    if (vsamPath.empty() || branchesPath.empty() || oraclePath.empty())
    {
        printUsage(std::cerr);
        return 2;
    }

    try
    {
        std::ifstream vsamFile(vsamPath);
        if (!vsamFile.is_open())
        {
            std::cerr << "Failed to open VSAM dataset: " << vsamPath << '\n';
            return 2;
        }

        oracle::CsvLedgerRepository repo(branchesPath, oraclePath);
        validator::MigrationValidator validator(repo);
        const auto report = validator.validate(vsamFile);
        printMigrationReportJson(report);
        return report.passed() ? 0 : 1;
    }
    catch (const std::exception& ex)
    {
        std::cerr << "Error: " << ex.what() << '\n';
        return 2;
    }
}
