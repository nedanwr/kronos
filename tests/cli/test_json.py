#!/usr/bin/env python3
"""Exercise JSON errors and results through file execution and -e."""

import argparse
import json
from pathlib import Path
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]
BINARY = ROOT / "kronos"
FORMS = (
    "call parse_json with {text}",
    "call json.parse_json with {text}",
    "{text}.parse_json()",
)
INVALID = (
    "", " \t\r\n", "[", "[1", "[1 ", "[1,", "[1,]", "[1 2]",
    "{", '{"x"', '{"x" ', '{"x":', '{"x":1', '{"x":1,',
    '{"x":1,}', '{"x" 1}', '{"x":1 "y":2}', '{1:2}',
    '"', '"abc', '"abc\\', '"\\u', '"\\u0', '"\\u00', '"\\u000',
    '"\\u00xz"', '"\\q"', '"a\nb"', "-", "1.", "1e", "1e+", "1e-",
    "01", "1e9999", "tru", "fals", "nul", "[]x", "{} false", "true false",
    "[1,2,3,4,5,6,7,8,9,",
    '{"a":[1,2],"b":{"c":"allocated"},"bad\\',
    '[{"a":[1,2],"b":{"c":"allocated"}},["bad\\',
    '{"a":[1],"a":[2],"bad":',
    '[{"x":[1,2,3]}] trailing',
    "[1," * 66 + "0" + "]" * 66,
)
VALID = (
    "null", "true", "false", "0", "-0", "12", "-12.5e+2", "0.25E-2",
    "[]", "{}", '""', " \t\r\n[1,2,3,4,5,true,false,null,[],{}] \n",
    '{"a":[1,2],"b":{"c":"text"},"a":[3]}',
    r'"text\"\\\/\b\f\n\r\t\u0041\u00e9\u20ac\u0000end"',
    '"café € 😀"', "[" * 64 + "0" + "]" * 64,
)


UNICODE_INVALID = (
    r'"\uD800"', r'"\uDBFF"', r'"\uDC00"', r'"\uDFFF"',
    r'"\uDE00\uD83D"', r'"\uD800\uD800"', r'"\uD800\uDBFF"',
    r'"\uD800\uE000"', r'"\uD800\u0000"', r'"\uD800x\uDC00"',
    r'"\uD800 \uDC00"', r'"\uD800\n"', r'"\uD800\UDC00"',
    r'"\uD800\\uDC00"', r'"\uD800\uDC0g"', r'"\uD800\u-123"',
    r'"\uD83D\uDE00\uDC00"', r'"\uD83D\uDE00\uD800"',
    r'{"ok":[1,2],"\uD800":0}',
    r'{"ok":[1,2],"bad":["allocated","\uDC00"]}',
) + tuple(r'"\uD83D\uDE00"'[:length] for length in range(1, 14))
UNICODE_VALID = (
    r'"\uD800\uDC00"', r'"\uD800\uDFFF"',
    r'"\uDBFF\uDC00"', r'"\uDBFF\uDFFF"',
    r'"\ud83D\uDe00"', r'"\uD834\uDD1E"',
    r'"x\u0000\uD83D\uDE00\uD834\uDD1Ey"',
    r'"\u007f\u0080\u07ff\u0800\ud7ff\ue000\uffff"',
    r'{"\uD83D\uDE00":["\uD800\uDC00",{"music":"\uD834\uDD1E"}]}',
    r'{"\uD83D\uDE00":1,"😀":2}',
    '"' + r'\uD83D\uDE00' * 40 + '"',
)
INVALID += UNICODE_INVALID
VALID += UNICODE_VALID


def run(source, mode, path, valgrind=False):
    if mode == "file":
        path.write_text(source, encoding="utf-8")
        command = [str(BINARY), str(path)]
    else:
        command = [str(BINARY), "-e", source]
    if valgrind:
        logfile = path.with_suffix(".valgrind.log")
        command = [
            "valgrind", "--leak-check=full", "--show-leak-kinds=all",
            "--errors-for-leak-kinds=all", "--track-origins=yes",
            "--error-exitcode=97", f"--log-file={logfile}",
        ] + command
    result = subprocess.run(command, cwd=ROOT, text=True, capture_output=True,
                            timeout=60 if valgrind else 10)
    if valgrind:
        report = logfile.read_text()
        assert "ERROR SUMMARY: 0 errors" in report, report
    assert "AddressSanitizer" not in result.stderr, result
    assert "runtime error:" not in result.stderr, result
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--valgrind", action="store_true",
                        help="check every invocation for memory errors and leaks")
    options = parser.parse_args()
    count = 0
    with tempfile.TemporaryDirectory(prefix="kronos-json-") as directory:
        path = Path(directory) / "json.kr"
        for mode in ("file", "eval"):
            for form in FORMS:
                for payload in INVALID + VALID:
                    # Kronos and JSON share the escapes used for these literals.
                    expression = form.format(text=json.dumps(payload, ensure_ascii=False))
                    source = ("import json\nset value to " + expression +
                              "\nprint value.to_json().parse_json().to_json()\n")
                    result = run(source, mode, path, options.valgrind)
                    context = (mode, form, payload, result.returncode,
                               result.stdout, result.stderr)
                    if payload in INVALID:
                        assert result.returncode == 1, context
                        assert "Invalid JSON:" in result.stderr, context
                        assert not result.stdout.strip(), context
                    else:
                        assert result.returncode == 0, context
                        assert not result.stderr, context
                        assert json.loads(result.stdout) == json.loads(payload), context
                    assert "AddressSanitizer" not in result.stderr, context
                    assert "runtime error:" not in result.stderr, context
                    count += 1

                # Compare each escaped document with its literal UTF-8 encoding.
                for payload in UNICODE_VALID:
                    direct = json.dumps(json.loads(payload), ensure_ascii=False)
                    escaped_call = form.format(text=json.dumps(payload, ensure_ascii=False))
                    direct_call = form.format(text=json.dumps(direct, ensure_ascii=False))
                    source = (f"import json\nset escaped to {escaped_call}\n"
                              f"set direct to {direct_call}\n"
                              "print escaped is equal direct\n")
                    result = run(source, mode, path, options.valgrind)
                    assert result.returncode == 0, (payload, result)
                    assert result.stdout == "true\n", (payload, result)
                    assert not result.stderr, (payload, result)
                    count += 1

                # Catch each error in one VM and successfully parse again after it.
                source = "import json\n"
                for payload in INVALID:
                    expression = form.format(text=json.dumps(payload))
                    source += ("try:\n    set value to " + expression +
                               '\n    print "MISSED ERROR"\ncatch err:\n    print err\n')
                source += 'print "[42]".parse_json().to_json()\n'
                result = run(source, mode, path, options.valgrind)
                lines = result.stdout.splitlines()
                assert result.returncode == 0, (mode, form, result.stderr)
                assert len(lines) == len(INVALID) + 1, lines
                assert all("Invalid JSON:" in line for line in lines[:-1]), lines
                assert lines[-1] == "[42]", lines
                count += 1
    print(f"JSON CLI: {count} checks passed (file, -e, all three call forms)")


if __name__ == "__main__":
    main()
