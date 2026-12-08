#include "../../src/compiler/compiler.h"
#include "../../src/core/gc.h"
#include "../../src/frontend/parser.h"
#include "../../src/frontend/tokenizer.h"
#include "../../src/lsp/lsp.h"
#include "../../src/vm/vm.h"
#include "../../src/vm/vm_builtins_registry.h"
#include "../framework/test_framework.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Editor metadata must describe exactly the functions the VM dispatches. */
TEST(lsp_builtins_match_vm_registry) {
  ASSERT_EQ(lsp_builtin_count(), vm_builtin_count());
  for (size_t i = 0; i < lsp_builtin_count(); i++) {
    const LspBuiltin *builtin = lsp_builtin_at(i);
    ASSERT_PTR_NOT_NULL(builtin);
    ASSERT_STR_EQ(builtin->name, vm_builtin_name_at(i));
    const char *vm_module = vm_builtin_module_at(i);
    ASSERT_TRUE((builtin->module == NULL) == (vm_module == NULL));
    if (builtin->module)
      ASSERT_STR_EQ(builtin->module, vm_module);
    ASSERT_PTR_NOT_NULL(vm_find_builtin(builtin->name));
    ASSERT_TRUE(lsp_builtin_find(builtin->name) == builtin);
    if (i > 0) {
      ASSERT_TRUE(strcmp(lsp_builtin_at(i - 1)->name, builtin->name) < 0);
    }
  }
  ASSERT_PTR_NULL(lsp_builtin_at(lsp_builtin_count()));
  ASSERT_PTR_NULL(vm_builtin_name_at(vm_builtin_count()));
  ASSERT_PTR_NULL(lsp_builtin_find("not_a_builtin"));
  ASSERT_PTR_NULL(lsp_builtin_find(NULL));
}

/* Every entry is internally consistent and fully documented. */
TEST(lsp_builtins_metadata_is_well_formed) {
  for (size_t i = 0; i < lsp_builtin_count(); i++) {
    const LspBuiltin *builtin = lsp_builtin_at(i);
    ASSERT_TRUE(builtin->param_count <= 3);
    ASSERT_TRUE(builtin->required_count <= builtin->param_count);
    ASSERT_TRUE(builtin->summary && builtin->summary[0] != '\0');
    ASSERT_TRUE(builtin->module == NULL ||
                lsp_is_builtin_module(builtin->module));
    if (builtin->variadic) {
      ASSERT_TRUE(builtin->param_count > 0);
    }
    for (size_t p = 0; p < builtin->param_count; p++) {
      ASSERT_PTR_NOT_NULL(builtin->params[p]);
      ASSERT_TRUE(builtin->params[p][0] != '\0');
    }
    char signature[256];
    ASSERT_TRUE(lsp_builtin_format_signature(builtin, NULL, false, signature,
                                             sizeof(signature)));
    ASSERT_TRUE(strncmp(signature, builtin->name, strlen(builtin->name)) == 0);
  }
}

static bool run_with_null_args(const char *name, size_t arg_count,
                               char *error, size_t error_size) {
  char source[256];
  size_t pos = 0;
  int n = snprintf(source, sizeof(source), "set result to call %s", name);
  // Each append fails the run on error or truncation instead of letting
  // `pos` run past the buffer.
  if (n < 0 || (size_t)n >= sizeof(source)) {
    return false;
  }
  pos = (size_t)n;
  for (size_t i = 0; i < arg_count; i++) {
    n = snprintf(source + pos, sizeof(source) - pos, "%s null",
                 i == 0 ? " with" : ",");
    if (n < 0 || (size_t)n >= sizeof(source) - pos) {
      return false;
    }
    pos += (size_t)n;
  }
  n = snprintf(source + pos, sizeof(source) - pos, "\n");
  if (n < 0 || (size_t)n >= sizeof(source) - pos) {
    return false;
  }

  error[0] = '\0';
  TokenizeError *tok_err = NULL;
  TokenArray *tokens = tokenize(source, &tok_err);
  if (!tokens) {
    tokenize_error_free(tok_err);
    return false;
  }
  AST *ast = parse(tokens, NULL);
  token_array_free(tokens);
  if (!ast) {
    return false;
  }
  const char *compile_err = NULL;
  Bytecode *bytecode = compile(ast, &compile_err);
  ast_free(ast);
  if (!bytecode) {
    return false;
  }

  KronosVM *vm = vm_new();
  if (!vm) {
    bytecode_free(bytecode);
    return false;
  }
  if (vm_execute(vm, bytecode) != 0 && vm->last_error_message) {
    snprintf(error, error_size, "%s", vm->last_error_message);
  }
  vm_free(vm);
  bytecode_free(bytecode);
  return true;
}

/*
 * The runtime rejects exactly the argument counts the editor rejects. Null
 * arguments fail type checks before any side effect, so accepted counts must
 * never produce an arity error.
 */
TEST(lsp_builtins_arity_matches_runtime) {
  for (size_t i = 0; i < lsp_builtin_count(); i++) {
    const LspBuiltin *builtin = lsp_builtin_at(i);
    size_t limit = (size_t)builtin->param_count + 2;
    for (size_t count = 0; count <= limit; count++) {
      char error[512];
      size_t before = gc_get_object_count();
      ASSERT_TRUE(
          run_with_null_args(builtin->name, count, error, sizeof(error)));
      ASSERT_EQ(gc_get_object_count(), before);

      bool runtime_arity_error = strstr(error, " expects ") != NULL;
      bool editor_accepts = lsp_builtin_accepts_arg_count(builtin, count);
      if (runtime_arity_error == editor_accepts) {
        char message[768];
        snprintf(message, sizeof(message),
                 "%s with %zu argument(s): editor %s, runtime said '%s'",
                 builtin->name, count, editor_accepts ? "accepts" : "rejects",
                 error);
        ASSERT_MSG(false, message);
      }
    }
  }
}

/* The 0.6.0 core library additions carry their documented module and shape. */
TEST(lsp_builtins_core_stdlib_signatures) {
  static const struct {
    const char *name;
    const char *module;
    const char *signature;
    const char *method_signature; // NULL when no receiver is accepted
  } expected[] = {
      {"sin", "math", "sin(number)", "sin()"},
      {"cos", "math", "cos(number)", "cos()"},
      {"tan", "math", "tan(number)", "tan()"},
      {"asin", "math", "asin(number)", "asin()"},
      {"acos", "math", "acos(number)", "acos()"},
      {"atan", "math", "atan(number)", "atan()"},
      {"log", "math", "log(number)", "log()"},
      {"log10", "math", "log10(number)", "log10()"},
      {"exp", "math", "exp(number)", "exp()"},
      {"cbrt", "math", "cbrt(number)", "cbrt()"},
      {"find", "string", "find(text, substring)", "find(substring)"},
      {"rfind", "string", "rfind(text, substring)", "rfind(substring)"},
      {"count", "string", "count(text, substring)", "count(substring)"},
      {"capitalize", "string", "capitalize(text)", "capitalize()"},
      {"title", "string", "title(text)", "title()"},
      {"now", "time", "now()", NULL},
      {"format_date", "time", "format_date(timestamp, format)",
       "format_date(format)"},
      {"parse_date", "time", "parse_date(text, format)", "parse_date(format)"},
      {"sleep", "time", "sleep(seconds)", "sleep()"},
      {"zip", "collections", "zip(list1, list2, ...lists)",
       "zip(list2, ...lists)"},
      {"enumerate", "collections", "enumerate(list)", "enumerate()"},
      {"any", "collections", "any(list)", "any()"},
      {"all", "collections", "all(list)", "all()"},
      {"sum", "collections", "sum(list)", "sum()"},
      {"exit", "os", "exit([code])", "exit()"},
      {"args", "os", "args()", NULL},
      {"env", "os", "env(name)", "env()"},
      {"parse_json", "json", "parse_json(text)", "parse_json()"},
      {"to_json", "json", "to_json(value)", "to_json()"},
  };
  ASSERT_EQ(sizeof(expected) / sizeof(expected[0]), 29);

  for (size_t i = 0; i < sizeof(expected) / sizeof(expected[0]); i++) {
    const LspBuiltin *builtin = lsp_builtin_find(expected[i].name);
    ASSERT_PTR_NOT_NULL(builtin);
    ASSERT_STR_EQ(builtin->module, expected[i].module);

    char signature[128];
    ASSERT_TRUE(lsp_builtin_format_signature(builtin, NULL, false, signature,
                                             sizeof(signature)));
    ASSERT_STR_EQ(signature, expected[i].signature);

    ASSERT_TRUE(lsp_builtin_accepts_receiver(builtin) ==
                (expected[i].method_signature != NULL));
    if (expected[i].method_signature) {
      ASSERT_TRUE(lsp_builtin_format_signature(builtin, NULL, true, signature,
                                               sizeof(signature)));
      ASSERT_STR_EQ(signature, expected[i].method_signature);
    }

    // Module-qualified names resolve to the same metadata.
    char qualified[64];
    snprintf(qualified, sizeof(qualified), "%s.%s", expected[i].module,
             expected[i].name);
    ASSERT_TRUE(lsp_resolve_builtin_call(qualified, NULL) == builtin);
  }
}

TEST(lsp_builtins_format_helpers) {
  const LspBuiltin *zip = lsp_builtin_find("zip");
  char out[64];
  ASSERT_TRUE(lsp_builtin_format_signature(zip, "collections.zip", false, out,
                                           sizeof(out)));
  ASSERT_STR_EQ(out, "collections.zip(list1, list2, ...lists)");
  ASSERT_TRUE(lsp_builtin_format_param(zip, 2, out, sizeof(out)));
  ASSERT_STR_EQ(out, "...lists");
  ASSERT_FALSE(lsp_builtin_format_param(zip, 3, out, sizeof(out)));

  // Truncation is reported rather than producing a partial label.
  char tiny[6];
  ASSERT_FALSE(
      lsp_builtin_format_signature(zip, NULL, false, tiny, sizeof(tiny)));
  ASSERT_FALSE(lsp_builtin_format_param(zip, 2, tiny, 3));
  ASSERT_FALSE(lsp_builtin_format_signature(NULL, NULL, false, out,
                                            sizeof(out)));

  lsp_builtin_describe_types(lsp_builtin_find("len")->receiver_types, out,
                             sizeof(out));
  ASSERT_STR_EQ(out, "a list, string, or range");
  lsp_builtin_describe_types(lsp_builtin_find("to_number")->receiver_types,
                             out, sizeof(out));
  ASSERT_STR_EQ(out, "a string or number");
  lsp_builtin_describe_types(lsp_builtin_find("sum")->receiver_types, out,
                             sizeof(out));
  ASSERT_STR_EQ(out, "a list");
  lsp_builtin_describe_types(0, out, sizeof(out));
  ASSERT_STR_EQ(out, "any value");
  lsp_builtin_describe_types(lsp_builtin_find("len")->receiver_types, tiny,
                             sizeof(tiny));
  ASSERT_TRUE(strlen(tiny) < sizeof(tiny));
}

TEST(lsp_builtins_arity_and_types) {
  const LspBuiltin *exit_fn = lsp_builtin_find("exit");
  ASSERT_TRUE(lsp_builtin_accepts_arg_count(exit_fn, 0));
  ASSERT_TRUE(lsp_builtin_accepts_arg_count(exit_fn, 1));
  ASSERT_FALSE(lsp_builtin_accepts_arg_count(exit_fn, 2));

  const LspBuiltin *zip = lsp_builtin_find("zip");
  ASSERT_FALSE(lsp_builtin_accepts_arg_count(zip, 1));
  ASSERT_TRUE(lsp_builtin_accepts_arg_count(zip, 2));
  ASSERT_TRUE(lsp_builtin_accepts_arg_count(zip, 200));
  ASSERT_EQ(lsp_builtin_max_args(zip), SIZE_MAX);

  const LspBuiltin *now = lsp_builtin_find("now");
  ASSERT_FALSE(lsp_builtin_accepts_receiver(now));
  ASSERT_FALSE(lsp_builtin_accepts_arg_count(now, 1));

  const LspBuiltin *find = lsp_builtin_find("find");
  ASSERT_TRUE(lsp_builtin_accepts_type(find, TYPE_STRING));
  ASSERT_TRUE(lsp_builtin_accepts_type(find, TYPE_UNKNOWN));
  ASSERT_FALSE(lsp_builtin_accepts_type(find, TYPE_LIST));
  ASSERT_TRUE(lsp_builtin_accepts_type(lsp_builtin_find("to_json"), TYPE_MAP));

  ASSERT_FALSE(lsp_builtin_accepts_arg_count(NULL, 0));
  ASSERT_EQ(lsp_builtin_min_args(NULL), 0);
  ASSERT_EQ(lsp_builtin_max_args(NULL), 0);
}

TEST(lsp_builtins_resolution_follows_runtime_dispatch) {
  // Every runtime module prefix routes to the shared registry.
  const char *modules[] = {"math", "string",      "collections", "time",
                           "os",   "json",        "regex"};
  for (size_t i = 0; i < sizeof(modules) / sizeof(modules[0]); i++) {
    ASSERT_TRUE(lsp_is_builtin_module(modules[i]));
    ASSERT_PTR_NOT_NULL(lsp_builtin_module_description(modules[i]));
  }
  ASSERT_FALSE(lsp_is_builtin_module("utils"));
  ASSERT_FALSE(lsp_is_builtin_module(NULL));

  size_t prefix = 0;
  ASSERT_TRUE(lsp_builtin_module_prefix("regex.match", &prefix));
  ASSERT_EQ(prefix, 5);
  ASSERT_FALSE(lsp_builtin_module_prefix("math.sin.cos", NULL));
  ASSERT_FALSE(lsp_builtin_module_prefix(".sin", NULL));
  ASSERT_FALSE(lsp_builtin_module_prefix("sin", NULL));
  ASSERT_FALSE(lsp_builtin_module_prefix("averyveryverylongmodule.sin", NULL));

  // Unqualified names prefer user functions; module prefixes never do.
  Symbol user_count = {0};
  user_count.name = "count";
  user_count.type = SYMBOL_FUNCTION;
  Symbol variable_find = {0};
  variable_find.name = "find";
  variable_find.type = SYMBOL_VARIABLE;
  variable_find.next = &user_count;

  ASSERT_PTR_NULL(lsp_resolve_builtin_call("count", &variable_find));
  ASSERT_TRUE(lsp_resolve_builtin_call("string.count", &variable_find) ==
              lsp_builtin_find("count"));
  // Variables (including lambdas) do not shadow built-ins at runtime.
  ASSERT_TRUE(lsp_resolve_builtin_call("find", &variable_find) ==
              lsp_builtin_find("find"));
  ASSERT_PTR_NULL(lsp_resolve_builtin_call("utils.find", NULL));
  ASSERT_PTR_NULL(lsp_resolve_builtin_call("math.missing", NULL));
  ASSERT_PTR_NULL(lsp_resolve_builtin_call(NULL, NULL));
}

/* An explicit file import owns a reserved module name, as in the VM. */
TEST(lsp_builtins_file_import_owns_module_name) {
  ImportedModule builtin_import = {"math", NULL, NULL, NULL};
  ImportedModule file_import = {"json", "json_module.kr", NULL,
                                &builtin_import};
  DocumentState doc = {0};
  doc.imported_modules = &file_import;
  DocumentState *saved = g_doc;
  g_doc = &doc;

  ASSERT_FALSE(lsp_is_builtin_module("json"));
  ASSERT_PTR_NOT_NULL(lsp_builtin_module_description("json"));
  ASSERT_FALSE(lsp_builtin_module_prefix("json.parse_json", NULL));
  ASSERT_PTR_NULL(lsp_builtin_find_qualified("json.parse_json"));
  ASSERT_PTR_NULL(lsp_resolve_builtin_call("json.parse_json", NULL));
  // Plain `import math` keeps the built-in, with strict membership.
  ASSERT_TRUE(lsp_is_builtin_module("math"));
  ASSERT_TRUE(lsp_resolve_builtin_call("math.sqrt", NULL) ==
              lsp_builtin_find("sqrt"));
  ASSERT_PTR_NULL(lsp_resolve_builtin_call("math.parse_json", NULL));

  g_doc = saved;
}
