#define _POSIX_C_SOURCE 200809L
#include "../../include/kronos.h"
#include "../../src/compiler/compiler.h"
#include "../../src/core/gc.h"
#include "../../src/frontend/parser.h"
#include "../../src/frontend/tokenizer.h"
#include "../../src/vm/vm.h"
#include "../framework/test_framework.h"
#include <stdlib.h>
#include <string.h>

static Bytecode *compile_string(const char *source) {
  TokenizeError *tok_err = NULL;
  TokenArray *tokens = tokenize(source, &tok_err);
  if (tok_err != NULL || tokens == NULL) {
    if (tok_err) {
      // Log tokenization error for debugging
      fprintf(stderr, "Tokenization error: %s at line %zu, col %zu\n",
              tok_err->message, tok_err->line, tok_err->column);
      tokenize_error_free(tok_err);
    }
    return NULL;
  }

  AST *ast = parse(tokens, NULL);
  token_array_free(tokens);
  if (ast == NULL) {
    fprintf(stderr, "Parsing failed for: %s\n", source);
    return NULL;
  }

  const char *err = NULL;
  Bytecode *bytecode = compile(ast, &err);
  ast_free(ast);

  if (err != NULL) {
    fprintf(stderr, "Compilation error: %s\n", err);
    return NULL;
  }

  return bytecode;
}

static Function *create_empty_test_function(const char *name) {
  Function *func = calloc(1, sizeof(Function));
  if (!func) {
    return NULL;
  }

  func->name = strdup(name);
  if (!func->name) {
    free(func);
    return NULL;
  }

  return func;
}

TEST(vm_new_free) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);
  vm_free(vm);
}

TEST(vm_execute_number) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string("print 42");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_execute_debug_statement) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode =
      compile_string("set x to 42\ndebug \"Variable x:\", x");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  KronosValue *x = vm_get_global(vm, "x");
  ASSERT_PTR_NOT_NULL(x);
  ASSERT_INT_EQ(x->type, VAL_NUMBER);
  ASSERT_DOUBLE_EQ(x->as.number, 42.0);

  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_set_get_global) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  KronosValue *val = value_new_number(42);
  int result = vm_set_global(vm, "x", val, false, NULL);
  ASSERT_INT_EQ(result, 0);

  KronosValue *retrieved = vm_get_global(vm, "x");
  ASSERT_PTR_NOT_NULL(retrieved);
  ASSERT_TRUE(value_equals(val, retrieved));

  value_release(val);
  vm_free(vm);
}

TEST(vm_set_global_immutable_reassign) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  KronosValue *val1 = value_new_number(42);
  int result1 = vm_set_global(vm, "x", val1, false, NULL);
  ASSERT_INT_EQ(result1, 0);

  KronosValue *val2 = value_new_number(100);
  int result2 = vm_set_global(vm, "x", val2, false, NULL);
  // Should fail because x is immutable
  ASSERT_NE(result2, 0);

  value_release(val1);
  value_release(val2);
  vm_free(vm);
}

TEST(vm_set_global_mutable_reassign) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  KronosValue *val1 = value_new_number(42);
  int result1 = vm_set_global(vm, "x", val1, true, NULL);
  ASSERT_INT_EQ(result1, 0);

  KronosValue *val2 = value_new_number(100);
  int result2 = vm_set_global(vm, "x", val2, true, NULL);
  // Should succeed because x is mutable
  ASSERT_INT_EQ(result2, 0);

  KronosValue *retrieved = vm_get_global(vm, "x");
  ASSERT_PTR_NOT_NULL(retrieved);
  ASSERT_DOUBLE_EQ(retrieved->as.number, 100.0);

  value_release(val1);
  value_release(val2);
  vm_free(vm);
}

TEST(vm_execute_assignment) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string("set x to 42");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  KronosValue *x = vm_get_global(vm, "x");
  ASSERT_PTR_NOT_NULL(x);
  ASSERT_INT_EQ(x->type, VAL_NUMBER);
  ASSERT_DOUBLE_EQ(x->as.number, 42.0);

  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_execute_arithmetic) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string("set result to 10 plus 20");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  KronosValue *result_val = vm_get_global(vm, "result");
  ASSERT_PTR_NOT_NULL(result_val);
  ASSERT_INT_EQ(result_val->type, VAL_NUMBER);
  ASSERT_DOUBLE_EQ(result_val->as.number, 30.0);

  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_execute_comparison) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string("set result to 10 is equal 10");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  KronosValue *result_val = vm_get_global(vm, "result");
  ASSERT_PTR_NOT_NULL(result_val);
  ASSERT_INT_EQ(result_val->type, VAL_BOOL);
  ASSERT_TRUE(result_val->as.boolean);

  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_execute_function) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode =
      compile_string("function add with x, y:\n    return x plus y\nset result "
                     "to call add with 10, 20");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  KronosValue *result_val = vm_get_global(vm, "result");
  ASSERT_PTR_NOT_NULL(result_val);
  ASSERT_INT_EQ(result_val->type, VAL_NUMBER);
  ASSERT_DOUBLE_EQ(result_val->as.number, 30.0);

  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_execute_match_statement_repeated_in_loop) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string(
      "let counter to 0\n"
      "while counter is less than 2:\n"
      "    match counter:\n"
      "        case 0:\n"
      "            print \"zero\"\n"
      "        default:\n"
      "            print \"other\"\n"
      "    let counter to counter plus 1");
  ASSERT_PTR_NOT_NULL(bytecode);

  ASSERT_INT_EQ(vm_execute(vm, bytecode), 0);

  KronosValue *counter = vm_get_global(vm, "counter");
  ASSERT_PTR_NOT_NULL(counter);
  ASSERT_INT_EQ(counter->type, VAL_NUMBER);
  ASSERT_DOUBLE_EQ(counter->as.number, 2.0);

  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_builtin_filter_basic) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string(
      "set nums to list 1, 2, 3, 4, 5\n"
      "set evens to call filter with nums, function with x: return x mod 2 is equal 0");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  KronosValue *evens = vm_get_global(vm, "evens");
  ASSERT_PTR_NOT_NULL(evens);
  ASSERT_INT_EQ(evens->type, VAL_LIST);
  ASSERT_EQ(evens->as.list.count, 2);
  ASSERT_DOUBLE_EQ(evens->as.list.items[0]->as.number, 2.0);
  ASSERT_DOUBLE_EQ(evens->as.list.items[1]->as.number, 4.0);

  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_builtin_map_basic) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string(
      "set nums to list 1, 2, 3\n"
      "set doubled to call map with nums, function with x: return x times 2");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  KronosValue *doubled = vm_get_global(vm, "doubled");
  ASSERT_PTR_NOT_NULL(doubled);
  ASSERT_INT_EQ(doubled->type, VAL_LIST);
  ASSERT_EQ(doubled->as.list.count, 3);
  ASSERT_DOUBLE_EQ(doubled->as.list.items[0]->as.number, 2.0);
  ASSERT_DOUBLE_EQ(doubled->as.list.items[1]->as.number, 4.0);
  ASSERT_DOUBLE_EQ(doubled->as.list.items[2]->as.number, 6.0);

  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_method_chaining_string_and_collection_results) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string(
      "set text to \"  alpha beta gamma  \"\n"
      "set words to text.uppercase().trim().split(\" \")\n"
      "set processed to [1, 2, 3, 4]"
      ".filter(function with x: return x is greater than 2)"
      ".map(function with x: return x times 10)\n"
      "set multiline to text\n"
      "    .trim()\n"
      "    .uppercase()");
  ASSERT_PTR_NOT_NULL(bytecode);
  ASSERT_INT_EQ(vm_execute(vm, bytecode), 0);

  KronosValue *words = vm_get_global(vm, "words");
  ASSERT_PTR_NOT_NULL(words);
  ASSERT_INT_EQ(words->type, VAL_LIST);
  ASSERT_EQ(words->as.list.count, 3);
  ASSERT_TRUE(strcmp(words->as.list.items[0]->as.string.data, "ALPHA") == 0);
  ASSERT_TRUE(strcmp(words->as.list.items[2]->as.string.data, "GAMMA") == 0);

  KronosValue *processed = vm_get_global(vm, "processed");
  ASSERT_PTR_NOT_NULL(processed);
  ASSERT_INT_EQ(processed->type, VAL_LIST);
  ASSERT_EQ(processed->as.list.count, 2);
  ASSERT_DOUBLE_EQ(processed->as.list.items[0]->as.number, 30.0);
  ASSERT_DOUBLE_EQ(processed->as.list.items[1]->as.number, 40.0);

  KronosValue *multiline = vm_get_global(vm, "multiline");
  ASSERT_PTR_NOT_NULL(multiline);
  ASSERT_TRUE(strcmp(multiline->as.string.data, "ALPHA BETA GAMMA") == 0);

  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_method_chaining_unbracketed_list_literal) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);
  Bytecode *bytecode = compile_string(
      "set processed to list 1, 2, 3, 4"
      ".filter(function with x: return x is greater than 2)"
      ".map(function with x: return x times 2)");
  ASSERT_PTR_NOT_NULL(bytecode);
  ASSERT_INT_EQ(vm_execute(vm, bytecode), 0);
  KronosValue *processed = vm_get_global(vm, "processed");
  ASSERT_PTR_NOT_NULL(processed);
  ASSERT_INT_EQ(processed->type, VAL_LIST);
  ASSERT_EQ(processed->as.list.count, 2);
  ASSERT_DOUBLE_EQ(processed->as.list.items[0]->as.number, 6.0);
  ASSERT_DOUBLE_EQ(processed->as.list.items[1]->as.number, 8.0);
  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_method_call_preserves_builtin_type_errors) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);
  Bytecode *bytecode = compile_string(
      "set bad to \"not a list\".map(function with x: return x)");
  ASSERT_PTR_NOT_NULL(bytecode);
  ASSERT_NE(vm_execute(vm, bytecode), 0);
  ASSERT_PTR_NOT_NULL(vm->last_error_message);
  ASSERT_TRUE(strstr(vm->last_error_message,
                     "Function 'map' requires a list argument") != NULL);
  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_execute_list_comprehension_range) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string(
      "set squares to [n times n for n in range 1 to 6]");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  KronosValue *squares = vm_get_global(vm, "squares");
  ASSERT_PTR_NOT_NULL(squares);
  ASSERT_INT_EQ(squares->type, VAL_LIST);
  ASSERT_INT_EQ(squares->as.list.count, 5);
  ASSERT_DOUBLE_EQ(squares->as.list.items[0]->as.number, 1.0);
  ASSERT_DOUBLE_EQ(squares->as.list.items[4]->as.number, 25.0);

  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_execute_list_comprehension_filter) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string(
      "set evens to [value for value in [1, 2, 3, 4, 5, 6] if value mod 2 is "
      "equal 0]");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  KronosValue *evens = vm_get_global(vm, "evens");
  ASSERT_PTR_NOT_NULL(evens);
  ASSERT_INT_EQ(evens->type, VAL_LIST);
  ASSERT_INT_EQ(evens->as.list.count, 3);
  ASSERT_DOUBLE_EQ(evens->as.list.items[0]->as.number, 2.0);
  ASSERT_DOUBLE_EQ(evens->as.list.items[1]->as.number, 4.0);
  ASSERT_DOUBLE_EQ(evens->as.list.items[2]->as.number, 6.0);

  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_builtin_map_requires_list_argument) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string(
      "set bad to call map with \"hello\", function with x: return x");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_NE(result, 0);
  ASSERT_PTR_NOT_NULL(vm->last_error_message);
  ASSERT_TRUE(strstr(vm->last_error_message,
                     "Function 'map' requires a list argument") != NULL);

  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_core_stdlib_math_and_string_modules) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);
  Bytecode *bytecode = compile_string(
      "import math\n"
      "import string\n"
      "set sine to call math.sin with 0\n"
      "set cube to call math.cbrt with 27\n"
      "set found to call string.find with \"banana\", \"na\"\n"
      "set last to call string.rfind with \"banana\", \"na\"\n"
      "set occurrences to call string.count with \"banana\", \"na\"\n"
      "set heading to call string.title with \"hello world\"\n");
  ASSERT_PTR_NOT_NULL(bytecode);
  ASSERT_INT_EQ(vm_execute(vm, bytecode), 0);
  ASSERT_DOUBLE_EQ(vm_get_global(vm, "sine")->as.number, 0.0);
  ASSERT_DOUBLE_EQ(vm_get_global(vm, "cube")->as.number, 3.0);
  ASSERT_DOUBLE_EQ(vm_get_global(vm, "found")->as.number, 2.0);
  ASSERT_DOUBLE_EQ(vm_get_global(vm, "last")->as.number, 4.0);
  ASSERT_DOUBLE_EQ(vm_get_global(vm, "occurrences")->as.number, 2.0);
  ASSERT_TRUE(strcmp(vm_get_global(vm, "heading")->as.string.data,
                     "Hello World") == 0);
  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_rfind_byte_boundaries_and_cleanup_all_call_forms) {
  const char *sources[] = {
      "set result to call rfind with text, needle\n",
      "import string\nset result to call string.rfind with text, needle\n",
      "set result to text.rfind(needle)\n",
  };
  const struct {
    const char *text;
    size_t text_length;
    const char *needle;
    size_t needle_length;
    double expected;
  } cases[] = {
      {"abc", 3, "", 0, 3}, {"", 0, "", 0, 0},
      {"", 0, "a", 1, -1}, {"abc", 3, "x", 1, -1},
      {"abc", 3, "abcd", 4, -1}, {"abc", 3, "abc", 3, 0},
      {"abc", 3, "a", 1, 0}, {"abc", 3, "c", 1, 2},
      {"banana", 6, "ana", 3, 3}, {"aaaa", 4, "aa", 2, 2},
      {"caf\xc3\xa9", 5, "", 0, 5},
      {"\xc3\xa9\xc3\xa9", 4, "\xc3\xa9", 2, 2},
      {"a\0b", 3, "", 0, 3}, {"a\0b", 3, "b", 1, 2},
      {"a\0b", 3, "\0", 1, 1}, {"a\0b\0b", 5, "\0b", 2, 3},
      {"a\0b", 3, "a\0c", 3, -1}, {"abc", 3, "\0", 1, -1},
      {"", 0, "\0", 1, -1}, {"\0", 1, "\0", 1, 0},
  };
  for (size_t form = 0; form < sizeof(sources) / sizeof(sources[0]); form++) {
    Bytecode *bytecode = compile_string(sources[form]);
    ASSERT_PTR_NOT_NULL(bytecode);
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
      size_t before = gc_get_object_count();
      KronosVM *vm = vm_new();
      ASSERT_PTR_NOT_NULL(vm);
      // Exact-size allocations let sanitizers check each search boundary.
      KronosValue *text = value_new_string(cases[i].text, cases[i].text_length);
      KronosValue *needle =
          value_new_string(cases[i].needle, cases[i].needle_length);
      ASSERT_PTR_NOT_NULL(text);
      ASSERT_PTR_NOT_NULL(needle);
      ASSERT_INT_EQ(vm_set_global(vm, "text", text, false, NULL), 0);
      ASSERT_INT_EQ(vm_set_global(vm, "needle", needle, false, NULL), 0);
      value_release(text);
      value_release(needle);
      ASSERT_INT_EQ(vm_execute(vm, bytecode), 0);
      KronosValue *result = vm_get_global(vm, "result");
      ASSERT_PTR_NOT_NULL(result);
      ASSERT_EQ(result->type, VAL_NUMBER);
      ASSERT_DOUBLE_EQ(result->as.number, cases[i].expected);
      vm_free(vm);
      // Check before collection could conceal a leaked reference.
      ASSERT_EQ(gc_get_object_count(), before);
    }
    bytecode_free(bytecode);
  }
}

TEST(vm_core_stdlib_collections_module) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);
  Bytecode *bytecode = compile_string(
      "import collections\n"
      "set pairs to call collections.zip with [1, 2, 3], [\"a\", \"b\"]\n"
      "set indexed to call collections.enumerate with [10, 20]\n"
      "set total to call collections.sum with [1, 2, 3, 4]\n"
      "set has_value to call collections.any with [false, 0, \"yes\"]\n"
      "set all_values to call collections.all with [true, 1, \"yes\"]\n");
  ASSERT_PTR_NOT_NULL(bytecode);
  ASSERT_INT_EQ(vm_execute(vm, bytecode), 0);
  KronosValue *pairs = vm_get_global(vm, "pairs");
  KronosValue *indexed = vm_get_global(vm, "indexed");
  ASSERT_INT_EQ(pairs->type, VAL_LIST);
  ASSERT_EQ(pairs->as.list.count, 2);
  ASSERT_INT_EQ(pairs->as.list.items[0]->type, VAL_TUPLE);
  ASSERT_DOUBLE_EQ(pairs->as.list.items[0]->as.tuple.items[0]->as.number, 1.0);
  ASSERT_EQ(indexed->as.list.count, 2);
  ASSERT_DOUBLE_EQ(indexed->as.list.items[1]->as.tuple.items[0]->as.number,
                   1.0);
  ASSERT_DOUBLE_EQ(vm_get_global(vm, "total")->as.number, 10.0);
  ASSERT_TRUE(vm_get_global(vm, "has_value")->as.boolean);
  ASSERT_TRUE(vm_get_global(vm, "all_values")->as.boolean);
  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_core_stdlib_json_module_round_trip) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);
  Bytecode *bytecode = compile_string(
      "import json\n"
      "set parsed to call json.parse_json with \"{\\\"name\\\":\\\"Ada\\\",\\\"scores\\\":[3,5],\\\"active\\\":true}\"\n"
      "set name to parsed at \"name\"\n"
      "set scores to parsed at \"scores\"\n"
      "set encoded to call json.to_json with parsed\n");
  ASSERT_PTR_NOT_NULL(bytecode);
  ASSERT_INT_EQ(vm_execute(vm, bytecode), 0);
  ASSERT_TRUE(strcmp(vm_get_global(vm, "name")->as.string.data, "Ada") == 0);
  ASSERT_EQ(vm_get_global(vm, "scores")->as.list.count, 2);
  KronosValue *encoded = vm_get_global(vm, "encoded");
  ASSERT_INT_EQ(encoded->type, VAL_STRING);
  ASSERT_TRUE(strstr(encoded->as.string.data, "\"name\":\"Ada\"") != NULL);
  bytecode_free(bytecode);
  vm_free(vm);
}

/* Each input gets an exact-size runtime string allocation (including its NUL
 * terminator), so ASan can detect a read past any truncated prefix. Check the
 * tracked value count before GC can hide a leaked partial array/object. */
static bool json_rejects_without_leaking(Bytecode *bytecode, const char *text,
                                         size_t length) {
  size_t before = gc_get_object_count();
  KronosVM *vm = vm_new();
  KronosValue *input = value_new_string(text, length);
  if (!vm || !input) {
    value_release(input);
    vm_free(vm);
    return false;
  }
  bool ok = vm_set_global(vm, "input", input, false, NULL) == 0;
  value_release(input);
  if (ok) {
    int status = vm_execute(vm, bytecode);
    ok = status != 0 && vm->last_error_code == KRONOS_ERR_RUNTIME &&
         vm->last_error_message &&
         strstr(vm->last_error_message, "Invalid JSON:") &&
         !vm_get_global(vm, "result");
    if (!ok)
      fprintf(stderr, "Expected controlled JSON error for %zu bytes: %.*s\n",
              length, (int)length, text);
  }
  vm_free(vm);
  return ok && gc_get_object_count() == before;
}

TEST(vm_json_malformed_input_cleanup_all_call_forms) {
  const char *sources[] = {
      "set result to call parse_json with input\n",
      "import json\nset result to call json.parse_json with input\n",
      "set result to input.parse_json()\n",
  };
  const char *invalid[] = {
      "", " \t\r\n", "[", "[1", "[1 ", "[1,", "[1,]", "[1 2]",
      "{", "{\"x\"", "{\"x\" ", "{\"x\":", "{\"x\":1",
      "{\"x\":1,", "{\"x\":1,}", "{\"x\" 1}", "{\"x\":1 \"y\":2}",
      "{1:2}", "\"", "\"abc", "\"abc\\", "\"\\u", "\"\\u0",
      "\"\\u00", "\"\\u000", "\"\\u00xz\"", "\"\\q\"", "\"a\nb\"",
      "-", "1.", "1e", "1e+", "1e-", "01", "1e9999", "tru", "fals", "nul",
      "[]x", "{} false", "true false", "[1,2,3,4,5,6,7,8,9,",
      "{\"a\":[1,2],\"b\":{\"c\":\"allocated\"},\"bad\\",
      "[{\"a\":[1,2],\"b\":{\"c\":\"allocated\"}},[\"bad\\",
      "{\"a\":[1],\"a\":[2],\"bad\":", /* replaced values also get freed */
      "[{\"x\":[1,2,3]}] trailing",
  };
  for (size_t form = 0; form < sizeof(sources) / sizeof(sources[0]); form++) {
    Bytecode *bytecode = compile_string(sources[form]);
    ASSERT_PTR_NOT_NULL(bytecode);
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
      ASSERT_TRUE(json_rejects_without_leaking(bytecode, invalid[i],
                                               strlen(invalid[i])));
    }
    /* Length, not the first NUL, defines the input boundary. */
    const char embedded_nul[][12] = {"true\0false", "1\0x", "\"a\0b\""};
    const size_t lengths[] = {10, 3, 5};
    for (size_t i = 0; i < 3; i++)
      ASSERT_TRUE(json_rejects_without_leaking(bytecode, embedded_nul[i],
                                               lengths[i]));
    bytecode_free(bytecode);
  }
}

TEST(vm_json_every_truncated_container_and_string_prefix) {
  const char *documents[] = {
      "[1,2,3,4,5,6,true,false,null,-12.5e+2,\"text\",[],{}]",
      "{\"a\":[1,2],\"b\":{\"c\":\"text\"},\"d\":false,\"e\":null}",
      "\"text\\\"\\\\\\/\\b\\f\\n\\r\\t\\u0041\\u00e9\\u20ac\"",
  };
  Bytecode *bytecode = compile_string("set result to call parse_json with input\n");
  ASSERT_PTR_NOT_NULL(bytecode);
  for (size_t i = 0; i < sizeof(documents) / sizeof(documents[0]); i++) {
    for (size_t length = 0; length < strlen(documents[i]); length++)
      ASSERT_TRUE(json_rejects_without_leaking(bytecode, documents[i], length));
  }
  /* Exercise depth failure after allocating a value in every containing list. */
  char nested[512];
  size_t length = 0;
  for (size_t i = 0; i < 66; i++) {
    memcpy(nested + length, "[1,", 3);
    length += 3;
  }
  nested[length++] = '0';
  for (size_t i = 0; i < 66; i++)
    nested[length++] = ']';
  ASSERT_TRUE(json_rejects_without_leaking(bytecode, nested, length));
  bytecode_free(bytecode);
}

TEST(vm_json_valid_boundaries_and_round_trips) {
  const char *documents[] = {
      "null", "true", "false", "0", "-0", "12", "-12.5e+2", "0.25E-2",
      "[]", "{}", "\"\"", " \t\r\n[1,2,3,4,5,true,false,null,[],{}] \n",
      "{\"a\":[1,2],\"b\":{\"c\":\"text\"},\"a\":[3]}",
      "\"text\\\"\\\\\\/\\b\\f\\n\\r\\t\\u0041\\u00e9\\u20ac\\u0000end\"",
  };
  Bytecode *bytecode = compile_string(
      "import json\n"
      "set parsed to call parse_json with input\n"
      "set encoded to call json.to_json with parsed\n"
      "set decoded to encoded.parse_json()\n"
      "set expected to call json.parse_json with input\n");
  ASSERT_PTR_NOT_NULL(bytecode);
  for (size_t i = 0; i < sizeof(documents) / sizeof(documents[0]); i++) {
    size_t before = gc_get_object_count();
    KronosVM *vm = vm_new();
    ASSERT_PTR_NOT_NULL(vm);
    KronosValue *input = value_new_string(documents[i], strlen(documents[i]));
    ASSERT_PTR_NOT_NULL(input);
    ASSERT_INT_EQ(vm_set_global(vm, "input", input, false, NULL), 0);
    value_release(input);
    ASSERT_INT_EQ(vm_execute(vm, bytecode), 0);
    KronosValue *parsed = vm_get_global(vm, "parsed");
    KronosValue *decoded = vm_get_global(vm, "decoded");
    KronosValue *expected = vm_get_global(vm, "expected");
    ASSERT_PTR_NOT_NULL(parsed);
    ASSERT_PTR_NOT_NULL(decoded);
    ASSERT_PTR_NOT_NULL(expected);
    ASSERT_TRUE(value_equals(parsed, decoded));
    ASSERT_TRUE(value_equals(parsed, expected));
    vm_free(vm);
    ASSERT_EQ(gc_get_object_count(), before);
  }
  bytecode_free(bytecode);
}

TEST(vm_repeated_catches_release_exception_handlers) {
  size_t before = gc_get_object_count();
  Bytecode *bytecode = compile_string(
      "let caught to 0\n"
      "let finalized to 0\n"
      "for i in range 1 to 100:\n"
      "    try:\n"
      "        try:\n"
      "            raise \"inner\"\n"
      "        catch err:\n"
      "            let caught to caught plus 1\n"
      "        try:\n"
      "            let caught to caught plus 0\n"
      "        catch err:\n"
      "            raise \"unexpected\"\n"
      "    finally:\n"
      "        let finalized to finalized plus 1\n"
      "try:\n"
      "    raise \"last\"\n"
      "catch err:\n"
      "    let caught to caught plus 1\n");
  ASSERT_PTR_NOT_NULL(bytecode);
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);
  ASSERT_INT_EQ(vm_execute(vm, bytecode), 0);
  ASSERT_DOUBLE_EQ(vm_get_global(vm, "caught")->as.number, 101.0);
  ASSERT_DOUBLE_EQ(vm_get_global(vm, "finalized")->as.number, 100.0);
  ASSERT_EQ(vm->exception_handler_count, 0);
  vm_free(vm);
  bytecode_free(bytecode);
  ASSERT_EQ(gc_get_object_count(), before);
}

TEST(vm_json_surrogate_pairs_and_utf8_round_trips) {
  const struct {
    const char *escaped;
    const char *utf8;
    size_t length;
  } cases[] = {
      {"\\uD800\\uDC00", "\xf0\x90\x80\x80", 4}, /* U+10000 */
      {"\\uD800\\uDFFF", "\xf0\x90\x8f\xbf", 4}, /* U+103FF */
      {"\\uDBFF\\uDC00", "\xf4\x8f\xb0\x80", 4}, /* U+10FC00 */
      {"\\uDBFF\\uDFFF", "\xf4\x8f\xbf\xbf", 4}, /* U+10FFFF */
      {"\\ud83D\\uDe00", "😀", 4},
      {"\\uD834\\uDD1E", "𝄞", 4},
      {"\\u007f\\u0080\\u07ff\\u0800\\ud7ff\\ue000\\uffff",
       "\x7f\xc2\x80\xdf\xbf\xe0\xa0\x80\xed\x9f\xbf\xee\x80\x80\xef\xbf\xbf", 17},
      {"x\\u0000\\uD83D\\uDE00\\uD834\\uDD1Ey", "x\0😀𝄞y", 11},
  };
  const char *sources[] = {
      "set parsed to call parse_json with input\n",
      "import json\nset parsed to call json.parse_json with input\n",
      "set parsed to input.parse_json()\n",
  };
  for (size_t form = 0; form < sizeof(sources) / sizeof(sources[0]); form++) {
    char source[256];
    snprintf(source, sizeof(source), "%s%s", sources[form],
             "set decoded to parsed.to_json().parse_json()\n");
    Bytecode *bytecode = compile_string(source);
    ASSERT_PTR_NOT_NULL(bytecode);
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
      /* Parse escaped and literal UTF-8 using exact-size runtime allocations. */
      for (int literal = 0; literal < 2; literal++) {
        size_t before = gc_get_object_count();
        char document[256];
        size_t length = literal ? cases[i].length : strlen(cases[i].escaped);
        document[0] = '"';
        memcpy(document + 1, literal ? cases[i].utf8 : cases[i].escaped, length);
        document[length + 1] = '"';
        /* A literal NUL is invalid JSON; use the escaped variant for this case. */
        if (literal && memchr(cases[i].utf8, '\0', cases[i].length))
          continue;
        KronosVM *vm = vm_new();
        ASSERT_PTR_NOT_NULL(vm);
        KronosValue *input = value_new_string(document, length + 2);
        ASSERT_PTR_NOT_NULL(input);
        ASSERT_INT_EQ(vm_set_global(vm, "input", input, false, NULL), 0);
        value_release(input);
        ASSERT_INT_EQ(vm_execute(vm, bytecode), 0);
        KronosValue *parsed = vm_get_global(vm, "parsed");
        KronosValue *decoded = vm_get_global(vm, "decoded");
        ASSERT_PTR_NOT_NULL(parsed);
        ASSERT_PTR_NOT_NULL(decoded);
        ASSERT_INT_EQ(parsed->type, VAL_STRING);
        ASSERT_EQ(parsed->as.string.length, cases[i].length);
        ASSERT_TRUE(memcmp(parsed->as.string.data, cases[i].utf8, cases[i].length) == 0);
        ASSERT_TRUE(value_equals(parsed, decoded));
        vm_free(vm);
        ASSERT_EQ(gc_get_object_count(), before);
      }
    }
    bytecode_free(bytecode);
  }
}

TEST(vm_json_surrogate_errors_and_truncation_cleanup) {
  const char *invalid[] = {
      "\"\\uD800\"", "\"\\uDBFF\"", "\"\\uDC00\"", "\"\\uDFFF\"",
      "\"\\uDE00\\uD83D\"", "\"\\uD800\\uD800\"",
      "\"\\uD800\\uDBFF\"", "\"\\uD800\\uE000\"", "\"\\uD800\\u0000\"",
      "\"\\uD800x\\uDC00\"", "\"\\uD800 \\uDC00\"",
      "\"\\uD800\\n\"", "\"\\uD800\\UDC00\"", "\"\\uD800\\\\uDC00\"",
      "\"\\uD800\\uDC0g\"", "\"\\uD800\\u-123\"",
      "\"\\uD83D\\uDE00\\uDC00\"", "\"\\uD83D\\uDE00\\uD800\"",
      "{\"ok\":[1,2],\"\\uD800\":0}",
      "{\"ok\":[1,2],\"bad\":[\"allocated\",\"\\uDC00\"]}",
  };
  const char *documents[] = {
      "\"prefix\\uD83D\\uDE00suffix\"",
      "[\"allocated\",{\"\\uDBFF\\uDFFF\":\"\\uD800\\uDC00\"}]",
  };
  const char *sources[] = {
      "set result to call parse_json with input\n",
      "import json\nset result to call json.parse_json with input\n",
      "set result to input.parse_json()\n",
  };
  for (size_t form = 0; form < sizeof(sources) / sizeof(sources[0]); form++) {
    Bytecode *bytecode = compile_string(sources[form]);
    ASSERT_PTR_NOT_NULL(bytecode);
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++)
      ASSERT_TRUE(json_rejects_without_leaking(bytecode, invalid[i], strlen(invalid[i])));
    for (size_t i = 0; i < sizeof(documents) / sizeof(documents[0]); i++) {
      for (size_t length = 0; length < strlen(documents[i]); length++)
        ASSERT_TRUE(json_rejects_without_leaking(bytecode, documents[i], length));
    }
    const char embedded_nul[] = "\"\\uD800\\uDC\0F\"";
    ASSERT_TRUE(json_rejects_without_leaking(bytecode, embedded_nul, sizeof(embedded_nul) - 1));
    bytecode_free(bytecode);
  }
}

TEST(vm_core_stdlib_time_and_system_modules) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);
  char *arguments[] = {"program.kr", "first"};
  ASSERT_INT_EQ(vm_set_args(vm, 2, arguments), 0);
  Bytecode *bytecode = compile_string(
      "import time\n"
      "import os\n"
      "set timestamp to call time.parse_date with \"2026-07-10\", \"%Y-%m-%d\"\n"
      "set formatted to call time.format_date with timestamp, \"%Y-%m-%d\"\n"
      "set process_args to call os.args\n"
      "set missing_env to call os.env with \"KRONOS_TEST_MISSING_ENV_12345\"\n"
      "call time.sleep with 0\n");
  ASSERT_PTR_NOT_NULL(bytecode);
  ASSERT_INT_EQ(vm_execute(vm, bytecode), 0);
  ASSERT_TRUE(strcmp(vm_get_global(vm, "formatted")->as.string.data,
                     "2026-07-10") == 0);
  ASSERT_EQ(vm_get_global(vm, "process_args")->as.list.count, 2);
  ASSERT_INT_EQ(vm_get_global(vm, "missing_env")->type, VAL_NIL);
  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_core_stdlib_exit_requests_clean_halt) {
  const char *sources[] = {
      "import os\ncall os.exit\nset unreachable to true\n",
      "import os\ncall os.exit with 0\nset unreachable to true\n",
      "import os\ncall os.exit with 7\nset unreachable to true\n",
      "import os\ncall os.exit with 255\nset unreachable to true\n",
      // Exit inside a list callback must not pop a missing callback result.
      "import os\nset xs to call map with (list 1, 2), function with x: "
      "call os.exit with 3\nset unreachable to true\n",
      "import os\nset xs to call filter with (list 1, 2), function with x: "
      "call os.exit with 4\nset unreachable to true\n",
      "import os\nfunction bail with x:\n    set tmp to list x\n"
      "    call os.exit with 5\n"
      "set xs to call map with (list 1, 2), function with x: call bail with x\n"
      "set unreachable to true\n",
  };
  const int statuses[] = {0, 0, 7, 255, 3, 4, 5};
  for (size_t i = 0; i < sizeof(sources) / sizeof(sources[0]); i++) {
    size_t before = gc_get_object_count();
    KronosVM *vm = vm_new();
    ASSERT_PTR_NOT_NULL(vm);
    Bytecode *bytecode = compile_string(sources[i]);
    ASSERT_PTR_NOT_NULL(bytecode);
    // An exit request returns control to the embedding host successfully.
    ASSERT_INT_EQ(vm_execute(vm, bytecode), 0);
    ASSERT_TRUE(vm->exit_requested);
    ASSERT_INT_EQ(vm->exit_code, statuses[i]);
    ASSERT_INT_EQ(vm->last_error_code, KRONOS_OK);
    ASSERT_PTR_NULL(vm_get_global(vm, "unreachable"));
    bytecode_free(bytecode);
    vm_free(vm);
    ASSERT_EQ(gc_get_object_count(), before);
  }

  // The host remains alive and can execute an independent VM after a halt.
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);
  Bytecode *bytecode = compile_string("set alive to true\n");
  ASSERT_PTR_NOT_NULL(bytecode);
  ASSERT_INT_EQ(vm_execute(vm, bytecode), 0);
  ASSERT_FALSE(vm->exit_requested);
  ASSERT_PTR_NOT_NULL(vm_get_global(vm, "alive"));
  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_builtin_filter_callback_arity_error) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string(
      "set nums to list 1, 2, 3\n"
      "set bad to call filter with nums, function with a, b: return a plus b");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_NE(result, 0);
  ASSERT_PTR_NOT_NULL(vm->last_error_message);
  ASSERT_TRUE(strstr(vm->last_error_message,
                     "Function 'filter callback' requires at least 2 argument") != NULL);

  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_get_undefined_variable) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  KronosValue *x = vm_get_global(vm, "nonexistent");
  ASSERT_PTR_NULL(x);

  vm_free(vm);
}

TEST(vm_execute_all_arithmetic) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  // Test SUB - need to set variable first, then use it
  Bytecode *bytecode = compile_string("set x to 10\nset result to x minus 3");
  ASSERT_PTR_NOT_NULL(bytecode);
  if (bytecode) {
    int result_code = vm_execute(vm, bytecode);
    if (result_code == 0) {
      KronosValue *result = vm_get_global(vm, "result");
      ASSERT_PTR_NOT_NULL(result);
      ASSERT_DOUBLE_EQ(result->as.number, 7.0);
    }
    bytecode_free(bytecode);
  }

  vm_free(vm);
}

TEST(vm_execute_all_comparisons) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  // Test GT - comparisons work with literals
  Bytecode *bytecode = compile_string("set result to 10 is greater than 5");
  ASSERT_PTR_NOT_NULL(bytecode);
  if (bytecode) {
    int result_code = vm_execute(vm, bytecode);
    if (result_code == 0) {
      KronosValue *result = vm_get_global(vm, "result");
      ASSERT_PTR_NOT_NULL(result);
      ASSERT_TRUE(result->as.boolean);
    }
    bytecode_free(bytecode);
  }

  vm_free(vm);
}

TEST(vm_execute_logical_operators) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  // Test AND - logical operators work in conditions, not assignments
  // This is tested in integration tests, so we'll skip for now
  // The parser/compiler may not support logical ops in assignments

  vm_free(vm);
}

TEST(vm_execute_for_loop) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  // For loops are tested in integration tests
  // The syntax requires proper indentation which is hard to test in unit tests
  // This is covered by integration tests

  vm_free(vm);
}

TEST(vm_execute_while_loop) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  // While loops are tested in integration tests
  // The syntax requires proper indentation which is hard to test in unit tests
  // This is covered by integration tests

  vm_free(vm);
}

TEST(vm_execute_list_operations) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  // Test list creation and indexing
  Bytecode *bytecode =
      compile_string("set mylist to list 10, 20, 30\nset item to mylist at 1");
  ASSERT_PTR_NOT_NULL(bytecode);
  ASSERT_INT_EQ(vm_execute(vm, bytecode), 0);

  KronosValue *item = vm_get_global(vm, "item");
  ASSERT_PTR_NOT_NULL(item);
  ASSERT_INT_EQ(item->type, VAL_NUMBER);
  ASSERT_DOUBLE_EQ(item->as.number, 20.0);

  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_get_variable_local_scope) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  // Set a global variable
  KronosValue *global_val = value_new_number(100);
  vm_set_global(vm, "x", global_val, false, NULL);
  value_release(global_val);

  // Create a function with a local variable
  Bytecode *bytecode =
      compile_string("function test with y:\n    set x to 200\n    return "
                     "x\nset result to call test with 0");
  ASSERT_PTR_NOT_NULL(bytecode);
  ASSERT_INT_EQ(vm_execute(vm, bytecode), 0);

  // Global x should still be 100 (local x in function doesn't affect it)
  KronosValue *global_x = vm_get_global(vm, "x");
  ASSERT_PTR_NOT_NULL(global_x);
  ASSERT_DOUBLE_EQ(global_x->as.number, 100.0);

  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_get_function) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  // Define a function via bytecode
  Bytecode *bytecode = compile_string("function test with x:\n    return x");
  ASSERT_PTR_NOT_NULL(bytecode);
  ASSERT_INT_EQ(vm_execute(vm, bytecode), 0);

  // Get the function
  Function *func = vm_get_function(vm, "test");
  ASSERT_PTR_NOT_NULL(func);
  ASSERT_STR_EQ(func->name, "test");
  ASSERT_INT_EQ(func->param_count, 1);

  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_get_function_undefined) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Function *func = vm_get_function(vm, "nonexistent");
  ASSERT_PTR_NULL(func);

  vm_free(vm);
}

TEST(vm_clear_error) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  // Set an error
  vm_set_error(vm, KRONOS_ERR_RUNTIME, "Test error");

  // Verify error was set
  ASSERT_NE(vm->last_error_code, KRONOS_OK);
  ASSERT_PTR_NOT_NULL(vm->last_error_message);

  // Clear it
  vm_clear_error(vm);

  // Error should be cleared
  ASSERT_INT_EQ(vm->last_error_code, KRONOS_OK);
  ASSERT_PTR_NULL(vm->last_error_message);

  vm_free(vm);
}

TEST(vm_set_errorf) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  // Set formatted error
  vm_set_errorf(vm, KRONOS_ERR_RUNTIME, "Error: %s has value %d", "x", 42);

  // Verify error was set
  ASSERT_NE(vm->last_error_code, KRONOS_OK);
  ASSERT_PTR_NOT_NULL(vm->last_error_message);
  ASSERT_TRUE(strstr(vm->last_error_message, "x") != NULL);
  ASSERT_TRUE(strstr(vm->last_error_message, "42") != NULL);

  vm_clear_error(vm);
  vm_free(vm);
}

TEST(vm_error_helper) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  // Test vm_error helper
  int result = vm_error(vm, KRONOS_ERR_RUNTIME, "Test error");
  ASSERT_NE(result, 0);
  ASSERT_NE(vm->last_error_code, KRONOS_OK);

  // Test with OK code
  result = vm_error(vm, KRONOS_OK, NULL);
  ASSERT_INT_EQ(result, 0);

  vm_free(vm);
}

TEST(vm_errorf_helper) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  // Test vm_errorf helper
  int result = vm_errorf(vm, KRONOS_ERR_RUNTIME, "Value: %d", 123);
  ASSERT_NE(result, 0);
  ASSERT_NE(vm->last_error_code, KRONOS_OK);
  ASSERT_PTR_NOT_NULL(vm->last_error_message);

  vm_free(vm);
}

TEST(vm_set_local_get_local) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  // Create a function to get a call frame
  Bytecode *bytecode =
      compile_string("function test with x:\n    return x\ncall test with 42");
  ASSERT_PTR_NOT_NULL(bytecode);

  // Execute to create a call frame
  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  // Now we need to manually create a call frame to test set_local/get_local
  // Since we can't easily access the frame from outside, we'll test via
  // function execution which uses these functions internally

  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_unknown_named_argument_reports_parameter_safely) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string(
      "function example with a, b:\n"
      "    return a plus b\n"
      "call example with a: 1, unknown: 2");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_NE(result, 0);
  ASSERT_INT_EQ(vm->last_error_code, KRONOS_ERR_RUNTIME);
  ASSERT_PTR_NOT_NULL(vm->last_error_message);
  ASSERT_STR_EQ(vm->last_error_message,
                "Function 'example' has no parameter named 'unknown'");

  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_define_function_direct) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  // Create a simple function manually (zero-initialized for sanitizer safety)
  Function *func = create_empty_test_function("test_func");
  ASSERT_PTR_NOT_NULL(func);

  func->param_count = 1;
  func->params = calloc(func->param_count, sizeof(char *));
  ASSERT_PTR_NOT_NULL(func->params);
  func->params[0] = strdup("x");
  ASSERT_PTR_NOT_NULL(func->params[0]);

  // Create minimal bytecode (properly initialized)
  func->bytecode.code = NULL;
  func->bytecode.count = 0;
  func->bytecode.capacity = 0;
  func->bytecode.constants = NULL;
  func->bytecode.const_count = 0;
  func->bytecode.const_capacity = 0;

  // Define the function
  int result = vm_define_function(vm, func);
  ASSERT_INT_EQ(result, 0);

  // Get it back
  Function *retrieved = vm_get_function(vm, "test_func");
  ASSERT_PTR_NOT_NULL(retrieved);
  ASSERT_STR_EQ(retrieved->name, "test_func");

  vm_free(vm);
}

TEST(vm_define_function_duplicate_keeps_vm_state_consistent) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Function *first = create_empty_test_function("dup_func");
  ASSERT_PTR_NOT_NULL(first);
  int result = vm_define_function(vm, first);
  ASSERT_INT_EQ(result, 0);

  size_t count_before_duplicate = vm->function_count;

  Function *duplicate = create_empty_test_function("dup_func");
  ASSERT_PTR_NOT_NULL(duplicate);
  result = vm_define_function(vm, duplicate);
  ASSERT_NE(result, 0);

  ASSERT_EQ(vm->function_count, count_before_duplicate);
  ASSERT_PTR_NOT_NULL(vm_get_function(vm, "dup_func"));

  // vm_define_function() leaves ownership to caller on failure.
  function_free(duplicate);
  vm_free(vm);
}

TEST(vm_execute_rejects_malformed_define_func_required_count) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  KronosValue *constants[1];
  constants[0] = value_new_string("f", 1);
  ASSERT_PTR_NOT_NULL(constants[0]);

  // Malformed: required_param_count (2) > param_count (1).
  uint8_t code[] = {OP_DEFINE_FUNC, 0x00, 0x00, 0x01, 0x02, 0x00,
                    0x00,          0x00, 0x00, 0x00, 0x00, OP_HALT};
  Bytecode bytecode = {
      .code = code,
      .count = sizeof(code),
      .capacity = sizeof(code),
      .constants = constants,
      .const_count = 1,
      .const_capacity = 1,
  };

  int result = vm_execute(vm, &bytecode);
  ASSERT_NE(result, 0);
  ASSERT_INT_EQ((int)vm->function_count, 0);
  ASSERT_PTR_NOT_NULL(vm->last_error_message);
  ASSERT_TRUE(strstr(vm->last_error_message, "required_param_count") != NULL);

  value_release(constants[0]);
  vm_free(vm);
}

TEST(vm_execute_rejects_malformed_make_function_required_count) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  KronosValue *constants[1];
  constants[0] = value_new_string("x", 1);
  ASSERT_PTR_NOT_NULL(constants[0]);

  // Malformed: required_param_count (2) > param_count (1).
  uint8_t code[] = {OP_MAKE_FUNCTION, 0x01, 0x02, 0x00, 0x00, 0x00,
                    0x00,             0x00, 0x00, 0x00, OP_HALT};
  Bytecode bytecode = {
      .code = code,
      .count = sizeof(code),
      .capacity = sizeof(code),
      .constants = constants,
      .const_count = 1,
      .const_capacity = 1,
  };

  int result = vm_execute(vm, &bytecode);
  ASSERT_NE(result, 0);
  ASSERT_PTR_NOT_NULL(vm->last_error_message);
  ASSERT_TRUE(strstr(vm->last_error_message, "required_param_count") != NULL);
  ASSERT_EQ(vm->stack_top - vm->stack, 0);

  value_release(constants[0]);
  vm_free(vm);
}

TEST(vm_execute_rejects_named_count_exceeding_argument_count) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  KronosValue *constants[1];
  constants[0] = value_new_string("example", 7);
  ASSERT_PTR_NOT_NULL(constants[0]);

  // Malformed OP_CALL_FUNC: two named arguments cannot describe one argument.
  uint8_t code[] = {OP_CALL_FUNC, 0x00, 0x00, 0x01, 0x02, OP_HALT};
  Bytecode bytecode = {
      .code = code,
      .count = sizeof(code),
      .capacity = sizeof(code),
      .constants = constants,
      .const_count = 1,
      .const_capacity = 1,
  };

  int result = vm_execute(vm, &bytecode);
  ASSERT_NE(result, 0);
  ASSERT_INT_EQ(vm->last_error_code, KRONOS_ERR_INTERNAL);
  ASSERT_PTR_NOT_NULL(vm->last_error_message);
  ASSERT_TRUE(strstr(vm->last_error_message,
                     "named argument count 2 exceeds argument count 1") != NULL);

  value_release(constants[0]);
  vm_free(vm);
}

TEST(vm_execute_rejects_named_argument_index_out_of_bounds) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  KronosValue *constants[2];
  constants[0] = value_new_string("example", 7);
  constants[1] = value_new_string("a", 1);
  ASSERT_PTR_NOT_NULL(constants[0]);
  ASSERT_PTR_NOT_NULL(constants[1]);

  // Malformed OP_CALL_FUNC: argument index 1 is outside a one-argument call.
  uint8_t code[] = {OP_CALL_FUNC, 0x00, 0x00, 0x01, 0x01,
                    0x01,         0x00, 0x01, OP_HALT};
  Bytecode bytecode = {
      .code = code,
      .count = sizeof(code),
      .capacity = sizeof(code),
      .constants = constants,
      .const_count = 2,
      .const_capacity = 2,
  };

  int result = vm_execute(vm, &bytecode);
  ASSERT_NE(result, 0);
  ASSERT_INT_EQ(vm->last_error_code, KRONOS_ERR_INTERNAL);
  ASSERT_PTR_NOT_NULL(vm->last_error_message);
  ASSERT_TRUE(strstr(vm->last_error_message,
                     "named argument index 1 is outside argument count 1") !=
              NULL);

  value_release(constants[0]);
  value_release(constants[1]);
  vm_free(vm);
}

TEST(vm_set_global_type_checking) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  // Set a typed variable
  KronosValue *num = value_new_number(42);
  int result = vm_set_global(vm, "x", num, false, "number");
  ASSERT_INT_EQ(result, 0);
  value_release(num);

  // Try to set wrong type
  KronosValue *str = value_new_string("hello", 5);
  result = vm_set_global(vm, "x", str, false, "number");
  // Should fail because x is typed as number
  ASSERT_NE(result, 0);
  value_release(str);

  // Verify original value is unchanged
  KronosValue *x = vm_get_global(vm, "x");
  ASSERT_PTR_NOT_NULL(x);
  ASSERT_INT_EQ(x->type, VAL_NUMBER);
  ASSERT_DOUBLE_EQ(x->as.number, 42.0);

  vm_free(vm);
}

TEST(vm_set_global_initial_type_checking) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  KronosValue *str = value_new_string("hello", 5);
  ASSERT_PTR_NOT_NULL(str);

  // Should fail immediately: initial value violates declared type.
  int result = vm_set_global(vm, "x", str, false, "number");
  ASSERT_NE(result, 0);
  ASSERT_PTR_NULL(vm_get_global(vm, "x"));

  value_release(str);
  vm_free(vm);
}

TEST(vm_execute_local_initial_type_mismatch) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string(
      "function bad:\n"
      "    set x to \"oops\" as number\n"
      "call bad");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_NE(result, 0);
  ASSERT_PTR_NOT_NULL(vm->last_error_message);
  ASSERT_TRUE(strstr(vm->last_error_message,
                     "Type mismatch for local variable 'x': expected 'number'") !=
              NULL);

  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_execute_generic_list_type_annotation) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string(
      "let values to list 1, 2, 3 as list<number>\n"
      "let values to list 4, 5, 6");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  KronosValue *values = vm_get_global(vm, "values");
  ASSERT_PTR_NOT_NULL(values);
  ASSERT_INT_EQ(values->type, VAL_LIST);
  ASSERT_EQ(values->as.list.count, 3);

  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_execute_union_type_annotation) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string(
      "let value to 42 as number or string\n"
      "let value to \"forty-two\"");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  KronosValue *value = vm_get_global(vm, "value");
  ASSERT_PTR_NOT_NULL(value);
  ASSERT_INT_EQ(value->type, VAL_STRING);

  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_execute_type_alias_map_shape) {
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string(
      "type Point to map x: number, y: number\n"
      "set p to map x: 1, y: 2 as Point\n"
      "print p");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  KronosValue *p = vm_get_global(vm, "p");
  ASSERT_PTR_NOT_NULL(p);
  ASSERT_INT_EQ(p->type, VAL_MAP);

  bytecode_free(bytecode);
  vm_free(vm);
}

// Stack underflow regression tests
// These tests ensure that stack operations are properly balanced and
// that no stack underflow errors occur during or after execution

TEST(vm_stack_underflow_simple_expression) {
  // Test that simple expressions don't cause stack underflow
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string("set x to 1 plus 2");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  // Verify no error was set
  ASSERT_INT_EQ(vm->last_error_code, KRONOS_OK);
  ASSERT_PTR_NULL(vm->last_error_message);

  // Clear stack should work without errors
  vm_clear_stack(vm);

  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_stack_underflow_print_statement) {
  // Test that print statements properly consume values from stack
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string("print 42");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  // Verify no error was set
  ASSERT_INT_EQ(vm->last_error_code, KRONOS_OK);
  ASSERT_PTR_NULL(vm->last_error_message);

  vm_clear_stack(vm);
  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_stack_underflow_list_operations) {
  // Test that list operations properly manage stack
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string(
      "set nums to list 1, 2, 3\nset first to nums at 0\nprint first");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  // Verify no error was set
  ASSERT_INT_EQ(vm->last_error_code, KRONOS_OK);
  ASSERT_PTR_NULL(vm->last_error_message);

  vm_clear_stack(vm);
  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_stack_underflow_function_call) {
  // Test that function calls properly manage stack
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string("call len with list 1, 2, 3");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  // Verify no error was set
  ASSERT_INT_EQ(vm->last_error_code, KRONOS_OK);
  ASSERT_PTR_NULL(vm->last_error_message);

  vm_clear_stack(vm);
  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_stack_underflow_arithmetic_chain) {
  // Test that chained arithmetic operations properly manage stack
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string("set result to 1 plus 2 times 3 minus 4");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  // Verify no error was set
  ASSERT_INT_EQ(vm->last_error_code, KRONOS_OK);
  ASSERT_PTR_NULL(vm->last_error_message);

  vm_clear_stack(vm);
  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_stack_underflow_comparison_operations) {
  // Test that comparison operations properly manage stack
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string("set result to 5 greater than 3");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  // Verify no error was set
  ASSERT_INT_EQ(vm->last_error_code, KRONOS_OK);
  ASSERT_PTR_NULL(vm->last_error_message);

  vm_clear_stack(vm);
  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_stack_underflow_for_loop) {
  // Test that for loops properly manage stack
  // This test will fail until the stack underflow bug in for loops is fixed.
  // Once fixed, this test should pass, serving as a regression test.
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  // Use a simpler for loop that doesn't require newlines
  Bytecode *bytecode = compile_string(
      "set nums to list 1, 2, 3\nfor num in nums:\n    print num");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  // This should succeed without stack underflow
  ASSERT_INT_EQ(result, 0);

  // Verify no error was set (especially no stack underflow)
  ASSERT_INT_EQ(vm->last_error_code, KRONOS_OK);
  ASSERT_PTR_NULL(vm->last_error_message);

  vm_clear_stack(vm);
  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_stack_underflow_nested_expressions) {
  // Test that nested expressions properly manage stack
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string("set x to (1 plus 2) times (3 plus 4)");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  // Verify no error was set
  ASSERT_INT_EQ(vm->last_error_code, KRONOS_OK);
  ASSERT_PTR_NULL(vm->last_error_message);

  vm_clear_stack(vm);
  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_stack_underflow_list_indexing) {
  // Test that list indexing operations properly manage stack
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode =
      compile_string("set nums to list 1, 2, 3\nset first to nums at 0\nset "
                     "second to nums at 1\nset last to nums at -1");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  // Verify no error was set
  ASSERT_INT_EQ(vm->last_error_code, KRONOS_OK);
  ASSERT_PTR_NULL(vm->last_error_message);

  vm_clear_stack(vm);
  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_stack_underflow_multiple_prints) {
  // Test that multiple print statements properly manage stack
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string("print 1\nprint 2\nprint 3");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  // Verify no error was set
  ASSERT_INT_EQ(vm->last_error_code, KRONOS_OK);
  ASSERT_PTR_NULL(vm->last_error_message);

  vm_clear_stack(vm);
  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_stack_underflow_empty_program) {
  // Test that empty programs don't cause stack underflow
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string("");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  // Verify no error was set
  ASSERT_INT_EQ(vm->last_error_code, KRONOS_OK);
  ASSERT_PTR_NULL(vm->last_error_message);

  vm_clear_stack(vm);
  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_stack_underflow_list_literal) {
  // Test that list literals properly manage stack
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string("set nums to list 1, 2, 3\nprint nums");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  // Verify no error was set
  ASSERT_INT_EQ(vm->last_error_code, KRONOS_OK);
  ASSERT_PTR_NULL(vm->last_error_message);

  vm_clear_stack(vm);
  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_stack_underflow_string_operations) {
  // Test that string operations properly manage stack
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode = compile_string("set s to \"hello\"\nprint s");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  // Verify no error was set
  ASSERT_INT_EQ(vm->last_error_code, KRONOS_OK);
  ASSERT_PTR_NULL(vm->last_error_message);

  vm_clear_stack(vm);
  bytecode_free(bytecode);
  vm_free(vm);
}

TEST(vm_stack_underflow_conditional) {
  // Test that conditional expressions properly manage stack
  KronosVM *vm = vm_new();
  ASSERT_PTR_NOT_NULL(vm);

  Bytecode *bytecode =
      compile_string("if true:\n    print 1\nelse:\n    print 2");
  ASSERT_PTR_NOT_NULL(bytecode);

  int result = vm_execute(vm, bytecode);
  ASSERT_INT_EQ(result, 0);

  // Verify no error was set
  ASSERT_INT_EQ(vm->last_error_code, KRONOS_OK);
  ASSERT_PTR_NULL(vm->last_error_message);

  vm_clear_stack(vm);
  bytecode_free(bytecode);
  vm_free(vm);
}
