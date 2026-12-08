import json
import sys
import os
import subprocess
import re
from pathlib import Path

PROTOCOL_VERSION = "2024-11-05"
REPO_ROOT = Path(__file__).resolve().parent.parent
VALIDATOR_BIN = Path(os.environ.get("VSAM_VALIDATOR_BIN", str(REPO_ROOT / "build" / "vsam_validator")))

TOOLS = [
    {
        "name": "decode_vsam_record",
        "description": "Decode a raw 70-byte VSAM ledger record using the C++ parser.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "line": {"type": "string", "description": "Raw 70-character VSAM line."},
            },
            "required": ["line"],
        },
    },
    {
        "name": "validate_migration",
        "description": "Reconcile a VSAM ledger dataset against Oracle CSV snapshots using the C++ MigrationValidator.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "vsam_path": {"type": "string", "description": "Path to VSAM .dat file (default: data/customer_ledger_valid.dat)."},
                "branches_csv": {"type": "string", "description": "Path to Oracle branches CSV (default: data/oracle_branches.csv)."},
                "oracle_csv": {"type": "string", "description": "Path to Oracle ledger CSV (default: data/oracle_ledger_valid.csv)."},
            },
        },
    },
    {
        "name": "inspect_copybook",
        "description": "Parse a COBOL copybook (.cpy) and return field byte offsets, lengths, and Oracle column mappings.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "copybook_path": {"type": "string", "description": "Path to .cpy file (default: data/CUSTOMER_LEDGER.cpy)."},
            },
        },
    },
]


def resolve_repo_path(path_str: str) -> str:
    p = Path(path_str)
    return str(p if p.is_absolute() else REPO_ROOT / p)


def run_validator(cli_args: list[str]) -> dict:
    if not VALIDATOR_BIN.is_file():
        raise FileNotFoundError(f"Validator binary not found: {VALIDATOR_BIN}")

    proc = subprocess.run(
        [str(VALIDATOR_BIN), *cli_args],
        capture_output=True,
        text=True,
        check=False,
    )
    if proc.returncode == 2:
        raise RuntimeError(proc.stderr.strip() or "vsam_validator failed with exit code 2")
    return json.loads(proc.stdout)


def parse_pic_clause(pic: str, field_name: str) -> tuple[int, str]:
    if m := re.fullmatch(r"X\((\d+)\)", pic):
        n = int(m.group(1))
        oracle_type = f"CHAR({n})" if n <= 3 else f"VARCHAR2({n} CHAR)"
        return n, oracle_type

    if m := re.fullmatch(r"9\((\d+)\)", pic):
        n = int(m.group(1))
        oracle_type = "DATE" if field_name.endswith("DATE") else f"NUMBER({n})"
        return n, oracle_type

    if m := re.fullmatch(r"S9\((\d+)\)V(9+)", pic):
        int_digits = int(m.group(1))
        frac_digits = len(m.group(2))
        total = int_digits + frac_digits
        return total, f"NUMBER({total}, {frac_digits})"

    raise ValueError(f"Unsupported COBOL PIC clause: {pic}")


def inspect_copybook(copybook_path: str) -> dict:
    path = Path(resolve_repo_path(copybook_path))
    if not path.is_file():
        raise FileNotFoundError(f"Copybook not found: {path}")

    fields = []
    offset = 0
    for raw_line in path.read_text(encoding="utf-8").splitlines():
        m = re.match(r"^\s*05\s+([A-Z0-9-]+)\s+PIC\s+([A-Z0-9()]+)\.", raw_line)
        if not m:
            continue
        name, pic = m.group(1), m.group(2)
        length, oracle_type = parse_pic_clause(pic, name)
        fields.append({
            "name": name,
            "pic": pic,
            "offset": offset,
            "length": length,
            "oracleType": oracle_type,
        })
        offset += length

    return {"copybook": str(path), "totalRecordBytes": offset, "fields": fields}


def call_tool(name: str, arguments: dict) -> dict:
    if name == "decode_vsam_record":
        line = arguments.get("line")
        if not isinstance(line, str):
            raise ValueError("Missing required string argument: 'line'")
        return run_validator(["--parse-line", line])

    if name == "validate_migration":
        vsam_path = resolve_repo_path(arguments.get("vsam_path", "data/customer_ledger_valid.dat"))
        branches_csv = resolve_repo_path(arguments.get("branches_csv", "data/oracle_branches.csv"))
        oracle_csv = resolve_repo_path(arguments.get("oracle_csv", "data/oracle_ledger_valid.csv"))
        return run_validator(["--vsam", vsam_path, "--branches", branches_csv, "--oracle", oracle_csv])
    
    if name == "inspect_copybook":
        return inspect_copybook(arguments.get("copybook_path", "data/CUSTOMER_LEDGER.cpy"))

    raise ValueError(f"Unknown tool: {name}")
    

def handle_request(req: dict) -> dict | None:
    method = req.get("method")
    req_id = req.get("id")

    # JSON-RPC rule: notifications have no "id" -> never reply!
    if "id" not in req:
        return None

    if method == "initialize":
        return {
            "jsonrpc": "2.0",
            "id": req_id,
            "result": {
                "protocolVersion": PROTOCOL_VERSION,
                "capabilities": {"tools": {}},
                "serverInfo": {
                    "name": "vsam-oracle-migration-validator",
                    "version": "1.0.0",
                },
            },
        }

    if method == "ping":
        return {"jsonrpc": "2.0", "id": req_id, "result": {}}
    
    if method == "tools/list":
        return {"jsonrpc": "2.0", "id": req_id, "result": {"tools": TOOLS}}

    if method == "tools/call":
        params = req.get("params") or {}
        tool_name = params.get("name", "")
        arguments = params.get("arguments") or {}
        try:
            payload = call_tool(tool_name, arguments)
            is_error = False
        except Exception as exc:
            payload = {"error": str(exc)}
            is_error = True

        return {
            "jsonrpc": "2.0",
            "id": req_id,
            "result": {
                "content": [{"type": "text", "text": json.dumps(payload)}],
                "isError": is_error,
            },
        }

    return {
        "jsonrpc": "2.0",
        "id": req_id,
        "error": {"code": -32601, "message": f"Method not found: {method}"},
    }


def main() -> None:
    for raw_line in sys.stdin:
        line = raw_line.strip()
        if not line:
            continue

        try:
            req = json.loads(line)
        except json.JSONDecodeError:
            resp = {"jsonrpc": "2.0", "id": None, "error": {"code": -32700, "message": "Parse error"}}
        else:
            resp = handle_request(req)

        if resp is not None:
            sys.stdout.write(json.dumps(resp) + "\n")
            sys.stdout.flush()


if __name__ == "__main__":
    main()
