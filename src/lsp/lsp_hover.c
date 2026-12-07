/**
 * @file lsp_hover.c
 * @brief Hover information for LSP server
 */

#include "lsp.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern DocumentState *g_doc;

#define LSP_HOVER_INITIAL_CAPACITY 256
#define LSP_HOVER_MAX_MARKDOWN_SIZE (64 * 1024)
#define LSP_HOVER_MAX_JSON_SIZE (128 * 1024)

static bool hover_appendf(char **buffer, size_t *length, size_t *capacity,
                          size_t max_length, const char *fmt, ...) {
  if (!buffer || !length || !capacity || !fmt) {
    return false;
  }

  va_list args;
  va_start(args, fmt);
  int needed = vsnprintf(NULL, 0, fmt, args);
  va_end(args);
  if (needed < 0) {
    return false;
  }

  size_t append_len = (size_t)needed;
  if (*length > max_length || append_len > max_length - *length) {
    return false;
  }

  size_t required_size = *length + append_len + 1;
  if (*capacity < required_size) {
    size_t new_capacity =
        *capacity > 0 ? *capacity : LSP_HOVER_INITIAL_CAPACITY;
    size_t max_capacity = max_length + 1;

    while (new_capacity < required_size) {
      if (new_capacity >= max_capacity / 2) {
        new_capacity = max_capacity;
      } else {
        new_capacity *= 2;
      }
      if (new_capacity == max_capacity) {
        break;
      }
    }

    if (new_capacity < required_size || new_capacity > max_capacity) {
      return false;
    }

    char *grown = realloc(*buffer, new_capacity);
    if (!grown) {
      return false;
    }
    *buffer = grown;
    *capacity = new_capacity;
  }

  va_start(args, fmt);
  int written =
      vsnprintf(*buffer + *length, *capacity - *length, fmt, args);
  va_end(args);
  if (written < 0 || (size_t)written != append_len) {
    return false;
  }

  *length += append_len;
  return true;
}

static bool send_markdown_hover_response(const char *id,
                                         const char *markdown_text) {
  if (!id || !markdown_text) {
    return false;
  }

  size_t escaped_len = json_escape_markdown(markdown_text, NULL, 0);
  if (escaped_len > LSP_HOVER_MAX_JSON_SIZE) {
    return false;
  }

  char *escaped_hover = malloc(escaped_len + 1);
  if (!escaped_hover) {
    return false;
  }

  size_t escaped_written =
      json_escape_markdown(markdown_text, escaped_hover, escaped_len + 1);
  if (escaped_written != escaped_len) {
    free(escaped_hover);
    return false;
  }

  int result_len = snprintf(
      NULL, 0, "{\"contents\":{\"kind\":\"markdown\",\"value\":\"%s\"}}",
      escaped_hover);
  if (result_len < 0 || (size_t)result_len > LSP_HOVER_MAX_JSON_SIZE) {
    free(escaped_hover);
    return false;
  }

  char *result = malloc((size_t)result_len + 1);
  if (!result) {
    free(escaped_hover);
    return false;
  }

  int result_written =
      snprintf(result, (size_t)result_len + 1,
               "{\"contents\":{\"kind\":\"markdown\",\"value\":\"%s\"}}",
               escaped_hover);
  free(escaped_hover);

  if (result_written != result_len) {
    free(result);
    return false;
  }

  send_response(id, result);
  free(result);
  return true;
}

static Symbol *find_function_named(const char *name) {
  if (!g_doc || !name) {
    return NULL;
  }
  for (Symbol *sym = g_doc->symbols; sym; sym = sym->next) {
    if (sym->type == SYMBOL_FUNCTION && sym->name &&
        strcmp(sym->name, name) == 0) {
      return sym;
    }
  }
  return NULL;
}

static bool hover_append_params(char **text, size_t *len, size_t *capacity,
                                const Symbol *fn, const char *optional_label) {
  if (fn->param_count == 0 || !fn->param_names) {
    return hover_appendf(text, len, capacity, LSP_HOVER_MAX_MARKDOWN_SIZE,
                         "No parameters\n");
  }
  bool ok = hover_appendf(text, len, capacity, LSP_HOVER_MAX_MARKDOWN_SIZE,
                          "**Parameters:**\n");
  for (size_t i = 0; ok && i < fn->param_count; i++) {
    const char *name = fn->param_names[i] ? fn->param_names[i] : "?";
    if (fn->has_variadic && i == fn->param_count - 1) {
      ok = hover_appendf(text, len, capacity, LSP_HOVER_MAX_MARKDOWN_SIZE,
                         "- `...%s` (variadic)\n", name);
    } else if (i >= fn->required_param_count) {
      ok = hover_appendf(text, len, capacity, LSP_HOVER_MAX_MARKDOWN_SIZE,
                         "- `%s` (%s)\n", name, optional_label);
    } else {
      ok = hover_appendf(text, len, capacity, LSP_HOVER_MAX_MARKDOWN_SIZE,
                         "- `%s` (required)\n", name);
    }
  }
  return ok;
}

static void send_symbol_hover(const char *id, Symbol *sym);

/* Hover for `module.function` exported from an imported file module. */
static bool send_file_module_function_hover(const char *id,
                                            const char *module_name,
                                            const char *func_name) {
  if (!g_doc) {
    return false;
  }
  for (ImportedModule *mod = g_doc->imported_modules; mod; mod = mod->next) {
    if (!mod->name || strcmp(mod->name, module_name) != 0) {
      continue;
    }
    if (!mod->exports && mod->file_path) {
      mod->exports = load_module_exports(mod->file_path);
    }
    for (Symbol *fn = mod->exports; fn; fn = fn->next) {
      if (fn->type != SYMBOL_FUNCTION || !fn->name ||
          strcmp(fn->name, func_name) != 0) {
        continue;
      }
      char *text = NULL;
      size_t len = 0;
      size_t capacity = 0;
      bool ok = hover_appendf(&text, &len, &capacity,
                              LSP_HOVER_MAX_MARKDOWN_SIZE,
                              "**function** `%s.%s`\n\n**Module:** `%s`\n\n",
                              module_name, func_name, module_name);
      ok = ok && hover_append_params(&text, &len, &capacity, fn, "optional");
      bool sent = ok && send_markdown_hover_response(id, text ? text : "");
      free(text);
      return sent;
    }
    return false;
  }
  return false;
}

/* Hover for a built-in called directly, through a module, or as a method. */
static bool send_builtin_hover(const char *id, const LspBuiltin *builtin,
                               const char *display_name, bool method) {
  char signature[256];
  if (!lsp_builtin_format_signature(builtin, display_name, method, signature,
                                    sizeof(signature))) {
    return false;
  }

  char *text = NULL;
  size_t len = 0;
  size_t capacity = 0;
  bool ok = hover_appendf(&text, &len, &capacity, LSP_HOVER_MAX_MARKDOWN_SIZE,
                          "**%s** `%s`", method ? "method" : "function",
                          signature);
  if (ok && builtin->returns != TYPE_UNKNOWN) {
    ok = hover_appendf(&text, &len, &capacity, LSP_HOVER_MAX_MARKDOWN_SIZE,
                       " → `%s`", lsp_expr_type_name(builtin->returns));
  }
  ok = ok && hover_appendf(&text, &len, &capacity,
                           LSP_HOVER_MAX_MARKDOWN_SIZE, "\n\n%s.\n\n",
                           builtin->summary);

  if (ok && method) {
    char receiver[64];
    lsp_builtin_describe_types(builtin->receiver_types, receiver,
                               sizeof(receiver));
    ok = hover_appendf(&text, &len, &capacity, LSP_HOVER_MAX_MARKDOWN_SIZE,
                       "The expression before the dot is passed as `%s` "
                       "(%s).\n\n",
                       builtin->params[0], receiver);
  }

  if (ok) {
    size_t min_args = lsp_builtin_min_args(builtin);
    size_t max_args = lsp_builtin_max_args(builtin);
    if (method) {
      min_args = min_args > 0 ? min_args - 1 : 0;
      max_args = max_args == SIZE_MAX ? SIZE_MAX : max_args - 1;
    }
    // Method counts exclude the receiver.
    if (max_args == SIZE_MAX) {
      ok = hover_appendf(&text, &len, &capacity, LSP_HOVER_MAX_MARKDOWN_SIZE,
                         "*Accepts %zu or more argument%s*", min_args,
                         min_args == 1 ? "" : "s");
    } else if (min_args == max_args) {
      ok = hover_appendf(&text, &len, &capacity, LSP_HOVER_MAX_MARKDOWN_SIZE,
                         "*Accepts %zu argument%s*", min_args,
                         min_args == 1 ? "" : "s");
    } else {
      ok = hover_appendf(&text, &len, &capacity, LSP_HOVER_MAX_MARKDOWN_SIZE,
                         "*Accepts %zu to %zu arguments*", min_args, max_args);
    }
  }

  if (ok && builtin->module) {
    ok = hover_appendf(&text, &len, &capacity, LSP_HOVER_MAX_MARKDOWN_SIZE,
                       "\n\n**Module:** `%s` (`call %s.%s`)", builtin->module,
                       builtin->module, builtin->name);
  }

  bool sent = ok && send_markdown_hover_response(id, text ? text : "");
  free(text);
  return sent;
}

/* Hover for a built-in module name, listing its functions. */
static bool send_builtin_module_hover(const char *id, const char *module) {
  const char *description = lsp_builtin_module_description(module);
  if (!description) {
    return false;
  }
  char *text = NULL;
  size_t len = 0;
  size_t capacity = 0;
  bool ok = hover_appendf(&text, &len, &capacity, LSP_HOVER_MAX_MARKDOWN_SIZE,
                          "**module** `%s`\n\n%s:\n\n", module, description);
  const char *example = NULL;
  for (size_t i = 0; ok && i < lsp_builtin_count(); i++) {
    const LspBuiltin *builtin = lsp_builtin_at(i);
    if (!builtin->module || strcmp(builtin->module, module) != 0) {
      continue;
    }
    char signature[256];
    if (!lsp_builtin_format_signature(builtin, NULL, false, signature,
                                      sizeof(signature))) {
      ok = false;
      break;
    }
    ok = hover_appendf(&text, &len, &capacity, LSP_HOVER_MAX_MARKDOWN_SIZE,
                       "- `%s` - %s\n", signature, builtin->summary);
    if (!example) {
      example = builtin->name;
    }
  }
  if (ok && example) {
    ok = hover_appendf(&text, &len, &capacity, LSP_HOVER_MAX_MARKDOWN_SIZE,
                       "\n**Usage:** `import %s` then `call %s.%s`", module,
                       module, example);
  }
  bool sent = ok && send_markdown_hover_response(id, text ? text : "");
  free(text);
  return sent;
}

/* Describe a built-in or imported file module by name. */
static bool send_module_hover(const char *id, const char *name) {
  if (lsp_is_builtin_module(name)) {
    return send_builtin_module_hover(id, name);
  }
  for (ImportedModule *mod = g_doc->imported_modules; mod; mod = mod->next) {
    if (mod->name && strcmp(mod->name, name) == 0) {
      char *module_info = get_module_hover_info(mod);
      bool sent = module_info && send_markdown_hover_response(id, module_info);
      free(module_info);
      return sent;
    }
  }
  return false;
}

/*
 * Copy the identifier (including dotted segments) under the cursor, ending at
 * the segment that contains the cursor. Reports whether the word directly
 * follows the `call` keyword, whether a `.` follows it (so it qualifies a
 * member), and the cursor's byte column. `character` is a UTF-16 offset.
 */
static char *hover_word_at(const char *source, size_t line, size_t character,
                           bool *after_call, bool *qualifier,
                           size_t *byte_column) {
  *after_call = false;
  *qualifier = false;
  const char *line_start = source;
  for (size_t current = 0; current < line; current++) {
    line_start = strchr(line_start, '\n');
    if (!line_start) {
      return NULL;
    }
    line_start++;
  }

  const char *cursor = lsp_line_offset_to_ptr(line_start, character);
  *byte_column = (size_t)(cursor - line_start);

#define WORD_CHAR(c) (isalnum((unsigned char)(c)) || (c) == '_' || (c) == '.')
  const char *start = cursor;
  while (start > line_start && WORD_CHAR(start[-1])) {
    start--;
  }
  const char *end = cursor;
  while (*end && *end != '\n' && WORD_CHAR(*end)) {
    if (*end == '.' && end >= cursor && end > start) {
      break; // Stop at the end of the segment under the cursor.
    }
    end++;
  }
#undef WORD_CHAR
  if (end <= start) {
    return NULL;
  }
  *qualifier = *end == '.';

  const char *before = start;
  while (before > line_start && (before[-1] == ' ' || before[-1] == '\t')) {
    before--;
  }
  if (before - line_start >= 4 && strncmp(before - 4, "call", 4) == 0 &&
      before != start &&
      (before - 4 == line_start ||
       !(isalnum((unsigned char)before[-5]) || before[-5] == '_'))) {
    *after_call = true;
  }

  size_t len = (size_t)(end - start);
  char *word = malloc(len + 1);
  if (!word) {
    return NULL;
  }
  memcpy(word, start, len);
  word[len] = '\0';
  return word;
}

void handle_hover(const char *id, const char *body) {
  if (!g_doc || !g_doc->text) {
    send_response(id, "null");
    return;
  }

  char *line_str = json_get_nested_value(body, "params.position.line");
  char *character_str =
      json_get_nested_value(body, "params.position.character");
  size_t line = 0;
  size_t character = 0;
  bool parsed = line_str && character_str && safe_strtoul(line_str, &line) &&
                safe_strtoul(character_str, &character);
  free(line_str);
  free(character_str);
  if (!parsed) {
    send_response(id, "null");
    return;
  }

  bool after_call = false;
  bool qualifier = false;
  size_t column = 0;
  char *word = hover_word_at(g_doc->text, line, character, &after_call,
                             &qualifier, &column);
  if (!word) {
    send_response(id, "null");
    return;
  }

  bool sent = false;
  char *first_dot = strchr(word, '.');
  if (first_dot) {
    char *last_dot = strrchr(word, '.');
    const char *func_name = last_dot + 1;
    if (*func_name == '\0') {
      // Cursor on a trailing dot: nothing to describe.
    } else if (after_call && first_dot == last_dot && first_dot != word) {
      // Qualified call: `call module.function with ...`.
      *first_dot = '\0';
      if (lsp_is_builtin_module(word)) {
        *first_dot = '.';
        const LspBuiltin *builtin = lsp_builtin_find_qualified(word);
        sent = builtin && send_builtin_hover(id, builtin, word, false);
      } else {
        sent = send_file_module_function_hover(id, word, func_name);
      }
    } else {
      // Method call: user functions shadow built-ins of the same name.
      Symbol *fn = find_function_named(func_name);
      if (fn) {
        send_symbol_hover(id, fn);
        free(word);
        return;
      }
      const LspBuiltin *builtin = lsp_builtin_find(func_name);
      sent = builtin && lsp_builtin_accepts_receiver(builtin) &&
             send_builtin_hover(id, builtin, func_name, true);
    }
    free(word);
    if (!sent) {
      send_response(id, "null");
    }
    return;
  }

  // `call module.function` always dispatches to the module, even when a
  // variable shares its name; `name.method()` keeps the variable receiver.
  if (after_call && qualifier) {
    sent = send_module_hover(id, word);
    free(word);
    if (!sent) {
      send_response(id, "null");
    }
    return;
  }

  // `call name`: user functions, then built-ins, then callable variables.
  Symbol *sym = after_call ? find_function_named(word) : NULL;
  if (!sym && after_call) {
    const LspBuiltin *builtin = lsp_builtin_find(word);
    if (builtin) {
      sent = send_builtin_hover(id, builtin, word, false);
      free(word);
      if (!sent) {
        send_response(id, "null");
      }
      return;
    }
  }
  if (!sym) {
    sym = find_symbol_at_position(word, line, column);
  }
  if (sym) {
    free(word);
    send_symbol_hover(id, sym);
    return;
  }

  sent = send_module_hover(id, word);
  if (!sent) {
    const LspBuiltin *builtin = lsp_builtin_find(word);
    sent = builtin && send_builtin_hover(id, builtin, word, false);
  }
  free(word);
  if (!sent) {
    send_response(id, "null");
  }
}

static void send_symbol_hover(const char *id, Symbol *sym) {
  // Build hover info
  char *hover_text = NULL;
  size_t hover_len = 0;
  size_t hover_capacity = 0;
  bool hover_ok = true;
  const char *type_str = "variable";
  if (sym->type == SYMBOL_FUNCTION)
    type_str = "function";
  else if (sym->type == SYMBOL_PARAMETER)
    type_str = "parameter";
  else if (sym->type == SYMBOL_TYPE_ALIAS)
    type_str = "type alias";

  char *escaped_name = malloc(strlen(sym->name) * 2 + 1);
  if (!escaped_name) {
    send_response(id, "null");
    return;
  }
  json_escape(sym->name, escaped_name, strlen(sym->name) * 2 + 1);

  if (sym->type == SYMBOL_FUNCTION) {
    // Build function signature with parameter info
    hover_ok = hover_appendf(&hover_text, &hover_len, &hover_capacity,
                             LSP_HOVER_MAX_MARKDOWN_SIZE,
                             "**function** `%s`\n\n", escaped_name);

    // Show parameter information
    if (hover_ok && sym->param_count > 0) {
      hover_ok = hover_appendf(&hover_text, &hover_len, &hover_capacity,
                               LSP_HOVER_MAX_MARKDOWN_SIZE,
                               "**Parameters:**\n");

      for (size_t i = 0; i < sym->param_count && hover_ok; i++) {
        const char *param_name = (sym->param_names && sym->param_names[i])
                                     ? sym->param_names[i]
                                     : "?";
        bool is_required = i < sym->required_param_count;
        bool is_variadic = sym->has_variadic && i == sym->param_count - 1;

        if (is_variadic) {
          hover_ok = hover_appendf(&hover_text, &hover_len, &hover_capacity,
                                   LSP_HOVER_MAX_MARKDOWN_SIZE,
                                   "- `...%s` (variadic)\n", param_name);
        } else if (!is_required) {
          hover_ok = hover_appendf(&hover_text, &hover_len, &hover_capacity,
                                   LSP_HOVER_MAX_MARKDOWN_SIZE,
                                   "- `%s` (optional, has default)\n",
                                   param_name);
        } else {
          hover_ok = hover_appendf(&hover_text, &hover_len, &hover_capacity,
                                   LSP_HOVER_MAX_MARKDOWN_SIZE,
                                   "- `%s` (required)\n", param_name);
        }
      }
    } else if (hover_ok) {
      hover_ok = hover_appendf(&hover_text, &hover_len, &hover_capacity,
                               LSP_HOVER_MAX_MARKDOWN_SIZE,
                               "No parameters\n");
    }

    // Show summary
    if (hover_ok && sym->has_variadic) {
      hover_ok = hover_appendf(&hover_text, &hover_len, &hover_capacity,
                               LSP_HOVER_MAX_MARKDOWN_SIZE,
                               "\n*Accepts %zu or more argument%s*",
                               sym->required_param_count,
                               sym->required_param_count == 1 ? "" : "s");
    } else if (hover_ok && sym->required_param_count < sym->param_count) {
      hover_ok = hover_appendf(&hover_text, &hover_len, &hover_capacity,
                               LSP_HOVER_MAX_MARKDOWN_SIZE,
                               "\n*Accepts %zu to %zu argument%s*",
                               sym->required_param_count, sym->param_count,
                               sym->param_count == 1 ? "" : "s");
    }
  } else if (sym->type == SYMBOL_TYPE_ALIAS) {
    if (sym->type_name) {
      char *escaped_type = malloc(strlen(sym->type_name) * 2 + 1);
      if (escaped_type) {
        json_escape(sym->type_name, escaped_type,
                    strlen(sym->type_name) * 2 + 1);
        hover_ok = hover_appendf(&hover_text, &hover_len, &hover_capacity,
                                 LSP_HOVER_MAX_MARKDOWN_SIZE,
                                 "**type alias** `%s`\n\nResolves to: `%s`",
                                 escaped_name, escaped_type);
        free(escaped_type);
      } else {
        hover_ok = hover_appendf(&hover_text, &hover_len, &hover_capacity,
                                 LSP_HOVER_MAX_MARKDOWN_SIZE,
                                 "**type alias** `%s`", escaped_name);
      }
    } else {
      hover_ok = hover_appendf(&hover_text, &hover_len, &hover_capacity,
                               LSP_HOVER_MAX_MARKDOWN_SIZE,
                               "**type alias** `%s`", escaped_name);
    }
  } else if (sym->type_name) {
    char *escaped_type = malloc(strlen(sym->type_name) * 2 + 1);
    if (escaped_type) {
      json_escape(sym->type_name, escaped_type, strlen(sym->type_name) * 2 + 1);
      hover_ok = hover_appendf(&hover_text, &hover_len, &hover_capacity,
                               LSP_HOVER_MAX_MARKDOWN_SIZE,
                               "**%s** `%s`\n\nType: `%s`\n%s", type_str,
                               escaped_name, escaped_type,
                               sym->is_mutable ? "Mutable" : "Immutable");
      free(escaped_type);
    } else {
      hover_ok = hover_appendf(&hover_text, &hover_len, &hover_capacity,
                               LSP_HOVER_MAX_MARKDOWN_SIZE, "**%s** `%s`",
                               type_str, escaped_name);
    }
  } else {
    hover_ok = hover_appendf(&hover_text, &hover_len, &hover_capacity,
                             LSP_HOVER_MAX_MARKDOWN_SIZE, "**%s** `%s`\n%s",
                             type_str, escaped_name,
                             sym->is_mutable ? "Mutable" : "Immutable");
  }
  free(escaped_name);
  if (hover_ok && send_markdown_hover_response(id, hover_text ? hover_text : "")) {
    free(hover_text);
    return;
  }

  free(hover_text);
  send_response(id, "null");
}
