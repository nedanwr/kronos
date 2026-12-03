#!/usr/bin/env python3
"""Run kronos-lsp under Valgrind across every integration and example file.

Each file is opened in one long-lived server, then queried with hover,
signature help, and completion at regular cursor positions, including partial
edits that simulate typing a call. The server is shut down cleanly so Valgrind
reports every leak kind; any error or leaked block fails the run.

Usage: python3 tests/lsp/test_lsp_valgrind.py [--step N]
Run from the repository root after `make lsp`.
"""
import argparse
import glob
import json
import os
import subprocess
import sys
import tempfile


def frame(message):
    body = json.dumps(message).encode()
    return b"Content-Length: %d\r\n\r\n" % len(body) + body


class Server:
    def __init__(self, command):
        self.proc = subprocess.Popen(command, stdin=subprocess.PIPE,
                                     stdout=subprocess.PIPE,
                                     stderr=subprocess.DEVNULL)
        self.next_id = 0

    def send(self, method, params, notify=False):
        message = {"jsonrpc": "2.0", "method": method, "params": params}
        if not notify:
            self.next_id += 1
            message["id"] = self.next_id
        self.proc.stdin.write(frame(message))
        self.proc.stdin.flush()
        return self.next_id

    def read(self):
        header = b""
        while not header.endswith(b"\r\n\r\n"):
            byte = self.proc.stdout.read(1)
            if not byte:
                raise RuntimeError("kronos-lsp exited unexpectedly")
            header += byte
        length = next(int(line.split(b":")[1]) for line in header.split(b"\r\n")
                      if line.lower().startswith(b"content-length"))
        return json.loads(self.proc.stdout.read(length))

    def request(self, method, params):
        request_id = self.send(method, params)
        while True:
            response = self.read()
            if response.get("id") == request_id:
                return response


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--step", type=int, default=6,
                        help="column interval between queried positions")
    args = parser.parse_args()

    log = tempfile.NamedTemporaryFile(prefix="kronos-lsp-valgrind-",
                                      suffix=".log", delete=False).name
    server = Server(["valgrind", "--leak-check=full", "--show-leak-kinds=all",
                     "--errors-for-leak-kinds=all", "--track-origins=yes",
                     "--error-exitcode=97", "--log-file=" + log,
                     "./kronos-lsp"])
    server.request("initialize", {})
    uri = "file://" + os.path.abspath("tests/integration/pass/lsp_valgrind.kr")
    server.send("textDocument/didOpen", {"textDocument": {
        "uri": uri, "languageId": "kronos", "version": 1, "text": ""}}, True)

    files = sorted(glob.glob("tests/integration/**/*.kr", recursive=True))
    files += sorted(glob.glob("examples/*.kr"))
    requests = 0
    version = 1
    for path in files:
        with open(path, encoding="utf-8", errors="replace") as handle:
            text = handle.read()
        version += 1
        server.send("textDocument/didChange", {
            "textDocument": {"uri": uri, "version": version},
            "contentChanges": [{"text": text}]}, True)
        lines = text.split("\n")[:40]
        for line_no, line in enumerate(lines):
            for column in range(0, len(line) + 1, args.step):
                for method in ("textDocument/hover",
                               "textDocument/signatureHelp",
                               "textDocument/completion"):
                    server.request(method, {
                        "textDocument": {"uri": uri},
                        "position": {"line": line_no, "character": column}})
                    requests += 1
            if not any(token in line for token in ("(", ".", "call")):
                continue
            # Partial lines exercise incomplete calls and chains.
            for cut in sorted({len(line) // 3, len(line) // 2, len(line)}):
                partial = "\n".join(lines[:line_no] + [line[:cut]] +
                                    lines[line_no + 1:])
                version += 1
                server.send("textDocument/didChange", {
                    "textDocument": {"uri": uri, "version": version},
                    "contentChanges": [{"text": partial}]}, True)
                for method in ("textDocument/signatureHelp",
                               "textDocument/completion"):
                    server.request(method, {
                        "textDocument": {"uri": uri},
                        "position": {"line": line_no, "character": cut}})
                    requests += 1
        server.request("textDocument/inlayHint", {
            "textDocument": {"uri": uri},
            "range": {"start": {"line": 0, "character": 0},
                      "end": {"line": 9999, "character": 0}}})

    server.request("shutdown", {})
    server.proc.stdin.close()
    status = server.proc.wait()

    with open(log, encoding="utf-8", errors="replace") as handle:
        report = handle.read()
    os.unlink(log)
    clean = (status == 0 and "ERROR SUMMARY: 0 errors" in report and
             "in use at exit: 0 bytes in 0 blocks" in report)
    print(f"LSP Valgrind: {requests} requests over {len(files)} files, "
          f"{'clean' if clean else 'FAILED'}")
    if not clean:
        print(report)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
