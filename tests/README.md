# Kronos Test Suite

Comprehensive test suite for the Kronos programming language.

## Directory Structure

```
tests/
├── integration/
│   ├── pass/    # Tests that should execute successfully
│   └── fail/    # Expected fail tests (tests that should produce errors)
├── unit/        # Unit tests for individual components
└── framework/   # Test framework code
```

## Running Tests

### Run All Tests

```bash
./scripts/run_tests.sh
```

### Run Specific Category

```bash
# Run only passing tests
./kronos tests/integration/pass/*.kr

# Run only expected fail tests (each will produce an error)
./kronos tests/integration/fail/immutable_reassign.kr
```

## Test Categories

### Passing Tests (`tests/integration/pass/`)

The test suite includes 83 passing integration tests covering:

- Variables (immutable, mutable, typed)
- Arithmetic operations
- Comparisons and logical operators
- Control flow (if, for, while, break, continue)
- Functions (simple, parameters, local variables)
- Built-in constants and functions
- Lists (creation, indexing, slicing, iteration)
- Strings (operations, functions, methods)
- F-strings (string interpolation)
- Type conversion
- Range objects
- Module imports

### Expected Fail Tests (`tests/integration/fail/`)

The test suite includes 46 expected fail tests covering:

- Immutability violations
- Type mismatches
- Undefined variables and functions
- Division by zero
- Index out of bounds
- Wrong argument counts/types
- Invalid operations

Together these cover 129 comprehensive tests (83 passing + 46 expected fail cases).

## Test Coverage

The test suite covers:

✅ **Variables**

- Immutable (`set`) and mutable (`let`) variables
- Type annotations (`as <type>`)
- Type enforcement
- Undefined variable detection

✅ **Functions**

- Function definitions and calls
- Multiple parameters
- Local variables
- Return values
- Argument count validation

✅ **Arithmetic**

- Basic operations: `plus`, `minus`, `times`, `divided by`
- Complex expressions
- Type checking
- Division by zero prevention

✅ **Comparisons**

- Equality: `is equal`, `is not equal`
- Relational: `is greater than`, `is less than`
- Type checking

✅ **Control Flow**

- If statements with conditions
- For loops with ranges
- While loops

✅ **Built-ins**

- Pi constant (immutable)
- Math functions: `add`, `subtract`, `multiply`, `divide`
- Argument validation
- Type checking

✅ **Data Types**

- Numbers (integers and floats)
- Strings
- Booleans (`true`, `false`)
- Null values

✅ **Error Handling**

- Human-readable error messages
- Immutability enforcement
- Type safety
- Undefined reference detection

## CI/CD Integration

Tests are automatically run on every commit via GitHub Actions.

See `.github/workflows/test.yml` for the CI configuration.

## Adding New Tests

### For Passing Tests

1. Create a new file in `tests/integration/pass/` with a descriptive name
2. Add a comment describing what the test validates
3. Write Kronos code that should execute successfully
4. Run `./scripts/run_tests.sh` to verify

Example:

```kronos
# Test: String concatenation (future feature)
# Expected: Pass

set greeting to "Hello, " plus "World!"
print greeting
```

### For Expected Fail Tests

1. Create a new file in `tests/integration/fail/` with a descriptive name
2. Add a comment describing the expected error
3. Write Kronos code that should produce an error
4. Run `./scripts/run_tests.sh` to verify

Example:

```kronos
# Test: Using reserved keyword as variable
# Expected: Error: 'function' is a reserved keyword

set function to 10
```

## Test Output Format

### Successful Run

```
════════════════════════════════════════════════════════════
              KRONOS TEST SUITE
════════════════════════════════════════════════════════════

Building Kronos...
✓ Build successful

Running passing tests...
────────────────────────────────────────────────────────────
✓ PASS: 01_variables_immutable
✓ PASS: 02_variables_mutable
...

Running expected fail tests...
────────────────────────────────────────────────────────────
✓ PASS: 01_immutable_reassign
   ↳ Error: Cannot reassign immutable variable 'x'
✓ PASS: 02_type_mismatch
   ↳ Error: Type mismatch for variable 'age': expected 'number'
...

════════════════════════════════════════════════════════════
                    TEST RESULTS
════════════════════════════════════════════════════════════

Total tests:  71
Passed:       42
Failed:       29

Success rate: 59%

✓ TESTS COMPLETED
```

## Debugging Failed Tests

If a test execution fails (unexpected failure):

1. Run the specific test file directly:

   ```bash
   ./kronos tests/integration/pass/variables_immutable.kr
   ```

2. Check the output and error messages

3. Compare with the expected behavior in the test file's comment

4. Use `make clean && make` if you suspect a build issue

## Performance Tests

For performance testing, use the dedicated `benchmarks/` directory (future).

## Related Documentation

- [Language Reference](https://kronos.nedanwr.dev/docs/language/variables) - Complete syntax guide
- [PROJECT.md](../docs/PROJECT.md) - Architecture and implementation details
- [COVERAGE_ANALYSIS.md](COVERAGE_ANALYSIS.md) - Test coverage analysis

## Date parsing regressions

Run `make test-date` for 670 timeout-protected CLI checks through files and `-e`, covering direct, module-qualified, and method calls. The suite asserts exact timestamps and formatted output, calendar boundaries, invalid formats and arguments, UTC and daylight-saving behavior, and recovery after caught errors. Run `python3 tests/cli/test_date.py --valgrind` for the same checks with every leak kind treated as an error.

`make test-unit` includes date VM tests that check every input/format prefix pair, embedded NULs, ownership cleanup, calendar limits, and repeated exception recovery. `make test-lsp` covers diagnostics and completion while editing date calls and chains.

`make test-date-native` builds and runs just the date VM tests without the POSIX CLI or LSP. On Windows, use MSYS2 UCRT64 with GCC, make, gperf, and Python installed:

```sh
make test-date-native CC=gcc EXEEXT=.exe LDFLAGS="-lm -pthread"
```

This target starts with `TZ=UTC0`; the calendar test also checks `EST5EDT` and restores the original timezone afterward. The Windows CI job runs this target. It validates the native compiler/VM and Windows CRT, not a full Windows CLI build.

## Built-in editor metadata

Editor features read built-in names, parameters, argument counts, module names, and receiver types from one table, `src/lsp/lsp_builtins.c`. `make test-unit` checks that table against the VM: every registered built-in must have metadata and every metadata entry must exist in the VM. For each built-in, the unit tests also call the runtime with argument counts from zero to two more than its parameter count. The runtime must reject exactly the counts the editor rejects.

`make test-lsp` covers the core standard library functions in direct, module-qualified, and method calls. The tests check signature help, hover, argument-count and receiver-type diagnostics, inlay hints, receiver-aware and module completion, incomplete calls, later chain segments, and user functions that shadow built-ins. `make test-lsp-memory` runs the LSP under Valgrind across every integration and example file, including partial edits; the memory-check workflow runs it.
