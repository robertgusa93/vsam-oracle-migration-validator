import json
import os
import subprocess
import sys
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
SERVER_SCRIPT = REPO_ROOT / "mcp" / "server.py"


def send_rpc_messages(messages: list[str]) -> list[dict]:
    """Spawn mcp/server.py over stdio, send NDJSON lines, and parse NDJSON replies."""
    payload = "\n".join(messages) + "\n"
    proc = subprocess.run(
        [sys.executable, str(SERVER_SCRIPT)],
        input=payload,
        capture_output=True,
        text=True,
        env=os.environ.copy(),
        check=True,
    )
    lines = [line for line in proc.stdout.splitlines() if line.strip()]
    return [json.loads(line) for line in lines]


class McpServerProtocolTest(unittest.TestCase):
    def test_handshake_notification_and_ping(self) -> None:
        replies = send_rpc_messages([
            json.dumps({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {}}),
            json.dumps({"jsonrpc": "2.0", "method": "notifications/initialized"}),
            json.dumps({"jsonrpc": "2.0", "id": 2, "method": "ping"}),
        ])
        # Notification must not emit a response -> exactly 2 replies
        self.assertEqual(len(replies), 2)
        self.assertEqual(replies[0]["id"], 1)
        self.assertIn("tools", replies[0]["result"]["capabilities"])
        self.assertEqual(replies[1], {"jsonrpc": "2.0", "id": 2, "result": {}})

    def test_tools_list_exposes_all_three_tools(self) -> None:
        replies = send_rpc_messages([
            json.dumps({"jsonrpc": "2.0", "id": 1, "method": "tools/list"}),
        ])
        tools = replies[0]["result"]["tools"]
        names = {t["name"] for t in tools}
        self.assertEqual(names, {"decode_vsam_record", "validate_migration", "inspect_copybook"})

    def test_inspect_copybook_returns_70_byte_layout(self) -> None:
        replies = send_rpc_messages([
            json.dumps({
                "jsonrpc": "2.0",
                "id": 1,
                "method": "tools/call",
                "params": {"name": "inspect_copybook", "arguments": {}},
            }),
        ])
        result = replies[0]["result"]
        self.assertFalse(result["isError"])
        body = json.loads(result["content"][0]["text"])
        self.assertEqual(body["totalRecordBytes"], 70)
        self.assertEqual(len(body["fields"]), 8)
        self.assertEqual(body["fields"][2]["name"], "BALANCE")
        self.assertEqual(body["fields"][2]["offset"], 35)
        self.assertEqual(body["fields"][2]["oracleType"], "NUMBER(10, 2)")

    def test_decode_vsam_record_valid_and_invalid(self) -> None:
        valid_line = "ACC0000002                         000005000}EUR1992122900000000A00105"
        replies = send_rpc_messages([
            json.dumps({
                "jsonrpc": "2.0",
                "id": 1,
                "method": "tools/call",
                "params": {"name": "decode_vsam_record", "arguments": {"line": valid_line}},
            }),
            json.dumps({
                "jsonrpc": "2.0",
                "id": 2,
                "method": "tools/call",
                "params": {"name": "decode_vsam_record", "arguments": {"line": "TOO_SHORT"}},
            }),
        ])
        valid_body = json.loads(replies[0]["result"]["content"][0]["text"])
        self.assertTrue(valid_body["ok"])
        self.assertEqual(valid_body["record"]["balanceCents"], -50000)
        self.assertIsNone(valid_body["record"]["oracleCustName"])

        invalid_body = json.loads(replies[1]["result"]["content"][0]["text"])
        self.assertFalse(invalid_body["ok"])
        self.assertEqual(invalid_body["error"]["code"], "InvalidRecordLength")

    def test_validate_migration_clean_and_corrupted(self) -> None:
        replies = send_rpc_messages([
            json.dumps({
                "jsonrpc": "2.0",
                "id": 1,
                "method": "tools/call",
                "params": {"name": "validate_migration", "arguments": {}},
            }),
            json.dumps({
                "jsonrpc": "2.0",
                "id": 2,
                "method": "tools/call",
                "params": {
                    "name": "validate_migration",
                    "arguments": {"oracle_csv": "data/oracle_ledger_corrupted.csv"},
                },
            }),
        ])
        clean_report = json.loads(replies[0]["result"]["content"][0]["text"])
        self.assertTrue(clean_report["passed"])
        self.assertEqual(clean_report["sourceRecordCount"], 6)

        corrupted_report = json.loads(replies[1]["result"]["content"][0]["text"])
        self.assertFalse(corrupted_report["passed"])
        self.assertEqual(corrupted_report["missingInTarget"], ["ACC0000004"])
        self.assertEqual(corrupted_report["extraInTarget"], ["ACC0000099"])
        self.assertEqual(len(corrupted_report["fieldMismatches"]), 3)

    def test_protocol_and_tool_error_handling(self) -> None:
        replies = send_rpc_messages([
            "{not-valid-json",
            json.dumps({"jsonrpc": "2.0", "id": 1, "method": "unknown/method"}),
            json.dumps({
                "jsonrpc": "2.0",
                "id": 2,
                "method": "tools/call",
                "params": {"name": "no_such_tool", "arguments": {}},
            }),
        ])
        self.assertEqual(replies[0]["error"]["code"], -32700)
        self.assertEqual(replies[1]["error"]["code"], -32601)
        self.assertTrue(replies[2]["result"]["isError"])


if __name__ == "__main__":
    unittest.main()
