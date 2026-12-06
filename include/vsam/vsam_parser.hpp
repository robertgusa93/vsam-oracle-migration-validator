#pragma once
#include <cstdint>
#include <string>
#include <variant>
#include <istream>
#include <unordered_set>
#include <vector>
#include "ledger_record.hpp"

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