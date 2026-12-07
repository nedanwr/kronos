#!/usr/bin/env python3
"""Run kronos-lsp under Valgrind across every integration and example file.

Each file is opened in one long-lived server, then queried with hover,
signature help, and completion at regular cursor positions, including partial
edits that simulate typing a call. The server is shut down cleanly so Valgrind
reports every leak kind; any error or leaked block fails the run.

Usage: python3 tests/lsp/test_lsp_valgrind.py [--step N] [--timeout SECONDS]
Run from the repository root after `make lsp`.
"""
import argparse
import glob
import json
import os
import select
import subprocess
import sys
import tempfile
import time

# Valgrind slows the server heavily, so the limits are generous; they only
# exist to turn a hung server into a reported failure.
SHUTDOWN_TIMEOUT = 120


def positive_int(value):
    number = int(value)
    if number <= 0:
        raise argparse.ArgumentTypeError("must be a positive integer")
    return number


def utf16_column(text, index):
    """Convert a code-point index into `text` to UTF-16 code units, the
    default LSP position encoding (no other encoding is negotiated)."""
    return sum(2 if ord(char) > 0xFFFF else 1 for char in text[:index])


def read_report(log):
    try:
        with open(log, encoding="utf-8", errors="replace") as handle:
            return handle.read()
    except OSError:
        return ""


def frame(message):
    # Raw UTF-8, as editors send it, so UTF-16 positions match the text.
    body = json.dumps(message, ensure_ascii=False).encode()
    return b"Content-Length: %d\r\n\r\n" % len(body) + body


class Server:
    def __init__(self, command, timeout):
        self.proc = subprocess.Popen(command, stdin=subprocess.PIPE,
                                     stdout=subprocess.PIPE,
                                     stderr=subprocess.DEVNULL)
        self.fd = self.proc.stdout.fileno()
        self.buffer = bytearray()
        self.timeout = timeout
        self.next_id = 0

    def send(self, method, params, notify=False):
        message = {"jsonrpc": "2.0", "method": method, "params": params}
        if not notify:
            self.next_id += 1
            message["id"] = self.next_id
        self.proc.stdin.write(frame(message))
        self.proc.stdin.flush()
        return self.next_id

    def fill(self, deadline):
        remaining = deadline - time.monotonic()
        if remaining <= 0 or not select.select([self.fd], [], [], remaining)[0]:
            raise TimeoutError
        chunk = os.read(self.fd, 65536)
        if not chunk:
            raise RuntimeError("kronos-lsp exited unexpectedly")
        self.buffer += chunk

    def read(self, deadline):
        end = self.buffer.find(b"\r\n\r\n")
        while end < 0:
            self.fill(deadline)
            end = self.buffer.find(b"\r\n\r\n")
        length = next(int(line.split(b":")[1])
                      for line in bytes(self.buffer[:end]).split(b"\r\n")
                      if line.lower().startswith(b"content-length"))
        start = end + 4
        while len(self.buffer) < start + length:
            self.fill(deadline)
        body = bytes(self.buffer[start:start + length])
        del self.buffer[:start + length]
        return json.loads(body)

    def request(self, method, params):
        request_id = self.send(method, params)
        deadline = time.monotonic() + self.timeout
        try:
            while True:
                response = self.read(deadline)
                if response.get("id") != request_id:
                    continue
                if "error" in response:
                    raise RuntimeError("kronos-lsp returned an error for %s %s: %s"
                                       % (method, json.dumps(params),
                                          json.dumps(response["error"])))
                return response
        except TimeoutError:
            where = ""
            if "position" in params:
                where = " at line %d, character %d" % (
                    params["position"]["line"], params["position"]["character"])
            raise RuntimeError("kronos-lsp did not answer %s%s within %ds"
                               % (method, where, self.timeout)) from None

    def stop(self):
        """Reap the child, letting it exit on EOF first so Valgrind can still
        write its report."""
        if self.proc.poll() is None:
            try:
                self.proc.stdin.close()
            except OSError:
                pass
            try:
                self.proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()
        self.proc.stdout.close()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--step", type=positive_int, default=6,
                        help="column interval between queried positions")
    parser.add_argument("--timeout", type=positive_int, default=120,
                        help="seconds to wait for each server response")
    args = parser.parse_args()

    handle, log = tempfile.mkstemp(prefix="kronos-lsp-valgrind-", suffix=".log")
    os.close(handle)
    server = None
    try:
        try:
            server = Server(["valgrind", "--leak-check=full",
                             "--show-leak-kinds=all",
                             "--errors-for-leak-kinds=all",
                             "--track-origins=yes", "--error-exitcode=97",
                             "--log-file=" + log, "./kronos-lsp"], args.timeout)
            status, requests, files = run(server, args.step)
        except (RuntimeError, OSError) as error:
            print(f"LSP Valgrind: FAILED, {error}")
            if server:
                server.stop()
            report = read_report(log)
            if report:
                print(report)
            return 1

        report = read_report(log)
        clean = (status == 0 and "ERROR SUMMARY: 0 errors" in report and
                 "in use at exit: 0 bytes in 0 blocks" in report)
        print(f"LSP Valgrind: {requests} requests over {files} files, "
              f"{'clean' if clean else 'FAILED'}")
        if not clean:
            print(report)
            return 1
        return 0
    finally:
        if server:
            server.stop()
        try:
            os.unlink(log)
        except FileNotFoundError:
            pass


def run(server, step):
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
        all_lines = text.split("\n")
        # Sample positions in the first 40 lines, but always send whole files.
        for line_no, line in enumerate(all_lines[:40]):
            for column in range(0, len(line) + 1, step):
                for method in ("textDocument/hover",
                               "textDocument/signatureHelp",
                               "textDocument/completion"):
                    server.request(method, {
                        "textDocument": {"uri": uri},
                        "position": {"line": line_no,
                                     "character": utf16_column(line, column)}})
                    requests += 1
            if not any(token in line for token in ("(", ".", "call")):
                continue
            # Partial lines exercise incomplete calls and chains.
            for cut in sorted({len(line) // 3, len(line) // 2, len(line)}):
                partial = "\n".join(all_lines[:line_no] + [line[:cut]] +
                                    all_lines[line_no + 1:])
                version += 1
                server.send("textDocument/didChange", {
                    "textDocument": {"uri": uri, "version": version},
                    "contentChanges": [{"text": partial}]}, True)
                for method in ("textDocument/signatureHelp",
                               "textDocument/completion"):
                    server.request(method, {
                        "textDocument": {"uri": uri},
                        "position": {"line": line_no,
                                     "character": utf16_column(line, cut)}})
                    requests += 1
        server.request("textDocument/inlayHint", {
            "textDocument": {"uri": uri},
            "range": {"start": {"line": 0, "character": 0},
                      "end": {"line": 9999, "character": 0}}})

    server.request("shutdown", {})
    server.proc.stdin.close()
    try:
        status = server.proc.wait(timeout=SHUTDOWN_TIMEOUT)
    except subprocess.TimeoutExpired:
        raise RuntimeError("kronos-lsp did not exit within %ds of shutdown"
                           % SHUTDOWN_TIMEOUT) from None
    return status, requests, len(files)


if __name__ == "__main__":
    sys.exit(main())
