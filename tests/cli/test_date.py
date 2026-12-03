#!/usr/bin/env python3
"""Portable date parsing through files, -e, methods, and local time zones."""

import argparse
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
FORMS = ("call parse_date with text, pattern",
         "call time.parse_date with text, pattern", "text.parse_date(pattern)")
DATE = "%Y-%m-%d"
FULL = DATE + " %H:%M:%S"
VALID = [
    ("1970-01-01", DATE, "1970-01-01 00:00:00"),
    ("2000-02-29", DATE, "2000-02-29 00:00:00"),
    ("2024-02-29 23:59:59", FULL, "2024-02-29 23:59:59"),
    ("2026-12-31 23:59:59", FULL, "2026-12-31 23:59:59"),
    ("2038-01-19 03:14:08", FULL, "2038-01-19 03:14:08"),
    ("2100-03-01", DATE, "2100-03-01 00:00:00"),
    ("2400-02-29", DATE, "2400-02-29 00:00:00"),
    ("3000-12-31 23:59:59", FULL, "3000-12-31 23:59:59"),
    ("31/12/2026", "%d/%m/%Y", "2026-12-31 00:00:00"),
    ("20260923T081509", "%Y%m%dT%H%M%S", "2026-09-23 08:15:09"),
    ("%2026-09-23%", "%%%Y-%m-%d%%", "2026-09-23 00:00:00"),
    (" 2026-09-23\t", " %Y-%m-%d\t", "2026-09-23 00:00:00"),
    ("2026-09-23 07", DATE + " %H", "2026-09-23 07:00:00"),
    ("59/2026-09-23", "%S/" + DATE, "2026-09-23 00:00:59"),
]
INVALID = [
    (value, DATE) for value in (
        "0000-01-01", "2026-00-01", "2026-13-01", "2026-01-00",
        "2026-01-32", "2026-04-31", "2026-02-29", "2026-02-30",
        "1900-02-29", "2100-02-29", "2026-1-01", "2026-01-1",
        "026-01-01", "02026-01-01", "202x-01-01", "+026-01-01",
        "2026/01/01", "2026-01-01x", " 2026-01-01", "2026-01-01 ",
        "2026-01-01\0", "2026-01-\x001", "２０２６-01-01")
] + [
    ("2026-01-01 " + value, FULL) for value in
    ("24:00:00", "00:60:00", "00:00:60", "-1:00:00", "1:00:00")
] + [
    ("", ""), ("2026", "%Y"), ("01-01", "%m-%d"),
    ("2026-01", "%Y-%m"), ("12:00:00", "%H:%M:%S"),
    ("2026-01-01", DATE + "%"), ("2026-01-01", DATE + "\0"),
    ("2026-01-01", "%F"), ("26-01-01", "%y-%m-%d"),
    ("2026-01-01Z", DATE + "%z"), ("2026-01-01UTC", DATE + "%Z"),
    ("2026-01-01", "%E Y-%m-%d"), ("2026-Jan-01", "%Y-%b-%d"),
    ("2026-01-01 2026", DATE + " %Y"),
    ("2026-01-01 01", DATE + " %m"),
    ("2026-01-01 01", DATE + " %d"),
    ("2026-01-01 01 01", DATE + " %H %H"),
    ("2026-01-01 01 01", DATE + " %M %M"),
    ("2026-01-01 01 01", DATE + " %S %S"),
]
# Every incomplete input and format prefix must fail without reading past it.
INVALID += [("2026-09-23 08:15:09"[:i], FULL) for i in range(19)]
INVALID += [("2026-09-23 08:15:09", FULL[:i]) for i in range(len(FULL))]


def literal(value):
    if "\0" in value:
        return "call parse_json with " + json.dumps(json.dumps(value))
    return json.dumps(value, ensure_ascii=False)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--valgrind", action="store_true")
    parser.add_argument("--binary", type=Path,
                        default=ROOT / ("kronos.exe" if os.name == "nt" else "kronos"))
    args = parser.parse_args()
    count = 0
    with tempfile.TemporaryDirectory(prefix="kronos-date-") as directory:
        path = Path(directory) / "date.kr"

        def run(source, mode, tz="UTC0", error=None, expected=None):
            nonlocal count
            if mode == "file":
                path.write_text(source, encoding="utf-8")
                command = [str(args.binary), str(path)]
            else:
                command = [str(args.binary), "-e", source]
            if args.valgrind:
                command = ["valgrind", "--quiet", "--leak-check=full",
                           "--show-leak-kinds=all", "--errors-for-leak-kinds=all",
                           "--error-exitcode=97"] + command
            result = subprocess.run(command, cwd=ROOT, capture_output=True,
                                    text=True, timeout=30 if args.valgrind else 5,
                                    env={**os.environ, "TZ": tz})
            context = (mode, tz, source, result)
            assert "AddressSanitizer" not in result.stderr, context
            assert "runtime error:" not in result.stderr, context
            if error:
                assert result.returncode == 1, context
                assert error in result.stderr, context
                assert not result.stdout.strip(), context
            else:
                assert result.returncode == 0, context
                assert not result.stderr, context
                if expected is not None:
                    assert result.stdout.strip() in expected, context
            count += 1
            return result.stdout.strip()

        for mode in ("file", "eval"):
            for form in FORMS:
                def source(text, pattern):
                    return (f"import time\nset text to {literal(text)}\n"
                            f"set pattern to {literal(pattern)}\n")

                for text, pattern, canonical in VALID:
                    stamp = int(datetime.strptime(canonical, "%Y-%m-%d %H:%M:%S")
                                .replace(tzinfo=timezone.utc).timestamp())
                    run(source(text, pattern) + f"set stamp to {form}\n"
                        f"print stamp\nprint stamp.format_date({json.dumps(FULL)})\n",
                        mode, expected={f"{stamp}\n{canonical}"})
                for text, pattern in INVALID:
                    run(source(text, pattern) + f"print {form}\n", mode,
                        error="Invalid date or unsupported date format")
                for text, pattern in ((42, DATE), ([], DATE), (None, DATE),
                                      ("2026-01-01", 42), ("2026-01-01", None)):
                    run(f"import time\nset text to {json.dumps(text)}\n"
                        f"set pattern to {json.dumps(pattern)}\nprint {form}\n",
                        mode, error="requires string arguments")
                # CRT and POSIX both understand this US daylight-saving zone.
                for text, offsets in (("2026-01-15 12:00:00", (5,)),
                                      ("2026-07-15 12:00:00", (4,)),
                                      ("2026-03-08 01:59:59", (5,)),
                                      ("2026-03-08 03:00:00", (4,)),
                                      ("2026-11-01 01:30:00", (4, 5))):
                    utc = int(datetime.strptime(text, "%Y-%m-%d %H:%M:%S")
                              .replace(tzinfo=timezone.utc).timestamp())
                    run(source(text, FULL) + f"set stamp to {form}\n"
                        f"print stamp\nprint stamp.format_date({json.dumps(FULL)})\n",
                        mode, tz="EST5EDT",
                        expected={f"{utc + offset * 3600}\n{text}" for offset in offsets})
                run(source("2026-03-08 02:30:00", FULL) + f"print {form}\n",
                    mode, tz="EST5EDT", error="not a valid local time")
                # Many failures caught in one VM, followed by a successful chain.
                recovery = "import time\n"
                for text, pattern in INVALID:
                    recovery += (source(text, pattern).replace("import time\n", "").replace("set ", "let ")
                                 + f"try:\n    print {form}\ncatch err:\n    print \"caught\"\n")
                recovery += ('print " 2026-09-23 ".trim().parse_date("%Y-%m-%d")'
                             '.format_date("%Y/%m/%d")\n')
                run(recovery, mode,
                    expected={"caught\n" * len(INVALID) + "2026/09/23"})
            for expression in (
                "call parse_date", 'call parse_date with "2026-01-01"',
                'call parse_date with "2026-01-01", "%Y-%m-%d", 0',
                "call time.parse_date", 'call time.parse_date with "2026-01-01"',
                'call time.parse_date with "2026-01-01", "%Y-%m-%d", 0',
                '"2026-01-01".parse_date()', '"2026-01-01".parse_date("%Y-%m-%d", 0)',
            ):
                run(f"import time\nprint {expression}\n", mode,
                    error="Function 'parse_date' expects 2 arguments")
            # Non-finite and out-of-range timestamps raise instead of reaching
            # an undefined time_t conversion; fractions floor to their second.
            unrepresentable = ("inf", "0 minus inf", "inf minus inf",
                               "inf divided by inf", "call exp with 700",
                               "0 minus call exp with 100")
            fractional = (("0.999", "1970-01-01 00:00:00"),
                          ("1.5", "1970-01-01 00:00:01"),
                          ("1790151309.75", "2026-09-23 08:15:09"))
            if os.name != "nt":
                fractional += (("0 minus 0.5", "1969-12-31 23:59:59"),
                               ("0 minus 1.5", "1969-12-31 23:59:58"))
            for form in ("call format_date with stamp, pattern",
                         "call time.format_date with stamp, pattern",
                         "stamp.format_date(pattern)"):
                prefix = ("import time\nset inf to call exp with 1000\n"
                          f"set pattern to {json.dumps(FULL)}\n")
                for value in unrepresentable:
                    run(prefix + f"set stamp to {value}\nprint {form}\n", mode,
                        error="Invalid date value")
                for value, expected in fractional:
                    run(prefix + f"set stamp to {value}\nprint {form}\n", mode,
                        expected={expected})
                recovery = prefix
                for value in unrepresentable:
                    recovery += (f"let stamp to {value}\ntry:\n    print {form}\n"
                                 "catch err:\n    print \"caught\"\n")
                recovery += f"let stamp to 0\nprint {form}\n"
                run(recovery, mode, expected={"caught\n" * len(unrepresentable)
                                              + "1970-01-01 00:00:00"})
    print(f"date CLI: {count} checks passed (file, -e, all three call forms)")


if __name__ == "__main__":
    main()
