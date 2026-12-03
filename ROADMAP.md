# Kronos Roadmap

This document outlines the planned features and release schedule for Kronos.

## Current Status

**Current Version:** 0.5.2-beta
**Status:** ✅ Completed - Website runtime migration

### What's Available Now

- ✅ Core language features (variables, types, operators, control flow)
- ✅ Functions with parameters and return values
- ✅ Logical operators (`and`, `or`, `not`)
- ✅ Lists/arrays with full operations (indexing, slicing, iteration)
- ✅ Maps/dictionaries with hash table implementation (literals, indexing, key-value storage)
- ✅ String operations (concatenation, indexing, slicing, built-ins)
- ✅ F-strings (string interpolation)
- ✅ Enhanced standard library (math functions, type conversion, list utilities)
- ✅ Module system (built-in modules like `math`)
- ✅ Enhanced control flow (else-if, break, continue)
- ✅ LSP support (error checking, go-to-definition, hover, completions)
- ✅ Range objects (literals, indexing, slicing, iteration, length)
- ✅ Advanced language features (lambdas, comprehensions, pattern matching, multi-return values)
- ✅ Function enhancements (default parameters, variadic functions, named arguments)
- ✅ Enhanced type system (generic types, type aliases, union types)
- ✅ Runtime diagnostics and LSP improvements (debug statements, signature help, semantic tokens, inlay hints)
- ✅ Website migration to TanStack Start for 0.5.2-beta

---

### Version 0.4.0: "Modules & Error Handling"

**Target:** Q4 2025
**Status:** ✅ Completed

#### Planned Features

- ✅ **Range Objects** - First-class range support (completed)

  - Range literals: `range 1 to 10`, `range 0 to 100 by 5`
  - Range indexing: `r at 0`, `r at -1` (supports positive and negative indices)
  - Range length: `call len with r`
  - Range iteration: `for i in r:`
  - Range slicing: `r from 2 to 5`

- ✅ **Type Conversion Functions** - Complete type conversion utilities (completed)

  - `to_number()` - ✅ Convert string to number
  - `to_bool()` - ✅ Convert string/number to boolean
  - `to_string()` - ✅ Already implemented

- ✅ **Dictionaries/Maps** - Key-value storage with hash table implementation (completed)

  - Map literals: `map key: value, key2: value2`
  - Map indexing: `map at key` (supports string, number, boolean, and null keys)
  - Map operations: `map_get()`, `map_set()`, `map_delete()`
  - Hash table implementation with automatic growth
  - Memory management with reference counting and garbage collection
  - Map printing and equality comparison

  ```kronos
  set person to map name: "Alice", age: 30, city: "NYC"
  print person at "name"
  # Note: Map assignment (let person at "age" to 31) deferred to future
  ```

- ✅ **File-based Module System** - Import code from other `.kr` files (completed)

  ```kronos
  import utils from "mylib.kr"
  # Modules are executed when imported
  # Functions and variables from modules are accessible via module namespace
  ```

- ✅ **Core Operator Improvements** - Missing fundamental operators (completed)

  - ✅ Modulo operator (`mod`): `set remainder to 10 mod 3` → `1`
  - ✅ Unary negation (`-x`): `set neg to -value` instead of `0 minus value`

- ✅ **Mutable Collection Operations** - In-place modification of collections (completed)

  - ✅ List index assignment: `let nums at 0 to 10` (modify list element)
  - ✅ Map key deletion: `delete person at "age"` (remove key from map)

  ```kronos
  let nums to list 1, 2, 3
  let nums at 0 to 10      # nums is now [10, 2, 3]

  let person to map name: "Alice", age: 30
  delete person at "age"   # person is now {name: "Alice"}
  ```

- ✅ **Exception Handling** - Try/catch/finally blocks for better error management (completed)

  ```kronos
  try:
      raise ValueError "Invalid input"
  catch ValueError as e:
      print "Caught ValueError:", e
  catch error:
      print "Caught error:", error
  finally:
      print "Cleanup"
  ```

- ✅ **File I/O Operations** - Complete file system interface (completed)

  ```kronos
  set content to call read_file with "data.txt"
  call write_file with "output.txt", content
  set lines to call read_lines with "data.txt"
  set exists to call file_exists with "data.txt"
  set files to call list_files with "."
  ```

- ✅ **Path Operations** - File path utilities (completed)

  ```kronos
  set full_path to call join_path with "dir", "file.txt"
  set dir to call dirname with "/path/to/file.txt"
  set file to call basename with "/path/to/file.txt"
  ```

- ✅ **Regular Expressions** - Pattern matching and text processing (completed)

  ```kronos
  import regex
  set matches to call regex.match with "hello", "h.*o"
  set result to call regex.search with "hello world", "world"
  set all_matches to call regex.findall with "cat, bat, sat", "[a-z]at"
  ```

- ✅ **LSP Improvements** (Completed)

  - ✅ Hover info for file-based modules (show module path and exports)
  - ✅ Module function validation (verify functions exist in imported modules)
  - ✅ Find all references
  - ✅ Rename symbol
  - ✅ Code actions & quick fixes
  - ✅ Document formatting
  - ✅ Workspace symbols
  - ✅ Code lens

- ✅ **REPL Expression Statements** - Python-like interactive shell (completed)

  - ✅ Allow expressions to be used as statements in the REPL
  - ✅ Automatically print expression results (like Python's interactive shell)
  - ✅ Support for evaluating expressions like `10 plus 20` directly in the REPL
  - ✅ Example: Running `./kronos` and typing `42` or `10 plus 20` will print the result
  - ✅ Command-line execution flag: `./kronos -e "print 42"` to execute code without entering REPL
  - ✅ Support multiple `-e` flags: `./kronos -e "set x to 10" -e "print x"`

- ✅ **REPL Line Editing & History** - Enhanced interactive experience (completed)

  - ✅ Arrow key navigation (up/down for history, left/right for editing)
  - ✅ Command history (configurable size: 100 entries, persistent across sessions via `.kronos_history`)
  - ✅ Tab completion (keywords, function names, variable names)
  - ✅ Basic editing (backspace, delete, home/end keys)
  - ✅ Implemented using **linenoise**: Lightweight, single-file library, BSD license, no external dependencies
  - History is automatically saved to `.kronos_history` file in the current directory
  - Tab completion provides suggestions for all Kronos keywords, user-defined functions, and global variables

- ✅ **Code Documentation Improvements** - Improve comment quality (completed)

  - ✅ Improve comments to explain "why" rather than just "what"
  - ✅ Add design decision documentation
  - ✅ Document edge cases and non-obvious behavior
  - Incremental improvement as code is modified (ongoing)

- 📋 **Code Refactoring** - Improve code organization (future)
  - Refactor functions with long parameter lists (5+ parameters) to use parameter structs
  - Example: `call_module_function()` currently takes 5 parameters; consider using a struct for better maintainability

---

### Version 0.4.5: "Website & Documentation"

**Target:** Q1 2026
**Status:** ✅ Completed

#### Completed Features

- ✅ **Official Website** - Public-facing website at kronos.nedanwr.dev

  - Modern, responsive dark-themed design
  - Interactive code examples with syntax highlighting
  - Live code playground with WebAssembly execution
  - Comprehensive documentation and tutorials
  - Download links and installation instructions
  - Examples gallery with runnable code snippets
  - Community links (GitHub, discussions, etc.)

- ✅ **Documentation Website** - Integrated documentation site

  - Full language reference documentation
  - Tutorials and getting started guides
  - Example programs and use cases
  - Search functionality
  - Dark theme with syntax highlighting

- ✅ **Interactive Playground** - Web-based code editor

  - In-browser Kronos code editor
  - TextMate-based syntax highlighting
  - WebAssembly-powered code execution
  - Real-time output and error display
  - Compile-time warnings (e.g., division by zero)
  - Example templates for all language features
  - Keyboard shortcut support (⌘/Ctrl+Enter to run)

- ✅ **Compiler Enhancements** - Improved diagnostics

  - Compile-time warning system
  - Division/modulo by zero detection
  - Fixed `else if` control flow bug

**Technical Implementation:**

- Next.js with Fumadocs for static site generation
- Custom TextMate grammar-based syntax highlighting
- WebAssembly VM via Emscripten compilation
- Hosted on Vercel at kronos.nedanwr.dev

---

### Version 0.5.0: "Advanced Language Features"

**Target:** Q1 2026
**Applied:** Q3 2026
**Status:** ✅ Completed

#### Planned Features

- ✅ **String Interpolation Enhancements** - Advanced formatting features (completed)

  ```kronos
  set price to 19.99
  set formatted to f"Price: {price:.2f}"  # Format specifiers
  set padded to f"|{x:>10}|"              # Width and alignment
  set zeroed to f"{num:0>5}"              # Fill characters
  ```

- ✅ **Anonymous Functions / Lambdas** - First-class functions (foundation for functional features) (completed)

  ```kronos
  set double to function with x: return x times 2
  set add to function with a, b:
      return a plus b
  print call double with 5  # Prints: 10
  ```

- ✅ **Multiple Return Values** - Tuple returns and destructuring (completed)

  ```kronos
  function divide_with_remainder with a, b:
      return q, r

  set q, r to call divide_with_remainder with 10, 3
  set x, y to y, x  # Swap
  ```

- ✅ **Function Enhancements** - Extended function capabilities (completed)

  - ✅ Default parameter values: `function greet with name, greeting="Hello":`
  - ✅ Variadic functions: `function sum with ...numbers:`
  - ✅ Named arguments: `call create_user with name: "Alice", age: 30`

- ✅ **List Utilities (Higher-Order)** - `filter()` and `map()` functions (requires lambdas) (completed)

  ```kronos
  set evens to filter numbers with function with x: return x mod 2 is equal 0
  set doubled to map numbers with function with x: return x times 2
  ```

- ✅ **List Comprehensions** - Concise list creation (syntax sugar for filter/map) (completed)

  ```kronos
  set squares to [x times x for x in range 1 to 10]
  set evens to [x for x in range 1 to 20 if x mod 2 is equal 0]
  ```

- ✅ **Pattern Matching** - Advanced control flow (completed)

  ```kronos
  match value:
      case 1:
          print "One"
      case 2:
          print "Two"
      default:
          print "Other"
  ```

  - Match value is evaluated once per statement
  - `case` branches are checked top to bottom
  - `default` is optional, but must appear last when present

- ✅ **Type System Enhancements** - Generic/union/alias support (completed)

  - ✅ Generic types: `list<number>`, `map<string, number>`
  - ✅ Type aliases: `type Point to map x: number, y: number`
  - ✅ Multi-type support: `as number or string`

- ✅ **Debugging Support** - Lightweight runtime diagnostics (completed)

  ```kronos
  debug "Variable x:", x
  ```

  - ✅ `debug` statement with one or more expressions
  - ✅ Runtime output with consistent `[DEBUG]` prefix
  - ✅ LSP coverage for completions, diagnostics, and symbol references inside debug statements

- ✅ **LSP Improvements** (completed)
  - ✅ Signature help
  - ✅ Semantic tokens
  - ✅ Inlay hints
  - ✅ Call hierarchy
  - ✅ Code folding
  - ✅ Bracket pair colorization

---

### Version 0.5.1: "Runtime & LSP Hardening"

**Applied:** Q3 2026
**Status:** ✅ Completed

#### Completed Features

- ✅ **Runtime Fixes** - Hardened exception, string, path, regex, and directory-listing behavior

  - Improved `try`/`finally` execution by validating jump targets and preserving exception handlers correctly
  - Reworked `contains` and `replace` substring scanning for more accurate edge-case behavior
  - Improved Windows directory listing with UTF-8 path handling
  - Added graceful errors for builds without POSIX regex support

- ✅ **Compiler Hardening** - Safer bytecode diagnostics and default-value compilation

  - Added metadata validation for function and call bytecode printing
  - Improved diagnostics for truncated `OP_DEFINE_FUNC` and `OP_CALL_FUNC` instructions
  - Added allocation checks while compiling default parameter values

- ✅ **LSP Fixes** - More robust module, hover, rename, and diagnostics behavior

  - Normalized module paths for relative imports
  - Treated disk-restricted module loading as pending instead of failing hard
  - Expanded hover markdown buffers and JSON escaping
  - Improved rename handling for strings with unescaped quotes
  - Tightened loop-variable scope diagnostics

- ✅ **Memory Management** - Tuple values are tracked during garbage collection

  - Added GC marking for tuple items
  - Covered tuple allocation accounting with regression tests

- ✅ **Testing & Coverage Tooling** - Expanded confidence for release validation

  - Added LSP tests to CI
  - Added optional lcov line/branch coverage reporting
  - Added regression tests for `try`/`catch`/`finally`, `try`/`finally`, `math.rand`, and slicing-to-end behavior
  - Improved cleanup of generated test artifacts

---

### Version 0.5.2: "Website Runtime Migration"

**Applied:** Q3 2026
**Status:** ✅ Completed

#### Completed Features

- ✅ **TanStack Start Website Migration** - Move the documentation site from Next.js routing to TanStack Start

  - Replaced Next.js app routes with TanStack file routes
  - Added Vite build/dev/preview workflow
  - Added TanStack router setup with scroll restoration and intent preloading
  - Ported docs, playground, search API, OG image, `llms-full.txt`, and home routes
  - Updated Fumadocs provider and MDX loading for TanStack integration

- ✅ **Website Build Tooling** - Align frontend dependencies and configuration with the new runtime

  - Removed Next.js-specific config and dependencies
  - Added TanStack Start, TanStack Router, Vite, React plugin, and tsconfig paths support
  - Updated TypeScript, ESLint, source config, lockfile, and package scripts for the Vite pipeline

---

### Version 0.6.0: "Core Runtime Beta"

**Target:** Q3 2026
**Status:** 📋 Planned

#### Scope

- ✅ **Core Standard Library Completion (Beta)** - Runtime functions, editor support, and native Windows date validation implemented
  - **Math:** `sin()`, `cos()`, `tan()`, `asin()`, `acos()`, `atan()`, `log()`, `log10()`, `exp()`, `cbrt()`
  - **String:** `find()`, `rfind()`, `count()`, `capitalize()`, `title()`
  - **Date/Time:** `now()`, `format_date()`, `parse_date()`, `sleep()`
    - `parse_date()` shares strict numeric formats and local-time validation across native platforms. See the [date API](website/content/docs/api/runtime-functions.mdx) for supported directives, DST behavior, and timestamp limits.
    - Windows VM tests pass natively in the UCRT64 CI job, including the CRT's timestamp range boundaries. The full Windows CLI/REPL port remains incomplete.
  - **Collections:** `zip()`, `enumerate()`, `any()`, `all()`, `sum()`
  - **System:** `exit()`, `args()`, `env()`
  - **JSON:** `parse_json()`, `to_json()`
  - **Modules in scope:** `math`, `string`, `os`, `json`, `time`, `collections`, `regex`
  - **Editor support:** Signature help, hover, argument-count and receiver-type diagnostics, inlay hints, and module and method completion cover every built-in in direct, module-qualified, and method calls. Method signatures omit the receiver, and method completion is filtered by the receiver's type when it is known. Unit tests check the editor metadata against the runtime.

- ✅ **Method Chaining (Beta)** - Fluent API support with parser/runtime and LSP hardening (completed)

  ```kronos
  set result to text.uppercase().trim().split(" ")
  set processed to list 1, 2, 3.filter(function with x: return x is greater than 2).map(function with x: return x times 2)
  ```

- ✅ **Baseline Optimizations (Beta)** - Safe compile-time optimizations targeted for 1.0 (completed)
  - Dedicated optimization pass framework integrated with bytecode emission
  - Constant folding for literal arithmetic, comparisons, boolean operations, unary operations, and string concatenation
  - Dead code elimination after guaranteed `return`, `raise`, `break`, and `continue` terminators across nested statement blocks

---

### Version 0.7.0: "Tooling & LSP Beta"

**Target:** Q4 2026
**Status:** 📋 Planned

#### Scope

- **Code Formatter (Beta)** - Opinionated formatter (like `gofmt`/`rustfmt`)

  ```bash
  kronos format <file>
  kronos format --check <file>
  ```

- **Linter (Beta)** - Code quality checks

  ```bash
  kronos lint <file>
  kronos lint --fix <file>
  ```

- **Test Runner & Test Module (Beta)** - Built-in testing workflow and module APIs

  ```bash
  kronos test
  kronos test --verbose
  ```

- **Documentation Generator (Beta)** - Generate docs from code

  ```bash
  kronos doc
  kronos doc --output docs/
  ```

- **LSP Complete (Beta)** - Full language server protocol support
  - All previous LSP features
  - Workspace symbols
  - Call hierarchy
  - Multi-root workspace support
  - Production-ready performance targets

- **CLI Utilities (Beta)** - `parse_args()` and argument parsing utilities used by tooling

- **Loop-Body Binding Semantics** - Settle how `set` behaves inside loop bodies before the 1.0 spec lock
  - Today, `set` inside a `for` body fails on the second iteration with "Cannot reassign immutable variable", forcing `let` for per-iteration values
  - Each iteration should get a fresh scope so immutable per-iteration bindings work as expected
  - Add integration tests and LSP diagnostics covering the chosen semantics

- **Benchmark Runner (Beta)** - Track performance over time

  ```bash
  kronos bench
  kronos bench --compare baseline.json
  ```

  - Benchmark scripts live in `tests/benchmarks/` with small committed datasets for CI
  - Large local datasets are supported but not required for CI
  - Results report wall time, throughput, and peak memory, and flag regressions against a stored baseline

- **Profiler (Beta)** - Per-function and per-builtin timing

  ```bash
  kronos --profile script.kr
  ```

  - Reports time and call counts for user functions and built-ins
  - Provides the data needed for profile-guided optimization in 0.8.0

---

### Version 0.8.0: "Concurrency & Ecosystem Beta"

**Target:** Q1 2027
**Status:** 📋 Planned

#### Scope

- **Concurrency (Beta)** - Goroutines and channels (Go-inspired)

  ```kronos
  spawn task with:
      for i in range 1 to 10:
          print "Task:", i

  set ch to channel
  spawn sender with ch:
      send ch, "hello"
  set msg to receive ch
  ```

- **Networking & Data Modules (Beta)** - `http`, `csv`, and `crypto` module hardening
  - **HTTP:** `http_get()`, `http_post()`, HTTP server (requires concurrency)
  - **CSV:** `read_csv()`, `write_csv()`, `parse_csv()`, `to_csv()`
  - **Crypto:** `sha256()`, `sha512()`, `random_bytes()`, `secure_random_int()`
  - **Crypto (legacy/checksum only):** `md5()`, `sha1()` (insecure for password hashing/signatures)

- **Streaming File I/O (Beta)** - Process files larger than memory
  - File handles: `open_file()`, `read_line()`, `read_chunk()`, `write()`, `close()`
  - Lazy line iteration: `for line in call open_file with "data.ndjson":` holds one line in memory at a time
  - Handles are closed automatically when their reference count drops to zero, and explicitly via `close()`
  - `read_csv()` and newline-delimited JSON parsing build on the same streaming reader
  - Goal: parse a 36.5 GB newline-delimited JSON file with peak memory bounded by the longest line, not the file size

  ```kronos
  import json
  set file to call open_file with "events.ndjson"
  for line in file:
      let event to call json.parse_json with line
  ```

- **Iterator Protocol (Beta)** - One mechanism for anything a `for` loop can consume
  - File handles, ranges, `enumerate()`, `zip()`, and CSV readers produce values on demand through a shared protocol instead of special cases in the VM
  - Designed together with Streaming File I/O

- **JSON Parsing Performance** - Raise `json.parse_json` throughput
  - Current baseline: about 90 MB/s, about 89% of run time when parsing newline-delimited JSON
  - Reduce allocations per value, including interning repeated object keys
  - Measured with the benchmark runner

- **Parallel Data Processing Example** - Streaming reader feeding parser workers over channels
  - Demonstrates concurrency and streaming I/O together
  - Shipped as a documented example and benchmark

- **Package Manager (Beta)** - Install and manage packages

  ```bash
  kronos install <package>
  kronos list
  kronos remove <package>
  ```

- **Advanced Runtime Optimizations (Beta-only in 0.8.0)** - Promote to 1.0 only after stability and profiling wins are proven
  - Inline caching for method calls
  - Profile-guided optimization
  - **F-string Expression Parsing Optimization** - Parse embedded expressions inline
    - Currently f-strings re-tokenize embedded expressions, which is inefficient
    - Optimize by tracking source positions in tokens and parsing inline
    - Requires architectural changes: position tracking, substring parsing capability
    - Will eliminate redundant tokenization for f-string expressions

---

### Version 1.0.0: "Production Release"

**Target:** After 0.8.0 exits beta
**Status:** 📋 Planned

#### Release Criteria (No Major Net-New Features)

- **Language Stability**
  - All core language features from 0.4.x-0.8.x are specification-locked
  - No known parser/runtime crashers in common usage paths

- **Core Library Stability**
  - `math`, `string`, `os`, `json`, `time`, `collections`, and `regex` are stable and documented
  - Backward compatibility policy published for standard library APIs

- **Tooling & DX Baseline**
  - Formatter, linter, test runner, and docs generator exit beta with stable CLI behavior
  - LSP features meet performance and correctness targets in medium-sized workspaces

- **Beta Graduation Rules**
  - Concurrency, package manager, and `http`/`csv`/`crypto` modules graduate only if 0.8.0 feedback is positive
  - Features that do not meet quality gates remain in beta and roll into post-1.0 releases

- **Operational Readiness**
  - Cross-platform CI coverage and release automation are in place
  - Migration guide and 1.0 compatibility guarantees are published

---

## Post-1.0.0 (Future)

### Advanced Features

- **Supervisor Trees / Fault Tolerance** (Erlang-style)

  - Process supervision
  - Restart strategies
  - Fault isolation

- **Package Manager (Advanced)**

  - Version resolution
  - Dependency graph
  - Lock files (`kronos.lock`)
  - Package caching
  - Offline mode support
  - Parallel package installation
  - Dependency conflict resolution

- **First-Party Installable Packages**

  - `@kronos/yaml` - YAML parsing and generation
  - `@kronos/toml` - TOML parsing and generation
  - `@kronos/xml` - XML parsing and generation
  - `@kronos/websocket` - WebSocket client and server
  - `@kronos/math-advanced` - Advanced mathematical functions
  - `@kronos/collections-advanced` - Advanced data structures
  - `@kronos/debug` - Enhanced debugging utilities

- **Web Templating Engine** (Blade-like)

  - Template inheritance
  - Component system
  - HTML escaping
  - Control flow directives

- **Performance Optimizations**

  - JIT compilation
  - Hot path optimization
  - Profile-guided optimization
  - **Dynamic String Intern Table** - Configurable and growable intern table
    - Replace fixed-size hash table with dynamically allocated table
    - Support for configuration via environment variable or API
    - Automatic growth when load factor exceeds threshold
    - Rehashing logic for table expansion
    - Improved memory efficiency for programs with many unique strings
  - **Relative Epsilon Comparison** - Improved floating-point comparison accuracy
    - Replace fixed epsilon with magnitude-scaled relative epsilon
    - More accurate comparisons for very large numbers (e.g., 1e20)
    - More accurate comparisons for very small numbers
    - Better handling of floating-point precision across different numeric ranges

- **Advanced Type System**
  - Optional static typing
  - Type inference
  - Generic types
  - Type constraints

---

## Feature Requests & Feedback

Have a feature idea? We'd love to hear from you! Please open an issue on GitHub to discuss.

## Contributing

Interested in contributing? Check out our [contributing guidelines](CONTRIBUTING.md) (coming soon) or review the [development documentation](docs/PROJECT.md).

---

**Last Updated:** July 2026
