#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <compare>

namespace vsam 
{
    struct Date
    {
        int year;
        int month;
        int day;
        auto operator<=>(const Date&) const = default;
    };

    enum class AccountStatus { Active, Closed, Suspended };

    enum class Currency { EUR, USD, GBP };

    enum class ParseErrorCode
    {
        InvalidRecordLength,
        InvalidOverpunch,
        NonNumericField,
        InvalidDate,
        InvalidStatus,
        InvalidCurrency,
        DuplicateKey,
        UnsortedKey,
        EmptyKey
    };

    struct ParseError
    {
        ParseErrorCode errorCode;
        std::string desc;
    };

    struct LedgerRecord
    {
        std::string accountId;
        std::string custName;
        int64_t balance;
        Currency currency;
        Date openDate;
        std::optional<Date> closeDate;
        AccountStatus accountStatus;
        uint32_t branchCode;
        bool operator==(const LedgerRecord&) const = default;
    };
};
