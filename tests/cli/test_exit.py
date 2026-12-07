#!/usr/bin/env python3
"""Check real process statuses and halt behavior for files, -e, and --execute."""

import argparse
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
BINARY = ROOT / "kronos"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--valgrind", action="store_true",
                        help="check every invocation for memory errors and leaks")
    options = parser.parse_args()
    count = 0

    with tempfile.TemporaryDirectory(prefix="kronos-exit-") as directory:
        directory = Path(directory)

        def run(command, stdin=None):
            """Run a command, under Valgrind when requested, and check its report."""
            if options.valgrind:
                logfile = directory / "valgrind.log"
                command = [
                    "valgrind", "--leak-check=full", "--show-leak-kinds=all",
                    "--errors-for-leak-kinds=all", "--track-origins=yes",
                    "--error-exitcode=97", f"--log-file={logfile}",
                ] + command
            result = subprocess.run(command, cwd=ROOT, text=True, input=stdin,
                                    capture_output=True,
                                    timeout=60 if options.valgrind else 5)
            if options.valgrind:
                report = logfile.read_text()
                # Check the report too: a requested exit status can equal 97.
                assert "ERROR SUMMARY: 0 errors" in report, report
            return result

        def check(mode, sources, status, output, error=None, missing_tail=False):
            nonlocal count
            command = [str(BINARY)]
            for index, source in enumerate(sources):
                if mode == "file":
                    path = directory / f"{index}.kr"
                    path.write_text(source, encoding="utf-8")
                    command.append(str(path))
                else:
                    command.extend([mode, source])
            if missing_tail:
                command.append(str(directory / "does-not-exist.kr"))
            result = run(command)
            context = (mode, sources, result)
            assert result.returncode == status, context
            assert result.stdout == output, context
            if error is None:
                assert not result.stderr, context
            else:
                assert error in result.stderr, context
                assert "AddressSanitizer" not in result.stderr, context
                assert "runtime error:" not in result.stderr, context
            count += 1

        for mode in ("file", "-e", "--execute"):
            for call in ("call exit", "call os.exit"):
                for status in (None, 0, 1, 7, 42, 97, 255):
                    expression = call if status is None else f"{call} with {status}"
                    source = (f'import os\nprint "before"\n{expression}\n'
                              'print "unreachable"\n')
                    expected = 0 if status is None else status
                    check(mode, [source], expected, "before\n")
                    # A later valid program must not run, even for exit(0).
                    check(mode, [source, 'print "later"\n'], expected, "before\n")
                    # A later syntax error must not even be parsed.
                    check(mode, ['print "first"\n', source, 'set to\n'],
                          expected, "first\nbefore\n")

            # File mode must stop before attempting to open the next file.
            if mode == "file":
                check(mode, ["import os\ncall os.exit with 7\n"], 7, "",
                      missing_tail=True)

            # Exercise cleanup with globals, a call frame, and allocated locals.
            check(mode, [
                'import os\nset items to [["one"], ["two"]]\n'
                'function stop:\n'
                '    set local_items to [["three"], ["four"]]\n'
                '    call os.exit with 7\n'
                '    print "inside unreachable"\n'
                'call stop\nprint "outside unreachable"\n',
                'print "later"\n',
            ], 7, "")

            # An explicit exit has the same precedence over earlier errors in
            # both drivers; without exit, errors still produce failure.
            for status in (0, 7):
                check(mode, ["print missing_variable\n",
                             f"import os\ncall os.exit with {status}\n",
                             'print "later"\n'], status, "", "Undefined variable")
            check(mode, ['set value to "shared"\n', 'print value\n'], 0, "shared\n")
            check(mode, ["print missing_variable\n", 'print "continued"\n'],
                  1, "continued\n", "Undefined variable")

            # Invalid requests remain runtime errors, never successful exits.
            for argument in ('-1', '256', '1.5', '"7"', 'null'):
                check(mode, [f"import os\ncall os.exit with {argument}\n"],
                      1, "", "Function 'exit' requires an integer from 0 to 255")
            check(mode, ["import os\ncall os.exit with 0, 7\n"],
                  1, "", "Function 'exit' expects at most 1 argument")

        # The REPL stops reading submissions after exit and reports its status.
        banner = "Kronos REPL - Type 'exit' or 'quit' to quit (or Ctrl+C)\n"
        for status in (0, 7, 255):
            for later in ('print "later"', "set to"):
                submissions = ['print "before"', "import os",
                               f"call os.exit with {status}", later]
                result = run([str(BINARY)],
                             stdin="\n\n".join(submissions) + "\n\n")
                context = (submissions, result)
                assert result.returncode == status, context
                assert result.stdout == banner + "before\n", context
                assert "TO" not in result.stderr, context
                count += 1

    print(f"exit CLI: {count} checks passed (file, -e, --execute, REPL)")


if __name__ == "__main__":
    main()
