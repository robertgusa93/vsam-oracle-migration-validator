#include "vsam/vsam_parser.hpp"
#include <algorithm>
#include <charconv>
#include <unordered_set>

namespace vsam
{
namespace
{
template<typename T>
using Expected = std::variant<T, ParseError>;

Expected<int64_t> parseOverpunch(std::string_view field)
{
    if (field.empty())
    {
        return ParseError{ParseErrorCode::InvalidOverpunch, "Field is empty."};
    }

    char lastChar = field.back();
    auto isAsciiDigit = [](char c) { return c >= '0' && c <= '9'; };
    if (!std::all_of(field.begin(), field.end() - 1, isAsciiDigit))
    {
        return ParseError{ParseErrorCode::NonNumericField, "Field contains non-numeric characters."};
    }

    int64_t value = 0;
    auto [ptr, ec] = std::from_chars(field.data(), field.data() + field.size() - 1, value);
    if (ec != std::errc() || ptr != field.data() + field.size() - 1)
    {
        return ParseError{ParseErrorCode::InvalidOverpunch, "Invalid overpunch value."};
    }

    if (lastChar >= '0' && lastChar <= '9')
    {
        return value * 10 + (lastChar - '0');
    }
    else if (lastChar >= 'A' && lastChar <= 'I')
    {
        return value * 10 + (1 + (lastChar - 'A'));
    }
    else if (lastChar >= 'J' && lastChar <= 'R')
    {
        return -(value * 10 + (1 + (lastChar - 'J')));
    }
    else if (lastChar == '{')
    {
        return value * 10;
    }
    else if (lastChar == '}')
    {
        return -(value * 10);
    }
    else
    {
        return ParseError{ParseErrorCode::InvalidOverpunch, "Invalid overpunch character."};
    }
}

Expected<Currency> parseCurrency(std::string_view field)
{
    if (field == "EUR")
    {
        return Currency::EUR;
    }
    else if (field == "USD")
    {
        return Currency::USD;
    }
    else if (field == "GBP")
    {
        return Currency::GBP;
    }
    else
    {
        return ParseError{ParseErrorCode::InvalidCurrency, "Invalid currency code."};
    }
}

Expected<Date> parseDate(std::string_view field)
{
    if (field.size() != 8)
    {
        return ParseError{ParseErrorCode::InvalidDate, "Date field must be 8 characters long."};
    }

    auto isAsciiDigit = [](char c) { return c >= '0' && c <= '9'; };
    if (!std::all_of(field.begin(), field.end(), isAsciiDigit))
    {
        return ParseError{ParseErrorCode::InvalidDate, "Date field contains non-numeric characters."};
    }

    Date date;
    auto [ptr, ec] = std::from_chars(field.data(), field.data() + 4, date.year);
    if (ec != std::errc() || ptr != field.data() + 4 || date.year < 1)
    {
        return ParseError{ParseErrorCode::InvalidDate, "Invalid year."};
    }

    auto [ptr1, ec1] = std::from_chars(field.data() + 4, field.data() + 6, date.month);
    if (ec1 != std::errc() || ptr1 != field.data() + 6)
    {
        return ParseError{ParseErrorCode::InvalidDate, "Invalid month."};
    }
    
    auto [ptr2, ec2] = std::from_chars(field.data() + 6, field.data() + 8, date.day);
    if (ec2 != std::errc() || ptr2 != field.data() + 8)
    {
        return ParseError{ParseErrorCode::InvalidDate, "Invalid day."};
    }

    if(date.month < 1 || date.month > 12)
    {
        return ParseError{ParseErrorCode::InvalidDate, "Invalid month."};
    }

    if(date.month == 2)
    {
        bool isLeapYear = (date.year % 4 == 0 && date.year % 100 != 0) || (date.year % 400 == 0);
        if(date.day < 1 || date.day > (isLeapYear ? 29 : 28))
        {
            return ParseError{ParseErrorCode::InvalidDate, "Invalid day for February."};
        }
    }
    else if(date.month == 4 || date.month == 6 || date.month == 9 || date.month == 11)
    {
        if(date.day < 1 || date.day > 30)
        {
            return ParseError{ParseErrorCode::InvalidDate, "Invalid day for the month."};
        }
    }
    else
    {
        if(date.day < 1 || date.day > 31)
        {
            return ParseError{ParseErrorCode::InvalidDate, "Invalid day for the month."};
        }
    }

    return date;
}

Expected<AccountStatus> parseAccountStatus(std::string_view field)
{
    if (field == "A")
    {
        return AccountStatus::Active;
    }
    else if (field == "C")
    {
        return AccountStatus::Closed;
    }
    else if (field == "S")
    {
        return AccountStatus::Suspended;
    }
    else
    {
        return ParseError{ParseErrorCode::InvalidStatus, "Invalid account status."};
    }
}
} // namespace

ParseResult parseRecord(std::string_view line)
{
    LedgerRecord record;

    if (line.size() != kLedgerRecordLength)
    {
        return ParseError{ParseErrorCode::InvalidRecordLength, "Record length is not 70 characters."};
    }

    auto trimRight = [](std::string_view sv) -> std::string_view
    {
        const auto pos = sv.find_last_not_of(' ');
        return pos == std::string_view::npos ? std::string_view{} : sv.substr(0, pos + 1);
    };

    record.accountId = std::string(trimRight(line.substr(0, 10)));
    if (record.accountId.empty())
    {
        return ParseError{ParseErrorCode::EmptyKey, "Account ID is empty."};
    }

    record.custName = std::string(trimRight(line.substr(10, 25)));

    auto balanceResult = parseOverpunch(line.substr(35, 10));
    if (const auto* error = std::get_if<ParseError>(&balanceResult))
    {
        return *error;
    }
    record.balance = std::get<int64_t>(balanceResult);

    auto currencyResult = parseCurrency(line.substr(45, 3));
    if (const auto* error = std::get_if<ParseError>(&currencyResult))
    {
        return *error;
    }
    record.currency = std::get<Currency>(currencyResult);

    auto openDateResult = parseDate(line.substr(48, 8));
    if (const auto* error = std::get_if<ParseError>(&openDateResult))
    {
        return *error;
    }
    record.openDate = std::get<Date>(openDateResult);

    std::string_view closeDateField = line.substr(56, 8);
    if (closeDateField != "00000000")
    {
        auto closeDateResult = parseDate(closeDateField);
        if (const auto* error = std::get_if<ParseError>(&closeDateResult))
        {
            return *error;
        }
        record.closeDate = std::get<Date>(closeDateResult);
    }
    else
    {
        record.closeDate = std::nullopt;
    }

    auto accountStatusResult = parseAccountStatus(line.substr(64, 1));
    if (const auto* error = std::get_if<ParseError>(&accountStatusResult))
    {
        return *error;
    }
    record.accountStatus = std::get<AccountStatus>(accountStatusResult);

    auto [ptr, ec] = std::from_chars(line.data() + 65, line.data() + 70, record.branchCode);
    if (ec != std::errc() || ptr != line.data() + 70)
    {
        return ParseError{ParseErrorCode::NonNumericField, "Branch code is not a valid number."};
    }

    return record;
}

DatasetParseResult parseDataset(std::istream& input)
{
    DatasetParseResult result;
    std::string line;
    std::size_t lineNumber = 0;
    std::unordered_set<std::string> seenAccountIds;
    std::string lastAccountId{};

    while (std::getline(input, line))
    {
        if (!line.empty() && line.back() == '\r') // Handle Windows-style line endings
        {
            line.pop_back();
        }

        ++lineNumber;
        auto parseResult = parseRecord(line);
        if (const auto* record = std::get_if<LedgerRecord>(&parseResult))
        {
            if (seenAccountIds.find(record->accountId) != seenAccountIds.end())
            {
                result.errors.push_back(LineError{lineNumber, ParseError{ParseErrorCode::DuplicateKey, "Duplicate account ID."}});
                continue;
            }
            else
            {
                seenAccountIds.insert(record->accountId);
            }

            if (record->accountId < lastAccountId)
            {
                result.errors.push_back(LineError{lineNumber, ParseError{ParseErrorCode::UnsortedKey, "Records are not in ascending order by account ID."}});
                continue;
            }
            lastAccountId = record->accountId;

            result.records.push_back(*record);
        }
        else if (const auto* error = std::get_if<ParseError>(&parseResult))
        {
            result.errors.push_back(LineError{lineNumber, *error});
        }
    }

    return result;
}
}
