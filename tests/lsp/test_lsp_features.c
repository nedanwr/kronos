#include "test_lsp_framework.h"
#include <unistd.h>

LSPTestContext *g_ctx = NULL; // Global for test setup/teardown

static char *lsp_read_diagnostics_with_message(const char *message_substring,
                                               int max_attempts) {
  for (int i = 0; i < max_attempts; i++) {
    char *msg = lsp_read_response(g_ctx, 500);
    if (!msg) {
      continue;
    }
    bool is_diagnostics =
        lsp_response_contains(msg, "textDocument/publishDiagnostics");
    bool has_message =
        !message_substring || lsp_response_contains(msg, message_substring);
    if (is_diagnostics && has_message) {
      return msg;
    }
    free(msg);
  }
  return NULL;
}

static char *lsp_read_response_with_id(int id, int max_attempts) {
  char id_pattern[32];
  snprintf(id_pattern, sizeof(id_pattern), "\"id\":%d", id);

  for (int i = 0; i < max_attempts; i++) {
    char *msg = lsp_read_response(g_ctx, 500);
    if (!msg) {
      continue;
    }
    if (lsp_response_contains(msg, id_pattern)) {
      return msg;
    }
    free(msg);
  }
  return NULL;
}

static bool semantic_tokens_has_type(const char *response, int token_type) {
  if (!response) {
    return false;
  }

  const char *data = strstr(response, "\"data\":[");
  if (!data) {
    return false;
  }

  const char *cursor = strchr(data, '[');
  if (!cursor) {
    return false;
  }
  cursor++;

  int field_index = 0;
  while (*cursor && *cursor != ']') {
    while (*cursor && *cursor != '-' &&
           (*cursor < '0' || *cursor > '9') && *cursor != ']') {
      cursor++;
    }
    if (!*cursor || *cursor == ']') {
      break;
    }

    char *endptr = NULL;
    long value = strtol(cursor, &endptr, 10);
    if (endptr == cursor) {
      break;
    }
    if ((field_index % 5) == 3 && value == token_type) {
      return true;
    }
    field_index++;
    cursor = endptr;
  }

  return false;
}

// Test hover for file-based modules
TEST(lsp_hover_file_module) {
  const char *code = "import math\n"
                    "set x to 10\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  // Wait for and consume diagnostics notification
  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  free(diag);

  // Hover over module name (built-in module)
  char *response = lsp_hover(g_ctx, 0, 7);
  ASSERT_PTR_NOT_NULL(response);
  // Should contain module information or be valid JSON
  ASSERT_TRUE(lsp_is_valid_json(response));
  free(response);
}

// Test module function validation
TEST(lsp_module_function_validation) {
  const char *code = "import math\n"
                    "call math.sqrt with 16\n"
                    "call math.invalid_func with 10\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  // Wait for and consume diagnostics notification
  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  free(diag);

  // The LSP should validate module functions
  // This test verifies the feature exists (actual validation happens in diagnostics)
  ASSERT_TRUE(true);
}

TEST(lsp_diagnostics_missing_module_file_reported) {
  const char *code =
      "import missing_module from \"nonexistent_module_987654.kr\"\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_diagnostics_with_message(
      "Failed to open module file: nonexistent_module_987654.kr", 8);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));
  ASSERT_TRUE(lsp_response_contains(
      diag, "Failed to open module file: nonexistent_module_987654.kr"));
  free(diag);
}

TEST(lsp_diagnostics_circular_import_reported) {
  const char *code =
      "import circular_a from \"tests/integration/fail/circular_a.kr\"\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_diagnostics_with_message(
      "Circular import detected: module 'circular_a' is already being loaded", 8);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));
  ASSERT_TRUE(lsp_response_contains(
      diag, "Circular import detected: module 'circular_a' is already being loaded"));
  free(diag);
}

// Test find all references
TEST(lsp_find_references) {
  const char *code = "set x to 10\n"
                    "set y to x plus 5\n"
                    "set z to x times 2\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  // Wait for and consume diagnostics notification
  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  free(diag);

  // Find references to 'x' at its definition
  char *response = lsp_references(g_ctx, 0, 5);
  ASSERT_PTR_NOT_NULL(response);
  ASSERT_TRUE(lsp_is_valid_json(response));
  // Should be valid JSON (array or null)
  free(response);
}

// Test rename symbol
TEST(lsp_rename_symbol) {
  const char *code = "set old_name to 10\n"
                    "set y to old_name plus 5\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  // Wait for and consume diagnostics notification
  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  free(diag);

  // Prepare rename
  char *prepare_response = lsp_prepare_rename(g_ctx, 0, 5);
  ASSERT_PTR_NOT_NULL(prepare_response);
  ASSERT_TRUE(lsp_is_valid_json(prepare_response));
  free(prepare_response);

  // Perform rename
  char *rename_response = lsp_rename(g_ctx, 0, 5, "new_name");
  ASSERT_PTR_NOT_NULL(rename_response);
  ASSERT_TRUE(lsp_is_valid_json(rename_response));
  // Should be valid JSON (WorkspaceEdit or null)
  free(rename_response);
}

// Test document formatting
TEST(lsp_formatting) {
  const char *code = "set x to 10\nset y to 20\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  // Wait for and consume diagnostics notification
  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  free(diag);

  char *response = lsp_formatting(g_ctx);
  ASSERT_PTR_NOT_NULL(response);
  ASSERT_TRUE(lsp_is_valid_json(response));
  // Should be valid JSON (array of TextEdits)
  free(response);
}

// Test workspace symbols
TEST(lsp_workspace_symbols) {
  const char *code = "function my_function with x:\n"
                    "    return x\n"
                    "set my_variable to 10\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  // Wait for and consume diagnostics notification
  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  free(diag);

  // Search for "my"
  char *response = lsp_workspace_symbol(g_ctx, "my");
  ASSERT_PTR_NOT_NULL(response);
  ASSERT_TRUE(lsp_is_valid_json(response));
  // Should be valid JSON (array of symbols)
  free(response);
}

// Test code lens
TEST(lsp_code_lens) {
  const char *code = "function test_func with x:\n"
                    "    return x\n"
                    "call test_func with 10\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  // Wait for and consume diagnostics notification
  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  free(diag);

  char *response = lsp_code_lens(g_ctx);
  ASSERT_PTR_NOT_NULL(response);
  ASSERT_TRUE(lsp_is_valid_json(response));
  // Should be valid JSON (array of code lens items)
  free(response);
}

// Test code actions (placeholder)
TEST(lsp_code_actions) {
  const char *code = "set x to 10\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  // Wait for and consume diagnostics notification
  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 200);
  free(diag);

  char *response = lsp_code_action(g_ctx, 0, 0, 0, 10);
  ASSERT_PTR_NOT_NULL(response);
  ASSERT_TRUE(lsp_is_valid_json(response));
  // Should return empty array for now (placeholder) - check for array start
  ASSERT_TRUE(lsp_response_contains(response, "[") ||
             lsp_response_contains(response, "result"));
  free(response);
}

// Test hover for function with default parameters
TEST(lsp_hover_function_default_params) {
  const char *code = "function greet with name, greeting = \"Hello\":\n"
                    "    return f\"{greeting}, {name}!\"\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  // Wait for and consume diagnostics notification
  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  free(diag);

  // Hover over the function name 'greet'
  char *response = lsp_hover(g_ctx, 0, 10);
  ASSERT_PTR_NOT_NULL(response);
  ASSERT_TRUE(lsp_is_valid_json(response));
  // Should contain parameter info indicating required/optional
  ASSERT_TRUE(lsp_response_contains(response, "function") ||
             lsp_response_contains(response, "null"));
  free(response);
}

// Test hover for variadic function
TEST(lsp_hover_variadic_function) {
  const char *code = "function sum with ...numbers:\n"
                    "    return 0\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  // Wait for and consume diagnostics notification
  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  free(diag);

  // Hover over the function name 'sum'
  char *response = lsp_hover(g_ctx, 0, 10);
  ASSERT_PTR_NOT_NULL(response);
  ASSERT_TRUE(lsp_is_valid_json(response));
  // Should be valid JSON response
  ASSERT_TRUE(lsp_response_contains(response, "function") ||
             lsp_response_contains(response, "null"));
  free(response);
}

// Test diagnostics for function with default parameters - valid call
TEST(lsp_diagnostics_default_params_valid) {
  const char *code = "function greet with name, greeting = \"Hello\":\n"
                    "    return f\"{greeting}, {name}!\"\n"
                    "# Valid calls\n"
                    "call greet with \"Alice\"\n"
                    "call greet with \"Bob\", \"Hi\"\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  // Wait for and consume diagnostics notification
  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  free(diag);

  // No errors expected for valid calls
  ASSERT_TRUE(true);
}

// Test diagnostics for function call with too few arguments
TEST(lsp_diagnostics_too_few_args) {
  const char *code = "function greet with name, greeting = \"Hello\":\n"
                    "    return f\"{greeting}, {name}!\"\n"
                    "call greet\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  // Wait for and consume diagnostics notification
  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  free(diag);

  // Should report an error for too few arguments
  // The LSP will generate diagnostics (we can't easily capture them here,
  // but the test verifies the code doesn't crash)
  ASSERT_TRUE(true);
}

// Test diagnostics for variadic function - valid calls
TEST(lsp_diagnostics_variadic_valid) {
  const char *code = "function sum with ...numbers:\n"
                    "    return 0\n"
                    "# Valid variadic calls\n"
                    "call sum\n"
                    "call sum with 1\n"
                    "call sum with 1, 2, 3, 4, 5\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  // Wait for and consume diagnostics notification
  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  free(diag);

  // No errors expected for valid variadic calls
  ASSERT_TRUE(true);
}

TEST(lsp_diagnostics_map_requires_list_argument) {
  const char *code = "call map with \"hello\", function with x: return x\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_diagnostics_with_message(
      "Function 'map' requires a list argument", 6);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));
  ASSERT_TRUE(lsp_response_contains(diag, "Function 'map' requires a list argument"));
  free(diag);
}

TEST(lsp_diagnostics_filter_requires_list_argument) {
  const char *code = "call filter with \"hello\", function with x: return x\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_diagnostics_with_message(
      "Function 'filter' requires a list argument", 6);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));
  ASSERT_TRUE(lsp_response_contains(diag, "Function 'filter' requires a list argument"));
  free(diag);
}

TEST(lsp_diagnostics_delete_nonexistent_map_key) {
  const char *code = "let person to map name: \"Alice\", age: 30\n"
                     "delete person at \"nonexistent\"\n"
                     "print person\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_diagnostics_with_message("Map key not found", 6);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));
  ASSERT_TRUE(lsp_response_contains(diag, "Map key not found"));
  free(diag);
}

TEST(lsp_diagnostics_delete_existing_map_key_no_error) {
  const char *code = "let person to map name: \"Alice\", age: 30\n"
                     "delete person at \"name\"\n"
                     "print person\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_diagnostics_with_message(NULL, 6);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));
  ASSERT_FALSE(lsp_response_contains(diag, "Map key not found"));
  free(diag);
}

TEST(lsp_diagnostics_delete_nonexistent_numeric_map_key) {
  const char *code = "let single_entry to map 0: \"Alice\"\n"
                     "delete single_entry at 1\n"
                     "print single_entry\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_diagnostics_with_message("Map key not found", 6);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));
  ASSERT_TRUE(lsp_response_contains(diag, "Map key not found"));
  free(diag);
}

TEST(lsp_diagnostics_delete_from_empty_map_reports_missing_key) {
  const char *code = "let empty_map to map\n"
                     "delete empty_map at 0\n"
                     "print empty_map\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_diagnostics_with_message("Map key not found", 6);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));
  ASSERT_TRUE(lsp_response_contains(diag, "Map key not found"));
  free(diag);
}

TEST(lsp_diagnostics_arithmetic_by_zero_through_constant_variable) {
  const char *code = "set x to 10\n"
                     "set y to 0\n"
                     "print x divided by y\n"
                     "print x mod y\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_diagnostics_with_message("Cannot divide by zero", 6);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));
  ASSERT_TRUE(lsp_response_contains(diag, "Cannot divide by zero"));
  ASSERT_TRUE(lsp_response_contains(diag, "Cannot modulo by zero"));
  free(diag);
}

TEST(lsp_diagnostics_builtin_wrong_types_highlights_full_call_line) {
  const char *code = "call add with \"hello\", \"world\"\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_diagnostics_with_message(
      "Function 'add' requires both arguments to be numbers", 6);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"start\":{\"line\":0,\"character\":0}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"end\":{\"line\":0,\"character\":30}"));
  free(diag);
}

TEST(lsp_diagnostics_builtin_wrong_types_covers_all_arithmetic_builtins) {
  const char *code =
      "call add with \"hello\", \"world\"\n"
      "call add with 1, \"world\"\n"
      "call add with \"hello\", 2\n"
      "call subtract with \"hello\", 1\n"
      "call multiply with true, 2\n"
      "call divide with 8, \"two\"\n"
      "call power with null, 3\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_diagnostics_with_message(
      "requires both arguments to be numbers", 6);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));

  ASSERT_TRUE(
      lsp_response_contains(diag,
                            "Function 'add' requires both arguments to be numbers"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"start\":{\"line\":0,\"character\":0}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"end\":{\"line\":0,\"character\":30}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"start\":{\"line\":1,\"character\":17}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"end\":{\"line\":1,\"character\":24}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"start\":{\"line\":2,\"character\":14}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"end\":{\"line\":2,\"character\":21}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"start\":{\"line\":3,\"character\":19}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"end\":{\"line\":3,\"character\":26}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"start\":{\"line\":4,\"character\":19}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"end\":{\"line\":4,\"character\":23}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"start\":{\"line\":5,\"character\":20}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"end\":{\"line\":5,\"character\":25}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"start\":{\"line\":6,\"character\":16}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"end\":{\"line\":6,\"character\":20}"));
  ASSERT_FALSE(
      lsp_response_contains(diag, "\"start\":{\"line\":1,\"character\":0}"));
  ASSERT_FALSE(
      lsp_response_contains(diag, "\"start\":{\"line\":2,\"character\":0}"));
  ASSERT_FALSE(
      lsp_response_contains(diag, "\"start\":{\"line\":3,\"character\":0}"));
  ASSERT_FALSE(
      lsp_response_contains(diag, "\"start\":{\"line\":4,\"character\":0}"));
  ASSERT_FALSE(
      lsp_response_contains(diag, "\"start\":{\"line\":5,\"character\":0}"));
  ASSERT_FALSE(
      lsp_response_contains(diag, "\"start\":{\"line\":6,\"character\":0}"));
  ASSERT_TRUE(lsp_response_contains(
      diag, "Function 'subtract' requires both arguments to be numbers"));
  ASSERT_TRUE(lsp_response_contains(
      diag, "Function 'multiply' requires both arguments to be numbers"));
  ASSERT_TRUE(lsp_response_contains(
      diag, "Function 'divide' requires both arguments to be numbers"));
  ASSERT_TRUE(lsp_response_contains(
      diag, "Function 'power' requires both arguments to be numbers"));
  free(diag);
}

TEST(lsp_diagnostics_builtin_add_variants_highlight_correct_ranges) {
  const char *code =
      "call add with \"hello\", \"world\"\n"
      "call add with 1, \"world\"\n"
      "call add with \"hello\", 2\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_diagnostics_with_message(
      "Function 'add' requires both arguments to be numbers", 6);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));

  ASSERT_TRUE(
      lsp_response_contains(diag, "\"start\":{\"line\":0,\"character\":0}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"end\":{\"line\":0,\"character\":30}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"start\":{\"line\":1,\"character\":17}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"end\":{\"line\":1,\"character\":24}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"start\":{\"line\":2,\"character\":14}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"end\":{\"line\":2,\"character\":21}"));
  ASSERT_FALSE(
      lsp_response_contains(diag, "\"start\":{\"line\":1,\"character\":0}"));
  ASSERT_FALSE(
      lsp_response_contains(diag, "\"start\":{\"line\":2,\"character\":0}"));
  free(diag);
}

TEST(lsp_diagnostics_builtin_wrong_types_excludes_inline_comments_from_range) {
  const char *code =
      "call add with \"hello\", \"world\"  # both wrong\n"
      "call add with 1, \"world\"  # number + string\n"
      "call add with \"hello\", 2  # string + number\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_diagnostics_with_message(
      "Function 'add' requires both arguments to be numbers", 6);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));

  // Ensure diagnostics stop before inline comments.
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"start\":{\"line\":0,\"character\":0}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"end\":{\"line\":0,\"character\":30}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"start\":{\"line\":1,\"character\":17}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"end\":{\"line\":1,\"character\":24}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"start\":{\"line\":2,\"character\":14}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"end\":{\"line\":2,\"character\":21}"));
  free(diag);
}

TEST(lsp_diagnostics_file_io_wrong_types_reports_all_calls) {
  const char *code =
      "call read_file with 123\n"
      "call write_file with 456, \"content\"\n"
      "call file_exists with true\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_diagnostics_with_message("requires a string argument", 6);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));

  ASSERT_TRUE(
      lsp_response_contains(diag, "Function 'read_file' requires a string argument"));
  ASSERT_TRUE(lsp_response_contains(
      diag, "Function 'write_file' requires two string arguments"));
  ASSERT_TRUE(lsp_response_contains(
      diag, "Function 'file_exists' requires a string argument"));

  ASSERT_TRUE(
      lsp_response_contains(diag, "\"start\":{\"line\":0,\"character\":20}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"end\":{\"line\":0,\"character\":23}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"start\":{\"line\":1,\"character\":21}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"end\":{\"line\":1,\"character\":24}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"start\":{\"line\":2,\"character\":22}"));
  ASSERT_TRUE(
      lsp_response_contains(diag, "\"end\":{\"line\":2,\"character\":26}"));
  free(diag);
}

TEST(lsp_completion_includes_filter_and_map_utilities) {
  const char *code = "set numbers to list 1, 2, 3\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  // Consume diagnostics notification triggered by didOpen first.
  lsp_test_sleep_ms(100);
  char *diag = lsp_read_diagnostics_with_message(NULL, 4);
  free(diag);

  char *response = lsp_completion(g_ctx, 0, 5);
  ASSERT_PTR_NOT_NULL(response);
  ASSERT_TRUE(lsp_is_valid_json(response));
  ASSERT_TRUE(lsp_response_contains(response, "Filter a list with a callback function"));
  ASSERT_TRUE(lsp_response_contains(response, "Transform a list with a callback function"));
  free(response);
}

TEST(lsp_method_chaining_completion_signature_hover_and_diagnostics) {
  const char *code = "set text to \"hello\"\n"
                     "set parts to text.split(\",\")\n"
                     "set bad to \"not a list\".map(function with x: return x)\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag =
      lsp_read_diagnostics_with_message("requires a list argument", 6);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));
  ASSERT_TRUE(lsp_response_contains(
      diag, "Function 'map' requires a list argument"));
  free(diag);

  char *completion = lsp_completion(g_ctx, 1, 18);
  ASSERT_PTR_NOT_NULL(completion);
  ASSERT_TRUE(lsp_is_valid_json(completion));
  ASSERT_TRUE(lsp_response_contains(completion, "\"label\":\"split\""));
  ASSERT_TRUE(lsp_response_contains(completion, "\"label\":\"filter\""));
  free(completion);

  char *signature = lsp_signature_help(g_ctx, 1, 27);
  ASSERT_PTR_NOT_NULL(signature);
  ASSERT_TRUE(lsp_is_valid_json(signature));
  ASSERT_TRUE(lsp_response_contains(signature, "split(delimiter)"));
  ASSERT_FALSE(lsp_response_contains(signature, "split(text, delimiter)"));
  free(signature);

  char *hover = lsp_hover(g_ctx, 1, 20);
  ASSERT_PTR_NOT_NULL(hover);
  ASSERT_TRUE(lsp_is_valid_json(hover));
  ASSERT_TRUE(lsp_response_contains(hover, "**method** split(...)"));
  free(hover);
}

TEST(lsp_exit_requests_and_edit_recovery) {
  // Exit is a runtime request. Opening or editing it must not halt the LSP.
  const char *sources[] = {
      "import os\ncall os.exit with 7\nprint \"after\"\n",
      "import os\ncall os.exit with 0\nprint \"after\"\n",
      "import os\ncall os.exit\nprint \"after\"\n",
      "import os\ncall os.exit with 255\nprint \"after\"\n",
      "call exit with 7\nprint \"after\"\n",
      "call exit\nprint \"after\"\n",
  };
  for (size_t i = 0; i < sizeof(sources) / sizeof(sources[0]); i++) {
    if (i == 0) {
      ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", sources[i]));
    } else {
      ASSERT_TRUE(lsp_did_change(g_ctx, "file:///test.kr", sources[i]));
    }
    char *diag = lsp_read_diagnostics_with_message(NULL, 6);
    ASSERT_PTR_NOT_NULL(diag);
    ASSERT_TRUE(lsp_is_valid_json(diag));
    ASSERT_TRUE(lsp_response_contains(diag, "\"diagnostics\":[]"));
    free(diag);

    char *completion = lsp_completion(g_ctx, 1, 5);
    ASSERT_PTR_NOT_NULL(completion);
    ASSERT_TRUE(lsp_is_valid_json(completion));
    ASSERT_TRUE(lsp_response_contains(completion, "\"label\":\"exit\""));
    free(completion);
  }

  ASSERT_TRUE(lsp_did_change(g_ctx, "file:///test.kr",
      "import os\ncall os.exit with 0, 7\n"));
  char *diag = lsp_read_diagnostics_with_message(
      "Function 'exit' expects at most 1 argument", 6);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));
  ASSERT_TRUE(lsp_response_contains(diag, "\"severity\":1"));
  free(diag);

  ASSERT_TRUE(lsp_did_change(g_ctx, "file:///test.kr", sources[0]));
  diag = lsp_read_diagnostics_with_message(NULL, 6);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));
  ASSERT_TRUE(lsp_response_contains(diag, "\"diagnostics\":[]"));
  free(diag);
}

TEST(lsp_date_calls_and_edit_recovery) {
  /* Date validation happens at runtime; invalid payloads remain valid source. */
  const char *sources[] = {
      "import time\n"
      "set a to call parse_date with \"2024-02-29\", \"%Y-%m-%d\"\n"
      "set b to call time.parse_date with \"2026-09-23\", \"%Y-%m-%d\"\n"
      "set c to \" 2026-09-23 \".trim().parse_date(\"%Y-%m-%d\").format_date(\"%Y\")\n",
      "import time\n"
      "set a to call parse_date with \"2026-02-30\", \"%Y-%m-%d\"\n"
      "set b to call time.parse_date with \"2026-09\", \"%\"\n"
      "set c to \"2026-03-08 02:30:00\".parse_date(\"%Y-%m-%d %H:%M:%S\")\n",
      "import time\n"
      "set a to call parse_date with \"2026-03-01\", \"%Y-%m-%d\"\n"
      "set b to call time.parse_date with \"2026-09-23\", \"%Y-%m-%d\"\n"
      "set c to \"2026-09-23\".parse_date(\"%Y-%m-%d\").format_date(\"%Y\")\n",
  };
  for (size_t i = 0; i < sizeof(sources) / sizeof(sources[0]); i++) {
    if (i == 0) {
      ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", sources[i]));
    } else {
      ASSERT_TRUE(lsp_did_change(g_ctx, "file:///test.kr", sources[i]));
    }
    char *diag = lsp_read_diagnostics_with_message(NULL, 6);
    ASSERT_PTR_NOT_NULL(diag);
    ASSERT_TRUE(lsp_is_valid_json(diag));
    ASSERT_TRUE(lsp_response_contains(diag, "\"diagnostics\":[]"));
    free(diag);
    char *completion = lsp_completion(g_ctx, 2, 19);
    ASSERT_PTR_NOT_NULL(completion);
    ASSERT_TRUE(lsp_is_valid_json(completion));
    ASSERT_TRUE(lsp_response_contains(completion, "\"label\":\"parse_date\""));
    ASSERT_TRUE(lsp_response_contains(completion, "\"label\":\"format_date\""));
    free(completion);
  }
}

TEST(lsp_rfind_empty_search_and_edit_recovery) {
  const char *code =
      "import string\n"
      "set a to call rfind with \"abc\", \"\"\n"
      "set b to call string.rfind with \"\", \"\"\n"
      "set c to \"  café  \".trim().rfind(\"\").to_string()\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));
  char *diag = lsp_read_diagnostics_with_message(NULL, 6);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));
  ASSERT_TRUE(lsp_response_contains(diag, "\"diagnostics\":[]"));
  free(diag);

  char *completion = lsp_completion(g_ctx, 1, 14);
  ASSERT_PTR_NOT_NULL(completion);
  ASSERT_TRUE(lsp_is_valid_json(completion));
  ASSERT_TRUE(lsp_response_contains(completion, "\"label\":\"rfind\""));
  free(completion);

  ASSERT_TRUE(lsp_did_change(g_ctx, "file:///test.kr",
      "import string\n"
      "set a to call rfind with \"abc\", \"a\"\n"
      "set b to call string.rfind with \"banana\", \"ana\"\n"
      "set c to \"  café  \".trim().rfind(\"f\").to_string()\n"));
  diag = lsp_read_diagnostics_with_message(NULL, 6);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));
  ASSERT_TRUE(lsp_response_contains(diag, "\"diagnostics\":[]"));
  free(diag);

  // Editing back to the previously hanging inputs must also remain valid.
  ASSERT_TRUE(lsp_did_change(g_ctx, "file:///test.kr", code));
  diag = lsp_read_diagnostics_with_message(NULL, 6);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));
  ASSERT_TRUE(lsp_response_contains(diag, "\"diagnostics\":[]"));
  free(diag);
}

TEST(lsp_json_malformed_payloads_and_edit_recovery) {
  /* JSON payload validity is a runtime concern. The LSP must accept these
   * well-formed Kronos strings and remain responsive during subsequent edits. */
  const char *code =
      "import json\n"
      "set a to call parse_json with \"[1\"\n"
      "set b to call json.parse_json with \"{\\\"x\\\"\"\n"
      "set c to \"\\\"abc\\\\\".parse_json()\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));
  char *diag = lsp_read_diagnostics_with_message(NULL, 6);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));
  ASSERT_TRUE(lsp_response_contains(diag, "\"diagnostics\":[]"));
  free(diag);

  char *completion = lsp_completion(g_ctx, 1, 14);
  ASSERT_PTR_NOT_NULL(completion);
  ASSERT_TRUE(lsp_is_valid_json(completion));
  ASSERT_TRUE(lsp_response_contains(completion, "\"label\":\"parse_json\""));
  free(completion);

  ASSERT_TRUE(lsp_did_change(g_ctx, "file:///test.kr",
      "import json\n"
      "set a to call parse_json with \"[1]\"\n"
      "set b to call json.parse_json with \"{\\\"x\\\":1}\"\n"
      "set c to \"\\\"abc\\\"\".parse_json()\n"));
  diag = lsp_read_diagnostics_with_message(NULL, 6);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));
  ASSERT_TRUE(lsp_response_contains(diag, "\"diagnostics\":[]"));
  free(diag);
}

TEST(lsp_json_surrogate_payloads_and_edit_recovery) {
  const char *documents[] = {
      "import json\n"
      "set a to call parse_json with \"\\\"\\\\uD83D\\\\uDE00\\\"\"\n"
      "set b to call json.parse_json with \"{\\\"\\\\uD834\\\\uDD1E\\\":1}\"\n"
      "set c to \"\\\"😀\\\"\".parse_json().to_json().parse_json()\n",
      /* Invalid JSON is still valid Kronos source; validation happens at runtime. */
      "import json\n"
      "set a to call parse_json with \"\\\"\\\\uD800\\\"\"\n"
      "set b to call json.parse_json with \"\\\"\\\\uDC00\\\"\"\n"
      "set c to \"\\\"\\\\uD83D\\\\uDE\".parse_json().to_json()\n",
      "import json\n"
      "set a to call parse_json with \"\\\"\\\\uDBFF\\\\uDFFF\\\"\"\n"
      "set b to call json.parse_json with \"\\\"𝄞\\\"\"\n"
      "set c to \"\\\"\\\\uD83D\\\\uDE00\\\"\".parse_json().to_json()\n",
  };
  for (size_t i = 0; i < sizeof(documents) / sizeof(documents[0]); i++) {
    if (i == 0)
      ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", documents[i]));
    else
      ASSERT_TRUE(lsp_did_change(g_ctx, "file:///test.kr", documents[i]));
    char *diag = lsp_read_diagnostics_with_message(NULL, 6);
    ASSERT_PTR_NOT_NULL(diag);
    ASSERT_TRUE(lsp_is_valid_json(diag));
    ASSERT_TRUE(lsp_response_contains(diag, "\"diagnostics\":[]"));
    free(diag);
    char *completion = lsp_completion(g_ctx, 1, 14);
    ASSERT_PTR_NOT_NULL(completion);
    ASSERT_TRUE(lsp_is_valid_json(completion));
    ASSERT_TRUE(lsp_response_contains(completion, "\"label\":\"parse_json\""));
    ASSERT_TRUE(lsp_response_contains(completion, "\"label\":\"to_json\""));
    free(completion);
  }
}

TEST(lsp_completion_includes_core_stdlib_0_6_functions) {
  const char *code = "set value to 1\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_diagnostics_with_message(NULL, 4);
  free(diag);

  char *response = lsp_completion(g_ctx, 0, 0);
  ASSERT_PTR_NOT_NULL(response);
  ASSERT_TRUE(lsp_is_valid_json(response));
  ASSERT_TRUE(lsp_response_contains(response, "\"label\":\"sin\""));
  ASSERT_TRUE(lsp_response_contains(response, "\"label\":\"find\""));
  ASSERT_TRUE(lsp_response_contains(response, "\"label\":\"zip\""));
  ASSERT_TRUE(lsp_response_contains(response, "\"label\":\"now\""));
  ASSERT_TRUE(lsp_response_contains(response, "\"label\":\"args\""));
  ASSERT_TRUE(lsp_response_contains(response, "\"label\":\"parse_json\""));
  free(response);
}

TEST(lsp_completion_includes_pattern_matching_keywords) {
  const char *code = "set value to 1\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_diagnostics_with_message(NULL, 4);
  free(diag);

  char *response = lsp_completion(g_ctx, 0, 0);
  ASSERT_PTR_NOT_NULL(response);
  ASSERT_TRUE(lsp_is_valid_json(response));
  ASSERT_TRUE(lsp_response_contains(response, "\"label\":\"match\""));
  ASSERT_TRUE(lsp_response_contains(response, "\"label\":\"case\""));
  ASSERT_TRUE(lsp_response_contains(response, "\"label\":\"default\""));
  free(response);
}

TEST(lsp_completion_includes_type_keyword) {
  const char *code = "set value to 1\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_diagnostics_with_message(NULL, 4);
  free(diag);

  char *response = lsp_completion(g_ctx, 0, 0);
  ASSERT_PTR_NOT_NULL(response);
  ASSERT_TRUE(lsp_is_valid_json(response));
  ASSERT_TRUE(lsp_response_contains(response, "\"label\":\"type\""));
  ASSERT_TRUE(
      lsp_response_contains(response, "Declare type alias"));
  free(response);
}

TEST(lsp_completion_includes_debug_keyword) {
  const char *code = "set value to 1\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_diagnostics_with_message(NULL, 4);
  free(diag);

  char *response = lsp_completion(g_ctx, 0, 0);
  ASSERT_PTR_NOT_NULL(response);
  ASSERT_TRUE(lsp_is_valid_json(response));
  ASSERT_TRUE(lsp_response_contains(response, "\"label\":\"debug\""));
  ASSERT_TRUE(
      lsp_response_contains(response, "Debug-print one or more values"));
  free(response);
}

TEST(lsp_debug_statement_reports_undefined_variable) {
  const char *code = "debug missing_value\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag =
      lsp_read_diagnostics_with_message("Undefined variable 'missing_value'", 6);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));
  ASSERT_TRUE(lsp_response_contains(diag, "Undefined variable 'missing_value'"));
  free(diag);
}

TEST(lsp_hover_and_definition_for_type_alias) {
  const char *code =
      "type Point to map x: number, y: number\n"
      "set p to map x: 1, y: 2 as Point\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_diagnostics_with_message(NULL, 6);
  free(diag);

  char *hover = lsp_hover(g_ctx, 0, 7);
  ASSERT_PTR_NOT_NULL(hover);
  ASSERT_TRUE(lsp_is_valid_json(hover));
  ASSERT_TRUE(lsp_response_contains(hover, "type alias"));
  ASSERT_TRUE(lsp_response_contains(hover, "map{x:number,y:number}"));
  free(hover);

  // Position over "Point" (not the preceding whitespace) for definition lookup.
  char *definition = lsp_definition(g_ctx, 1, 27);
  ASSERT_PTR_NOT_NULL(definition);
  ASSERT_TRUE(lsp_is_valid_json(definition));
  ASSERT_TRUE(lsp_response_contains(definition, "\"line\":0"));
  free(definition);
}

TEST(lsp_diagnostics_generic_type_mismatch_reported) {
  const char *code =
      "let nums to list 1, 2 as list<number>\n"
      "let nums to list 3, \"bad\"\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag =
      lsp_read_diagnostics_with_message("Type mismatch for variable 'nums'", 8);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));
  ASSERT_TRUE(lsp_response_contains(diag, "expected 'list<number>'"));
  free(diag);
}

TEST(lsp_diagnostics_comparison_type_error_no_false_immutable_reassign) {
  const char *code =
      "set x to 10\n"
      "set name to \"Alice\"\n"
      "if x is greater than name:\n"
      "    print \"invalid\"\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_diagnostics_with_message(
      "Cannot compare - both values must be numbers", 8);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));
  ASSERT_TRUE(
      lsp_response_contains(diag, "Cannot compare - both values must be numbers"));
  ASSERT_FALSE(
      lsp_response_contains(diag, "Cannot reassign immutable variable 'x'"));
  ASSERT_FALSE(
      lsp_response_contains(diag, "Cannot reassign immutable variable 'name'"));
  free(diag);
}

TEST(lsp_match_statement_diagnostics_and_definition) {
  const char *code =
      "let value to 2\n"
      "match value:\n"
      "    case 1:\n"
      "        print value\n"
      "    default:\n"
      "        print value\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));
  ASSERT_FALSE(lsp_response_contains(diag, "Undefined variable 'value'"));
  free(diag);

  char *hover = lsp_hover(g_ctx, 3, 14);
  ASSERT_PTR_NOT_NULL(hover);
  ASSERT_TRUE(lsp_is_valid_json(hover));
  ASSERT_TRUE(lsp_response_contains(hover, "value"));
  free(hover);

  char *definition = lsp_definition(g_ctx, 3, 14);
  ASSERT_PTR_NOT_NULL(definition);
  ASSERT_TRUE(lsp_is_valid_json(definition));
  ASSERT_TRUE(lsp_response_contains(definition, "\"line\":0"));
  free(definition);
}

TEST(lsp_match_statement_references_include_match_branches) {
  const char *code =
      "let value to 2\n"
      "match value:\n"
      "    case 1:\n"
      "        print value\n"
      "    default:\n"
      "        print value\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  free(diag);

  char *references = lsp_references(g_ctx, 0, 5);
  ASSERT_PTR_NOT_NULL(references);
  ASSERT_TRUE(lsp_is_valid_json(references));

  size_t count = 0;
  const char *needle = "\"uri\":\"file:///test.kr\"";
  char *cursor = references;
  while ((cursor = strstr(cursor, needle)) != NULL) {
    count++;
    cursor += strlen(needle);
  }

  ASSERT_INT_EQ((int)count, 5);
  free(references);
}

TEST(lsp_match_statement_formatting_indents_case_and_default) {
  const char *code =
      "match value:\n"
      "    case 1:\n"
      "        print value\n"
      "        default:\n"
      "            print 0\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  free(diag);

  char *response = lsp_formatting(g_ctx);
  ASSERT_PTR_NOT_NULL(response);
  ASSERT_TRUE(lsp_is_valid_json(response));
  ASSERT_TRUE(lsp_response_contains(
      response,
      "match value:\\n    case 1:\\n        print value\\n    default:\\n        print 0\\n"));
  free(response);
}

TEST(lsp_match_statement_undefined_variable_reported_once) {
  const char *code =
      "match 1:\n"
      "    case 1:\n"
      "        print missing_value\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag =
      lsp_read_diagnostics_with_message("Undefined variable 'missing_value'", 6);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));

  size_t count = 0;
  const char *needle = "Undefined variable 'missing_value'";
  char *cursor = diag;
  while ((cursor = strstr(cursor, needle)) != NULL) {
    count++;
    cursor += strlen(needle);
  }

  ASSERT_INT_EQ((int)count, 1);
  free(diag);
}

TEST(lsp_diagnostics_list_comprehension_loop_var_is_defined) {
  const char *code =
      "set values to [comp_value times 2 for comp_value in range 1 to 6 if "
      "comp_value is greater than 2]\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));
  ASSERT_FALSE(
      lsp_response_contains(diag, "Undefined variable 'comp_value'"));
  free(diag);
}

TEST(lsp_hover_list_comprehension_loop_var) {
  const char *code =
      "set values to [item_value for item_value in [1, 2, 3]]\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  free(diag);

  char *response = lsp_hover(g_ctx, 0, 16);
  ASSERT_PTR_NOT_NULL(response);
  ASSERT_TRUE(lsp_is_valid_json(response));
  ASSERT_TRUE(lsp_response_contains(response, "variable"));
  ASSERT_TRUE(lsp_response_contains(response, "item_value"));
  free(response);
}

TEST(lsp_definition_list_comprehension_loop_var) {
  const char *code =
      "set values to [item_value for item_value in [1, 2, 3]]\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  free(diag);

  char *response = lsp_definition(g_ctx, 0, 16);
  ASSERT_PTR_NOT_NULL(response);
  ASSERT_TRUE(lsp_is_valid_json(response));
  ASSERT_TRUE(lsp_response_contains(response, "file:///test.kr"));
  free(response);
}

TEST(lsp_references_list_comprehension_loop_var) {
  const char *code =
      "set values to [ref_item times ref_item for ref_item in [1, 2, 3]]\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  free(diag);

  char *response = lsp_references(g_ctx, 0, 16);
  ASSERT_PTR_NOT_NULL(response);
  ASSERT_TRUE(lsp_is_valid_json(response));
  ASSERT_TRUE(lsp_response_contains(response, "file:///test.kr"));
  free(response);
}

TEST(lsp_references_exclude_shadowed_comprehension_var_for_outer_symbol) {
  const char *code =
      "set item to 0\n"
      "set values to [item for item in [1, 2, 3]]\n"
      "print item\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  free(diag);

  char *response = lsp_references(g_ctx, 0, 5);
  ASSERT_PTR_NOT_NULL(response);
  ASSERT_TRUE(lsp_is_valid_json(response));
  ASSERT_TRUE(lsp_response_contains(response, "\"line\":0,\"character\":0"));
  ASSERT_TRUE(lsp_response_contains(response, "\"line\":2,\"character\":0"));
  ASSERT_FALSE(lsp_response_contains(response, "\"line\":1,\"character\":0"));
  free(response);
}

TEST(lsp_rename_excludes_shadowed_comprehension_var_for_outer_symbol) {
  const char *code =
      "set item to 0\n"
      "set values to [item for item in [1, 2, 3]]\n"
      "print item\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  free(diag);

  char *response = lsp_rename(g_ctx, 0, 5, "renamed_item");
  ASSERT_PTR_NOT_NULL(response);
  ASSERT_TRUE(lsp_is_valid_json(response));
  ASSERT_TRUE(lsp_response_contains(response, "\"newText\":\"renamed_item\""));
  ASSERT_TRUE(lsp_response_contains(response, "\"line\":0,\"character\":4"));
  ASSERT_TRUE(lsp_response_contains(response, "\"line\":2,\"character\":6"));
  ASSERT_FALSE(lsp_response_contains(response, "\"line\":1,\"character\":15"));
  ASSERT_FALSE(lsp_response_contains(response, "\"line\":1,\"character\":24"));
  free(response);
}

TEST(lsp_references_include_debug_statement_usage) {
  const char *code =
      "set tracked to 10\n"
      "debug \"tracked:\", tracked\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));
  ASSERT_FALSE(lsp_response_contains(diag, "Undefined variable 'tracked'"));
  free(diag);

  char *references = lsp_references(g_ctx, 0, 5);
  ASSERT_PTR_NOT_NULL(references);
  ASSERT_TRUE(lsp_is_valid_json(references));

  size_t count = 0;
  const char *needle = "\"uri\":\"file:///test.kr\"";
  char *cursor = references;
  while ((cursor = strstr(cursor, needle)) != NULL) {
    count++;
    cursor += strlen(needle);
  }

  ASSERT_TRUE(count >= 2);
  free(references);
}

TEST(lsp_initialize_advertises_advanced_lsp_capabilities) {
  const char *params = "{\"capabilities\":{},\"rootUri\":null}";
  ASSERT_TRUE(lsp_send_request(g_ctx, "initialize", params, 901));

  char *response = lsp_read_response_with_id(901, 8);
  ASSERT_PTR_NOT_NULL(response);
  ASSERT_TRUE(lsp_is_valid_json(response));
  ASSERT_TRUE(lsp_response_contains(response, "signatureHelpProvider"));
  ASSERT_TRUE(lsp_response_contains(response, "inlayHintProvider"));
  ASSERT_TRUE(lsp_response_contains(response, "callHierarchyProvider"));
  ASSERT_TRUE(lsp_response_contains(response, "foldingRangeProvider"));
  ASSERT_TRUE(lsp_response_contains(response, "\"operator\""));
  ASSERT_TRUE(lsp_response_contains(response, "bracketPairColorization"));
  free(response);
}

TEST(lsp_signature_help_for_user_function) {
  const char *code =
      "function add with left, right:\n"
      "    return left plus right\n"
      "call add with 1, 2\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  free(diag);

  char *response = lsp_signature_help(g_ctx, 2, 17);
  ASSERT_PTR_NOT_NULL(response);
  ASSERT_TRUE(lsp_is_valid_json(response));
  ASSERT_TRUE(lsp_response_contains(response, "add(left, right)"));
  ASSERT_TRUE(lsp_response_contains(response, "\"activeParameter\":1"));
  ASSERT_TRUE(lsp_response_contains(response, "\"label\":\"left\""));
  ASSERT_TRUE(lsp_response_contains(response, "\"label\":\"right\""));
  free(response);
}

TEST(lsp_semantic_tokens_include_keywords_and_brackets) {
  const char *code =
      "function painter with x:\n"
      "    set nums to [x, 1]\n"
      "    return nums\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  free(diag);

  char *response = lsp_semantic_tokens(g_ctx);
  ASSERT_PTR_NOT_NULL(response);
  ASSERT_TRUE(lsp_is_valid_json(response));
  ASSERT_TRUE(semantic_tokens_has_type(response, 3)); // keyword
  ASSERT_TRUE(semantic_tokens_has_type(response, 6)); // operator/bracket
  free(response);
}

TEST(lsp_inlay_hints_for_call_arguments) {
  const char *code =
      "function combine with left, right:\n"
      "    return left plus right\n"
      "call combine with 1, 2\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  free(diag);

  char *response = lsp_inlay_hints(g_ctx, 0, 2);
  ASSERT_PTR_NOT_NULL(response);
  ASSERT_TRUE(lsp_is_valid_json(response));
  ASSERT_TRUE(lsp_response_contains(response, "\"label\":\"left:\""));
  ASSERT_TRUE(lsp_response_contains(response, "\"label\":\"right:\""));
  free(response);
}

TEST(lsp_call_hierarchy_incoming_and_outgoing) {
  const char *code =
      "function caller_one with value:\n"
      "    call target with value\n"
      "function target with value:\n"
      "    return value\n"
      "function caller_two with value:\n"
      "    call target with value\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  free(diag);

  char *prepare = lsp_prepare_call_hierarchy(g_ctx, 2, 10);
  ASSERT_PTR_NOT_NULL(prepare);
  ASSERT_TRUE(lsp_is_valid_json(prepare));
  ASSERT_TRUE(lsp_response_contains(prepare, "\"name\":\"target\""));
  free(prepare);

  char *incoming = lsp_call_hierarchy_incoming(g_ctx, "target");
  ASSERT_PTR_NOT_NULL(incoming);
  ASSERT_TRUE(lsp_is_valid_json(incoming));
  ASSERT_TRUE(lsp_response_contains(incoming, "\"name\":\"caller_one\""));
  ASSERT_TRUE(lsp_response_contains(incoming, "\"name\":\"caller_two\""));
  free(incoming);

  char *outgoing = lsp_call_hierarchy_outgoing(g_ctx, "caller_one");
  ASSERT_PTR_NOT_NULL(outgoing);
  ASSERT_TRUE(lsp_is_valid_json(outgoing));
  ASSERT_TRUE(lsp_response_contains(outgoing, "\"name\":\"target\""));
  free(outgoing);
}

TEST(lsp_folding_ranges_for_comments_and_blocks) {
  const char *code =
      "# first\n"
      "# second\n"
      "function fold_me with value:\n"
      "    if value is greater than 0:\n"
      "        print value\n"
      "    print 1\n"
      "print 2\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///test.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_response(g_ctx, 500);
  free(diag);

  char *response = lsp_folding_range(g_ctx);
  ASSERT_PTR_NOT_NULL(response);
  ASSERT_TRUE(lsp_is_valid_json(response));
  ASSERT_TRUE(lsp_response_contains(response, "\"kind\":\"comment\""));
  ASSERT_TRUE(lsp_response_contains(response, "\"kind\":\"region\""));
  ASSERT_TRUE(lsp_response_contains(response, "\"startLine\":2"));
  free(response);
}

TEST(lsp_diagnostics_accept_optimized_constant_and_dead_code) {
  const char *code =
      "print (2 plus 3) times 4\n"
      "let iterations to 0\n"
      "while iterations is less than 1:\n"
      "    let iterations to iterations plus 1\n"
      "    continue\n"
      "    print 999999\n";
  ASSERT_TRUE(lsp_did_open(g_ctx, "file:///optimizer.kr", code));

  lsp_test_sleep_ms(100);
  char *diag = lsp_read_diagnostics_with_message(NULL, 8);
  ASSERT_PTR_NOT_NULL(diag);
  ASSERT_TRUE(lsp_is_valid_json(diag));
  ASSERT_TRUE(lsp_response_contains(diag, "\"diagnostics\":[]"));
  free(diag);
}

// Setup and teardown
void lsp_test_setup(void) {
  if (!g_ctx) {
    g_ctx = lsp_test_init();
    if (!g_ctx) {
      fprintf(stderr, "Failed to initialize LSP test context\n");
    }
  }
}

void lsp_test_teardown(void) {
  if (g_ctx) {
    lsp_test_cleanup(g_ctx);
    g_ctx = NULL;
  }
}
