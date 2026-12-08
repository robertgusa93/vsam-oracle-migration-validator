# VSAM-to-Oracle Migration Validator

[![CI](https://github.com/robertgusa93/vsam-oracle-migration-validator/actions/workflows/ci.yml/badge.svg)](https://github.com/robertgusa93/vsam-oracle-migration-validator/actions/workflows/ci.yml)

A C++20 verification library, CLI tool, GoogleTest/GoogleMock test suite, and zero-dependency **Model Context Protocol (MCP)** server for validating legacy fixed-width **VSAM KSDS** text exports against a target **Oracle Database** schema.

## Architecture

```text
  Legacy Mainframe Export                          Target Oracle Schema / Data
  ├── data/CUSTOMER_LEDGER.cpy                     ├── sql/schema.sql (BRANCHES + CUSTOMER_LEDGER)
  └── data/customer_ledger_valid.dat               └── oracle::ILedgerRepository (DB HAL)
                │                                        ├── MockLedgerRepository (GoogleMock unit tests)
                ▼                                        └── CsvLedgerRepository (Oracle snapshot adapter)
        vsam::parseDataset()                                           │
    (70-byte fixed-width, trailing                                     │
     overpunch signs, KSDS invariants)                                 │
                │                                                      │
                ▼                                                      │
    oracle::validateBusinessRules()                                    │
    oracle::toOracleRow()                                              │
   (Oracle ''->NULL, CHECK & FK rules)                                 │
                │                                                      │
                └───────────────────────► ┌────────────────────────────┘
                                          ▼
                            validator::MigrationValidator
                           ┌──────────────────────────────┐
                           │ 1. Source parse & SQL rules  │
                           │ 2. O(N+M) merge-join keys    │
                           │ 3. Field-by-field diff       │
                           │ 4. Per-currency control sums │
                           └──────────────┬───────────────┘
                                          │ JSON report (exit 0 / 1)
                                          ▼
                             CLI binary (vsam_validator)
                                          │ stdio subprocess
                                          ▼
                              MCP Server (mcp/server.py)
                        JSON-RPC 2.0 tools for AI workflows:
                        • inspect_copybook
                        • decode_vsam_record
                        • validate_migration
```

## VSAM & Oracle Edge Cases Covered

| Domain | Edge Case / Pitfall | How It Is Handled & Tested |
| :--- | :--- | :--- |
| **COBOL / VSAM** | Implied decimals (`PIC S9(8)V99`) | Stored as exact `int64_t` cents (never `double`), formatted without `INT64_MIN` overflow |
| **COBOL / VSAM** | Trailing signed overpunch (`{`/`}`, `A`–`I`, `J`–`R`) | Full zoned-decimal decoding including `-0.00` (`}`), `×10` digit placement, and boundary values (`±99999999.99`) |
| **COBOL / VSAM** | KSDS dataset invariants | Rejects duplicate `ACCT-ID` keys (`DuplicateKey`) and out-of-order records (`UnsortedKey`) while collecting all errors with 1-based line numbers |
| **COBOL / VSAM** | Stray non-ASCII/EBCDIC bytes & CRLF endings | Locale-independent ASCII digit checks (no `::isdigit` UB on signed `char`) and transparent `\r\n` handling |
| **Oracle DB** | Empty string `''` is `NULL` in Oracle | Blank right-padded `CUST-NAME` trims to `""` in VSAM and maps explicitly to `std::nullopt` (`NULL`) in `OracleLedgerRow`; catches untrimmed `"   "` ETL bugs |
| **Oracle DB** | `NUMBER(10, 2)` vs `PIC S9(8)V99` | Schema uses `NUMBER(10, 2)` (8 integer + 2 fractional digits) to avoid `ORA-01438` overflows on large balances |
| **Oracle DB** | UTF-8 length semantics (`VARCHAR2(n CHAR)`) | DDL specifies `CHAR` semantics instead of default `BYTE` semantics to avoid `ORA-12899` truncation on multibyte European names |
| **Oracle DB** | Calendar dates & no Year `0` (`ORA-01841`) | Validates leap years and rejects year `0000`; sentinel `00000000` on `CLOSE-DATE` maps to `NULL` |
| **Oracle DB** | `CHECK` & `FOREIGN KEY` constraints | C++ mirrors `FK_LEDGER_BRANCH`, `CHK_LEDGER_CLOSE_DATE`, and `CHK_LEDGER_STATUS_CLOSE` with explicit `NOT NULL` guards against SQL 3-valued logic |
| **Reconciliation** | Financial audit control totals | Independent count & balance sums grouped strictly per currency (`EUR`, `USD`, `GBP`) alongside row-level `O(N+M)` merge-join diffs |

## Build & Run Tests

Requirements: CMake 3.20+, a C++20 compiler (tested with GCC 15 / Ubuntu), and Python 3.10+ (for MCP protocol tests — stdlib only, no `pip` packages needed).

```bash
cmake -B build -S .
cmake --build build
ctest --test-dir build --output-on-failure
```

This runs **75 test targets**:
* **74 C++ unit & integration tests** (`TEST`, `TEST_F` fixtures, `TEST_P` parameterized suites, and `GoogleMock`) across `vsam_parser_test.cpp`, `migration_transformer_test.cpp`, `migration_validator_test.cpp`, and `csv_ledger_repository_test.cpp`
* **`McpServerProtocolTests`** (`unittest`) verifying real JSON-RPC 2.0 frames over stdio against `mcp/server.py` and the compiled `vsam_validator` binary

## CLI Usage

### 1. Validate a migration snapshot
```bash
# Clean migration (exits 0)
./build/vsam_validator \
  --vsam data/customer_ledger_valid.dat \
  --branches data/oracle_branches.csv \
  --oracle data/oracle_ledger_valid.csv

# Corrupted migration snapshot with seeded ETL defects (exits 1)
./build/vsam_validator \
  --vsam data/customer_ledger_valid.dat \
  --branches data/oracle_branches.csv \
  --oracle data/oracle_ledger_corrupted.csv
```

Sample output on the corrupted snapshot:
```json
{
  "passed": false,
  "sourceRecordCount": 6,
  "targetRecordCount": 6,
  "parseErrors": [],
  "constraintViolations": [],
  "missingInTarget": ["ACC0000004"],
  "extraInTarget": ["ACC0000099"],
  "fieldMismatches": [
    {"acctId": "ACC0000002", "field": "CUST_NAME", "expected": "NULL", "actual": "   "},
    {"acctId": "ACC0000002", "field": "BALANCE", "expected": "-500.00", "actual": "500.00"},
    {"acctId": "ACC0000005", "field": "BALANCE", "expected": "1230.00", "actual": "123.00"}
  ],
  "controlTotalsByCurrency": {
    "EUR": {"sourceCount": 2, "targetCount": 2, "sourceBalance": "777277.73", "targetBalance": "542.00", "matches": false},
    "USD": {"sourceCount": 4, "targetCount": 4, "sourceBalance": "100002464.50", "targetBalance": "100001357.50", "matches": false}
  }
}
```

### 2. Decode a single 70-byte VSAM record
```bash
./build/vsam_validator --parse-line "ACC0000002                         000005000}EUR1992122900000000A00105"
```

## MCP Server (AI-Assisted Validation Workflow)

`mcp/server.py` implements a zero-dependency **Model Context Protocol (MCP)** server speaking line-delimited JSON-RPC 2.0 over `stdin`/`stdout`. It exposes three tools for AI agents diagnosing migration failures or authoring regression tests:

| Tool | Description |
| :--- | :--- |
| `inspect_copybook` | Parses `data/CUSTOMER_LEDGER.cpy` into byte offsets, field widths, COBOL `PIC` clauses, and Oracle column types |
| `decode_vsam_record` | Invokes `vsam_validator --parse-line` to decode any raw 70-byte VSAM record using the verified C++ parser |
| `validate_migration` | Invokes `vsam_validator` against a VSAM file and Oracle snapshots, returning the full structured `MigrationReport` |

![MCP validate_migration demo](docs/mcp-demo.png)

### Example MCP Client Configuration
```json
{
  "mcpServers": {
    "vsam-oracle-validator": {
      "command": "python3",
      "args": ["/absolute/path/to/vsam-oracle-migration-validator/mcp/server.py"]
    }
  }
}
```

### Manual Stdio Smoke Test
```bash
printf '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{}}\n{"jsonrpc":"2.0","id":2,"method":"tools/list"}\n' | python3 mcp/server.py
```

## Project Layout

```text
.
├── CMakeLists.txt
├── .github/workflows/ci.yml
├── data/
│   ├── CUSTOMER_LEDGER.cpy           # 70-byte COBOL copybook definition
│   ├── customer_ledger_valid.dat     # Sample KSDS fixed-width dataset
│   ├── oracle_branches.csv           # Sample BRANCHES lookup snapshot
│   ├── oracle_ledger_valid.csv       # Clean reconciled Oracle target snapshot
│   └── oracle_ledger_corrupted.csv   # Snapshot with seeded ETL migration defects
├── docs/
│   └── mcp-demo.png                  # Live MCP agent tool-call demo screenshot
├── sql/
│   └── schema.sql                    # Target Oracle DDL (PK, FK, CHECK, NOT NULL, seed data)
├── include/
│   ├── vsam/                         # Domain types & fixed-width KSDS parser
│   ├── oracle/                       # Oracle row model, transformer, ILedgerRepository & CSV adapter
│   └── validator/                    # MigrationValidator & MigrationReport
├── src/
│   ├── vsam_parser.cpp
│   ├── migration_transformer.cpp
│   ├── migration_validator.cpp
│   ├── csv_ledger_repository.cpp
│   └── main.cpp                      # JSON CLI (vsam_validator)
├── mcp/
│   └── server.py                     # Zero-dependency stdio MCP server
└── tests/
    ├── vsam_parser_test.cpp          # Single-record, TEST_P overpunch/malformed & KSDS stream tests
    ├── migration_transformer_test.cpp # Fixed-point formatting, Oracle NULL & constraint tests
    ├── mock_ledger_repository.hpp    # GoogleMock ILedgerRepository double
    ├── migration_validator_test.cpp  # GoogleMock reconciliation & control-total tests
    ├── csv_ledger_repository_test.cpp # File-backed repository & end-to-end snapshot tests
    └── test_mcp_server.py            # End-to-end MCP JSON-RPC 2.0 protocol tests
```
