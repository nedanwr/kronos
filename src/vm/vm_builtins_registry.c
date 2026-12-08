#include "vm_builtins_registry.h"
#include "vm_builtins_internal.h"
#include <stdlib.h>
#include <string.h>

// Built-in function dispatch table entry
typedef struct {
  const char *name;
  const char *module; // Built-in module that exports it, or NULL if global only
  BuiltinHandler handler;
} BuiltinEntry;

// Comparison function for binary search in builtin dispatch table
static int builtin_compare(const void *a, const void *b) {
  const BuiltinEntry *entry_a = (const BuiltinEntry *)a;
  const BuiltinEntry *entry_b = (const BuiltinEntry *)b;
  return strcmp(entry_a->name, entry_b->name);
}

// Built-in function dispatch table (sorted alphabetically for binary search)
static const BuiltinEntry builtin_table[] = {
    {"abs", "math", builtin_abs},
    {"acos", "math", builtin_acos},
    {"add", NULL, builtin_add},
    {"all", "collections", builtin_all},
    {"any", "collections", builtin_any},
    {"args", "os", builtin_args},
    {"asin", "math", builtin_asin},
    {"atan", "math", builtin_atan},
    {"basename", NULL, builtin_basename},
    {"capitalize", "string", builtin_capitalize},
    {"cbrt", "math", builtin_cbrt},
    {"ceil", "math", builtin_ceil},
    {"contains", "string", builtin_contains},
    {"cos", "math", builtin_cos},
    {"count", "string", builtin_count},
    {"dirname", NULL, builtin_dirname},
    {"divide", NULL, builtin_divide},
    {"ends_with", "string", builtin_ends_with},
    {"enumerate", "collections", builtin_enumerate},
    {"env", "os", builtin_env},
    {"exit", "os", builtin_exit},
    {"exp", "math", builtin_exp},
    {"file_exists", NULL, builtin_file_exists},
    {"filter", "collections", builtin_filter},
    {"find", "string", builtin_find},
    {"findall", "regex", builtin_regex_findall},
    {"floor", "math", builtin_floor},
    {"format_date", "time", builtin_format_date},
    {"join", "string", builtin_join},
    {"join_path", NULL, builtin_join_path},
    {"len", NULL, builtin_len},
    {"list_files", NULL, builtin_list_files},
    {"log", "math", builtin_log},
    {"log10", "math", builtin_log10},
    {"lowercase", "string", builtin_lowercase},
    {"map", "collections", builtin_map},
    {"match", "regex", builtin_regex_match},
    {"max", "math", builtin_max},
    {"min", "math", builtin_min},
    {"multiply", NULL, builtin_multiply},
    {"now", "time", builtin_now},
    {"parse_date", "time", builtin_parse_date},
    {"parse_json", "json", builtin_parse_json},
    {"power", "math", builtin_power},
    {"rand", "math", builtin_rand},
    {"read_file", NULL, builtin_read_file},
    {"read_lines", NULL, builtin_read_lines},
    {"replace", "string", builtin_replace},
    {"reverse", "collections", builtin_reverse},
    {"rfind", "string", builtin_rfind},
    {"round", "math", builtin_round},
    {"search", "regex", builtin_regex_search},
    {"sin", "math", builtin_sin},
    {"sleep", "time", builtin_sleep},
    {"sort", "collections", builtin_sort},
    {"split", "string", builtin_split},
    {"sqrt", "math", builtin_sqrt},
    {"starts_with", "string", builtin_starts_with},
    {"subtract", NULL, builtin_subtract},
    {"sum", "collections", builtin_sum},
    {"tan", "math", builtin_tan},
    {"title", "string", builtin_title},
    {"to_bool", NULL, builtin_to_bool},
    {"to_json", "json", builtin_to_json},
    {"to_number", NULL, builtin_to_number},
    {"to_string", NULL, builtin_to_string},
    {"trim", "string", builtin_trim},
    {"uppercase", "string", builtin_uppercase},
    {"write_file", NULL, builtin_write_file},
    {"zip", "collections", builtin_zip},
};
static const size_t builtin_table_size =
    sizeof(builtin_table) / sizeof(builtin_table[0]);

// Look up built-in function by name using binary search
static const BuiltinEntry *find_entry(const char *name) {
  BuiltinEntry key = {name, NULL, NULL};
  return bsearch(&key, builtin_table, builtin_table_size, sizeof(BuiltinEntry),
                 builtin_compare);
}

BuiltinHandler vm_find_builtin(const char *name) {
  const BuiltinEntry *result = find_entry(name);
  return result ? result->handler : NULL;
}

BuiltinHandler vm_find_module_builtin(const char *module, const char *name) {
  const BuiltinEntry *result = find_entry(name);
  return result && result->module && strcmp(result->module, module) == 0
             ? result->handler
             : NULL;
}

size_t vm_builtin_count(void) { return builtin_table_size; }

const char *vm_builtin_name_at(size_t index) {
  return index < builtin_table_size ? builtin_table[index].name : NULL;
}

const char *vm_builtin_module_at(size_t index) {
  return index < builtin_table_size ? builtin_table[index].module : NULL;
}
