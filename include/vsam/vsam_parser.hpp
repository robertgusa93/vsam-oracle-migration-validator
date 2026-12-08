#pragma once
#include <cstdint>
#include <istream>
#include <string>
#include <string_view>
#include <variant>
#include <vector>
#include "vsam/ledger_record.hpp"

namespace vsam
{

struct LineError
{
    std::size_t lineNumber; // 1-based line number
    ParseError error;
};

struct DatasetParseResult
{
    std::vector<LedgerRecord> records;
    std::vector<LineError> errors;
};

inline constexpr std::size_t kLedgerRecordLength = 70;

using ParseResult = std::variant<LedgerRecord, ParseError>;

ParseResult parseRecord(std::string_view line);
DatasetParseResult parseDataset(std::istream& input);
}
