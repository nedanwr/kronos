#!/usr/bin/env python3
"""Exercise JSON errors and results through file execution and -e."""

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


def run(source, mode, path):
    if mode == "file":
        path.write_text(source, encoding="utf-8")
        command = [str(BINARY), str(path)]
    else:
        command = [str(BINARY), "-e", source]
    return subprocess.run(command, cwd=ROOT, text=True, capture_output=True,
                          timeout=10)


def main():
    count = 0
    with tempfile.TemporaryDirectory(prefix="kronos-json-") as directory:
        path = Path(directory) / "json.kr"
        for mode in ("file", "eval"):
            for form in FORMS:
                for payload in INVALID + VALID:
                    # Kronos and JSON share the escapes used for these literals.
                    expression = form.format(text=json.dumps(payload, ensure_ascii=False))
                    source = ("import json\nset value to " + expression +
                              "\nprint call to_json with value\n")
                    result = run(source, mode, path)
                    context = (mode, form, payload, result.returncode,
                               result.stdout, result.stderr)
                    if payload in INVALID:
                        assert result.returncode > 0, context
                        assert "Invalid JSON:" in result.stderr, context
                        assert not result.stdout.strip(), context
                    else:
                        assert result.returncode == 0, context
                        assert json.loads(result.stdout) == json.loads(payload), context
                    assert "AddressSanitizer" not in result.stderr, context
                    assert "runtime error:" not in result.stderr, context
                    count += 1

                # Catch each error in one VM and successfully parse again after it.
                source = "import json\n"
                for payload in INVALID:
                    expression = form.format(text=json.dumps(payload))
                    source += ("try:\n    set value to " + expression +
                               '\n    print "MISSED ERROR"\ncatch err:\n    print err\n')
                source += 'print "[42]".parse_json().to_json()\n'
                result = run(source, mode, path)
                lines = result.stdout.splitlines()
                assert result.returncode == 0, (mode, form, result.stderr)
                assert len(lines) == len(INVALID) + 1, lines
                assert all("Invalid JSON:" in line for line in lines[:-1]), lines
                assert lines[-1] == "[42]", lines
                count += 1
    print(f"JSON CLI: {count} checks passed (file, -e, all three call forms)")


if __name__ == "__main__":
    main()
