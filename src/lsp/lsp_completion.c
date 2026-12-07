/**
 * @file lsp_completion.c
 * @brief Autocomplete logic for LSP server
 *
 * Completion is context-aware:
 * - after `module.` it lists that built-in module's functions (or a file
 *   module's exported functions);
 * - after `value.` it lists functions callable as methods, filtered by the
 *   receiver's type when that type can be inferred;
 * - otherwise it lists keywords, built-ins, document symbols, and snippets.
 */

#include "lsp.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern DocumentState *g_doc;

// LSP CompletionItemKind values.
#define COMPLETION_KIND_METHOD 2
#define COMPLETION_KIND_FUNCTION 3
#define COMPLETION_KIND_VARIABLE 6
#define COMPLETION_KIND_USER_FUNCTION 12
#define COMPLETION_KIND_TYPE 13
#define COMPLETION_KIND_KEYWORD 14
#define COMPLETION_KIND_SNIPPET 15
#define COMPLETION_KIND_CONSTANT 21

static const char *const KEYWORDS[][2] = {
    // Variable declarations
    {"set", "Immutable variable"},
    {"let", "Mutable variable"},
    {"type", "Declare type alias (type Name to TypeExpr)"},
    {"to", "Assignment operator (set x to 5)"},
    {"as", "Type annotation (as number)"},
    // Control flow
    {"if", "Conditional statement"},
    {"match", "Pattern matching statement"},
    {"case", "Pattern matching branch"},
    {"default", "Fallback match branch"},
    {"else", "Else clause"},
    {"else if", "Else-if clause"},
    {"for", "For loop"},
    {"in", "Loop iterator (for x in list)"},
    {"while", "While loop"},
    {"break", "Break out of loop"},
    {"continue", "Continue to next iteration"},
    {"delete", "Delete map key (delete var at key)"},
    // Exception handling
    {"try", "Try block (exception handling)"},
    {"catch", "Catch exception (catch ErrorType as var)"},
    {"finally", "Finally block (always executes)"},
    {"raise", "Raise exception (raise ErrorType \"message\")"},
    // Logical operators
    {"and", "Logical AND operator"},
    {"or", "Logical OR operator"},
    {"not", "Logical NOT operator"},
    // Arithmetic operators
    {"plus", "Addition operator"},
    {"minus", "Subtraction operator"},
    {"times", "Multiplication operator"},
    {"divided", "Division operator"},
    {"by", "Step value or division (divided by)"},
    {"mod", "Modulo operator"},
    // Comparison operators
    {"is", "Comparison prefix (is equal to)"},
    {"equal", "Equality comparison"},
    {"greater", "Greater than comparison"},
    {"less", "Less than comparison"},
    {"than", "Comparison suffix (greater than)"},
    // Data structures
    {"list", "Create list literal"},
    {"map", "Create map literal"},
    {"range", "Create range literal (range 1 to 10)"},
    {"at", "List/map indexing operator"},
    {"from", "List slicing operator"},
    {"end", "End of list (for slicing)"},
    // Functions
    {"function", "Define function or lambda (function with x: expr)"},
    {"call", "Call function"},
    {"with", "Function arguments (call fn with args)"},
    {"return", "Return value"},
    // Modules
    {"import", "Import module"},
    // I/O
    {"print", "Print value"},
    {"debug", "Debug-print one or more values"},
    // Literals
    {"true", "Boolean true"},
    {"false", "Boolean false"},
    {"null", "Null value"},
};

static const char *const FORMAT_SPECS[][2] = {
    {":.2f", "2 decimal places (e.g., 3.14)"},
    {":.3f", "3 decimal places (e.g., 3.142)"},
    {":.0f", "No decimal places (rounds to integer)"},
    {":d", "Integer format (truncates decimals)"},
    {":s", "String format (default for strings)"},
    {":>10", "Right-align in 10 characters"},
    {":<10", "Left-align in 10 characters"},
    {":^10", "Center in 10 characters"},
    {":0>5", "Zero-pad to 5 characters"},
};

typedef struct {
  char *data;
  size_t len;
  size_t capacity;
  bool first;
  bool ok;
} CompletionBuffer;

static void completion_append(CompletionBuffer *buf, const char *fmt, ...) {
  if (!buf->ok) {
    return;
  }
  va_list args;
  va_start(args, fmt);
  int needed = vsnprintf(NULL, 0, fmt, args);
  va_end(args);
  if (needed < 0) {
    buf->ok = false;
    return;
  }
  size_t required = buf->len + (size_t)needed + 1;
  if (required > buf->capacity) {
    size_t capacity = buf->capacity ? buf->capacity : LSP_INITIAL_BUFFER_SIZE;
    while (capacity < required) {
      capacity *= 2;
    }
    char *grown = realloc(buf->data, capacity);
    if (!grown) {
      buf->ok = false;
      return;
    }
    buf->data = grown;
    buf->capacity = capacity;
  }
  va_start(args, fmt);
  vsnprintf(buf->data + buf->len, buf->capacity - buf->len, fmt, args);
  va_end(args);
  buf->len += (size_t)needed;
}

static void completion_add(CompletionBuffer *buf, const char *label, int kind,
                           const char *detail) {
  char escaped_label[LSP_PATTERN_BUFFER_SIZE];
  char escaped_detail[LSP_ERROR_MSG_SIZE * 2];
  json_escape(label, escaped_label, sizeof(escaped_label));
  json_escape(detail ? detail : "", escaped_detail, sizeof(escaped_detail));
  completion_append(buf, "%s{\"label\":\"%s\",\"kind\":%d,\"detail\":\"%s\"}",
                    buf->first ? "" : ",", escaped_label, kind,
                    escaped_detail);
  buf->first = false;
}

static void completion_add_builtin(CompletionBuffer *buf,
                                   const LspBuiltin *builtin, bool method,
                                   int kind) {
  char signature[LSP_PATTERN_BUFFER_SIZE];
  char detail[LSP_ERROR_MSG_SIZE];
  if (lsp_builtin_format_signature(builtin, NULL, method, signature,
                                   sizeof(signature))) {
    snprintf(detail, sizeof(detail), "%s - %s", signature, builtin->summary);
  } else {
    snprintf(detail, sizeof(detail), "%s", builtin->summary);
  }
  completion_add(buf, builtin->name, kind, detail);
}

static bool is_ident_char(char c) {
  return isalnum((unsigned char)c) || c == '_';
}

/* True when `offset` lies inside a string literal or comment on this line. */
static bool offset_in_string_or_comment(const char *line, size_t offset) {
  char quote = '\0';
  for (size_t i = 0; i < offset; i++) {
    if (quote) {
      if (line[i] == '\\') {
        i++;
      } else if (line[i] == quote) {
        quote = '\0';
      }
    } else if (line[i] == '"' || line[i] == '\'') {
      quote = line[i];
    } else if (line[i] == '#') {
      return true;
    }
  }
  return quote != '\0';
}

static ExprType infer_variable_type(const char *name, size_t name_len,
                                    size_t line, size_t column) {
  char var_name[128];
  if (name_len == 0 || name_len >= sizeof(var_name)) {
    return TYPE_UNKNOWN;
  }
  memcpy(var_name, name, name_len);
  var_name[name_len] = '\0';
  if (strcmp(var_name, "true") == 0 || strcmp(var_name, "false") == 0) {
    return TYPE_BOOL;
  }
  if (strcmp(var_name, "null") == 0) {
    return TYPE_NULL;
  }
  if (!g_doc) {
    return TYPE_UNKNOWN;
  }
  // Reuse diagnostics inference (annotations, scoped parameters, assignments).
  ASTNode var_node;
  memset(&var_node, 0, sizeof(var_node));
  var_node.type = AST_VAR;
  var_node.line = line + 1;
  var_node.column = column + 1;
  var_node.as.var_name = var_name;
  return infer_receiver_type_with_ast(&var_node, g_doc->symbols, g_doc->ast);
}

/*
 * Infer the type of the receiver expression that ends just before `end` (the
 * dot). Only cheap textual forms are recognised; anything else is unknown.
 */
static ExprType infer_receiver_type(const char *line, size_t end,
                                    size_t line_no) {
  if (end == 0) {
    return TYPE_UNKNOWN;
  }
  char last = line[end - 1];
  if (last == '"' || last == '\'') {
    return TYPE_STRING;
  }
  if (last == ']') {
    return TYPE_LIST;
  }
  if (last == ')') {
    // Find the matching '(' and the method name before it.
    int nesting = 0;
    size_t open = end;
    while (open > 0) {
      char c = line[--open];
      if (c == ')') {
        nesting++;
      } else if (c == '(' && --nesting == 0) {
        break;
      }
    }
    if (nesting != 0) {
      return TYPE_UNKNOWN;
    }
    size_t name_end = open;
    size_t name_start = name_end;
    while (name_start > 0 && is_ident_char(line[name_start - 1])) {
      name_start--;
    }
    if (name_start == name_end || name_start == 0 ||
        line[name_start - 1] != '.') {
      return TYPE_UNKNOWN;
    }
    char name[128];
    size_t name_len = name_end - name_start;
    if (name_len >= sizeof(name)) {
      return TYPE_UNKNOWN;
    }
    memcpy(name, line + name_start, name_len);
    name[name_len] = '\0';
    const LspBuiltin *builtin =
        lsp_resolve_builtin_call(name, g_doc ? g_doc->symbols : NULL);
    return builtin ? builtin->returns : TYPE_UNKNOWN;
  }
  if (is_ident_char(last)) {
    size_t start = end;
    while (start > 0 && is_ident_char(line[start - 1])) {
      start--;
    }
    if (start > 0 && line[start - 1] == '.') {
      return TYPE_UNKNOWN; // A later segment of a dotted name.
    }
    return infer_variable_type(line + start, end - start, line_no, start);
  }
  return TYPE_UNKNOWN;
}

static void add_module_completions(CompletionBuffer *buf, const char *module) {
  if (lsp_is_builtin_module(module)) {
    for (size_t i = 0; i < lsp_builtin_count(); i++) {
      const LspBuiltin *builtin = lsp_builtin_at(i);
      if (builtin->module && strcmp(builtin->module, module) == 0) {
        completion_add_builtin(buf, builtin, false, COMPLETION_KIND_FUNCTION);
      }
    }
    return;
  }

  for (ImportedModule *mod = g_doc ? g_doc->imported_modules : NULL; mod;
       mod = mod->next) {
    if (!mod->name || strcmp(mod->name, module) != 0) {
      continue;
    }
    if (!mod->exports && mod->file_path) {
      mod->exports = load_module_exports(mod->file_path);
    }
    for (Symbol *sym = mod->exports; sym; sym = sym->next) {
      if (sym->type == SYMBOL_FUNCTION && sym->name) {
        completion_add(buf, sym->name, COMPLETION_KIND_FUNCTION,
                       "Module function");
      }
    }
    return;
  }
}

static void add_method_completions(CompletionBuffer *buf, ExprType receiver) {
  Symbol *symbols = g_doc ? g_doc->symbols : NULL;
  // User functions receive the value before the dot as their first argument.
  for (Symbol *sym = symbols; sym; sym = sym->next) {
    if (sym->type == SYMBOL_FUNCTION && sym->name && sym->param_count > 0) {
      completion_add(buf, sym->name, COMPLETION_KIND_METHOD,
                     "User-defined function");
    }
  }
  for (size_t i = 0; i < lsp_builtin_count(); i++) {
    const LspBuiltin *builtin = lsp_builtin_at(i);
    // Skip built-ins that are shadowed, take no receiver, or reject its type.
    if (lsp_resolve_builtin_call(builtin->name, symbols) != builtin ||
        !lsp_builtin_accepts_receiver(builtin) ||
        !lsp_builtin_accepts_type(builtin, receiver)) {
      continue;
    }
    completion_add_builtin(buf, builtin, true, COMPLETION_KIND_METHOD);
  }
}

static void add_general_completions(CompletionBuffer *buf) {
  for (size_t i = 0; i < sizeof(KEYWORDS) / sizeof(KEYWORDS[0]); i++) {
    completion_add(buf, KEYWORDS[i][0], COMPLETION_KIND_KEYWORD,
                   KEYWORDS[i][1]);
  }
  for (size_t i = 0; i < lsp_builtin_count(); i++) {
    completion_add_builtin(buf, lsp_builtin_at(i), false,
                           COMPLETION_KIND_FUNCTION);
  }
  for (Symbol *sym = g_doc ? g_doc->symbols : NULL; sym; sym = sym->next) {
    int kind = COMPLETION_KIND_VARIABLE;
    const char *detail = "Variable";
    if (sym->type == SYMBOL_FUNCTION) {
      kind = COMPLETION_KIND_USER_FUNCTION;
      detail = "User-defined function";
    } else if (sym->type == SYMBOL_TYPE_ALIAS) {
      kind = COMPLETION_KIND_TYPE;
      detail = "Type alias";
    }
    completion_add(buf, sym->name, kind, detail);
  }
  completion_add(buf, "Pi", COMPLETION_KIND_CONSTANT, "Mathematical constant");
  for (size_t i = 0; i < sizeof(FORMAT_SPECS) / sizeof(FORMAT_SPECS[0]); i++) {
    char detail[LSP_PATTERN_BUFFER_SIZE];
    snprintf(detail, sizeof(detail), "Format specifier: %s",
             FORMAT_SPECS[i][1]);
    completion_add(buf, FORMAT_SPECS[i][0], COMPLETION_KIND_SNIPPET, detail);
  }
}

/* Find the start of the cursor's line and the cursor offset within it. */
static const char *completion_line(const char *body, size_t *line_no,
                                   size_t *cursor) {
  if (!g_doc || !g_doc->text || !body) {
    return NULL;
  }
  char *line_str = json_get_nested_value(body, "params.position.line");
  char *char_str = json_get_nested_value(body, "params.position.character");
  size_t character = 0;
  bool parsed = line_str && char_str && safe_strtoul(line_str, line_no) &&
                safe_strtoul(char_str, &character);
  free(line_str);
  free(char_str);
  if (!parsed) {
    return NULL;
  }

  const char *line_start = g_doc->text;
  for (size_t i = 0; i < *line_no; i++) {
    line_start = strchr(line_start, '\n');
    if (!line_start) {
      return NULL;
    }
    line_start++;
  }
  size_t offset = 0;
  while (offset < character && line_start[offset] &&
         line_start[offset] != '\n') {
    offset++;
  }
  *cursor = offset;
  return line_start;
}

void handle_completion(const char *id, const char *body) {
  CompletionBuffer buf = {NULL, 0, 0, true, true};
  completion_append(&buf, "{\"isIncomplete\":false,\"items\":[");

  size_t line_no = 0;
  size_t cursor = 0;
  const char *line = completion_line(body, &line_no, &cursor);

  // Member access: `receiver.partial` with the cursor after the dot.
  size_t word_start = cursor;
  while (line && word_start > 0 && is_ident_char(line[word_start - 1])) {
    word_start--;
  }
  bool member = line && word_start > 0 && line[word_start - 1] == '.' &&
                !offset_in_string_or_comment(line, word_start - 1);

  if (!member) {
    add_general_completions(&buf);
  } else {
    size_t dot = word_start - 1;
    size_t recv_start = dot;
    while (recv_start > 0 && is_ident_char(line[recv_start - 1])) {
      recv_start--;
    }
    size_t recv_len = dot - recv_start;
    bool numeric = recv_len > 0 && isdigit((unsigned char)line[recv_start]);

    // `call module.` always resolves to the module; a bare `module.` does
    // unless a variable with that name is visible here.
    char module[64];
    bool is_module = false;
    if (recv_len > 0 && recv_len < sizeof(module) && !numeric &&
        (recv_start == 0 || line[recv_start - 1] != '.')) {
      memcpy(module, line + recv_start, recv_len);
      module[recv_len] = '\0';
      size_t kw_end = recv_start;
      while (kw_end > 0 &&
             (line[kw_end - 1] == ' ' || line[kw_end - 1] == '\t')) {
        kw_end--;
      }
      bool after_call = kw_end < recv_start && kw_end >= 4 &&
                        strncmp(line + kw_end - 4, "call", 4) == 0 &&
                        (kw_end == 4 || !is_ident_char(line[kw_end - 5]));
      is_module = (lsp_is_builtin_module(module) ||
                   is_module_imported(module)) &&
                  (after_call ||
                   !find_symbol_at_position(module, line_no, recv_start));
    }

    if (is_module) {
      add_module_completions(&buf, module);
    } else {
      // Number literals are valid receivers (`4.sqrt()`).
      add_method_completions(&buf, numeric ? TYPE_NUMBER
                                           : infer_receiver_type(line, dot,
                                                                 line_no));
    }
  }

  completion_append(&buf, "]}");
  if (buf.ok && buf.data) {
    send_response(id, buf.data);
  } else {
    send_response(id, "{\"isIncomplete\":false,\"items\":[]}");
  }
  free(buf.data);
}
