/**
 * @file lsp_builtins.c
 * @brief Shared editor metadata for runtime built-in functions
 *
 * Every LSP feature (completion, hover, signature help, inlay hints, and
 * diagnostics) reads built-in names, arity, parameter names, and receiver
 * types from this table. Unit tests compare it with the VM dispatch table and
 * the runtime's argument-count checks so the two definitions cannot drift.
 */

#include "lsp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define T(type) LSP_TYPE_MASK(type)
#define NUM T(TYPE_NUMBER)
#define STR T(TYPE_STRING)
#define LST T(TYPE_LIST)
#define ANY 0u

// Sorted by name (strcmp order) for binary search; matches the VM registry.
static const LspBuiltin BUILTINS[] = {
    {"abs", "math", "Absolute value of a number", {"number"}, 1, 1, false, NUM,
     TYPE_NUMBER},
    {"acos", "math", "Inverse cosine in radians; input must be between -1 and 1",
     {"number"}, 1, 1, false, NUM, TYPE_NUMBER},
    {"add", NULL, "Add two numbers", {"a", "b"}, 2, 2, false, NUM, TYPE_NUMBER},
    {"all", "collections",
     "Check whether every list item is truthy; empty lists return true",
     {"list"}, 1, 1, false, LST, TYPE_BOOL},
    {"any", "collections", "Check whether at least one list item is truthy",
     {"list"}, 1, 1, false, LST, TYPE_BOOL},
    {"args", "os", "List of script paths and process arguments", {NULL}, 0, 0,
     false, ANY, TYPE_LIST},
    {"asin", "math", "Inverse sine in radians; input must be between -1 and 1",
     {"number"}, 1, 1, false, NUM, TYPE_NUMBER},
    {"atan", "math", "Inverse tangent in radians", {"number"}, 1, 1, false, NUM,
     TYPE_NUMBER},
    {"basename", NULL, "Get the file name from a path", {"path"}, 1, 1, false,
     STR, TYPE_STRING},
    {"capitalize", "string",
     "Uppercase the first character and lowercase the remainder", {"text"}, 1,
     1, false, STR, TYPE_STRING},
    {"cbrt", "math", "Cube root of a number", {"number"}, 1, 1, false, NUM,
     TYPE_NUMBER},
    {"ceil", "math", "Round a number up", {"number"}, 1, 1, false, NUM,
     TYPE_NUMBER},
    {"contains", "string", "Check whether a string contains a substring",
     {"text", "substring"}, 2, 2, false, STR, TYPE_BOOL},
    {"cos", "math", "Cosine of an angle in radians", {"number"}, 1, 1, false,
     NUM, TYPE_NUMBER},
    {"count", "string", "Count non-overlapping substring occurrences",
     {"text", "substring"}, 2, 2, false, STR, TYPE_NUMBER},
    {"dirname", NULL, "Get the directory name from a path", {"path"}, 1, 1,
     false, STR, TYPE_STRING},
    {"divide", NULL, "Divide the first number by the second", {"a", "b"}, 2, 2,
     false, NUM, TYPE_NUMBER},
    {"ends_with", "string", "Check whether a string ends with a suffix",
     {"text", "suffix"}, 2, 2, false, STR, TYPE_BOOL},
    {"enumerate", "collections",
     "Return (index, item) tuples starting at zero", {"list"}, 1, 1, false, LST,
     TYPE_LIST},
    {"env", "os", "Environment value, or null when missing", {"name"}, 1, 1,
     false, STR, TYPE_UNKNOWN},
    {"exit", "os",
     "Request interpreter exit with a status from 0 to 255 (default 0)",
     {"code"}, 1, 0, false, NUM, TYPE_UNKNOWN},
    {"exp", "math", "Euler's number raised to a power", {"number"}, 1, 1, false,
     NUM, TYPE_NUMBER},
    {"file_exists", NULL, "Check whether a file or directory exists", {"path"},
     1, 1, false, STR, TYPE_BOOL},
    {"filter", "collections", "Filter a list with a callback function",
     {"list", "callback"}, 2, 2, false, LST, TYPE_LIST},
    {"find", "string", "First byte index of a substring, or -1 when absent",
     {"text", "substring"}, 2, 2, false, STR, TYPE_NUMBER},
    {"findall", "regex", "Find all regex matches in a string",
     {"text", "pattern"}, 2, 2, false, STR, TYPE_LIST},
    {"floor", "math", "Round a number down", {"number"}, 1, 1, false, NUM,
     TYPE_NUMBER},
    {"format_date", "time", "Format a Unix timestamp as local time",
     {"timestamp", "format"}, 2, 2, false, NUM, TYPE_STRING},
    {"join", "string", "Join a list of strings with a delimiter",
     {"list", "delimiter"}, 2, 2, false, LST, TYPE_STRING},
    {"join_path", NULL, "Join two path components", {"path1", "path2"}, 2, 2,
     false, STR, TYPE_STRING},
    {"len", NULL, "Length of a list, string, or range", {"value"}, 1, 1, false,
     STR | LST | T(TYPE_RANGE), TYPE_NUMBER},
    {"list_files", NULL, "List files in a directory", {"path"}, 1, 1, false,
     STR, TYPE_LIST},
    {"log", "math", "Natural logarithm of a positive number", {"number"}, 1, 1,
     false, NUM, TYPE_NUMBER},
    {"log10", "math", "Base-10 logarithm of a positive number", {"number"}, 1,
     1, false, NUM, TYPE_NUMBER},
    {"lowercase", "string", "Convert a string to lowercase", {"text"}, 1, 1,
     false, STR, TYPE_STRING},
    {"map", "collections", "Transform a list with a callback function",
     {"list", "callback"}, 2, 2, false, LST, TYPE_LIST},
    {"match", "regex", "Check whether a pattern matches the entire string",
     {"text", "pattern"}, 2, 2, false, STR, TYPE_BOOL},
    {"max", "math", "Maximum of one or more numbers", {"values"}, 1, 1, true,
     NUM, TYPE_NUMBER},
    {"min", "math", "Minimum of one or more numbers", {"values"}, 1, 1, true,
     NUM, TYPE_NUMBER},
    {"multiply", NULL, "Multiply two numbers", {"a", "b"}, 2, 2, false, NUM,
     TYPE_NUMBER},
    {"now", "time", "Current Unix timestamp in seconds", {NULL}, 0, 0, false,
     ANY, TYPE_NUMBER},
    {"parse_date", "time", "Parse local time and return a Unix timestamp",
     {"text", "format"}, 2, 2, false, STR, TYPE_NUMBER},
    {"parse_json", "json", "Parse JSON text into Kronos values", {"text"}, 1, 1,
     false, STR, TYPE_UNKNOWN},
    {"power", "math", "Raise a base to an exponent", {"base", "exponent"}, 2, 2,
     false, NUM, TYPE_NUMBER},
    {"rand", "math", "Random number between 0 and 1", {NULL}, 0, 0, false, ANY,
     TYPE_NUMBER},
    {"read_file", NULL, "Read an entire file as a string", {"path"}, 1, 1,
     false, STR, TYPE_STRING},
    {"read_lines", NULL, "Read a file as a list of lines", {"path"}, 1, 1,
     false, STR, TYPE_LIST},
    {"replace", "string", "Replace all occurrences of a substring",
     {"text", "old", "new"}, 3, 3, false, STR, TYPE_STRING},
    {"reverse", "collections", "Reverse a list", {"list"}, 1, 1, false, LST,
     TYPE_LIST},
    {"rfind", "string",
     "Last byte index of a substring, or -1 when absent; an empty substring "
     "returns the byte length",
     {"text", "substring"}, 2, 2, false, STR, TYPE_NUMBER},
    {"round", "math", "Round a number to the nearest integer", {"number"}, 1, 1,
     false, NUM, TYPE_NUMBER},
    {"search", "regex", "First regex match in a string, or null", {"text",
     "pattern"}, 2, 2, false, STR, TYPE_UNKNOWN},
    {"sin", "math", "Sine of an angle in radians", {"number"}, 1, 1, false, NUM,
     TYPE_NUMBER},
    {"sleep", "time", "Pause for a non-negative number of seconds",
     {"seconds"}, 1, 1, false, NUM, TYPE_NULL},
    {"sort", "collections", "Sort a list of numbers or strings", {"list"}, 1, 1,
     false, LST, TYPE_LIST},
    {"split", "string", "Split a string by a delimiter into a list",
     {"text", "delimiter"}, 2, 2, false, STR, TYPE_LIST},
    {"sqrt", "math", "Square root of a non-negative number", {"number"}, 1, 1,
     false, NUM, TYPE_NUMBER},
    {"starts_with", "string", "Check whether a string starts with a prefix",
     {"text", "prefix"}, 2, 2, false, STR, TYPE_BOOL},
    {"subtract", NULL, "Subtract the second number from the first",
     {"a", "b"}, 2, 2, false, NUM, TYPE_NUMBER},
    {"sum", "collections",
     "Sum a list containing only numbers; empty lists return 0", {"list"}, 1,
     1, false, LST, TYPE_NUMBER},
    {"tan", "math", "Tangent of an angle in radians", {"number"}, 1, 1, false,
     NUM, TYPE_NUMBER},
    {"title", "string", "Capitalize each whitespace-separated word", {"text"},
     1, 1, false, STR, TYPE_STRING},
    {"to_bool", NULL, "Convert a value to a boolean", {"value"}, 1, 1, false,
     ANY, TYPE_BOOL},
    {"to_json", "json", "Serialize a Kronos value as JSON", {"value"}, 1, 1,
     false, ANY, TYPE_STRING},
    {"to_number", NULL, "Convert a string or number to a number", {"value"}, 1,
     1, false, STR | NUM, TYPE_NUMBER},
    {"to_string", NULL, "Convert a value to a string", {"value"}, 1, 1, false,
     ANY, TYPE_STRING},
    {"trim", "string", "Remove leading and trailing whitespace", {"text"}, 1, 1,
     false, STR, TYPE_STRING},
    {"uppercase", "string", "Convert a string to uppercase", {"text"}, 1, 1,
     false, STR, TYPE_STRING},
    {"write_file", NULL, "Write string content to a file", {"path", "content"},
     2, 2, false, STR, TYPE_UNKNOWN},
    {"zip", "collections",
     "Combine lists into tuples, stopping at the shortest list",
     {"list1", "list2", "lists"}, 3, 2, true, LST, TYPE_LIST},
};

#undef T
#undef NUM
#undef STR
#undef LST
#undef ANY

static const struct {
  const char *name;
  const char *description;
} BUILTIN_MODULES[] = {
    {"collections", "Collection functions"},
    {"json", "JSON parsing and serialization"},
    {"math", "Mathematical functions"},
    {"os", "Process and environment access"},
    {"regex", "Regular expressions (POSIX extended)"},
    {"string", "String functions"},
    {"time", "Date and time functions"},
};

size_t lsp_builtin_count(void) { return sizeof(BUILTINS) / sizeof(BUILTINS[0]); }

const LspBuiltin *lsp_builtin_at(size_t index) {
  return index < lsp_builtin_count() ? &BUILTINS[index] : NULL;
}

static int builtin_name_compare(const void *key, const void *entry) {
  return strcmp((const char *)key, ((const LspBuiltin *)entry)->name);
}

const LspBuiltin *lsp_builtin_find(const char *name) {
  if (!name) {
    return NULL;
  }
  return bsearch(name, BUILTINS, lsp_builtin_count(), sizeof(BUILTINS[0]),
                 builtin_name_compare);
}

static bool has_file_module_import(const char *name) {
  for (const ImportedModule *mod = g_doc ? g_doc->imported_modules : NULL; mod;
       mod = mod->next) {
    if (mod->file_path && mod->name && strcmp(mod->name, name) == 0) {
      return true;
    }
  }
  return false;
}

bool lsp_is_builtin_module(const char *name) {
  // Like the VM, an explicitly imported file module owns its name, even a
  // reserved one such as `json`.
  return lsp_builtin_module_description(name) != NULL &&
         !has_file_module_import(name);
}

const char *lsp_builtin_module_description(const char *name) {
  if (!name) {
    return NULL;
  }
  for (size_t i = 0; i < sizeof(BUILTIN_MODULES) / sizeof(BUILTIN_MODULES[0]);
       i++) {
    if (strcmp(BUILTIN_MODULES[i].name, name) == 0) {
      return BUILTIN_MODULES[i].description;
    }
  }
  return NULL;
}

bool lsp_builtin_module_prefix(const char *qualified_name, size_t *prefix_len) {
  if (!qualified_name) {
    return false;
  }
  const char *dot = strchr(qualified_name, '.');
  if (!dot || dot == qualified_name || strchr(dot + 1, '.')) {
    return false;
  }
  size_t len = (size_t)(dot - qualified_name);
  char module[16];
  if (len >= sizeof(module)) {
    return false;
  }
  memcpy(module, qualified_name, len);
  module[len] = '\0';
  if (!lsp_is_builtin_module(module)) {
    return false;
  }
  if (prefix_len) {
    *prefix_len = len;
  }
  return true;
}

const LspBuiltin *lsp_builtin_find_qualified(const char *qualified_name) {
  size_t prefix_len = 0;
  if (!lsp_builtin_module_prefix(qualified_name, &prefix_len)) {
    return NULL;
  }
  // Like the runtime, a module only exposes its own members (`json.sin` is
  // not `math.sin`).
  const LspBuiltin *builtin = lsp_builtin_find(qualified_name + prefix_len + 1);
  if (!builtin || !builtin->module ||
      strncmp(builtin->module, qualified_name, prefix_len) != 0 ||
      builtin->module[prefix_len] != '\0') {
    return NULL;
  }
  return builtin;
}

static bool has_user_function(const Symbol *symbols, const char *name) {
  for (const Symbol *sym = symbols; sym; sym = sym->next) {
    if (sym->type == SYMBOL_FUNCTION && sym->name &&
        strcmp(sym->name, name) == 0) {
      return true;
    }
  }
  return false;
}

const LspBuiltin *lsp_resolve_builtin_call(const char *name,
                                           const Symbol *symbols) {
  if (!name) {
    return NULL;
  }
  if (lsp_builtin_module_prefix(name, NULL)) {
    // Built-in module prefixes always dispatch to the module's members.
    return lsp_builtin_find_qualified(name);
  }
  if (strchr(name, '.')) {
    return NULL; // File-module or otherwise unknown qualified name.
  }
  // Unqualified calls prefer user-defined functions at runtime.
  if (has_user_function(symbols, name)) {
    return NULL;
  }
  return lsp_builtin_find(name);
}

size_t lsp_builtin_min_args(const LspBuiltin *builtin) {
  return builtin ? builtin->required_count : 0;
}

size_t lsp_builtin_max_args(const LspBuiltin *builtin) {
  if (!builtin) {
    return 0;
  }
  return builtin->variadic ? SIZE_MAX : builtin->param_count;
}

bool lsp_builtin_accepts_arg_count(const LspBuiltin *builtin, size_t count) {
  return builtin && count >= lsp_builtin_min_args(builtin) &&
         count <= lsp_builtin_max_args(builtin);
}

bool lsp_builtin_accepts_receiver(const LspBuiltin *builtin) {
  return builtin && lsp_builtin_max_args(builtin) > 0;
}

bool lsp_builtin_accepts_type(const LspBuiltin *builtin, ExprType type) {
  if (!builtin || builtin->receiver_types == 0 || type == TYPE_UNKNOWN) {
    return true;
  }
  return (builtin->receiver_types & LSP_TYPE_MASK(type)) != 0;
}

const char *lsp_expr_type_name(ExprType type) {
  switch (type) {
  case TYPE_NUMBER:
    return "number";
  case TYPE_STRING:
    return "string";
  case TYPE_LIST:
    return "list";
  case TYPE_MAP:
    return "map";
  case TYPE_RANGE:
    return "range";
  case TYPE_BOOL:
    return "boolean";
  case TYPE_NULL:
    return "null";
  default:
    return "unknown";
  }
}

static const ExprType DESCRIBED_TYPES[] = {TYPE_LIST,  TYPE_STRING,
                                           TYPE_RANGE, TYPE_NUMBER,
                                           TYPE_MAP,   TYPE_BOOL,
                                           TYPE_NULL};

void lsp_builtin_describe_types(unsigned mask, char *out, size_t out_size) {
  if (!out || out_size == 0) {
    return;
  }
  out[0] = '\0';
  if (mask == 0) {
    snprintf(out, out_size, "any value");
    return;
  }

  size_t total = 0;
  for (size_t i = 0; i < sizeof(DESCRIBED_TYPES) / sizeof(DESCRIBED_TYPES[0]);
       i++) {
    if (mask & LSP_TYPE_MASK(DESCRIBED_TYPES[i])) {
      total++;
    }
  }

  size_t pos = 0;
  size_t seen = 0;
  for (size_t i = 0; i < sizeof(DESCRIBED_TYPES) / sizeof(DESCRIBED_TYPES[0]);
       i++) {
    if (!(mask & LSP_TYPE_MASK(DESCRIBED_TYPES[i]))) {
      continue;
    }
    const char *separator = "";
    if (seen == 0) {
      separator = "a ";
    } else if (seen + 1 == total) {
      separator = total > 2 ? ", or " : " or ";
    } else {
      separator = ", ";
    }
    int written = snprintf(out + pos, out_size - pos, "%s%s", separator,
                           lsp_expr_type_name(DESCRIBED_TYPES[i]));
    if (written < 0 || (size_t)written >= out_size - pos) {
      return; // Truncated output remains NUL-terminated.
    }
    pos += (size_t)written;
    seen++;
  }
}

bool lsp_builtin_format_signature(const LspBuiltin *builtin,
                                  const char *display_name, bool method,
                                  char *out, size_t out_size) {
  if (!builtin || !out || out_size == 0) {
    return false;
  }
  const char *name = display_name ? display_name : builtin->name;
  int written = snprintf(out, out_size, "%s(", name);
  if (written < 0 || (size_t)written >= out_size) {
    return false;
  }
  size_t pos = (size_t)written;
  size_t first = method && builtin->param_count > 0 ? 1 : 0;
  for (size_t i = first; i < builtin->param_count; i++) {
    char param[64];
    if (!lsp_builtin_format_param(builtin, i, param, sizeof(param))) {
      return false;
    }
    written = snprintf(out + pos, out_size - pos, "%s%s",
                       i > first ? ", " : "", param);
    if (written < 0 || (size_t)written >= out_size - pos) {
      return false;
    }
    pos += (size_t)written;
  }
  written = snprintf(out + pos, out_size - pos, ")");
  return written > 0 && (size_t)written < out_size - pos;
}

bool lsp_builtin_format_param(const LspBuiltin *builtin, size_t index,
                              char *out, size_t out_size) {
  if (!builtin || index >= builtin->param_count || !out || out_size == 0 ||
      !builtin->params[index]) {
    return false;
  }
  const char *name = builtin->params[index];
  int written;
  if (builtin->variadic && index + 1 == builtin->param_count) {
    written = snprintf(out, out_size, "...%s", name);
  } else if (index >= builtin->required_count) {
    written = snprintf(out, out_size, "[%s]", name);
  } else {
    written = snprintf(out, out_size, "%s", name);
  }
  return written > 0 && (size_t)written < out_size;
}
