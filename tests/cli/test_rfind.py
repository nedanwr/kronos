#!/usr/bin/env python3
"""Timeout-protected rfind regressions through file execution and -e."""

import json
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
BINARY = ROOT / "kronos"
FORMS = (
    "call rfind with text, needle",
    "call string.rfind with text, needle",
    "text.rfind(needle)",
)
CASES = (
    ("abc", "", 3), ("", "", 0), ("", "a", -1),
    ("abc", "x", -1), ("abc", "abcd", -1), ("abc", "abc", 0),
    ("abc", "a", 0), ("abc", "c", 2), ("banana", "na", 4),
    ("banana", "ana", 3), ("aaaa", "aa", 2), ("aaaa", "aaa", 1),
    ("a", "a", 0), ("a", "", 1), ("abc", "ABC", -1),
    ("café", "", 5), ("éé", "é", 2), ("😀a😀", "😀", 5),
    ("a\0b", "", 3), ("a\0b", "b", 2), ("a\0b", "\0", 1),
    ("a\0b\0b", "\0b", 3), ("a\0b", "a\0c", -1),
    ("abc", "\0", -1), ("", "\0", -1), ("\0", "\0", 0),
)


def literal(value):
    if "\0" in value:
        # JSON decoding creates runtime strings containing NUL bytes.
        return "call parse_json with " + json.dumps(json.dumps(value))
    return json.dumps(value, ensure_ascii=False)


def run(source, mode, path):
    if mode == "file":
        path.write_text(source, encoding="utf-8")
        command = [str(BINARY), str(path)]
    else:
        command = [str(BINARY), "-e", source]
    try:
        result = subprocess.run(command, cwd=ROOT, text=True,
                                capture_output=True, timeout=5)
    except subprocess.TimeoutExpired as error:
        raise AssertionError(f"rfind hung in {mode} mode:\n{source}") from error
    assert "AddressSanitizer" not in result.stderr, result.stderr
    assert "runtime error:" not in result.stderr, result.stderr
    return result


def main():
    count = 0
    with tempfile.TemporaryDirectory(prefix="kronos-rfind-") as directory:
        path = Path(directory) / "rfind.kr"
        for mode in ("file", "eval"):
            for form in FORMS:
                for text, needle, expected in CASES:
                    source = (f"import string\nset text to {literal(text)}\n"
                              f"set needle to {literal(needle)}\nprint {form}\n")
                    result = run(source, mode, path)
                    context = (mode, form, text, needle, result)
                    assert result.returncode == 0, context
                    assert result.stdout.strip() == str(expected), context
                    assert not result.stderr, context
                    count += 1

                for text, needle in (("42", '\"\"'), ('\"abc\"', "42"),
                                     ("[]", '\"\"'), ('\"abc\"', "null")):
                    source = (f"import string\nset text to {text}\n"
                              f"set needle to {needle}\nprint {form}\n")
                    result = run(source, mode, path)
                    assert result.returncode > 0, (mode, source, result)
                    assert "Function 'rfind' requires string arguments" in result.stderr, result
                    assert not result.stdout.strip(), result
                    count += 1

            for expression in (
                "call rfind", 'call rfind with "abc"',
                'call rfind with "abc", "", "extra"',
                "call string.rfind", 'call string.rfind with "abc"',
                'call string.rfind with "abc", "", "extra"',
                '"abc".rfind()', '"abc".rfind("", "extra")',
            ):
                result = run(f"import string\nprint {expression}\n", mode, path)
                assert result.returncode > 0, (mode, expression, result)
                assert "Function 'rfind' expects 2 arguments" in result.stderr, result
                assert not result.stdout.strip(), result
                count += 1

            source = (ROOT / "tests/integration/pass/rfind.kr").read_text(encoding="utf-8")
            result = run(source, mode, path)
            assert result.returncode == 0, (mode, result)
            assert result.stdout.strip() == "rfind passed", result
            assert not result.stderr, result
            count += 1
    print(f"rfind CLI: {count} checks passed (file, -e, all three call forms)")


if __name__ == "__main__":
    main()
