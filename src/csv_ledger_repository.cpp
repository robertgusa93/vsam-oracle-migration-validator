#include "oracle/csv_ledger_repository.hpp"

#include <charconv>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace oracle
{
namespace
{
void stripTrailingCr(std::string& line)
{
    if (!line.empty() && line.back() == '\r')
    {
        line.pop_back();
    }
}

std::vector<std::string> splitCsvLine(std::string_view line)
{
    std::vector<std::string> fields;
    std::size_t start = 0;
    while (true)
    {
        const std::size_t comma = line.find(',', start);
        if (comma == std::string_view::npos)
        {
            fields.emplace_back(line.substr(start));
            break;
        }
        fields.emplace_back(line.substr(start, comma - start));
        start = comma + 1;
    }
    return fields;
}

uint32_t parseUint32(std::string_view text, std::string_view context)
{
    uint32_t value = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || ec != std::errc() || ptr != text.data() + text.size())
    {
        throw std::runtime_error("Invalid unsigned integer for " + std::string(context) + ": '" + std::string(text) + "'");
    }
    return value;
}

// Parse exact base-10 decimal string (e.g., "-500.00", "1234.51", "-0.05", "42") into cents without floating-point drift.
int64_t parseDecimalCents(std::string_view text)
{
    if (text.empty())
    {
        throw std::runtime_error("Empty balance field in Oracle CSV");
    }

    bool negative = false;
    if (text.front() == '-')
    {
        negative = true;
        text.remove_prefix(1);
    }
    else if (text.front() == '+')
    {
        text.remove_prefix(1);
    }

    if (text.empty())
    {
        throw std::runtime_error("Missing digits in balance field");
    }

    std::string_view wholePart = text;
    std::string_view fracPart;
    const std::size_t dot = text.find('.');
    if (dot != std::string_view::npos)
    {
        wholePart = text.substr(0, dot);
        fracPart = text.substr(dot + 1);
    }

    if (wholePart.empty() || fracPart.size() > 2)
    {
        throw std::runtime_error("Unsupported decimal precision in balance: '" + std::string(text) + "'");
    }

    int64_t whole = 0;
    const auto [wPtr, wEc] = std::from_chars(wholePart.data(), wholePart.data() + wholePart.size(), whole);
    if (wEc != std::errc() || wPtr != wholePart.data() + wholePart.size())
    {
        throw std::runtime_error("Invalid integer part in balance: '" + std::string(text) + "'");
    }

    int64_t frac = 0;
    if (!fracPart.empty())
    {
        const auto [fPtr, fEc] = std::from_chars(fracPart.data(), fracPart.data() + fracPart.size(), frac);
        if (fEc != std::errc() || fPtr != fracPart.data() + fracPart.size())
        {
            throw std::runtime_error("Invalid fractional part in balance: '" + std::string(text) + "'");
        }
        if (fracPart.size() == 1)
        {
            frac *= 10;
        }
    }

    constexpr int64_t kMaxWhole = (std::numeric_limits<int64_t>::max() - 99) / 100;
    if (whole > kMaxWhole)
    {
        throw std::runtime_error("Balance value overflows int64_t cents: '" + std::string(text) + "'");
    }

    const int64_t cents = whole * 100 + frac;
    return negative ? -cents : cents;
}

vsam::Date parseIsoDate(std::string_view text)
{
    if (text.size() != 10 || text[4] != '-' || text[7] != '-')
    {
        throw std::runtime_error("Expected YYYY-MM-DD date in Oracle CSV, got: '" + std::string(text) + "'");
    }

    vsam::Date date{};
    auto parsePart = [](std::string_view sv, int& out) -> bool {
        const auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), out);
        return ec == std::errc() && ptr == sv.data() + sv.size();
    };

    if (!parsePart(text.substr(0, 4), date.year) ||
        !parsePart(text.substr(5, 2), date.month) ||
        !parsePart(text.substr(8, 2), date.day))
    {
        throw std::runtime_error("Invalid date digits in Oracle CSV: '" + std::string(text) + "'");
    }
    return date;
}
} // namespace

CsvLedgerRepository::CsvLedgerRepository(std::string branchesCsvPath, std::string ledgerCsvPath)
    : branchesCsvPath_(std::move(branchesCsvPath)),
      ledgerCsvPath_(std::move(ledgerCsvPath))
{
}

std::unordered_set<uint32_t> CsvLedgerRepository::fetchValidBranchCodes() const
{
    std::ifstream input(branchesCsvPath_);
    if (!input.is_open())
    {
        throw std::runtime_error("Failed to open branches CSV: " + branchesCsvPath_);
    }

    std::unordered_set<uint32_t> branches;
    std::string line;
    bool isHeader = true;
    while (std::getline(input, line))
    {
        stripTrailingCr(line);
        if (line.empty())
        {
            continue;
        }
        if (isHeader)
        {
            isHeader = false;
            continue;
        }

        const auto cols = splitCsvLine(line);
        if (cols.empty())
        {
            continue;
        }
        branches.insert(parseUint32(cols[0], "BRANCH_CODE"));
    }

    return branches;
}

std::vector<OracleLedgerRow> CsvLedgerRepository::fetchExistingLedgerRows() const
{
    std::ifstream input(ledgerCsvPath_);
    if (!input.is_open())
    {
        throw std::runtime_error("Failed to open Oracle ledger CSV: " + ledgerCsvPath_);
    }

    std::vector<OracleLedgerRow> rows;
    std::string line;
    bool isHeader = true;
    while (std::getline(input, line))
    {
        stripTrailingCr(line);
        if (line.empty())
        {
            continue;
        }
        if (isHeader)
        {
            isHeader = false;
            continue;
        }

        const auto cols = splitCsvLine(line);
        if (cols.size() != 8)
        {
            throw std::runtime_error("Expected 8 columns in Oracle ledger CSV, got " + std::to_string(cols.size()));
        }

        OracleLedgerRow row;
        row.acctId = cols[0];
        row.custName = cols[1].empty() ? std::nullopt : std::optional<std::string>{cols[1]};
        row.balanceCents = parseDecimalCents(cols[2]);
        row.currency = cols[3];
        row.openDate = parseIsoDate(cols[4]);
        row.closeDate = cols[5].empty() ? std::nullopt : std::optional<vsam::Date>{parseIsoDate(cols[5])};
        row.status = cols[6];
        row.branchCode = parseUint32(cols[7], "BRANCH_CODE");
        rows.push_back(std::move(row));
    }

    return rows;
}
} // namespace oracle
