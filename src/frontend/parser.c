/**
 * @file parser.c
 * @brief Parser for Kronos source code
 *
 * DESIGN DECISIONS:
 * - Recursive descent: Each grammar rule maps to a function, making the parser
 *   easy to understand and maintain. Trade-off is that left-recursive grammars
 *   require transformation (we use iteration for left-associative operators).
 * - AST representation: Preserves source structure with line/column information
 *   for error reporting. More memory than bytecode but easier to
 * analyze/transform.
 * - Indentation-based blocks: Kronos uses indentation (like Python) rather than
 *   braces. The parser tracks indentation levels to determine block boundaries.
 * - Error recovery: On parse error, returns NULL with error details. No attempt
 *   at error recovery (keeps parser simple, errors are clear).
 * - Recursion depth limit: MAX_RECURSION_DEPTH prevents stack overflow from
 *   deeply nested expressions (e.g., ((((1+2)+3)+4)...)).
 *
 * EDGE CASES:
 * - Stack overflow: MAX_RECURSION_DEPTH (512) prevents stack exhaustion
 * - Malformed input: Returns NULL with ParseError containing line/column info
 * - Indentation errors: Detected when indentation decreases unexpectedly
 * - Missing tokens: Detected when expected token not found (e.g., missing "to"
 *   in assignment)
 * - F-string parsing: Embedded expressions are re-tokenized (see ROADMAP.md for
 *   future optimization)
 * - Empty blocks: Allowed (e.g., empty function body, empty if block)
 *
 * Implements recursive descent parsing to build an Abstract Syntax Tree (AST)
 * from tokens. Handles all Kronos language constructs:
 * - Expressions (arithmetic, comparisons, logical operators)
 * - Statements (assignments, conditionals, loops, functions)
 * - Control flow (if/else, for, while, break, continue)
 * - Data structures (lists, indexing, slicing)
 * - F-strings with embedded expressions
 */

#define _POSIX_C_SOURCE 200809L
#include "parser.h"
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/**
 * Maximum recursion depth to prevent stack exhaustion
 *
 * DESIGN DECISION: 512 balances reasonable nesting depth with overflow
 * prevention. Most code has depth < 100. Limit hit likely indicates bug or
 * malicious input.
 */
#define MAX_RECURSION_DEPTH 512

/**
 * Initial capacity for dynamically growing arrays
 *
 * DESIGN DECISION: 4 balances memory waste vs reallocation frequency. Arrays
 * double when full (amortized O(1) append).
 */
#define INITIAL_ARRAY_CAPACITY 4

/**
 * @brief Generic function to grow a pointer array
 *
 * DESIGN DECISION: Doubling capacity provides amortized O(1) append. Check
 * growth needed before reallocating. void** works with any pointer type.
 *
 * EDGE CASES: Sufficient capacity returns true (no-op), allocation failure
 * returns false, overflow not checked (extremely unlikely).
 *
 * @param arr Pointer to the array pointer (void** to work with any pointer type)
 * @param count Current count (used for bounds checking)
 * @param capacity Pointer to capacity variable
 * @param element_size Size of each element in bytes
 * @return true on success, false on allocation failure
 */
static bool grow_array(void **arr, size_t count, size_t *capacity,
                       size_t element_size) {
  if (count < *capacity) {
    return true; // No need to grow
  }

  size_t new_capacity = *capacity * 2;
  void *new_arr = realloc(*arr, element_size * new_capacity);
  if (!new_arr) {
    return false;
  }

  *arr = new_arr;
  *capacity = new_capacity;
  return true;
}

/**
 * Parser state structure
 * Tracks current position in the token stream and recursion depth
 */
typedef struct {
  TokenArray *tokens;     /**< Array of tokens to parse */
  size_t pos;             /**< Current position in token array */
  size_t recursion_depth; /**< Current recursion depth for stack overflow
                             protection */
  ParseError **error_out; /**< Optional pointer to error output (for structured
                             errors) */
  char **type_alias_names;   /**< Type alias names declared in the document */
  char **type_alias_targets; /**< Canonical alias targets (same index as names) */
  size_t type_alias_count;
  size_t type_alias_capacity;
} Parser;

// Forward declarations
static void parser_set_error(Parser *p, const char *message);
static Token *consume(Parser *p, KronosTokenType expected);

/**
 * @brief Create a new parser instance
 *
 * Allocates and initializes a new Parser structure. The parser does not
 * own the tokens array - it only holds a reference to it.
 *
 * @param tokens Token array to parse (must not be NULL)
 * @param error_out Optional pointer to error output (may be NULL)
 * @return Newly allocated Parser, or NULL on allocation failure
 */
static Parser *parser_new(TokenArray *tokens, ParseError **error_out) {
  Parser *p = malloc(sizeof(Parser));
  if (!p) {
    return NULL;
  }
  p->tokens = tokens;
  p->pos = 0;
  p->recursion_depth = 0;
  p->error_out = error_out;
  p->type_alias_names = NULL;
  p->type_alias_targets = NULL;
  p->type_alias_count = 0;
  p->type_alias_capacity = 0;
  return p;
}

/**
 * @brief Free a parser instance
 *
 * Frees a parser allocated with parser_new(). The parser does not own
 * the tokens array, so it is not freed here.
 *
 * @param p Parser to free (may be NULL, in which case this is a no-op)
 */
static void parser_free(Parser *p) {
  if (p) {
    for (size_t i = 0; i < p->type_alias_count; i++) {
      free(p->type_alias_names[i]);
      free(p->type_alias_targets[i]);
    }
    free(p->type_alias_names);
    free(p->type_alias_targets);
    free(p);
  }
}

/**
 * @brief Convert token type to human-readable string
 *
 * @param type Token type enum value
 * @return Human-readable string name for the token type
 */
static const char *token_type_name(KronosTokenType type) {
  switch (type) {
  case TOK_NUMBER:
    return "NUMBER";
  case TOK_STRING:
    return "STRING";
  case TOK_FSTRING:
    return "FSTRING";
  case TOK_SET:
    return "SET";
  case TOK_LET:
    return "LET";
  case TOK_TO:
    return "TO";
  case TOK_AS:
    return "AS";
  case TOK_IF:
    return "IF";
  case TOK_ELSE:
    return "ELSE";
  case TOK_ELSE_IF:
    return "ELSE_IF";
  case TOK_FOR:
    return "FOR";
  case TOK_WHILE:
    return "WHILE";
  case TOK_BREAK:
    return "BREAK";
  case TOK_CONTINUE:
    return "CONTINUE";
  case TOK_IN:
    return "IN";
  case TOK_RANGE:
    return "RANGE";
  case TOK_LIST:
    return "LIST";
  case TOK_MAP:
    return "MAP";
  case TOK_AT:
    return "AT";
  case TOK_FROM:
    return "FROM";
  case TOK_END:
    return "END";
  case TOK_FUNCTION:
    return "FUNCTION";
  case TOK_WITH:
    return "WITH";
  case TOK_CALL:
    return "CALL";
  case TOK_RETURN:
    return "RETURN";
  case TOK_IMPORT:
    return "IMPORT";
  case TOK_TRUE:
    return "TRUE";
  case TOK_FALSE:
    return "FALSE";
  case TOK_NULL:
    return "NULL";
  case TOK_UNDEFINED:
    return "UNDEFINED";
  case TOK_IS:
    return "IS";
  case TOK_EQUAL:
    return "EQUAL";
  case TOK_NOT:
    return "NOT";
  case TOK_GREATER:
    return "GREATER";
  case TOK_LESS:
    return "LESS";
  case TOK_THAN:
    return "THAN";
  case TOK_AND:
    return "AND";
  case TOK_OR:
    return "OR";
  case TOK_PRINT:
    return "PRINT";
  case TOK_DEBUG:
    return "DEBUG";
  case TOK_PLUS:
    return "PLUS";
  case TOK_MINUS:
    return "MINUS";
  case TOK_TIMES:
    return "TIMES";
  case TOK_DIVIDED:
    return "DIVIDED";
  case TOK_BY:
    return "BY";
  case TOK_MOD:
    return "MOD";
  case TOK_DELETE:
    return "DELETE";
  case TOK_TRY:
    return "TRY";
  case TOK_CATCH:
    return "CATCH";
  case TOK_FINALLY:
    return "FINALLY";
  case TOK_RAISE:
    return "RAISE";
  case TOK_MATCH:
    return "MATCH";
  case TOK_CASE:
    return "CASE";
  case TOK_DEFAULT:
    return "DEFAULT";
  case TOK_NAME:
    return "NAME";
  case TOK_COLON:
    return "COLON";
  case TOK_COMMA:
    return "COMMA";
  case TOK_LPAREN:
    return "LPAREN";
  case TOK_RPAREN:
    return "RPAREN";
  case TOK_LBRACKET:
    return "LBRACKET";
  case TOK_RBRACKET:
    return "RBRACKET";
  case TOK_LANGLE:
    return "LANGLE";
  case TOK_RANGLE:
    return "RANGLE";
  case TOK_NEWLINE:
    return "NEWLINE";
  case TOK_INDENT:
    return "INDENT";
  case TOK_EOF:
    return "EOF";
  default:
    return "UNKNOWN";
  }
}

/**
 * @brief Check and increment recursion depth
 *
 * @param p Parser state
 * @return true if depth is acceptable, false if max depth exceeded
 */
static bool check_recursion_depth(Parser *p) {
  if (p->recursion_depth >= MAX_RECURSION_DEPTH) {
    char msg[128];
    snprintf(msg, sizeof(msg), "Maximum recursion depth (%d) exceeded",
             MAX_RECURSION_DEPTH);
    parser_set_error(p, msg);
    return false;
  }
  p->recursion_depth++;
  return true;
}

/**
 * @brief Decrement recursion depth
 *
 * @param p Parser state
 */
static void decrement_recursion_depth(Parser *p) {
  if (p->recursion_depth > 0) {
    p->recursion_depth--;
  }
}

/**
 * @brief Report a parse error
 *
 * Sets the error in the output parameter if provided, otherwise falls back
 * to stderr for backward compatibility.
 *
 * @param p Parser state
 * @param message Error message (will be copied)
 */
static void parser_set_error(Parser *p, const char *message) {
  if (!p || !message) {
    return;
  }

  // If error output is provided, use structured error reporting
  if (p->error_out && *p->error_out == NULL) {
    ParseError *err = malloc(sizeof(ParseError));
    if (err) {
      err->message = strdup(message);
      if (!err->message) {
        // strdup failed - free the error structure and fall through to stderr
        free(err);
      } else {
        err->line = 0;   // TODO: Track line numbers from tokens
        err->column = 0; // TODO: Track column numbers from tokens
        *p->error_out = err;
        return;
      }
    }
  }

  // Fall back to stderr for backward compatibility
  fprintf(stderr, "%s\n", message);
}

/**
 * @brief Free a ParseError structure
 *
 * @param err ParseError to free (may be NULL)
 */
void parse_error_free(ParseError *err) {
  if (!err) {
    return;
  }
  free(err->message);
  free(err);
}

/**
 * @brief Look ahead at a token without consuming it
 *
 * @param p Parser state
 * @param offset How many tokens ahead to look (0 = current token, negative for
 * looking back)
 * @return Token pointer, or NULL if out of bounds
 */
/**
 * @brief Peek at a token at a relative offset from current position
 *
 * Returns a token at the specified offset from the current parser position
 * without advancing the parser. Supports both positive (forward) and negative
 * (backward) offsets. This function only reads from parser state and does not
 * modify it, so it takes a const pointer.
 *
 * @param p Parser state (const, as this function only reads)
 * @param offset Offset from current position:
 *               - Positive: look ahead (e.g., 0 = current, 1 = next)
 *               - Negative: look behind (e.g., -1 = previous token)
 *               - Large offsets (beyond array bounds) return NULL
 * @return Pointer to Token at offset, or NULL if:
 *         - Offset is out of bounds (too far ahead or behind)
 *         - Parser is at end of input
 *         - Negative offset would underflow (looking too far back)
 */
static Token *peek(const Parser *p, int offset) {
  // Handle negative offsets to prevent unsigned underflow
  if (offset < 0) {
    // For negative offsets, check if p->pos is large enough
    size_t abs_offset = (size_t)(-offset);
    if (p->pos < abs_offset) {
      // Would underflow - return NULL
      return NULL;
    }
    size_t idx = p->pos - abs_offset;
    if (idx >= p->tokens->count) {
      return NULL;
    }
    return &p->tokens->tokens[idx];
  }

  // Positive offset - safe to add
  size_t idx = p->pos + (size_t)offset;
  if (idx >= p->tokens->count) {
    return NULL;
  }
  return &p->tokens->tokens[idx];
}

/**
 * @brief Consume a token of the expected type
 *
 * Advances the parser position if the current token matches the expected type.
 * Reports an error if the token doesn't match.
 *
 * @param p Parser state
 * @param expected Expected token type
 * @return Token pointer on success, NULL on mismatch or end of input
 *
 * Note: The return value can be ignored when you only need to consume/validate
 * the token type. Use (void)consume(...) to explicitly mark intentional
 * ignoring. When you need the token's text or other properties, capture the
 * return value.
 */
static Token *consume(Parser *p, KronosTokenType expected) {
  if (p->pos >= p->tokens->count) {
    parser_set_error(p, "Unexpected end of input");
    return NULL;
  }

  Token *tok = &p->tokens->tokens[p->pos];
  if (tok->type != expected) {
    char msg[128];
    snprintf(msg, sizeof(msg), "Expected token type %s, got %s",
             token_type_name(expected), token_type_name(tok->type));
    parser_set_error(p, msg);
    return NULL;
  }

  p->pos++;
  return tok;
}

/**
 * @brief Consume any token (advance parser position)
 *
 * @param p Parser state
 * @return Token pointer, or NULL if at end of input
 */
static Token *consume_any(Parser *p) {
  if (p->pos >= p->tokens->count) {
    return NULL;
  }
  return &p->tokens->tokens[p->pos++];
}

// Forward declarations for recursive parsing functions
static ASTNode *parse_expression(Parser *p);
static ASTNode *parse_condition(Parser *p);
static ASTNode **parse_block(Parser *p, int parent_indent, size_t *block_size);
static ASTNode *parse_assignment(Parser *p, int indent);
static ASTNode *parse_print(Parser *p, int indent);
static ASTNode *parse_debug(Parser *p, int indent);
static ASTNode *parse_if(Parser *p, int indent);
static ASTNode *parse_for(Parser *p, int indent);
static ASTNode *parse_while(Parser *p, int indent);
static ASTNode *parse_function(Parser *p, int indent);
static ASTNode *parse_call(Parser *p, int indent);
static ASTNode *parse_return(Parser *p, int indent);
static ASTNode *parse_import(Parser *p, int indent);
static ASTNode *parse_break(Parser *p, int indent);
static ASTNode *parse_continue(Parser *p, int indent);
static ASTNode *parse_delete(Parser *p, int indent);
static ASTNode *parse_try(Parser *p, int indent);
static ASTNode *parse_raise(Parser *p, int indent);
static ASTNode *parse_match(Parser *p, int indent);
static ASTNode *parse_lambda(Parser *p);
static ASTNode *parse_type_alias(Parser *p, int indent);

// Helper functions for parse_try
static bool try_parse_catch_block(Parser *p, int indent, ASTNode *try_node,
                                  size_t *catch_capacity);
static bool try_parse_finally_block(Parser *p, int indent, ASTNode *try_node);

// Helper functions for parse_if
static bool if_parse_else_if(Parser *p, int indent, ASTNode *if_node);
static bool if_parse_else(Parser *p, int indent, ASTNode *if_node);

// Helper functions for parse_match
static bool match_add_case(ASTNode *node, ASTNode *pattern, ASTNode **block,
                           size_t block_size);

// Helper functions for parse_for
static bool for_parse_range_iteration(Parser *p, ASTNode **iterable,
                                      ASTNode **end, ASTNode **step);
static void for_cleanup_resources(ASTNode *iterable, ASTNode *end,
                                  ASTNode *step, ASTNode **block,
                                  size_t block_size);
static ASTNode *parse_list_literal(Parser *p);
static ASTNode *parse_bracket_list_or_comprehension(Parser *p);
static ASTNode *parse_range_literal(Parser *p);
static ASTNode *parse_map_literal(Parser *p);

// Helper functions for parse_map_literal
static ASTNode *map_parse_key(Parser *p);
static bool map_grow_entries(ASTNode ***keys, ASTNode ***values,
                             size_t *capacity);
static void map_cleanup_entries(ASTNode **keys, ASTNode **values,
                                size_t entry_count);

// Helper functions for parse_list_literal
static bool list_grow_elements(ASTNode ***elements, size_t *capacity);
static void list_cleanup_elements(ASTNode **elements, size_t element_count);
static bool token_starts_expression(const Token *tok);

// Helper functions for parse_assignment
static ASTNode *assignment_parse_index(Parser *p, int indent, Token *name);
static ASTNode *assignment_parse_regular(Parser *p, int indent, Token *name,
                                         bool is_mutable, Token *start_tok);
static char *parse_type_expression(Parser *p);

// Result structure for extended parameter parsing
typedef struct {
  char **params;                // Parameter names
  ASTNode **defaults;           // Default value expressions (NULL for required params)
  size_t count;                 // Total parameter count
  size_t required_count;        // Number of required params (without defaults)
  bool has_variadic;            // true if last param is variadic (...param)
} ParsedParams;

// Helper functions for parse_function
static bool function_parse_parameters_ext(Parser *p, ParsedParams *result);
static void function_cleanup_parsed_params(ParsedParams *params);

// Helper functions for parse_call
static bool call_parse_arguments(Parser *p, ASTNode ***args, char ***arg_names,
                                 size_t *arg_count, size_t *arg_capacity);
static void call_cleanup_arguments(ASTNode **args, char **arg_names,
                                   size_t arg_count);
static ASTNode *parse_method_call(Parser *p, ASTNode *receiver);
static ASTNode *parse_primary(Parser *p);
static ASTNode *parse_fstring(Parser *p);

// Helper functions for parse_fstring
static ASTNode *fstring_create_string_part(const char *content, size_t start,
                                           size_t end);
static ASTNode *fstring_parse_expression(const char *content, size_t expr_start,
                                         size_t expr_end,
                                         char **out_format_spec);
static size_t fstring_find_next_brace(const char *content, size_t content_len,
                                      size_t start);
static size_t fstring_find_matching_brace(const char *content,
                                          size_t content_len, size_t start,
                                          size_t *out_colon_pos);
static void fstring_cleanup_format_specs(char **format_specs, size_t count);
static void fstring_cleanup_parts(ASTNode **parts, char **format_specs,
                                  size_t part_count);
static bool fstring_grow_parts_array(ASTNode ***parts, size_t *capacity);
static bool fstring_add_part(ASTNode ***parts, size_t *part_count,
                             size_t *capacity, ASTNode *part);

// Create AST node helpers
static ASTNode *ast_node_new(ASTNodeType type) {
  ASTNode *node = calloc(1, sizeof(ASTNode));
  if (!node) {
    return NULL;
  }
  node->type = type;
  node->line = 0;   // Unknown by default
  node->column = 0; // Unknown by default
  return node;
}

/**
 * @brief Set line and column information on an AST node from a token
 *
 * @param node AST node to update
 * @param token Token to get line/column from (may be NULL)
 */
static void ast_node_set_position(ASTNode *node, const Token *token) {
  if (node && token) {
    node->line = token->line;
    node->column = token->column;
  }
}

static ASTNode *ast_node_new_checked(ASTNodeType type) {
  ASTNode *node = ast_node_new(type);
  if (!node) {
    fprintf(stderr, "Failed to allocate AST node (type=%d)\n", type);
    return NULL;
  }
  return node;
}

// Helper function for parse_fstring: create a string literal AST node from
// content
static ASTNode *fstring_create_string_part(const char *content, size_t start,
                                           size_t end) {
  size_t str_len = end - start;
  ASTNode *str_node = ast_node_new_checked(AST_STRING);
  if (!str_node) {
    return NULL;
  }

  str_node->as.string.value = malloc(str_len + 1);
  if (!str_node->as.string.value) {
    free(str_node);
    return NULL;
  }
  memcpy(str_node->as.string.value, content + start, str_len);
  str_node->as.string.value[str_len] = '\0';
  str_node->as.string.length = str_len;
  return str_node;
}

// Helper function for parse_fstring: parse expression from f-string content
//
// NOTE: This implementation re-tokenizes the expression substring, which is
// inefficient. A more optimal approach would track source positions in tokens
// and parse inline without re-tokenization. However, this would require
// significant architectural changes (e.g., position tracking in tokens,
// ability to parse substrings of the token stream). The current approach
// works correctly and is acceptable for most use cases.
//
// @param content F-string content
// @param expr_start Start position of expression
// @param expr_end End position of expression (exclusive)
// @param out_format_spec If non-NULL, receives heap-allocated format specifier
//                        string (caller must free), or NULL if no format spec
// @return Parsed expression AST node, or NULL on error
static ASTNode *fstring_parse_expression(const char *content, size_t expr_start,
                                         size_t expr_end,
                                         char **out_format_spec) {
  if (out_format_spec) {
    *out_format_spec = NULL;
  }

  // Extract expression string
  size_t expr_len = expr_end - expr_start;
  char *expr_str = malloc(expr_len + 1);
  if (!expr_str) {
    return NULL;
  }

  memcpy(expr_str, content + expr_start, expr_len);
  expr_str[expr_len] = '\0';

  // Tokenize and parse the expression
  // TODO: Optimize by parsing inline without re-tokenization (requires
  //       source position tracking in tokens)
  TokenArray *expr_tokens = tokenize(expr_str, NULL);
  free(expr_str);
  if (!expr_tokens) {
    return NULL;
  }

  // Create a temporary parser for the expression
  Parser expr_parser = {
      .tokens = expr_tokens,
      .pos = 0,
      .recursion_depth = 0,
      .error_out = NULL,
      .type_alias_names = NULL,
      .type_alias_targets = NULL,
      .type_alias_count = 0,
      .type_alias_capacity = 0,
  };

  // Skip INDENT token if present (tokenizer adds it for each line)
  if (expr_parser.pos < expr_tokens->count &&
      expr_tokens->tokens[expr_parser.pos].type == TOK_INDENT) {
    expr_parser.pos++;
  }

  ASTNode *expr_node = parse_expression(&expr_parser);
  token_array_free(expr_tokens);
  return expr_node;
}

/**
 * @brief Find the next opening brace in f-string content
 *
 * Skips escaped characters. Returns content_len if no brace is found.
 *
 * @param content F-string content
 * @param content_len Length of content
 * @param start Starting position to search from
 * @return Position of opening brace, or content_len if not found
 */
static size_t fstring_find_next_brace(const char *content, size_t content_len,
                                      size_t start) {
  size_t i = start;
  while (i < content_len) {
    if (content[i] == '\\' && i + 1 < content_len) {
      i += 2; // Skip escaped character
    } else if (content[i] == '{') {
      return i;
    } else {
      i++;
    }
  }
  return content_len;
}

/**
 * @brief Find the matching closing brace for an opening brace
 *
 * Handles nested braces by tracking depth. Returns content_len if no matching
 * brace is found. Also finds the position of ':' at depth 1 (format specifier
 * separator).
 *
 * @param content F-string content
 * @param content_len Length of content
 * @param start Position after the opening brace
 * @param out_colon_pos If non-NULL, set to position of ':' at depth 1, or
 *                      content_len if no colon found
 * @return Position of matching closing brace, or content_len if not found
 */
static size_t fstring_find_matching_brace(const char *content,
                                          size_t content_len, size_t start,
                                          size_t *out_colon_pos) {
  size_t i = start;
  int depth = 1;
  size_t colon_pos = content_len; // Not found by default

  while (i < content_len && depth > 0) {
    if (content[i] == '\\' && i + 1 < content_len) {
      i += 2;
    } else if (content[i] == '{') {
      depth++;
      i++;
    } else if (content[i] == '}') {
      depth--;
      if (depth == 0) {
        if (out_colon_pos) {
          *out_colon_pos = colon_pos;
        }
        return i;
      }
      i++;
    } else if (content[i] == ':' && depth == 1 && colon_pos == content_len) {
      // First colon at depth 1 marks format specifier start
      colon_pos = i;
      i++;
    } else {
      i++;
    }
  }

  if (out_colon_pos) {
    *out_colon_pos = content_len;
  }
  return content_len; // No matching brace found
}

/**
 * @brief Cleanup allocated format_specs array
 *
 * Frees all format spec strings in the array and the array itself.
 *
 * @param format_specs Array of format spec strings (may contain NULLs)
 * @param count Number of entries in the array
 */
static void fstring_cleanup_format_specs(char **format_specs, size_t count) {
  if (!format_specs) {
    return;
  }
  for (size_t i = 0; i < count; i++) {
    free(format_specs[i]);
  }
  free(format_specs);
}

/**
 * @brief Cleanup allocated parts array and format_specs array
 *
 * Frees all AST nodes in the parts array, all format spec strings,
 * and both arrays themselves.
 *
 * @param parts Array of AST nodes
 * @param format_specs Array of format spec strings (may be NULL)
 * @param part_count Number of parts in the arrays
 */
static void fstring_cleanup_parts(ASTNode **parts, char **format_specs,
                                  size_t part_count) {
  if (parts) {
    for (size_t i = 0; i < part_count; i++) {
      ast_node_free(parts[i]);
    }
    free(parts);
  }
  fstring_cleanup_format_specs(format_specs, part_count);
}

/**
 * @brief Grow the parts array if needed
 *
 * Doubles the capacity of the parts array. On failure, returns false.
 *
 * @param parts Pointer to parts array pointer
 * @param capacity Pointer to current capacity
 * @return true on success, false on allocation failure
 */
static bool fstring_grow_parts_array(ASTNode ***parts, size_t *capacity) {
  // Use a dummy count that's >= capacity to force growth
  return grow_array((void **)parts, *capacity, capacity, sizeof(ASTNode *));
}

/**
 * @brief Add a part to the parts array, growing if necessary
 *
 * Adds a part to the array, automatically growing the array if needed.
 * On failure, frees the part and returns false.
 *
 * @param parts Pointer to parts array pointer
 * @param part_count Pointer to current part count
 * @param capacity Pointer to current capacity
 * @param part Part to add (will be freed on failure)
 * @return true on success, false on allocation failure
 */
static bool fstring_add_part(ASTNode ***parts, size_t *part_count,
                             size_t *capacity, ASTNode *part) {
  if (*part_count >= *capacity) {
    if (!fstring_grow_parts_array(parts, capacity)) {
      ast_node_free(part);
      return false;
    }
  }
  (*parts)[(*part_count)++] = part;
  return true;
}

/**
 * @brief Parse a value (literal or variable reference)
 *
 * Handles: numbers, strings, f-strings, booleans, null, variables,
 * list literals, and function calls (when used as expressions).
 *
 * @param p Parser state
 * @return AST node, or NULL on error
 */
/**
 * @brief Parse a value (number, string, boolean, null, variable, etc.)
 *
 * Parses atomic values and literals from the token stream.
 * Handles: numbers, strings, booleans (true/false), null/undefined, variables.
 *
 * @param p Parser state
 * @return AST node for the value, or NULL on error
 */
static ASTNode *parse_value(Parser *p) {
  Token *tok = peek(p, 0);
  if (!tok) {
    return NULL;
  }

  if (tok->type == TOK_NUMBER) {
    consume_any(p);
    ASTNode *node = ast_node_new_checked(AST_NUMBER);
    if (!node) {
      return NULL;
    }
    ast_node_set_position(node, tok);

    // Use strtod() with proper error checking instead of atof()
    errno = 0; // Clear errno before conversion
    char *endptr;
    double value = strtod(tok->text, &endptr);

    // Check for conversion errors
    if (errno == ERANGE) {
      // Overflow or underflow occurred
      if (value == HUGE_VAL || value == -HUGE_VAL) {
        char msg[256];
        snprintf(msg, sizeof(msg), "Number overflow: %s", tok->text);
        parser_set_error(p, msg);
        free(node);
        return NULL;
      }
      // Underflow (value is 0.0 or very small) - acceptable, continue
    }

    // Check if the entire string was consumed
    // endptr should point to the null terminator if conversion succeeded
    if (endptr == tok->text || *endptr != '\0') {
      char msg[256];
      snprintf(msg, sizeof(msg), "Invalid number format: %s", tok->text);
      parser_set_error(p, msg);
      free(node);
      return NULL;
    }

    node->as.number = value;
    return node;
  }

  if (tok->type == TOK_TRUE) {
    consume_any(p);
    ASTNode *node = ast_node_new_checked(AST_BOOL);
    if (!node) {
      return NULL;
    }
    ast_node_set_position(node, tok);
    node->as.boolean = true;
    return node;
  }

  if (tok->type == TOK_FALSE) {
    consume_any(p);
    ASTNode *node = ast_node_new_checked(AST_BOOL);
    if (!node) {
      return NULL;
    }
    ast_node_set_position(node, tok);
    node->as.boolean = false;
    return node;
  }

  if (tok->type == TOK_NULL || tok->type == TOK_UNDEFINED) {
    consume_any(p);
    ASTNode *node = ast_node_new_checked(AST_NULL);
    if (!node) {
      return NULL;
    }
    ast_node_set_position(node, tok);
    return node;
  }

  if (tok->type == TOK_STRING) {
    consume_any(p);
    // Tokenizer already strips quotes, so tok->text contains only the content
    ASTNode *node = ast_node_new_checked(AST_STRING);
    if (!node) {
      return NULL;
    }
    ast_node_set_position(node, tok);
    size_t len = tok->length;
    node->as.string.value = malloc(len + 1);
    if (!node->as.string.value) {
      fprintf(stderr, "Memory allocation failed for string value\n");
      free(node);
      return NULL;
    }
    strncpy(node->as.string.value, tok->text, len);
    node->as.string.value[len] = '\0';
    node->as.string.length = len;
    return node;
  }

  if (tok->type == TOK_FSTRING) {
    return parse_fstring(p);
  }

  if (tok->type == TOK_NAME) {
    consume_any(p);
    ASTNode *node = ast_node_new_checked(AST_VAR);
    if (!node) {
      return NULL;
    }
    ast_node_set_position(node, tok);
    char *var_name = strdup(tok->text);
    if (!var_name) {
      fprintf(stderr, "Memory allocation failed for variable name\n");
      free(node);
      return NULL;
    }
    node->as.var_name = var_name;
    return node;
  }

  if (tok->type == TOK_LIST) {
    return parse_list_literal(p);
  }

  if (tok->type == TOK_LBRACKET) {
    return parse_bracket_list_or_comprehension(p);
  }

  if (tok->type == TOK_RANGE) {
    return parse_range_literal(p);
  }

  if (tok->type == TOK_MAP) {
    return parse_map_literal(p);
  }

  if (tok->type == TOK_CALL) {
    // Function calls can be used as expressions
    return parse_call(
        p, -1); // -1 indicates expression context (no newline required)
  }

  if (tok->type == TOK_FUNCTION) {
    // Anonymous function (lambda) expression
    return parse_lambda(p);
  }

  // Handle parenthesized expressions: ( expression )
  if (tok->type == TOK_LPAREN) {
    consume_any(p); // consume '('
    ASTNode *expr = parse_expression(p);
    if (!expr) {
      return NULL;
    }
    // Expect closing parenthesis
    Token *rparen_tok = peek(p, 0);
    if (!rparen_tok || rparen_tok->type != TOK_RPAREN) {
      ast_node_free(expr);
      parser_set_error(p, "Expected closing parenthesis ')'");
      return NULL;
    }
    consume_any(p); // consume ')'
    return expr;
  }

  parser_set_error(p, "Unexpected token in value position");
  return NULL;
}

/**
 * @brief Get operator precedence for expression parsing
 *
 * Higher numbers indicate tighter binding (higher precedence).
 * Used by the Pratt parser to correctly handle operator associativity.
 *
 * @param type Token type to check
 * @return Precedence value (0 if not a binary operator)
 */
static int get_precedence(KronosTokenType type) {
  switch (type) {
  case TOK_OR:
    return 1; // Lowest precedence
  case TOK_AND:
    return 2; // Higher than OR
  case TOK_PLUS:
  case TOK_MINUS:
    return 4; // Arithmetic (lower than multiplication)
  case TOK_TIMES:
  case TOK_DIVIDED:
  case TOK_MOD:
    return 5; // Highest arithmetic precedence
  default:
    return 0; // Not a binary operator
  }
}

/**
 * @brief Match natural-language comparison operators
 *
 * Handles Kronos's natural-language comparisons:
 * - "is equal" or "is equal to" -> ==
 * - "is not equal" -> !=
 * - "is greater than" -> >
 * - "is less than" -> <
 * - "is greater than or equal" -> >=
 * - "is less than or equal" -> <=
 *
 * @param p Parser state (const, as this function only reads via peek())
 * @param out_op Output parameter for the binary operator type
 * @param tokens_to_consume Output parameter for number of tokens to consume
 * @return true if a comparison operator was matched
 */
static bool match_comparison_operator(const Parser *p, BinOp *out_op,
                                      size_t *tokens_to_consume) {
  Token *current = peek(p, 0);
  if (!current || current->type != TOK_IS) {
    return false;
  }

  Token *next = peek(p, 1);
  if (!next) {
    return false;
  }

  size_t consumed = 0;
  BinOp op = BINOP_EQ;

  if (next->type == TOK_NOT) {
    Token *after_not = peek(p, 2);
    if (!after_not || after_not->type != TOK_EQUAL) {
      return false;
    }
    op = BINOP_NEQ;
    consumed = 3; // is not equal
  } else if (next->type == TOK_EQUAL) {
    op = BINOP_EQ;
    consumed = 2; // is equal
  } else if (next->type == TOK_GREATER || next->type == TOK_LESS) {
    bool is_greater = (next->type == TOK_GREATER);
    consumed = 2; // is greater/less
    Token *look = peek(p, consumed);
    if (look && look->type == TOK_THAN) {
      consumed++;
      look = peek(p, consumed);
    }
    bool or_equal = false;
    if (look && look->type == TOK_OR) {
      Token *after_or = peek(p, consumed + 1);
      if (after_or && after_or->type == TOK_EQUAL) {
        or_equal = true;
        consumed += 2;
      }
    }
    op = is_greater ? (or_equal ? BINOP_GTE : BINOP_GT)
                    : (or_equal ? BINOP_LTE : BINOP_LT);
  } else {
    return false;
  }

  // Allow optional trailing "to" (e.g., "is equal to")
  Token *maybe_to = peek(p, consumed);
  if (maybe_to && maybe_to->type == TOK_TO) {
    consumed++;
  }

  if (tokens_to_consume) {
    *tokens_to_consume = consumed;
  }
  if (out_op) {
    *out_op = op;
  }
  return true;
}

/**
 * @brief Grow the list elements array
 *
 * Doubles the capacity of the elements array.
 *
 * @param elements Pointer to elements array pointer
 * @param capacity Pointer to current capacity
 * @return true on success, false on allocation failure
 */
static bool list_grow_elements(ASTNode ***elements, size_t *capacity) {
  // Use a dummy count that's >= capacity to force growth
  return grow_array((void **)elements, *capacity, capacity, sizeof(ASTNode *));
}

static bool token_starts_expression(const Token *tok) {
  if (!tok) {
    return false;
  }

  switch (tok->type) {
  case TOK_NUMBER:
  case TOK_STRING:
  case TOK_FSTRING:
  case TOK_TRUE:
  case TOK_FALSE:
  case TOK_NULL:
  case TOK_UNDEFINED:
  case TOK_NAME:
  case TOK_LIST:
  case TOK_RANGE:
  case TOK_MAP:
  case TOK_CALL:
  case TOK_FUNCTION:
  case TOK_NOT:
  case TOK_MINUS:
  case TOK_LPAREN:
  case TOK_LBRACKET:
    return true;
  default:
    return false;
  }
}

/**
 * @brief Cleanup list elements array
 *
 * Frees all element AST nodes and the array itself.
 *
 * @param elements Elements array
 * @param element_count Number of elements
 */
static void list_cleanup_elements(ASTNode **elements, size_t element_count) {
  if (!elements) {
    return;
  }
  for (size_t i = 0; i < element_count; i++) {
    if (elements[i]) {
      ast_node_free(elements[i]);
    }
  }
  free(elements);
}

/**
 * @brief Parse a list literal
 *
 * Handles: "list 1, 2, 3" or "list" (empty list).
 * Elements are comma-separated expressions.
 *
 * @param p Parser state
 * @return AST node for the list, or NULL on error
 */
/**
 * @brief Parse a list literal
 *
 * Parses: [element1, element2, ...]
 * Returns an empty list if no elements are present.
 *
 * @param p Parser state
 * @return AST node for the list, or NULL on error
 */
static ASTNode *parse_list_literal(Parser *p) {
  Token *list_tok = consume(p, TOK_LIST);
  if (!list_tok) {
    return NULL;
  }

  ASTNode **elements = NULL;
  size_t element_count = 0;
  size_t element_capacity = INITIAL_ARRAY_CAPACITY;

  elements = malloc(sizeof(ASTNode *) * element_capacity);
  if (!elements) {
    fprintf(stderr, "Failed to allocate memory for list elements\n");
    return NULL;
  }

  // Check if list is empty (next token is not a comma or expression-starting
  // token)
  Token *next = peek(p, 0);
  if (!token_starts_expression(next)) {
    // Empty list
    ASTNode *node = ast_node_new_checked(AST_LIST);
    if (!node) {
      list_cleanup_elements(elements, element_count);
      return NULL;
    }
    node->as.list.elements = elements;
    node->as.list.element_count = 0;
    return node;
  }

  // Parse first element
  ASTNode *first = parse_expression(p);
  if (!first) {
    list_cleanup_elements(elements, element_count);
    return NULL;
  }
  elements[element_count++] = first;

  // Parse remaining elements (comma-separated)
  while (peek(p, 0) && peek(p, 0)->type == TOK_COMMA) {
    consume_any(p); // consume comma

    if (element_count == element_capacity) {
      if (!list_grow_elements(&elements, &element_capacity)) {
        fprintf(stderr, "Failed to grow list elements array\n");
        list_cleanup_elements(elements, element_count);
        return NULL;
      }
    }

    ASTNode *elem = parse_expression(p);
    if (!elem) {
      list_cleanup_elements(elements, element_count);
      return NULL;
    }
    elements[element_count++] = elem;
  }

  ASTNode *node = ast_node_new_checked(AST_LIST);
  if (!node) {
    list_cleanup_elements(elements, element_count);
    return NULL;
  }
  ast_node_set_position(node, list_tok);
  node->as.list.elements = elements;
  node->as.list.element_count = element_count;

  // Unbracketed list literals have no closing delimiter, so a postfix chain
  // after the final element is initially parsed as part of that element.
  // Kronos defines that form as a method on the completed list; a bracketed
  // list can be used when a chained expression is intended as its last item.
  if (element_count > 0) {
    ASTNode *chain = elements[element_count - 1];
    if (chain && chain->type == AST_CALL && chain->as.call.is_method) {
      ASTNode *innermost = chain;
      while (innermost->as.call.arg_count > 0 &&
             innermost->as.call.args[0] &&
             innermost->as.call.args[0]->type == AST_CALL &&
             innermost->as.call.args[0]->as.call.is_method) {
        innermost = innermost->as.call.args[0];
      }
      if (innermost->as.call.arg_count > 0 &&
          innermost->as.call.args[0]) {
        elements[element_count - 1] = innermost->as.call.args[0];
        innermost->as.call.args[0] = node;
        return chain;
      }
    }
  }
  return node;
}

static ASTNode *parse_bracket_list_or_comprehension(Parser *p) {
  Token *start_tok = consume(p, TOK_LBRACKET);
  if (!start_tok) {
    return NULL;
  }

  if (peek(p, 0) && peek(p, 0)->type == TOK_RBRACKET) {
    consume_any(p);

    ASTNode *node = ast_node_new_checked(AST_LIST);
    if (!node) {
      return NULL;
    }
    ast_node_set_position(node, start_tok);
    node->as.list.elements = NULL;
    node->as.list.element_count = 0;
    return node;
  }

  ASTNode *first = parse_expression(p);
  if (!first) {
    return NULL;
  }

  if (peek(p, 0) && peek(p, 0)->type == TOK_FOR) {
    consume_any(p); // consume 'for'

    Token *var_tok = consume(p, TOK_NAME);
    if (!var_tok) {
      ast_node_free(first);
      return NULL;
    }

    if (!consume(p, TOK_IN)) {
      ast_node_free(first);
      return NULL;
    }

    ASTNode *iterable = parse_expression(p);
    if (!iterable) {
      ast_node_free(first);
      return NULL;
    }

    ASTNode *condition = NULL;
    if (peek(p, 0) && peek(p, 0)->type == TOK_IF) {
      consume_any(p); // consume 'if'
      condition = parse_expression(p);
      if (!condition) {
        ast_node_free(first);
        ast_node_free(iterable);
        return NULL;
      }
    }

    if (!consume(p, TOK_RBRACKET)) {
      ast_node_free(first);
      ast_node_free(iterable);
      ast_node_free(condition);
      return NULL;
    }

    ASTNode *node = ast_node_new_checked(AST_LIST_COMPREHENSION);
    if (!node) {
      ast_node_free(first);
      ast_node_free(iterable);
      ast_node_free(condition);
      return NULL;
    }

    ast_node_set_position(node, start_tok);
    node->as.list_comprehension.element_expr = first;
    node->as.list_comprehension.var = strdup(var_tok->text);
    node->as.list_comprehension.iterable = iterable;
    node->as.list_comprehension.condition = condition;

    if (!node->as.list_comprehension.var) {
      ast_node_free(first);
      ast_node_free(iterable);
      ast_node_free(condition);
      free(node);
      return NULL;
    }

    return node;
  }

  size_t element_capacity = INITIAL_ARRAY_CAPACITY;
  ASTNode **elements = malloc(sizeof(ASTNode *) * element_capacity);
  if (!elements) {
    ast_node_free(first);
    return NULL;
  }

  size_t element_count = 0;
  elements[element_count++] = first;

  while (peek(p, 0) && peek(p, 0)->type == TOK_COMMA) {
    consume_any(p); // consume comma

    if (peek(p, 0) && peek(p, 0)->type == TOK_RBRACKET) {
      break;
    }

    if (element_count == element_capacity) {
      if (!list_grow_elements(&elements, &element_capacity)) {
        list_cleanup_elements(elements, element_count);
        return NULL;
      }
    }

    ASTNode *elem = parse_expression(p);
    if (!elem) {
      list_cleanup_elements(elements, element_count);
      return NULL;
    }
    elements[element_count++] = elem;
  }

  if (!consume(p, TOK_RBRACKET)) {
    list_cleanup_elements(elements, element_count);
    return NULL;
  }

  ASTNode *node = ast_node_new_checked(AST_LIST);
  if (!node) {
    list_cleanup_elements(elements, element_count);
    return NULL;
  }
  ast_node_set_position(node, start_tok);
  node->as.list.elements = elements;
  node->as.list.element_count = element_count;
  return node;
}

/**
 * @brief Parse a range literal
 *
 * Parses: range start to end [by step]
 * Used for range expressions in for loops.
 *
 * @param p Parser state
 * @return AST node for the range, or NULL on error
 */
static ASTNode *parse_range_literal(Parser *p) {
  Token *range_tok = consume(p, TOK_RANGE);
  if (!range_tok) {
    return NULL;
  }

  // Parse start expression
  ASTNode *start = parse_expression(p);
  if (!start) {
    return NULL;
  }

  // Expect "to" keyword
  if (!consume(p, TOK_TO)) {
    ast_node_free(start);
    return NULL;
  }

  // Parse end expression
  ASTNode *end = parse_expression(p);
  if (!end) {
    ast_node_free(start);
    return NULL;
  }

  // Check for optional "by step" clause
  ASTNode *step = NULL;
  Token *next = peek(p, 0);
  if (next && next->type == TOK_BY) {
    consume_any(p); // consume "by"
    step = parse_expression(p);
    if (!step) {
      ast_node_free(start);
      ast_node_free(end);
      return NULL;
    }
  }

  ASTNode *node = ast_node_new_checked(AST_RANGE);
  if (!node) {
    ast_node_free(start);
    ast_node_free(end);
    if (step) {
      ast_node_free(step);
    }
    return NULL;
  }
  ast_node_set_position(node, range_tok);
  node->as.range.start = start;
  node->as.range.end = end;
  node->as.range.step = step; // NULL means step=1
  return node;
}

/**
 * @brief Parse a map key (identifier or expression)
 *
 * If the key is an identifier (TOK_NAME), converts it to a string literal.
 * Otherwise, parses it as an expression.
 *
 * @param p Parser state
 * @return AST node for the key, or NULL on error
 */
static ASTNode *map_parse_key(Parser *p) {
  Token *key_tok = peek(p, 0);
  if (key_tok && key_tok->type == TOK_NAME) {
    // Convert identifier to string literal
    consume_any(p); // consume identifier
    ASTNode *key = ast_node_new_checked(AST_STRING);
    if (!key) {
      return NULL;
    }
    key->as.string.value = strdup(key_tok->text);
    if (!key->as.string.value) {
      free(key);
      return NULL;
    }
    key->as.string.length = key_tok->length;
    return key;
  } else {
    // Parse as expression (for number, string, bool, null keys)
    return parse_expression(p);
  }
}

/**
 * @brief Grow the map entries arrays
 *
 * Doubles the capacity of both keys and values arrays.
 *
 * @param keys Pointer to keys array pointer
 * @param values Pointer to values array pointer
 * @param capacity Pointer to current capacity
 * @return true on success, false on allocation failure
 */
static bool map_grow_entries(ASTNode ***keys, ASTNode ***values,
                             size_t *capacity) {
  // Grow both arrays - if second fails, first is already grown, so we can't
  // easily rollback. This is acceptable since we check both before using.
  bool keys_ok =
      grow_array((void **)keys, *capacity, capacity, sizeof(ASTNode *));
  bool values_ok =
      grow_array((void **)values, *capacity, capacity, sizeof(ASTNode *));
  if (!keys_ok || !values_ok) {
    // If one succeeded and the other failed, we have a problem
    // In practice, this is very rare and indicates severe memory pressure
    return false;
  }
  return true;
}

/**
 * @brief Cleanup map entries arrays
 *
 * Frees all key and value AST nodes and the arrays themselves.
 *
 * @param keys Keys array
 * @param values Values array
 * @param entry_count Number of entries
 */
static void map_cleanup_entries(ASTNode **keys, ASTNode **values,
                                size_t entry_count) {
  if (!keys || !values) {
    return;
  }
  for (size_t i = 0; i < entry_count; i++) {
    if (keys[i]) {
      ast_node_free(keys[i]);
    }
    if (values[i]) {
      ast_node_free(values[i]);
    }
  }
  free(keys);
  free(values);
}

/**
 * @brief Parse a map literal
 *
 * Parses: {key1: value1, key2: value2, ...}
 * Keys can be identifiers (converted to strings) or expressions.
 * Returns an empty map if no entries are present.
 *
 * @param p Parser state
 * @return AST node for the map, or NULL on error
 */
static ASTNode *parse_map_literal(Parser *p) {
  Token *map_tok = consume(p, TOK_MAP);
  if (!map_tok) {
    return NULL;
  }

  ASTNode **keys = NULL;
  ASTNode **values = NULL;
  size_t entry_count = 0;
  size_t entry_capacity = INITIAL_ARRAY_CAPACITY;

  keys = malloc(sizeof(ASTNode *) * entry_capacity);
  values = malloc(sizeof(ASTNode *) * entry_capacity);
  if (!keys || !values) {
    map_cleanup_entries(keys, values, entry_count);
    fprintf(stderr, "Failed to allocate memory for map entries\n");
    return NULL;
  }

  // Check if map is empty
  Token *next = peek(p, 0);
  if (!token_starts_expression(next)) {
    // Empty map
    ASTNode *node = ast_node_new_checked(AST_MAP);
    if (!node) {
      map_cleanup_entries(keys, values, entry_count);
      return NULL;
    }
    ast_node_set_position(node, map_tok);
    node->as.map.keys = keys;
    node->as.map.values = values;
    node->as.map.entry_count = 0;
    return node;
  }

  // Parse first entry
  ASTNode *key = map_parse_key(p);
  if (!key) {
    map_cleanup_entries(keys, values, entry_count);
    return NULL;
  }

  // Expect colon
  if (!consume(p, TOK_COLON)) {
    ast_node_free(key);
    map_cleanup_entries(keys, values, entry_count);
    return NULL;
  }

  ASTNode *value = parse_expression(p);
  if (!value) {
    ast_node_free(key);
    map_cleanup_entries(keys, values, entry_count);
    return NULL;
  }

  keys[entry_count] = key;
  values[entry_count] = value;
  entry_count++;

  // Parse remaining entries (comma-separated)
  while (peek(p, 0) && peek(p, 0)->type == TOK_COMMA) {
    consume_any(p); // consume comma

    if (entry_count == entry_capacity) {
      if (!map_grow_entries(&keys, &values, &entry_capacity)) {
        map_cleanup_entries(keys, values, entry_count);
        return NULL;
      }
    }

    key = map_parse_key(p);
    if (!key) {
      map_cleanup_entries(keys, values, entry_count);
      return NULL;
    }

    // Expect colon
    if (!consume(p, TOK_COLON)) {
      ast_node_free(key);
      map_cleanup_entries(keys, values, entry_count);
      return NULL;
    }

    value = parse_expression(p);
    if (!value) {
      ast_node_free(key);
      map_cleanup_entries(keys, values, entry_count);
      return NULL;
    }

    keys[entry_count] = key;
    values[entry_count] = value;
    entry_count++;
  }

  ASTNode *node = ast_node_new_checked(AST_MAP);
  if (!node) {
    map_cleanup_entries(keys, values, entry_count);
    return NULL;
  }
  ast_node_set_position(node, map_tok);
  node->as.map.keys = keys;
  node->as.map.values = values;
  node->as.map.entry_count = entry_count;
  return node;
}

/**
 * @brief Parse an f-string with embedded expressions and format specifiers
 *
 * F-strings allow embedding expressions: f"Hello {name}".
 * Format specifiers are supported: f"Price: {price:.2f}".
 * Handles nested braces and escape sequences. Each expression
 * is tokenized and parsed separately.
 *
 * @param p Parser state
 * @return AST node for the f-string, or NULL on error
 */
static ASTNode *parse_fstring(Parser *p) {
  Token *tok = consume(p, TOK_FSTRING);
  if (!tok) {
    return NULL;
  }

  const char *content = tok->text;
  size_t content_len = tok->length;

  // Allocate parts array (alternating: string, expr, string, expr, ...)
  size_t part_capacity = INITIAL_ARRAY_CAPACITY;
  size_t part_count = 0;
  ASTNode **parts = malloc(sizeof(ASTNode *) * part_capacity);
  if (!parts) {
    fprintf(stderr, "Failed to allocate memory for f-string parts\n");
    return NULL;
  }

  // Allocate parallel format_specs array
  char **format_specs = calloc(part_capacity, sizeof(char *));
  if (!format_specs) {
    fprintf(stderr, "Failed to allocate memory for format specifiers\n");
    free(parts);
    return NULL;
  }
  size_t format_specs_capacity = part_capacity;

  size_t i = 0;
  while (i < content_len) {
    size_t start = i;
    size_t brace_start = fstring_find_next_brace(content, content_len, i);

    // Add string literal part (from start to brace_start)
    if (brace_start > start) {
      ASTNode *str_node =
          fstring_create_string_part(content, start, brace_start);
      if (!str_node ||
          !fstring_add_part(&parts, &part_count, &part_capacity, str_node)) {
        fstring_cleanup_parts(parts, format_specs, part_count);
        return NULL;
      }
      // Grow format_specs array if parts array grew
      if (part_capacity > format_specs_capacity) {
        char **new_specs = realloc(format_specs, part_capacity * sizeof(char *));
        if (!new_specs) {
          fstring_cleanup_parts(parts, format_specs, part_count);
          return NULL;
        }
        // Zero-initialize new entries
        for (size_t j = format_specs_capacity; j < part_capacity; j++) {
          new_specs[j] = NULL;
        }
        format_specs = new_specs;
        format_specs_capacity = part_capacity;
      }
      format_specs[part_count - 1] = NULL; // String literals have no format spec
    }

    // If we found a {, parse the expression inside
    if (brace_start < content_len) {
      size_t expr_start = brace_start + 1;
      size_t colon_pos = content_len;
      size_t brace_end =
          fstring_find_matching_brace(content, content_len, expr_start,
                                      &colon_pos);

      if (brace_end >= content_len) {
        fprintf(stderr, "Unmatched { in f-string\n");
        fstring_cleanup_parts(parts, format_specs, part_count);
        return NULL;
      }

      // Determine expression end (either colon or brace)
      size_t expr_end = (colon_pos < brace_end) ? colon_pos : brace_end;

      // Extract format specifier if present
      char *format_spec = NULL;
      if (colon_pos < brace_end) {
        size_t spec_len = brace_end - colon_pos - 1;
        if (spec_len > 0) {
          format_spec = malloc(spec_len + 1);
          if (!format_spec) {
            fstring_cleanup_parts(parts, format_specs, part_count);
            return NULL;
          }
          memcpy(format_spec, content + colon_pos + 1, spec_len);
          format_spec[spec_len] = '\0';
        }
      }

      // Parse expression from f-string content
      ASTNode *expr_node =
          fstring_parse_expression(content, expr_start, expr_end, NULL);
      if (!expr_node ||
          !fstring_add_part(&parts, &part_count, &part_capacity, expr_node)) {
        free(format_spec);
        fstring_cleanup_parts(parts, format_specs, part_count);
        return NULL;
      }

      // Grow format_specs array if parts array grew
      if (part_capacity > format_specs_capacity) {
        char **new_specs = realloc(format_specs, part_capacity * sizeof(char *));
        if (!new_specs) {
          free(format_spec);
          fstring_cleanup_parts(parts, format_specs, part_count);
          return NULL;
        }
        for (size_t j = format_specs_capacity; j < part_capacity; j++) {
          new_specs[j] = NULL;
        }
        format_specs = new_specs;
        format_specs_capacity = part_capacity;
      }
      format_specs[part_count - 1] = format_spec;

      i = brace_end + 1; // Skip }
    } else {
      i = content_len; // No more braces, we're done
    }
  }

  // If no parts, add empty string
  if (part_count == 0) {
    ASTNode *empty_str = ast_node_new_checked(AST_STRING);
    if (!empty_str) {
      free(parts);
      free(format_specs);
      return NULL;
    }
    empty_str->as.string.value = malloc(1);
    if (!empty_str->as.string.value) {
      free(parts);
      free(format_specs);
      free(empty_str);
      return NULL;
    }
    empty_str->as.string.value[0] = '\0';
    empty_str->as.string.length = 0;
    parts[part_count++] = empty_str;
    format_specs[0] = NULL;
  }

  ASTNode *node = ast_node_new_checked(AST_FSTRING);
  if (!node) {
    fstring_cleanup_parts(parts, format_specs, part_count);
    return NULL;
  }
  ast_node_set_position(node, tok);
  node->as.fstring.parts = parts;
  node->as.fstring.part_count = part_count;
  node->as.fstring.format_specs = format_specs;
  return node;
}

/**
 * @brief Find the indentation level of the statement containing the current
 * position
 *
 * Scans back to the nearest line-start INDENT token, skipping lines that are
 * themselves method-chain continuations (INDENT followed by '.').
 *
 * @param p Parser state
 * @return Indentation level, or -1 if no line-start INDENT precedes pos
 */
static int statement_indent_level(const Parser *p) {
  size_t i = p->pos;
  while (i-- > 0) {
    const Token *tok = &p->tokens->tokens[i];
    if (tok->type == TOK_INDENT &&
        !(i + 1 < p->tokens->count &&
          p->tokens->tokens[i + 1].type == TOK_DOT)) {
      return tok->indent_level;
    }
  }
  return -1;
}

/**
 * @brief Parse a primary expression with postfix operations
 *
 * Parses values, then handles postfix operations:
 * - Indexing: "list at 0"
 * - Slicing: "list from 1 to 5" or "list from 1 to end"
 *
 * @param p Parser state
 * @return AST node, or NULL on error
 */
static ASTNode *parse_primary(Parser *p) {
  ASTNode *expr = parse_value(p);
  if (!expr) {
    return NULL;
  }

  // Handle postfix operations: method calls, indexing, and slicing.
  while (true) {
    Token *tok = peek(p, 0);
    if (!tok) {
      break;
    }

    // A chain may continue on an indented following line:
    //   value
    //       .trim()
    if (tok->type == TOK_NEWLINE) {
      // The dot line must be indented beyond the statement that owns the
      // chain; a dot at the same or a shallower level is not a continuation.
      Token *indent_tok = peek(p, 1);
      Token *next = peek(p, 2);
      if (indent_tok && indent_tok->type == TOK_INDENT && next &&
          next->type == TOK_DOT &&
          indent_tok->indent_level > statement_indent_level(p)) {
        consume_any(p); // newline
        consume_any(p); // indent
        tok = peek(p, 0);
      }
    }

    if (tok && tok->type == TOK_DOT) {
      expr = parse_method_call(p, expr);
      if (!expr) {
        return NULL;
      }
    } else if (tok->type == TOK_AT) {
      // Indexing: expr at index
      consume_any(p); // consume 'at'
      ASTNode *index = parse_expression(p);
      if (!index) {
        ast_node_free(expr);
        return NULL;
      }

      ASTNode *index_node = ast_node_new_checked(AST_INDEX);
      if (!index_node) {
        ast_node_free(expr);
        ast_node_free(index);
        return NULL;
      }
      // Use the expression's position (it starts before the "at" keyword)
      ast_node_set_position(index_node, tok);
      index_node->as.index.list_expr = expr;
      index_node->as.index.index = index;
      expr = index_node;
    } else if (tok->type == TOK_FROM) {
      // Slicing: expr from start to end
      consume_any(p); // consume 'from'
      ASTNode *start = parse_expression(p);
      if (!start) {
        ast_node_free(expr);
        return NULL;
      }

      if (!peek(p, 0) || peek(p, 0)->type != TOK_TO) {
        ast_node_free(expr);
        ast_node_free(start);
        fprintf(stderr, "Expected 'to' after 'from' in slice\n");
        return NULL;
      }
      consume_any(p); // consume 'to'

      ASTNode *end = NULL;
      if (peek(p, 0) && peek(p, 0)->type == TOK_END) {
        consume_any(p); // consume 'end'
        end = NULL;     // NULL means to end
      } else {
        end = parse_expression(p);
        if (!end) {
          ast_node_free(expr);
          ast_node_free(start);
          return NULL;
        }
      }

      ASTNode *slice_node = ast_node_new_checked(AST_SLICE);
      if (!slice_node) {
        ast_node_free(expr);
        ast_node_free(start);
        if (end) {
          ast_node_free(end);
        }
        return NULL;
      }
      slice_node->as.slice.list_expr = expr;
      slice_node->as.slice.start = start;
      slice_node->as.slice.end = end;
      expr = slice_node;
    } else {
      // Not a postfix operation, stop
      break;
    }
  }

  return expr;
}

/** Parse `.name(arg, ...)`, desugaring it to `call name with receiver, ...`. */
static ASTNode *parse_method_call(Parser *p, ASTNode *receiver) {
  Token *dot = consume(p, TOK_DOT);
  if (!dot) {
    ast_node_free(receiver);
    return NULL;
  }

  Token *name = peek(p, 0);
  // `map` is a keyword in literal position but also a collection method.
  if (!name || (name->type != TOK_NAME && name->type != TOK_MAP &&
                name->type != TOK_MATCH)) {
    parser_set_error(p, "Expected method name after '.'");
    ast_node_free(receiver);
    return NULL;
  }
  consume_any(p);

  if (!consume(p, TOK_LPAREN)) {
    ast_node_free(receiver);
    return NULL;
  }

  size_t capacity = INITIAL_ARRAY_CAPACITY;
  size_t count = 1;
  ASTNode **args = malloc(sizeof(ASTNode *) * capacity);
  char **arg_names = calloc(capacity, sizeof(char *));
  if (!args || !arg_names) {
    free(args);
    free(arg_names);
    ast_node_free(receiver);
    parser_set_error(p, "Failed to allocate method call arguments");
    return NULL;
  }
  args[0] = receiver;

  if (!peek(p, 0) || peek(p, 0)->type != TOK_RPAREN) {
    while (true) {
      ASTNode *arg = parse_expression(p);
      if (!arg) {
        call_cleanup_arguments(args, arg_names, count);
        return NULL;
      }
      if (count >= capacity) {
        if (capacity > SIZE_MAX / 2 ||
            capacity * 2 > SIZE_MAX / sizeof(ASTNode *)) {
          ast_node_free(arg);
          call_cleanup_arguments(args, arg_names, count);
          parser_set_error(p, "Method call has too many arguments");
          return NULL;
        }
        size_t new_capacity = capacity * 2;
        ASTNode **new_args = realloc(args, sizeof(ASTNode *) * new_capacity);
        if (!new_args) {
          ast_node_free(arg);
          call_cleanup_arguments(args, arg_names, count);
          parser_set_error(p, "Failed to grow method call arguments");
          return NULL;
        }
        args = new_args;
        char **new_names = realloc(arg_names, sizeof(char *) * new_capacity);
        if (!new_names) {
          ast_node_free(arg);
          call_cleanup_arguments(args, arg_names, count);
          parser_set_error(p, "Failed to grow method call argument names");
          return NULL;
        }
        arg_names = new_names;
        memset(arg_names + capacity, 0,
               sizeof(char *) * (new_capacity - capacity));
        capacity = new_capacity;
      }
      args[count++] = arg;

      if (!peek(p, 0) || peek(p, 0)->type != TOK_COMMA) {
        break;
      }
      consume_any(p);
      if (peek(p, 0) && peek(p, 0)->type == TOK_RPAREN) {
        break; // Allow a trailing comma.
      }
    }
  }

  if (!consume(p, TOK_RPAREN)) {
    call_cleanup_arguments(args, arg_names, count);
    return NULL;
  }

  ASTNode *node = ast_node_new_checked(AST_CALL);
  if (!node) {
    call_cleanup_arguments(args, arg_names, count);
    return NULL;
  }
  ast_node_set_position(node, dot);
  node->indent = -1;
  node->as.call.name = strdup(name->text);
  if (!node->as.call.name) {
    call_cleanup_arguments(args, arg_names, count);
    free(node);
    return NULL;
  }
  node->as.call.args = args;
  node->as.call.arg_names = arg_names;
  node->as.call.arg_count = count;
  node->as.call.is_method = true;
  return node;
}

/**
 * @brief Parse an expression using precedence-climbing (Pratt parser)
 *
 * Recursively parses expressions respecting operator precedence and
 * associativity. Handles unary operators (NOT) and binary operators
 * (arithmetic, comparisons, logical).
 *
 * @param p Parser state
 * @param min_prec Minimum precedence to parse (stops when encountering lower
 * precedence)
 * @return AST node for the expression, or NULL on error
 */
/**
 * @brief Parse an expression with operator precedence handling
 *
 * Uses the precedence climbing algorithm to parse expressions with
 * correct operator precedence and associativity.
 *
 * @param p Parser state
 * @param min_prec Minimum precedence level to parse
 * @return AST node for the expression, or NULL on error
 */
static ASTNode *parse_expression_prec(Parser *p, int min_prec) {
  // Check recursion depth
  if (!check_recursion_depth(p)) {
    return NULL;
  }

  // Handle unary operators (NOT and negation)
  ASTNode *left = NULL;
  Token *tok = peek(p, 0);
  if (tok && tok->type == TOK_NOT) {
    consume_any(p); // consume NOT
    ASTNode *operand =
        parse_expression_prec(p, 10); // High precedence to bind tightly
    if (!operand) {
      decrement_recursion_depth(p);
      return NULL;
    }
    ASTNode *node = ast_node_new_checked(AST_BINOP);
    if (!node) {
      ast_node_free(operand);
      decrement_recursion_depth(p);
      return NULL;
    }
    // Use the "not" token's position
    ast_node_set_position(node, tok);
    node->as.binop.left = operand; // For unary, we'll use left operand
    node->as.binop.op = BINOP_NOT;
    node->as.binop.right = NULL; // NULL indicates unary operation
    left = node;
  } else if (tok && tok->type == TOK_MINUS) {
    // Check if this is unary negation (not binary subtraction)
    // Peek ahead to see if there's a value after the minus
    Token *next = peek(p, 1);
    if (next && (next->type == TOK_NUMBER || next->type == TOK_NAME ||
                 next->type == TOK_LIST || next->type == TOK_LBRACKET ||
                 next->type == TOK_RANGE ||
                 next->type == TOK_MAP || next->type == TOK_CALL ||
                 next->type == TOK_MINUS || next->type == TOK_NOT ||
                 next->type == TOK_TRUE || next->type == TOK_FALSE ||
                 next->type == TOK_NULL || next->type == TOK_UNDEFINED ||
                 next->type == TOK_STRING || next->type == TOK_FSTRING ||
                 next->type == TOK_LPAREN)) {
      consume_any(p); // consume MINUS
      // Parse the operand recursively to handle nested unary operators
      ASTNode *operand =
          parse_expression_prec(p, 10); // High precedence to bind tightly
      if (!operand) {
        decrement_recursion_depth(p);
        return NULL;
      }
      ASTNode *node = ast_node_new_checked(AST_BINOP);
      if (!node) {
        ast_node_free(operand);
        decrement_recursion_depth(p);
        return NULL;
      }
      // Use the operand's position (minus sign is part of the number literal)
      if (operand->line > 0) {
        ast_node_set_position(node, NULL); // Will use operand's position
        node->line = operand->line;
        node->column = operand->column;
      }
      node->as.binop.left = operand;
      node->as.binop.op = BINOP_NEG; // Use a new unary operator
      node->as.binop.right = NULL;   // NULL indicates unary operation
      left = node;
    } else {
      // Binary subtraction - parse primary and continue
      left = parse_primary(p);
      if (!left) {
        decrement_recursion_depth(p);
        return NULL;
      }
    }
  } else {
    // Parse primary expression (values, list literals, postfix operations)
    left = parse_primary(p);
    if (!left) {
      decrement_recursion_depth(p);
      return NULL;
    }
  }

  // While there's an operator with precedence >= min_prec
  while (1) {
    // Peek at the next token to check if it's a binary operator
    Token *tok = peek(p, 0);
    if (!tok) {
      break;
    }

    // Stop if we encounter a closing parenthesis (handled by caller)
    if (tok->type == TOK_RPAREN || tok->type == TOK_RBRACKET) {
      break;
    }

    // Check if it's a binary operator and get its precedence
    int prec = 0;
    BinOp op;
    bool is_binary_op = false;
    size_t comparison_consumed = 0;

    switch (tok->type) {
    case TOK_OR:
      prec = get_precedence(TOK_OR);
      op = BINOP_OR;
      is_binary_op = true;
      break;
    case TOK_AND:
      prec = get_precedence(TOK_AND);
      op = BINOP_AND;
      is_binary_op = true;
      break;
    case TOK_PLUS:
      prec = get_precedence(TOK_PLUS);
      op = BINOP_ADD;
      is_binary_op = true;
      break;
    case TOK_MINUS:
      prec = get_precedence(TOK_MINUS);
      op = BINOP_SUB;
      is_binary_op = true;
      break;
    case TOK_TIMES:
      prec = get_precedence(TOK_TIMES);
      op = BINOP_MUL;
      is_binary_op = true;
      break;
    case TOK_DIVIDED: {
      Token *next = peek(p, 1);
      if (next && next->type == TOK_BY) {
        prec = get_precedence(TOK_DIVIDED);
        op = BINOP_DIV;
        is_binary_op = true;
      }
      break;
    }
    case TOK_MOD:
      prec = get_precedence(TOK_MOD);
      op = BINOP_MOD;
      is_binary_op = true;
      break;
    case TOK_IS: {
      size_t consume_count = 0;
      if (match_comparison_operator(p, &op, &consume_count)) {
        prec = 3; // Comparison precedence (between AND and arithmetic)
        is_binary_op = true;
        comparison_consumed = consume_count;
      }
      break;
    }
    default:
      break;
    }

    // If not a binary operator or precedence too low, stop
    if (!is_binary_op || prec < min_prec) {
      break;
    }

    // Now consume the operator(s)
    if (tok->type == TOK_DIVIDED) {
      consume_any(p); // consume DIVIDED
      consume_any(p); // consume BY
    } else if (tok->type == TOK_IS) {
      match_comparison_operator(p, NULL, &comparison_consumed);
      for (size_t i = 0; i < comparison_consumed; i++) {
        consume_any(p);
      }
    } else {
      consume_any(p); // consume the operator
    }

    // Parse right operand with precedence + 1 (for left-associativity)
    ASTNode *right = parse_expression_prec(p, prec + 1);
    if (!right) {
      ast_node_free(left);
      decrement_recursion_depth(p);
      return NULL;
    }

    // Build AST node
    ASTNode *node = ast_node_new_checked(AST_BINOP);
    if (!node) {
      ast_node_free(left);
      ast_node_free(right);
      decrement_recursion_depth(p);
      return NULL;
    }
    // Use the left operand's position (the operator comes after it)
    if (left && left->line > 0) {
      node->line = left->line;
      node->column = left->column;
    }
    node->as.binop.left = left;
    node->as.binop.op = op;
    node->as.binop.right = right;
    left = node;
  }

  decrement_recursion_depth(p);

  // Safety check: left should never be NULL at this point since we always
  // parse a primary expression first. But if it is NULL, return NULL to
  // avoid crashes.
  if (!left) {
    parser_set_error(p, "Internal error: expression parsing returned NULL");
    return NULL;
  }

  return left;
}

/**
 * @brief Parse an expression (entry point)
 *
 * Starts precedence-climbing parsing with minimum precedence.
 *
 * @param p Parser state
 * @return AST node for the expression, or NULL on error
 */
/**
 * @brief Parse an expression
 *
 * Entry point for parsing expressions. Delegates to parse_expression_prec
 * with minimum precedence.
 *
 * @param p Parser state
 * @return AST node for the expression, or NULL on error
 */
static ASTNode *parse_expression(Parser *p) {
  return parse_expression_prec(p, 1); // Start with minimum precedence
}

/**
 * @brief Parse a condition for if/while statements
 *
 * Conditions are full expressions (can include comparisons and logical
 * operators).
 *
 * @param p Parser state
 * @return AST node for the condition, or NULL on error
 */
/**
 * @brief Parse a condition expression
 *
 * Parses a condition for if/while statements. Currently delegates to
 * parse_expression as the expression parser handles comparisons with "is".
 *
 * @param p Parser state
 * @return AST node for the condition, or NULL on error
 */
static ASTNode *parse_condition(Parser *p) {
  // Parse as a full expression - the expression parser now handles comparisons
  // with "is"
  return parse_expression(p);
}

static const char *parser_find_type_alias(const Parser *p, const char *name) {
  if (!p || !name) {
    return NULL;
  }
  for (size_t i = 0; i < p->type_alias_count; i++) {
    if (p->type_alias_names[i] &&
        strcmp(p->type_alias_names[i], name) == 0) {
      return p->type_alias_targets[i];
    }
  }
  return NULL;
}

static bool parser_is_reserved_type_name(const char *name) {
  if (!name) {
    return true;
  }
  return strcmp(name, "number") == 0 || strcmp(name, "string") == 0 ||
         strcmp(name, "boolean") == 0 || strcmp(name, "bool") == 0 ||
         strcmp(name, "null") == 0 || strcmp(name, "list") == 0 ||
         strcmp(name, "map") == 0 || strcmp(name, "range") == 0 ||
         strcmp(name, "tuple") == 0 || strcmp(name, "function") == 0 ||
         strcmp(name, "channel") == 0;
}

static bool parser_add_type_alias(Parser *p, const char *name,
                                  const char *target_type) {
  if (!p || !name || !target_type) {
    return false;
  }

  if (parser_is_reserved_type_name(name)) {
    parser_set_error(p, "Type alias name cannot shadow built-in type names");
    return false;
  }

  if (parser_find_type_alias(p, name) != NULL) {
    parser_set_error(p, "Type alias already defined");
    return false;
  }

  if (p->type_alias_count >= p->type_alias_capacity) {
    size_t new_capacity = p->type_alias_capacity == 0 ? 8 : p->type_alias_capacity * 2;
    char **new_names =
        realloc(p->type_alias_names, sizeof(char *) * new_capacity);
    if (!new_names) {
      parser_set_error(p, "Failed to allocate type alias table");
      return false;
    }
    p->type_alias_names = new_names;

    char **new_targets =
        realloc(p->type_alias_targets, sizeof(char *) * new_capacity);
    if (!new_targets) {
      parser_set_error(p, "Failed to allocate type alias table");
      return false;
    }
    p->type_alias_targets = new_targets;
    p->type_alias_capacity = new_capacity;
  }

  char *name_copy = strdup(name);
  char *target_copy = strdup(target_type);
  if (!name_copy || !target_copy) {
    free(name_copy);
    free(target_copy);
    parser_set_error(p, "Failed to allocate type alias");
    return false;
  }

  p->type_alias_names[p->type_alias_count] = name_copy;
  p->type_alias_targets[p->type_alias_count] = target_copy;
  p->type_alias_count++;
  return true;
}

static bool type_builder_append(char **buf, size_t *len, size_t *cap,
                                const char *text) {
  if (!buf || !len || !cap || !text) {
    return false;
  }

  size_t add_len = strlen(text);
  if (*len + add_len + 1 > *cap) {
    size_t new_cap = *cap == 0 ? 64 : *cap;
    while (*len + add_len + 1 > new_cap) {
      new_cap *= 2;
    }
    char *new_buf = realloc(*buf, new_cap);
    if (!new_buf) {
      return false;
    }
    *buf = new_buf;
    *cap = new_cap;
  }

  memcpy(*buf + *len, text, add_len);
  *len += add_len;
  (*buf)[*len] = '\0';
  return true;
}

static bool token_is_type_identifier(const Token *tok) {
  if (!tok) {
    return false;
  }

  switch (tok->type) {
  case TOK_NAME:
  case TOK_LIST:
  case TOK_MAP:
  case TOK_RANGE:
  case TOK_FUNCTION:
  case TOK_NULL:
    return true;
  default:
    return false;
  }
}

static const char *token_type_identifier_text(const Token *tok) {
  if (!tok) {
    return NULL;
  }

  switch (tok->type) {
  case TOK_NAME:
    return tok->text;
  case TOK_LIST:
    return "list";
  case TOK_MAP:
    return "map";
  case TOK_RANGE:
    return "range";
  case TOK_FUNCTION:
    return "function";
  case TOK_NULL:
    return "null";
  default:
    return NULL;
  }
}

static char *parse_type_primary(Parser *p) {
  Token *tok = peek(p, 0);
  if (!tok || !token_is_type_identifier(tok)) {
    parser_set_error(p, "Expected type name in type annotation");
    return NULL;
  }

  // Special shape syntax for map aliases:
  // type Point to map x: number, y: number
  if (tok->type == TOK_MAP) {
    consume_any(p); // consume "map"

    Token *next = peek(p, 0);
    Token *next2 = peek(p, 1);
    bool is_shape =
        next && next2 && next->type == TOK_NAME && next2->type == TOK_COLON;
    if (is_shape) {
      char *buf = NULL;
      size_t len = 0, cap = 0;
      if (!type_builder_append(&buf, &len, &cap, "map{")) {
        free(buf);
        parser_set_error(p, "Failed to allocate map type shape");
        return NULL;
      }

      bool first_field = true;
      while (true) {
        Token *field_tok = consume(p, TOK_NAME);
        if (!field_tok) {
          free(buf);
          return NULL;
        }
        if (!consume(p, TOK_COLON)) {
          free(buf);
          return NULL;
        }

        char *field_type = parse_type_expression(p);
        if (!field_type) {
          free(buf);
          return NULL;
        }

        if (!first_field &&
            !type_builder_append(&buf, &len, &cap, ",")) {
          free(buf);
          free(field_type);
          parser_set_error(p, "Failed to allocate map type shape");
          return NULL;
        }
        first_field = false;

        if (!type_builder_append(&buf, &len, &cap, field_tok->text) ||
            !type_builder_append(&buf, &len, &cap, ":") ||
            !type_builder_append(&buf, &len, &cap, field_type)) {
          free(buf);
          free(field_type);
          parser_set_error(p, "Failed to allocate map type shape");
          return NULL;
        }
        free(field_type);

        Token *comma = peek(p, 0);
        if (!comma || comma->type != TOK_COMMA) {
          break;
        }
        consume_any(p);
      }

      if (!type_builder_append(&buf, &len, &cap, "}")) {
        free(buf);
        parser_set_error(p, "Failed to allocate map type shape");
        return NULL;
      }

      return buf;
    }

    // Parse generic map<K, V> if present.
    next = peek(p, 0);
    if (next && next->type == TOK_LANGLE) {
      consume_any(p); // consume '<'

      char *key_type = parse_type_expression(p);
      if (!key_type) {
        return NULL;
      }

      if (!consume(p, TOK_COMMA)) {
        free(key_type);
        return NULL;
      }

      char *value_type = parse_type_expression(p);
      if (!value_type) {
        free(key_type);
        return NULL;
      }

      if (!consume(p, TOK_RANGLE)) {
        free(key_type);
        free(value_type);
        return NULL;
      }

      size_t out_len = strlen("map<,>") + strlen(key_type) + strlen(value_type) + 1;
      char *out = malloc(out_len);
      if (!out) {
        free(key_type);
        free(value_type);
        parser_set_error(p, "Failed to allocate generic map type");
        return NULL;
      }
      snprintf(out, out_len, "map<%s,%s>", key_type, value_type);
      free(key_type);
      free(value_type);
      return out;
    }

    return strdup("map");
  }

  consume_any(p);
  const char *base_text = token_type_identifier_text(tok);
  if (!base_text) {
    parser_set_error(p, "Expected type name in type annotation");
    return NULL;
  }

  // Parse generic list<T> and generic forms for named types.
  Token *next = peek(p, 0);
  if (next && next->type == TOK_LANGLE) {
    consume_any(p); // consume '<'

    char **generic_args = NULL;
    size_t arg_count = 0;
    size_t arg_cap = 0;

    while (true) {
      char *arg = parse_type_expression(p);
      if (!arg) {
        for (size_t i = 0; i < arg_count; i++) {
          free(generic_args[i]);
        }
        free(generic_args);
        return NULL;
      }

      if (arg_count >= arg_cap) {
        size_t new_cap = arg_cap == 0 ? 4 : arg_cap * 2;
        char **new_args = realloc(generic_args, sizeof(char *) * new_cap);
        if (!new_args) {
          for (size_t i = 0; i < arg_count; i++) {
            free(generic_args[i]);
          }
          free(generic_args);
          free(arg);
          parser_set_error(p, "Failed to allocate generic type arguments");
          return NULL;
        }
        generic_args = new_args;
        arg_cap = new_cap;
      }
      generic_args[arg_count++] = arg;

      Token *comma = peek(p, 0);
      if (!comma || comma->type != TOK_COMMA) {
        break;
      }
      consume_any(p);
    }

    if (!consume(p, TOK_RANGLE)) {
      for (size_t i = 0; i < arg_count; i++) {
        free(generic_args[i]);
      }
      free(generic_args);
      return NULL;
    }

    if (strcmp(base_text, "list") == 0 && arg_count != 1) {
      for (size_t i = 0; i < arg_count; i++) {
        free(generic_args[i]);
      }
      free(generic_args);
      parser_set_error(p, "Generic list type requires exactly one type argument");
      return NULL;
    }
    if (strcmp(base_text, "map") == 0 && arg_count != 2) {
      for (size_t i = 0; i < arg_count; i++) {
        free(generic_args[i]);
      }
      free(generic_args);
      parser_set_error(p, "Generic map type requires exactly two type arguments");
      return NULL;
    }

    char *buf = NULL;
    size_t len = 0, cap = 0;
    bool ok = type_builder_append(&buf, &len, &cap, base_text) &&
              type_builder_append(&buf, &len, &cap, "<");
    for (size_t i = 0; ok && i < arg_count; i++) {
      if (i > 0) {
        ok = type_builder_append(&buf, &len, &cap, ",");
      }
      if (ok) {
        ok = type_builder_append(&buf, &len, &cap, generic_args[i]);
      }
    }
    if (ok) {
      ok = type_builder_append(&buf, &len, &cap, ">");
    }

    for (size_t i = 0; i < arg_count; i++) {
      free(generic_args[i]);
    }
    free(generic_args);

    if (!ok) {
      free(buf);
      parser_set_error(p, "Failed to allocate generic type annotation");
      return NULL;
    }
    return buf;
  }

  if (tok->type == TOK_NAME) {
    const char *alias_target = parser_find_type_alias(p, base_text);
    if (alias_target) {
      return strdup(alias_target);
    }
  }

  return strdup(base_text);
}

static char *parse_type_expression(Parser *p) {
  char *left = parse_type_primary(p);
  if (!left) {
    return NULL;
  }

  while (peek(p, 0) && peek(p, 0)->type == TOK_OR) {
    consume_any(p); // consume 'or'

    char *right = parse_type_primary(p);
    if (!right) {
      free(left);
      return NULL;
    }

    size_t out_len =
        strlen(left) + strlen(" or ") + strlen(right) + 1;
    char *combined = malloc(out_len);
    if (!combined) {
      free(left);
      free(right);
      parser_set_error(p, "Failed to allocate union type annotation");
      return NULL;
    }
    snprintf(combined, out_len, "%s or %s", left, right);
    free(left);
    free(right);
    left = combined;
  }

  return left;
}

/**
 * @brief Parse an index assignment
 *
 * Parses: "let var at index to value"
 *
 * @param p Parser state
 * @param indent Indent level
 * @param name Variable name token
 * @return AST node for index assignment, or NULL on error
 */
static ASTNode *assignment_parse_index(Parser *p, int indent, Token *name) {
  Token *start_tok = name; // Use the name token as the starting position
  consume(p, TOK_AT);

  ASTNode *index = parse_expression(p);
  if (!index) {
    return NULL;
  }

  if (!consume(p, TOK_TO)) {
    ast_node_free(index);
    return NULL;
  }

  ASTNode *value = parse_expression(p);
  if (!value) {
    ast_node_free(index);
    return NULL;
  }

  if (!consume(p, TOK_NEWLINE)) {
    ast_node_free(index);
    ast_node_free(value);
    return NULL;
  }

  ASTNode *node = ast_node_new_checked(AST_ASSIGN_INDEX);
  if (!node) {
    ast_node_free(index);
    ast_node_free(value);
    return NULL;
  }
  ast_node_set_position(node, start_tok);
  node->indent = indent;

  // Create a variable AST node for the target
  ASTNode *target = ast_node_new_checked(AST_VAR);
  if (!target) {
    ast_node_free(index);
    ast_node_free(value);
    free(node);
    return NULL;
  }
  target->as.var_name = strdup(name->text);
  if (!target->as.var_name) {
    ast_node_free(index);
    ast_node_free(value);
    free(target);
    free(node);
    return NULL;
  }
  node->as.assign_index.target = target;
  node->as.assign_index.index = index;
  node->as.assign_index.value = value;

  return node;
}

/**
 * @brief Parse a regular assignment
 *
 * Parses: "set/let var to value [as type]"
 *
 * @param p Parser state
 * @param indent Indent level
 * @param name Variable name token
 * @param is_mutable Whether this is a mutable (let) assignment
 * @return AST node for assignment, or NULL on error
 */
static ASTNode *assignment_parse_regular(Parser *p, int indent, Token *name,
                                         bool is_mutable, Token *start_tok) {
  if (!consume(p, TOK_TO)) {
    return NULL;
  }

  ASTNode *value = parse_expression(p);
  if (!value) {
    return NULL;
  }

  // Optional type annotation: as <type>
  char *type_name = NULL;
  Token *next = peek(p, 0);
  if (next && next->type == TOK_AS) {
    consume(p, TOK_AS);
    type_name = parse_type_expression(p);
    if (!type_name) {
      ast_node_free(value);
      return NULL;
    }
  }

  // For multi-line expressions (like lambdas with blocks), the block's last
  // statement already consumed the trailing NEWLINE. In that case, we're now
  // at an INDENT token (start of next line) or EOF, which is also valid.
  next = peek(p, 0);
  if (next && next->type == TOK_NEWLINE) {
    consume(p, TOK_NEWLINE);
  } else if (!(next && (next->type == TOK_INDENT || next->type == TOK_EOF))) {
    // Neither NEWLINE, INDENT, nor EOF - this is an error
    parser_set_error(p, "Expected newline after assignment");
    ast_node_free(value);
    free(type_name);
    return NULL;
  }

  ASTNode *node = ast_node_new_checked(AST_ASSIGN);
  if (!node) {
    ast_node_free(value);
    free(type_name);
    return NULL;
  }
  ast_node_set_position(node, start_tok);
  node->indent = indent;
  node->as.assign.name = strdup(name->text);
  if (!node->as.assign.name) {
    ast_node_free(value);
    free(type_name);
    free(node);
    return NULL;
  }
  node->as.assign.value = value;
  node->as.assign.is_mutable = is_mutable;
  node->as.assign.type_name = type_name;

  return node;
}

/**
 * @brief Parse a variable assignment statement
 *
 * Handles: "set x to 10" (immutable) or "let x to 10" (mutable).
 * Supports optional type annotations: "set x to 10 as number".
 *
 * @param p Parser state
 * @param indent Indentation level of this statement
 * @return AST node for the assignment, or NULL on error
 */
/**
 * @brief Parse an assignment statement
 *
 * Parses: set/let var to value [as type] or set/let var at index to value
 * Handles both regular assignments and index assignments.
 * "set" creates immutable variables, "let" creates mutable variables.
 *
 * @param p Parser state
 * @param indent Indentation level of this statement
 * @return AST node for the assignment, or NULL on error
 */
static ASTNode *parse_assignment(Parser *p, int indent) {
  Token *first = peek(p, 0);
  bool is_mutable = (first->type == TOK_LET);
  Token *start_tok = NULL;

  // Consume 'set' or 'let'
  if (first->type == TOK_SET) {
    start_tok = consume(p, TOK_SET);
  } else if (first->type == TOK_LET) {
    start_tok = consume(p, TOK_LET);
  } else {
    return NULL;
  }
  if (!start_tok) {
    return NULL;
  }

  Token *name = consume(p, TOK_NAME);
  if (!name) {
    return NULL;
  }

  // Check if this is an index assignment: let var at index to value
  Token *at_token = peek(p, 0);
  if (at_token && at_token->type == TOK_AT) {
    return assignment_parse_index(p, indent, name);
  }

  // Check if this is an unpack assignment: set x, y to expr
  Token *comma_token = peek(p, 0);
  if (comma_token && comma_token->type == TOK_COMMA) {
    // Parse unpack assignment with multiple names
    char **names = malloc(sizeof(char *));
    if (!names) {
      return NULL;
    }
    names[0] = strdup(name->text);
    if (!names[0]) {
      free(names);
      return NULL;
    }
    size_t name_count = 1;
    size_t name_capacity = 1;

    // Collect additional names
    while (peek(p, 0) && peek(p, 0)->type == TOK_COMMA) {
      consume(p, TOK_COMMA);
      Token *next_name = consume(p, TOK_NAME);
      if (!next_name) {
        for (size_t i = 0; i < name_count; i++) {
          free(names[i]);
        }
        free(names);
        return NULL;
      }

      // Grow array if needed
      if (name_count >= name_capacity) {
        size_t new_capacity = name_capacity * 2;
        char **new_names = realloc(names, new_capacity * sizeof(char *));
        if (!new_names) {
          for (size_t i = 0; i < name_count; i++) {
            free(names[i]);
          }
          free(names);
          return NULL;
        }
        names = new_names;
        name_capacity = new_capacity;
      }

      names[name_count] = strdup(next_name->text);
      if (!names[name_count]) {
        for (size_t i = 0; i < name_count; i++) {
          free(names[i]);
        }
        free(names);
        return NULL;
      }
      name_count++;
    }

    // Expect 'to' keyword
    if (!consume(p, TOK_TO)) {
      for (size_t i = 0; i < name_count; i++) {
        free(names[i]);
      }
      free(names);
      return NULL;
    }

    // Parse the value expression (which should be a tuple or single value)
    ASTNode *value = parse_expression(p);
    if (!value) {
      for (size_t i = 0; i < name_count; i++) {
        free(names[i]);
      }
      free(names);
      return NULL;
    }

    // Check for additional values (tuple on RHS): set x, y to a, b
    Token *next = peek(p, 0);
    if (next && next->type == TOK_COMMA) {
      // Parse additional values into a tuple
      ASTNode **tuple_elements = malloc(sizeof(ASTNode *));
      if (!tuple_elements) {
        for (size_t i = 0; i < name_count; i++) {
          free(names[i]);
        }
        free(names);
        ast_node_free(value);
        return NULL;
      }
      tuple_elements[0] = value;
      size_t elem_count = 1;
      size_t elem_capacity = 1;

      while (peek(p, 0) && peek(p, 0)->type == TOK_COMMA) {
        consume(p, TOK_COMMA);
        ASTNode *additional = parse_expression(p);
        if (!additional) {
          for (size_t i = 0; i < elem_count; i++) {
            ast_node_free(tuple_elements[i]);
          }
          free(tuple_elements);
          for (size_t i = 0; i < name_count; i++) {
            free(names[i]);
          }
          free(names);
          return NULL;
        }

        // Grow array if needed
        if (elem_count >= elem_capacity) {
          size_t new_capacity = elem_capacity * 2;
          ASTNode **new_elements =
              realloc(tuple_elements, new_capacity * sizeof(ASTNode *));
          if (!new_elements) {
            ast_node_free(additional);
            for (size_t i = 0; i < elem_count; i++) {
              ast_node_free(tuple_elements[i]);
            }
            free(tuple_elements);
            for (size_t i = 0; i < name_count; i++) {
              free(names[i]);
            }
            free(names);
            return NULL;
          }
          tuple_elements = new_elements;
          elem_capacity = new_capacity;
        }

        tuple_elements[elem_count++] = additional;
      }

      // Create a tuple node for the RHS
      ASTNode *tuple_node = ast_node_new_checked(AST_TUPLE);
      if (!tuple_node) {
        for (size_t i = 0; i < elem_count; i++) {
          ast_node_free(tuple_elements[i]);
        }
        free(tuple_elements);
        for (size_t i = 0; i < name_count; i++) {
          free(names[i]);
        }
        free(names);
        return NULL;
      }
      tuple_node->as.tuple.elements = tuple_elements;
      tuple_node->as.tuple.element_count = elem_count;
      value = tuple_node;
    }

    // Expect newline
    next = peek(p, 0);
    if (next && next->type == TOK_NEWLINE) {
      consume(p, TOK_NEWLINE);
    } else if (!(next && (next->type == TOK_INDENT || next->type == TOK_EOF))) {
      for (size_t i = 0; i < name_count; i++) {
        free(names[i]);
      }
      free(names);
      ast_node_free(value);
      return NULL;
    }

    // Create unpack assign node
    ASTNode *node = ast_node_new_checked(AST_UNPACK_ASSIGN);
    if (!node) {
      for (size_t i = 0; i < name_count; i++) {
        free(names[i]);
      }
      free(names);
      ast_node_free(value);
      return NULL;
    }
    ast_node_set_position(node, start_tok);
    node->indent = indent;
    node->as.unpack_assign.names = names;
    node->as.unpack_assign.name_count = name_count;
    node->as.unpack_assign.value = value;
    node->as.unpack_assign.is_mutable = is_mutable;

    return node;
  }

  // Regular assignment: set/let var to value
  return assignment_parse_regular(p, indent, name, is_mutable, start_tok);
}

/**
 * @brief Parse a delete statement
 *
 * Parses: delete var at key
 * Deletes an element from a map or list at the specified key/index.
 *
 * @param p Parser state
 * @param indent Indentation level of this statement
 * @return AST node for the delete statement, or NULL on error
 */
static ASTNode *parse_delete(Parser *p, int indent) {
  Token *start_tok = consume(p, TOK_DELETE);
  if (!start_tok) {
    return NULL;
  }

  Token *name = consume(p, TOK_NAME);
  if (!name) {
    return NULL;
  }

  if (!consume(p, TOK_AT)) {
    return NULL;
  }

  ASTNode *key = parse_expression(p);
  if (!key) {
    return NULL;
  }

  if (!consume(p, TOK_NEWLINE)) {
    ast_node_free(key);
    return NULL;
  }

  ASTNode *node = ast_node_new_checked(AST_DELETE);
  if (!node) {
    ast_node_free(key);
    return NULL;
  }
  node->indent = indent;
  // Create a variable AST node for the target
  ASTNode *target = ast_node_new_checked(AST_VAR);
  if (!target) {
    ast_node_free(key);
    free(node);
    return NULL;
  }
  target->as.var_name = strdup(name->text);
  if (!target->as.var_name) {
    ast_node_free(key);
    free(target);
    free(node);
    return NULL;
  }
  node->as.delete_stmt.target = target;
  node->as.delete_stmt.key = key;

  return node;
}

/**
 * @brief Parse a raise statement
 *
 * Parses: raise ErrorType "message" or raise "message"
 * Raises an exception with an optional error type and message.
 *
 * @param p Parser state
 * @param indent Indentation level of this statement
 * @return AST node for the raise statement, or NULL on error
 */
static ASTNode *parse_raise(Parser *p, int indent) {
  Token *start_tok = consume(p, TOK_RAISE);
  if (!start_tok) {
    return NULL;
  }

  char *error_type = NULL;
  ASTNode *message = NULL;

  // Check what comes next - if it's a name, it could be error type or a
  // variable
  Token *next = peek(p, 0);
  if (next && next->type == TOK_NAME) {
    // Check if this is followed by a string or expression
    Token *after = peek(p, 1);
    if (after && (after->type == TOK_STRING || after->type == TOK_FSTRING)) {
      // Syntax: raise ErrorType "message"
      consume(p, TOK_NAME);
      error_type = strdup(next->text);
      if (!error_type) {
        return NULL;
      }
      message = parse_expression(p);
      if (!message) {
        free(error_type);
        return NULL;
      }
    } else {
      // Syntax: raise expression (error_type is NULL)
      message = parse_expression(p);
      if (!message) {
        return NULL;
      }
    }
  } else if (next && (next->type == TOK_STRING || next->type == TOK_FSTRING)) {
    // Syntax: raise "message" (no type specified)
    message = parse_expression(p);
    if (!message) {
      return NULL;
    }
  } else {
    // Error: expected error type or message
    return NULL;
  }

  if (!consume(p, TOK_NEWLINE)) {
    free(error_type);
    ast_node_free(message);
    return NULL;
  }

  ASTNode *node = ast_node_new_checked(AST_RAISE);
  if (!node) {
    free(error_type);
    ast_node_free(message);
    return NULL;
  }
  ast_node_set_position(node, start_tok);
  node->indent = indent;
  node->as.raise_stmt.error_type = error_type;
  node->as.raise_stmt.message = message;

  return node;
}

/**
 * @brief Parse a catch block in a try statement
 *
 * Parses: catch [ErrorType] [as var]:
 * Returns false on error (caller should cleanup try_node).
 *
 * @param p Parser state
 * @param indent Expected indent level
 * @param try_node The try statement node
 * @param catch_capacity Pointer to current catch blocks capacity (will be
 * updated)
 * @return true on success, false on error
 */
static bool try_parse_catch_block(Parser *p, int indent, ASTNode *try_node,
                                  size_t *catch_capacity) {
  consume_any(p); // consume INDENT
  consume(p, TOK_CATCH);

  char *error_type = NULL;
  char *catch_var = NULL;

  // Check if next token is a name (could be error type or variable)
  Token *name_tok = peek(p, 0);
  if (name_tok && name_tok->type == TOK_NAME) {
    consume_any(p); // consume name

    // Check if next is "as" - if so, this was an error type
    Token *after_name = peek(p, 0);
    if (after_name && after_name->type == TOK_AS) {
      // Syntax: catch ErrorType as var:
      error_type = strdup(name_tok->text);
      if (!error_type) {
        return false;
      }
      consume(p, TOK_AS);

      // Parse catch variable name
      Token *var_tok = consume(p, TOK_NAME);
      if (!var_tok) {
        free(error_type);
        return false;
      }
      catch_var = strdup(var_tok->text);
      if (!catch_var) {
        free(error_type);
        return false;
      }
    } else {
      // Syntax: catch var: (catch all errors)
      catch_var = strdup(name_tok->text);
      if (!catch_var) {
        return false;
      }
    }
  }

  if (!consume(p, TOK_COLON)) {
    free(error_type);
    free(catch_var);
    return false;
  }

  if (!consume(p, TOK_NEWLINE)) {
    free(error_type);
    free(catch_var);
    return false;
  }

  size_t catch_block_size = 0;
  ASTNode **catch_block = parse_block(p, indent, &catch_block_size);
  if (!catch_block) {
    free(error_type);
    free(catch_var);
    return false;
  }

  // Grow catch blocks array if needed
  if (!grow_array((void **)&try_node->as.try_stmt.catch_blocks,
                  try_node->as.try_stmt.catch_block_count, catch_capacity,
                  sizeof(try_node->as.try_stmt.catch_blocks[0]))) {
    free(error_type);
    free(catch_var);
    for (size_t i = 0; i < catch_block_size; i++) {
      ast_node_free(catch_block[i]);
    }
    free(catch_block);
    return false;
  }

  // Add catch block to array
  size_t idx = try_node->as.try_stmt.catch_block_count++;
  try_node->as.try_stmt.catch_blocks[idx].error_type = error_type;
  try_node->as.try_stmt.catch_blocks[idx].catch_var = catch_var;
  try_node->as.try_stmt.catch_blocks[idx].catch_block = catch_block;
  try_node->as.try_stmt.catch_blocks[idx].catch_block_size = catch_block_size;

  return true;
}

/**
 * @brief Parse a finally block in a try statement
 *
 * Parses: finally:
 * Returns false on error (caller should cleanup try_node).
 *
 * @param p Parser state
 * @param indent Expected indent level
 * @param try_node The try statement node
 * @return true on success, false on error
 */
static bool try_parse_finally_block(Parser *p, int indent, ASTNode *try_node) {
  consume_any(p); // consume INDENT
  consume(p, TOK_FINALLY);

  if (!consume(p, TOK_COLON)) {
    return false;
  }

  if (!consume(p, TOK_NEWLINE)) {
    return false;
  }

  size_t finally_block_size = 0;
  ASTNode **finally_block = parse_block(p, indent, &finally_block_size);
  if (!finally_block) {
    return false;
  }

  try_node->as.try_stmt.finally_block = finally_block;
  try_node->as.try_stmt.finally_block_size = finally_block_size;

  return true;
}

// Parse try/catch/finally statement
/**
 * @brief Parse a try/catch/finally statement
 *
 * Parses: try: ... [catch [ErrorType] [as var]: ...] ... [finally: ...]
 * Handles exception handling with optional catch blocks and finally block.
 *
 * @param p Parser state
 * @param indent Indentation level of this statement
 * @return AST node for the try statement, or NULL on error
 */
static ASTNode *parse_try(Parser *p, int indent) {
  Token *start_tok = consume(p, TOK_TRY);
  if (!start_tok) {
    return NULL;
  }

  if (!consume(p, TOK_COLON)) {
    return NULL;
  }

  if (!consume(p, TOK_NEWLINE)) {
    return NULL;
  }

  // Parse try block
  size_t try_block_size = 0;
  ASTNode **try_block = parse_block(p, indent, &try_block_size);
  if (!try_block) {
    return NULL;
  }

  ASTNode *node = ast_node_new_checked(AST_TRY);
  if (!node) {
    // Cleanup try_block
    for (size_t i = 0; i < try_block_size; i++) {
      ast_node_free(try_block[i]);
    }
    free(try_block);
    return NULL;
  }
  ast_node_set_position(node, start_tok);
  node->indent = indent;
  node->as.try_stmt.try_block = try_block;
  node->as.try_stmt.try_block_size = try_block_size;
  node->as.try_stmt.catch_blocks = NULL;
  node->as.try_stmt.catch_block_count = 0;
  node->as.try_stmt.finally_block = NULL;
  node->as.try_stmt.finally_block_size = 0;

  size_t catch_capacity = INITIAL_ARRAY_CAPACITY;
  node->as.try_stmt.catch_blocks =
      malloc(sizeof(node->as.try_stmt.catch_blocks[0]) * catch_capacity);
  if (!node->as.try_stmt.catch_blocks) {
    ast_node_free(node);
    return NULL;
  }

  // Parse optional catch and finally blocks
  while (p->pos < p->tokens->count) {
    Token *tok = peek(p, 0);
    if (!tok || tok->type != TOK_INDENT) {
      break;
    }

    int next_indent = tok->indent_level;
    if (next_indent != indent) {
      break;
    }

    Token *next_tok = peek(p, 1);
    if (!next_tok) {
      break;
    }

    if (next_tok->type == TOK_CATCH) {
      if (!try_parse_catch_block(p, indent, node, &catch_capacity)) {
        ast_node_free(node);
        return NULL;
      }
    } else if (next_tok->type == TOK_FINALLY) {
      if (!try_parse_finally_block(p, indent, node)) {
        ast_node_free(node);
        return NULL;
      }
      // Finally is typically last, but we'll continue to check for more blocks
    } else {
      // Not catch or finally, stop parsing
      break;
    }
  }

  return node;
}

/**
 * @brief Parse a print statement
 *
 * Parses: print expression
 * Prints the value of an expression.
 *
 * @param p Parser state
 * @param indent Indentation level of this statement
 * @return AST node for the print statement, or NULL on error
 */
static ASTNode *parse_print(Parser *p, int indent) {
  Token *start_tok = consume(p, TOK_PRINT);
  if (!start_tok) {
    return NULL;
  }

  ASTNode *value = parse_expression(p);
  if (!value) {
    return NULL;
  }

  if (!consume(p, TOK_NEWLINE)) {
    ast_node_free(value);
    return NULL;
  }

  ASTNode *node = ast_node_new_checked(AST_PRINT);
  if (!node) {
    ast_node_free(value);
    return NULL;
  }
  ast_node_set_position(node, start_tok);
  node->indent = indent;
  node->as.print.value = value;

  return node;
}

/**
 * @brief Parse a debug statement
 *
 * Parses: debug expression[, expression2, ...]
 * Emits debug output for one or more expressions.
 *
 * @param p Parser state
 * @param indent Indentation level of this statement
 * @return AST node for the debug statement, or NULL on error
 */
static ASTNode *parse_debug(Parser *p, int indent) {
  Token *start_tok = consume(p, TOK_DEBUG);
  if (!start_tok) {
    return NULL;
  }

  ASTNode *first_value = parse_expression(p);
  if (!first_value) {
    return NULL;
  }

  ASTNode **values = malloc(sizeof(ASTNode *));
  if (!values) {
    ast_node_free(first_value);
    return NULL;
  }
  values[0] = first_value;
  size_t value_count = 1;
  size_t value_capacity = 1;

  Token *next = peek(p, 0);
  while (next && next->type == TOK_COMMA) {
    consume(p, TOK_COMMA);

    ASTNode *additional_value = parse_expression(p);
    if (!additional_value) {
      for (size_t i = 0; i < value_count; i++) {
        ast_node_free(values[i]);
      }
      free(values);
      return NULL;
    }

    if (value_count >= value_capacity) {
      size_t new_capacity = value_capacity * 2;
      ASTNode **new_values = realloc(values, new_capacity * sizeof(ASTNode *));
      if (!new_values) {
        ast_node_free(additional_value);
        for (size_t i = 0; i < value_count; i++) {
          ast_node_free(values[i]);
        }
        free(values);
        return NULL;
      }
      values = new_values;
      value_capacity = new_capacity;
    }

    values[value_count++] = additional_value;
    next = peek(p, 0);
  }

  if (!consume(p, TOK_NEWLINE)) {
    for (size_t i = 0; i < value_count; i++) {
      ast_node_free(values[i]);
    }
    free(values);
    return NULL;
  }

  ASTNode *node = ast_node_new_checked(AST_DEBUG);
  if (!node) {
    for (size_t i = 0; i < value_count; i++) {
      ast_node_free(values[i]);
    }
    free(values);
    return NULL;
  }
  ast_node_set_position(node, start_tok);
  node->indent = indent;
  node->as.debug_stmt.values = values;
  node->as.debug_stmt.value_count = value_count;

  return node;
}

/**
 * @brief Parse a block of indented statements
 *
 * Collects all statements with indentation greater than parent_indent.
 * Used for if/for/while bodies and function bodies.
 *
 * @param p Parser state
 * @param parent_indent Indentation level of the parent statement
 * @param block_size Output parameter for number of statements in block
 * @return Array of AST nodes, or NULL on error
 */
static ASTNode **parse_block(Parser *p, int parent_indent, size_t *block_size) {
  // Check recursion depth
  if (!check_recursion_depth(p)) {
    return NULL;
  }

  if (block_size) {
    *block_size = 0;
  }

  size_t capacity =
      INITIAL_ARRAY_CAPACITY * 2; // Larger initial capacity for blocks
  size_t count = 0;
  ASTNode **block = malloc(sizeof(ASTNode *) * capacity);
  if (!block) {
    fprintf(stderr, "Parser failed to allocate block statements\n");
    decrement_recursion_depth(p);
    return NULL;
  }

  while (p->pos < p->tokens->count) {
    Token *tok = peek(p, 0);
    if (!tok || tok->type != TOK_INDENT) {
      break;
    }

    int next_indent = tok->indent_level;
    if (next_indent <= parent_indent) {
      break;
    }

    // Parse statement (we'll implement a full parse_statement later)
    consume_any(p); // consume INDENT

    tok = peek(p, 0);
    if (!tok) {
      break;
    }

    ASTNode *stmt = NULL;
    if (tok->type == TOK_SET || tok->type == TOK_LET) {
      stmt = parse_assignment(p, next_indent);
    } else if (tok->type == TOK_PRINT) {
      stmt = parse_print(p, next_indent);
    } else if (tok->type == TOK_DEBUG) {
      stmt = parse_debug(p, next_indent);
    } else if (tok->type == TOK_IF) {
      stmt = parse_if(p, next_indent);
    } else if (tok->type == TOK_FOR) {
      stmt = parse_for(p, next_indent);
    } else if (tok->type == TOK_WHILE) {
      stmt = parse_while(p, next_indent);
    } else if (tok->type == TOK_FUNCTION) {
      stmt = parse_function(p, next_indent);
    } else if (tok->type == TOK_CALL) {
      stmt = parse_call(p, next_indent);
    } else if (tok->type == TOK_RETURN) {
      stmt = parse_return(p, next_indent);
    } else if (tok->type == TOK_IMPORT) {
      stmt = parse_import(p, next_indent);
    } else if (tok->type == TOK_BREAK) {
      stmt = parse_break(p, next_indent);
    } else if (tok->type == TOK_CONTINUE) {
      stmt = parse_continue(p, next_indent);
    } else if (tok->type == TOK_DELETE) {
      stmt = parse_delete(p, next_indent);
    } else if (tok->type == TOK_TRY) {
      stmt = parse_try(p, next_indent);
    } else if (tok->type == TOK_RAISE) {
      stmt = parse_raise(p, next_indent);
    } else if (tok->type == TOK_MATCH) {
      stmt = parse_match(p, next_indent);
    }

    if (!stmt) {
      // Parsing failed; free previously parsed statements.
      for (size_t i = 0; i < count; i++) {
        ast_node_free(block[i]);
      }
      free(block);
      if (block_size) {
        *block_size = 0;
      }
      decrement_recursion_depth(p);
      return NULL;
    }

    if (!grow_array((void **)&block, count, &capacity, sizeof(ASTNode *))) {
      fprintf(stderr, "Parser failed to grow block statements\n");
      for (size_t i = 0; i < count; i++) {
        ast_node_free(block[i]);
      }
      free(block);
      if (block_size) {
        *block_size = 0;
      }
      decrement_recursion_depth(p);
      return NULL;
    }
    block[count++] = stmt;
  }

  if (block_size) {
    *block_size = count;
  }
  decrement_recursion_depth(p);
  return block;
}

/**
 * @brief Parse an else-if block in an if statement
 *
 * Parses: else if condition:
 * Returns false on error (caller should cleanup if_node).
 *
 * @param p Parser state
 * @param indent Expected indent level
 * @param if_node The if statement node
 * @return true on success, false on error
 */
static bool if_parse_else_if(Parser *p, int indent, ASTNode *if_node) {
  consume_any(p); // consume INDENT
  consume(p, TOK_ELSE);
  consume(p, TOK_IF);

  ASTNode *else_if_condition = parse_condition(p);
  if (!else_if_condition) {
    return false;
  }

  if (!consume(p, TOK_COLON)) {
    ast_node_free(else_if_condition);
    return false;
  }

  if (!consume(p, TOK_NEWLINE)) {
    ast_node_free(else_if_condition);
    return false;
  }

  size_t else_if_block_size = 0;
  ASTNode **else_if_block = parse_block(p, indent, &else_if_block_size);
  if (!else_if_block) {
    ast_node_free(else_if_condition);
    return false;
  }

  // Grow arrays using all-or-nothing allocation to avoid partial realloc
  // failures leaving moved pointers behind.
  size_t old_count = if_node->as.if_stmt.else_if_count;
  size_t new_count = if_node->as.if_stmt.else_if_count + 1;
  ASTNode **new_conditions = malloc(sizeof(ASTNode *) * new_count);
  ASTNode ***new_blocks = malloc(sizeof(ASTNode **) * new_count);
  size_t *new_block_sizes = malloc(sizeof(size_t) * new_count);

  if (!new_conditions || !new_blocks || !new_block_sizes) {
    free(new_conditions);
    free(new_blocks);
    free(new_block_sizes);
    ast_node_free(else_if_condition);
    for (size_t i = 0; i < else_if_block_size; i++) {
      ast_node_free(else_if_block[i]);
    }
    free(else_if_block);
    return false;
  }

  if (old_count > 0) {
    memcpy(new_conditions, if_node->as.if_stmt.else_if_conditions,
           sizeof(ASTNode *) * old_count);
    memcpy(new_blocks, if_node->as.if_stmt.else_if_blocks,
           sizeof(ASTNode **) * old_count);
    memcpy(new_block_sizes, if_node->as.if_stmt.else_if_block_sizes,
           sizeof(size_t) * old_count);
  }

  new_conditions[new_count - 1] = else_if_condition;
  new_blocks[new_count - 1] = else_if_block;
  new_block_sizes[new_count - 1] = else_if_block_size;

  free(if_node->as.if_stmt.else_if_conditions);
  free(if_node->as.if_stmt.else_if_blocks);
  free(if_node->as.if_stmt.else_if_block_sizes);
  if_node->as.if_stmt.else_if_conditions = new_conditions;
  if_node->as.if_stmt.else_if_blocks = new_blocks;
  if_node->as.if_stmt.else_if_block_sizes = new_block_sizes;
  if_node->as.if_stmt.else_if_count = new_count;

  return true;
}

/**
 * @brief Parse an else block in an if statement
 *
 * Parses: else:
 * Returns false on error (caller should cleanup if_node).
 *
 * @param p Parser state
 * @param indent Expected indent level
 * @param if_node The if statement node
 * @return true on success, false on error
 */
static bool if_parse_else(Parser *p, int indent, ASTNode *if_node) {
  consume_any(p); // consume INDENT
  consume(p, TOK_ELSE);

  if (!consume(p, TOK_COLON)) {
    return false;
  }

  if (!consume(p, TOK_NEWLINE)) {
    return false;
  }

  size_t else_block_size = 0;
  ASTNode **else_block = parse_block(p, indent, &else_block_size);
  if (!else_block) {
    return false;
  }

  if_node->as.if_stmt.else_block = else_block;
  if_node->as.if_stmt.else_block_size = else_block_size;

  return true;
}

/**
 * @brief Parse an if statement
 *
 * Parses: if condition: ... [else if condition: ...] [else: ...]
 * Handles if statements with optional else-if chains and else blocks.
 *
 * @param p Parser state
 * @param indent Indentation level of this statement
 * @return AST node for the if statement, or NULL on error
 */
static ASTNode *parse_if(Parser *p, int indent) {
  Token *start_tok = consume(p, TOK_IF);
  if (!start_tok) {
    return NULL;
  }

  ASTNode *condition = parse_condition(p);
  if (!condition) {
    return NULL;
  }

  if (!consume(p, TOK_COLON)) {
    ast_node_free(condition);
    return NULL;
  }

  if (!consume(p, TOK_NEWLINE)) {
    ast_node_free(condition);
    return NULL;
  }

  size_t block_size = 0;
  ASTNode **block = parse_block(p, indent, &block_size);
  if (!block) {
    ast_node_free(condition);
    return NULL;
  }

  ASTNode *node = ast_node_new_checked(AST_IF);
  if (!node) {
    ast_node_free(condition);
    // Cleanup block
    for (size_t i = 0; i < block_size; i++) {
      ast_node_free(block[i]);
    }
    free(block);
    return NULL;
  }
  ast_node_set_position(node, start_tok);
  node->indent = indent;
  node->as.if_stmt.condition = condition;
  node->as.if_stmt.block = block;
  node->as.if_stmt.block_size = block_size;
  node->as.if_stmt.else_if_conditions = NULL;
  node->as.if_stmt.else_if_blocks = NULL;
  node->as.if_stmt.else_if_block_sizes = NULL;
  node->as.if_stmt.else_if_count = 0;
  node->as.if_stmt.else_block = NULL;
  node->as.if_stmt.else_block_size = 0;

  // Parse else-if chains
  while (p->pos < p->tokens->count) {
    Token *tok = peek(p, 0);
    if (!tok || tok->type != TOK_INDENT) {
      break;
    }

    int next_indent = tok->indent_level;
    if (next_indent != indent) {
      break;
    }

    // Check if next token is else
    Token *next_tok = peek(p, 1);
    if (!next_tok) {
      break;
    }

    if (next_tok->type == TOK_ELSE) {
      // Check if it's else-if or just else
      Token *after_else = peek(p, 2);
      if (after_else && after_else->type == TOK_IF) {
        // It's else-if
        if (!if_parse_else_if(p, indent, node)) {
          ast_node_free(node);
          return NULL;
        }
      } else {
        // It's just else
        if (!if_parse_else(p, indent, node)) {
          ast_node_free(node);
          return NULL;
        }
        break; // else is always last
      }
    } else {
      break; // Not an else/else-if, we're done
    }
  }

  return node;
}

static bool match_add_case(ASTNode *node, ASTNode *pattern, ASTNode **block,
                           size_t block_size) {
  size_t new_count = node->as.match_stmt.case_count + 1;
  ASTNode **new_patterns =
      realloc(node->as.match_stmt.case_patterns, sizeof(ASTNode *) * new_count);
  ASTNode ***new_blocks =
      realloc(node->as.match_stmt.case_blocks, sizeof(ASTNode **) * new_count);
  size_t *new_sizes =
      realloc(node->as.match_stmt.case_block_sizes, sizeof(size_t) * new_count);

  if (!new_patterns || !new_blocks || !new_sizes) {
    if (new_patterns) {
      node->as.match_stmt.case_patterns = new_patterns;
    }
    if (new_blocks) {
      node->as.match_stmt.case_blocks = new_blocks;
    }
    if (new_sizes) {
      node->as.match_stmt.case_block_sizes = new_sizes;
    }
    return false;
  }

  node->as.match_stmt.case_patterns = new_patterns;
  node->as.match_stmt.case_blocks = new_blocks;
  node->as.match_stmt.case_block_sizes = new_sizes;
  node->as.match_stmt.case_patterns[new_count - 1] = pattern;
  node->as.match_stmt.case_blocks[new_count - 1] = block;
  node->as.match_stmt.case_block_sizes[new_count - 1] = block_size;
  node->as.match_stmt.case_count = new_count;
  return true;
}

static ASTNode *parse_match(Parser *p, int indent) {
  Token *start_tok = consume(p, TOK_MATCH);
  if (!start_tok) {
    return NULL;
  }

  ASTNode *value = parse_expression(p);
  if (!value) {
    return NULL;
  }

  if (!consume(p, TOK_COLON) || !consume(p, TOK_NEWLINE)) {
    ast_node_free(value);
    return NULL;
  }

  ASTNode *node = ast_node_new_checked(AST_MATCH);
  if (!node) {
    ast_node_free(value);
    return NULL;
  }
  ast_node_set_position(node, start_tok);
  node->indent = indent;
  node->as.match_stmt.value = value;
  node->as.match_stmt.case_patterns = NULL;
  node->as.match_stmt.case_blocks = NULL;
  node->as.match_stmt.case_block_sizes = NULL;
  node->as.match_stmt.case_count = 0;
  node->as.match_stmt.default_block = NULL;
  node->as.match_stmt.default_block_size = 0;
  int branch_indent = -1;

  while (p->pos < p->tokens->count) {
    Token *tok = peek(p, 0);
    if (!tok || tok->type != TOK_INDENT || tok->indent_level <= indent) {
      break;
    }

    if (branch_indent == -1) {
      branch_indent = tok->indent_level;
    }
    if (tok->indent_level != branch_indent) {
      break;
    }

    Token *branch_tok = peek(p, 1);
    if (!branch_tok) {
      ast_node_free(node);
      return NULL;
    }

    if (branch_tok->type != TOK_CASE && branch_tok->type != TOK_DEFAULT) {
      break;
    }

    consume_any(p); // consume branch INDENT
    branch_tok = peek(p, 0);

    if (branch_tok->type == TOK_CASE) {
      if (node->as.match_stmt.default_block) {
        parser_set_error(p, "case blocks cannot appear after default");
        ast_node_free(node);
        return NULL;
      }

      consume_any(p); // consume CASE
      ASTNode *pattern = parse_expression(p);
      if (!pattern) {
        ast_node_free(node);
        return NULL;
      }

      if (!consume(p, TOK_COLON) || !consume(p, TOK_NEWLINE)) {
        ast_node_free(pattern);
        ast_node_free(node);
        return NULL;
      }

      size_t block_size = 0;
      ASTNode **block = parse_block(p, branch_indent, &block_size);
      if (!block) {
        ast_node_free(pattern);
        ast_node_free(node);
        return NULL;
      }

      if (!match_add_case(node, pattern, block, block_size)) {
        parser_set_error(p, "Failed to allocate match case arrays");
        ast_node_free(pattern);
        for (size_t i = 0; i < block_size; i++) {
          ast_node_free(block[i]);
        }
        free(block);
        ast_node_free(node);
        return NULL;
      }
    } else if (branch_tok->type == TOK_DEFAULT) {
      if (node->as.match_stmt.default_block) {
        parser_set_error(p, "match statement can only contain one default block");
        ast_node_free(node);
        return NULL;
      }

      consume_any(p); // consume DEFAULT
      if (!consume(p, TOK_COLON) || !consume(p, TOK_NEWLINE)) {
        ast_node_free(node);
        return NULL;
      }

      size_t block_size = 0;
      ASTNode **block = parse_block(p, branch_indent, &block_size);
      if (!block) {
        ast_node_free(node);
        return NULL;
      }

      node->as.match_stmt.default_block = block;
      node->as.match_stmt.default_block_size = block_size;
    } else {
      parser_set_error(p, "Expected case or default in match statement");
      ast_node_free(node);
      return NULL;
    }
  }

  if (node->as.match_stmt.case_count == 0 &&
      node->as.match_stmt.default_block == NULL) {
    parser_set_error(p, "match statement requires at least one case or default");
    ast_node_free(node);
    return NULL;
  }

  return node;
}

/**
 * @brief Parse range iteration in a for statement
 *
 * Parses: range start to end [by step]
 * Sets iterable to start, end to end, and step to step (or NULL).
 * Returns false on error.
 *
 * @param p Parser state
 * @param iterable Output parameter for start/iterable expression
 * @param end Output parameter for end expression
 * @param step Output parameter for step expression (NULL if not provided)
 * @return true on success, false on error
 */
static bool for_parse_range_iteration(Parser *p, ASTNode **iterable,
                                      ASTNode **end, ASTNode **step) {
  consume_any(p); // consume TOK_RANGE

  ASTNode *start = parse_expression(p);
  if (!start) {
    return false;
  }

  if (!consume(p, TOK_TO)) {
    ast_node_free(start);
    return false;
  }

  *end = parse_expression(p);
  if (!*end) {
    ast_node_free(start);
    return false;
  }
  *iterable = start; // For range, iterable is the start value

  // Check for optional "by step" clause
  Token *after_end = peek(p, 0);
  if (after_end && after_end->type == TOK_BY) {
    consume_any(p); // consume TOK_BY
    *step = parse_expression(p);
    if (!*step) {
      ast_node_free(start);
      ast_node_free(*end);
      return false;
    }
  } else {
    *step = NULL;
  }

  return true;
}

/**
 * @brief Cleanup resources allocated during for statement parsing
 *
 * Frees iterable, end, step expressions and the block array.
 *
 * @param iterable Iterable expression (may be NULL)
 * @param end End expression (may be NULL)
 * @param step Step expression (may be NULL)
 * @param block Block array (may be NULL)
 * @param block_size Number of statements in block
 */
static void for_cleanup_resources(ASTNode *iterable, ASTNode *end,
                                  ASTNode *step, ASTNode **block,
                                  size_t block_size) {
  if (iterable) {
    ast_node_free(iterable);
  }
  if (end) {
    ast_node_free(end);
  }
  if (step) {
    ast_node_free(step);
  }
  if (block) {
    for (size_t i = 0; i < block_size; i++) {
      ast_node_free(block[i]);
    }
    free(block);
  }
}

/**
 * @brief Parse a for statement
 *
 * Parses: for var in iterable: ... or for var in range start to end [by step]:
 * ... Handles both list iteration and range iteration.
 *
 * @param p Parser state
 * @param indent Indentation level of this statement
 * @return AST node for the for statement, or NULL on error
 */
static ASTNode *parse_for(Parser *p, int indent) {
  Token *start_tok = consume(p, TOK_FOR);
  if (!start_tok) {
    return NULL;
  }

  Token *var = consume(p, TOK_NAME);
  if (!var) {
    return NULL;
  }

  if (!consume(p, TOK_IN)) {
    return NULL;
  }

  Token *next = peek(p, 0);
  if (!next) {
    return NULL;
  }

  ASTNode *iterable = NULL;
  ASTNode *end = NULL;
  ASTNode *step = NULL;
  bool is_range = false;

  if (next->type == TOK_RANGE) {
    // Range iteration: for i in range start to end [by step]
    is_range = true;
    if (!for_parse_range_iteration(p, &iterable, &end, &step)) {
      return NULL;
    }
  } else {
    // List iteration: for item in list_expr
    is_range = false;
    iterable = parse_expression(p);
    if (!iterable) {
      return NULL;
    }
  }

  if (!consume(p, TOK_COLON)) {
    for_cleanup_resources(iterable, end, step, NULL, 0);
    return NULL;
  }

  if (!consume(p, TOK_NEWLINE)) {
    for_cleanup_resources(iterable, end, step, NULL, 0);
    return NULL;
  }

  size_t block_size = 0;
  ASTNode **block = parse_block(p, indent, &block_size);
  if (!block) {
    for_cleanup_resources(iterable, end, step, NULL, 0);
    return NULL;
  }

  ASTNode *node = ast_node_new_checked(AST_FOR);
  if (!node) {
    for_cleanup_resources(iterable, end, step, block, block_size);
    return NULL;
  }
  ast_node_set_position(node, start_tok);
  node->indent = indent;
  node->as.for_stmt.var = strdup(var->text);
  if (!node->as.for_stmt.var) {
    for_cleanup_resources(iterable, end, step, block, block_size);
    free(node);
    return NULL;
  }
  node->as.for_stmt.iterable = iterable;
  node->as.for_stmt.is_range = is_range;
  node->as.for_stmt.end = end;
  node->as.for_stmt.step = step; // NULL means step=1
  node->as.for_stmt.block = block;
  node->as.for_stmt.block_size = block_size;

  return node;
}

/**
 * @brief Parse a while statement
 *
 * Parses: while condition: ...
 * Executes a block of code while a condition is true.
 *
 * @param p Parser state
 * @param indent Indentation level of this statement
 * @return AST node for the while statement, or NULL on error
 */
static ASTNode *parse_while(Parser *p, int indent) {
  Token *start_tok = consume(p, TOK_WHILE);
  if (!start_tok) {
    return NULL;
  }

  ASTNode *condition = parse_condition(p);
  if (!condition) {
    return NULL;
  }

  if (!consume(p, TOK_COLON)) {
    ast_node_free(condition);
    return NULL;
  }

  if (!consume(p, TOK_NEWLINE)) {
    ast_node_free(condition);
    return NULL;
  }

  size_t block_size = 0;
  ASTNode **block = parse_block(p, indent, &block_size);
  if (!block) {
    ast_node_free(condition);
    return NULL;
  }

  ASTNode *node = ast_node_new_checked(AST_WHILE);
  if (!node) {
    ast_node_free(condition);
    // Cleanup block
    for (size_t i = 0; i < block_size; i++) {
      ast_node_free(block[i]);
    }
    free(block);
    return NULL;
  }
  ast_node_set_position(node, start_tok);
  node->indent = indent;
  node->as.while_stmt.condition = condition;
  node->as.while_stmt.block = block;
  node->as.while_stmt.block_size = block_size;

  return node;
}


/**
 * @brief Cleanup parsed parameters structure
 *
 * Frees all parameter names, default value expressions, and arrays.
 *
 * @param params ParsedParams structure to cleanup
 */
static void function_cleanup_parsed_params(ParsedParams *params) {
  if (!params) {
    return;
  }
  if (params->params) {
    for (size_t i = 0; i < params->count; i++) {
      free(params->params[i]);
    }
    free(params->params);
  }
  if (params->defaults) {
    for (size_t i = 0; i < params->count; i++) {
      if (params->defaults[i]) {
        ast_node_free(params->defaults[i]);
      }
    }
    free(params->defaults);
  }
  params->params = NULL;
  params->defaults = NULL;
  params->count = 0;
  params->required_count = 0;
  params->has_variadic = false;
}

/**
 * @brief Extended parameter parsing with defaults and variadic support
 *
 * Parses parameter list with support for:
 * - Required parameters: param
 * - Parameters with defaults: param = expr
 * - Variadic parameters: ...param (must be last)
 *
 * Rules:
 * - Required params must come before params with defaults
 * - Variadic param must be last and cannot have a default
 * - Only one variadic param allowed
 *
 * @param p Parser state
 * @param result Output structure for parsed parameters
 * @return true on success, false on error
 */
static bool function_parse_parameters_ext(Parser *p, ParsedParams *result) {
  // Initialize result
  result->params = NULL;
  result->defaults = NULL;
  result->count = 0;
  result->required_count = 0;
  result->has_variadic = false;

  Token *tok = peek(p, 0);
  if (!tok || tok->type != TOK_WITH) {
    return true; // No parameters is valid
  }

  consume_any(p); // consume 'with'

  size_t capacity = INITIAL_ARRAY_CAPACITY;
  result->params = malloc(sizeof(char *) * capacity);
  result->defaults = malloc(sizeof(ASTNode *) * capacity);
  if (!result->params || !result->defaults) {
    free(result->params);
    free(result->defaults);
    result->params = NULL;
    result->defaults = NULL;
    parser_set_error(p, "Failed to allocate parameters array");
    return false;
  }

  bool seen_default = false; // Track if we've seen a param with default

  // Parse first parameter
  tok = peek(p, 0);

  // Check for variadic parameter
  bool is_variadic = false;
  if (tok && tok->type == TOK_ELLIPSIS) {
    consume_any(p); // consume '...'
    is_variadic = true;
    result->has_variadic = true;
  }

  Token *param = consume(p, TOK_NAME);
  if (!param) {
    function_cleanup_parsed_params(result);
    return false;
  }

  char *param_name = strdup(param->text);
  if (!param_name) {
    function_cleanup_parsed_params(result);
    parser_set_error(p, "Failed to allocate parameter name");
    return false;
  }
  result->params[result->count] = param_name;
  result->defaults[result->count] = NULL;
  result->count++;  // Increment now so cleanup will free param_name on error

  // Check for default value
  ASTNode *default_val = NULL;
  tok = peek(p, 0);
  if (tok && tok->type == TOK_EQUAL) {
    if (is_variadic) {
      function_cleanup_parsed_params(result);
      parser_set_error(p, "Variadic parameter cannot have a default value");
      return false;
    }
    consume_any(p); // consume '='
    default_val = parse_expression(p);
    if (!default_val) {
      function_cleanup_parsed_params(result);
      return false;
    }
    result->defaults[result->count - 1] = default_val;
    seen_default = true;
  } else if (!is_variadic) {
    result->required_count++;
  }

  // If first param was variadic, check that no more params follow
  if (is_variadic) {
    tok = peek(p, 0);
    if (tok && tok->type == TOK_COMMA) {
      function_cleanup_parsed_params(result);
      parser_set_error(p, "Variadic parameter must be the last parameter");
      return false;
    }
    return true;
  }

  // Parse remaining parameters
  while (peek(p, 0) && peek(p, 0)->type == TOK_COMMA) {
    consume_any(p); // consume ','

    // Grow arrays if needed
    if (result->count >= capacity) {
      size_t new_capacity = capacity * 2;
      char **new_params = realloc(result->params, sizeof(char *) * new_capacity);
      if (!new_params) {
        function_cleanup_parsed_params(result);
        parser_set_error(p, "Failed to grow parameters array");
        return false;
      }
      result->params = new_params;
      ASTNode **new_defaults = realloc(result->defaults, sizeof(ASTNode *) * new_capacity);
      if (!new_defaults) {
        function_cleanup_parsed_params(result);
        parser_set_error(p, "Failed to grow parameters array");
        return false;
      }
      result->defaults = new_defaults;
      capacity = new_capacity;
    }

    // Check for variadic parameter
    is_variadic = false;
    tok = peek(p, 0);
    if (tok && tok->type == TOK_ELLIPSIS) {
      if (result->has_variadic) {
        function_cleanup_parsed_params(result);
        parser_set_error(p, "Only one variadic parameter allowed");
        return false;
      }
      consume_any(p); // consume '...'
      is_variadic = true;
      result->has_variadic = true;
    }

    param = consume(p, TOK_NAME);
    if (!param) {
      function_cleanup_parsed_params(result);
      return false;
    }

    param_name = strdup(param->text);
    if (!param_name) {
      function_cleanup_parsed_params(result);
      parser_set_error(p, "Failed to allocate parameter name");
      return false;
    }
    result->params[result->count] = param_name;
    result->defaults[result->count] = NULL;
    result->count++;  // Increment now so cleanup will free param_name on error

    // Check for default value
    default_val = NULL;
    tok = peek(p, 0);
    if (tok && tok->type == TOK_EQUAL) {
      if (is_variadic) {
        function_cleanup_parsed_params(result);
        parser_set_error(p, "Variadic parameter cannot have a default value");
        return false;
      }
      consume_any(p); // consume '='
      default_val = parse_expression(p);
      if (!default_val) {
        function_cleanup_parsed_params(result);
        return false;
      }
      result->defaults[result->count - 1] = default_val;
      seen_default = true;
    } else if (!is_variadic) {
      // Required parameter - check ordering
      if (seen_default) {
        function_cleanup_parsed_params(result);
        parser_set_error(p, "Required parameter cannot follow parameter with default value");
        return false;
      }
      result->required_count++;
    }

    // If this param was variadic, no more params allowed
    if (is_variadic) {
      tok = peek(p, 0);
      if (tok && tok->type == TOK_COMMA) {
        function_cleanup_parsed_params(result);
        parser_set_error(p, "Variadic parameter must be the last parameter");
        return false;
      }
      break;
    }
  }

  return true;
}

/**
 * @brief Parse a function definition
 *
 * Parses: function name [with param1, param2, ...]: ...
 * Defines a function with an optional parameter list.
 *
 * @param p Parser state
 * @param indent Indentation level of this statement
 * @return AST node for the function definition, or NULL on error
 */
static ASTNode *parse_function(Parser *p, int indent) {
  Token *start_tok = consume(p, TOK_FUNCTION);
  if (!start_tok) {
    return NULL;
  }

  Token *name = consume(p, TOK_NAME);
  if (!name) {
    return NULL;
  }

  // Parse parameters with extended syntax (defaults, variadic)
  ParsedParams parsed_params;
  if (!function_parse_parameters_ext(p, &parsed_params)) {
    return NULL;
  }

  if (!consume(p, TOK_COLON)) {
    function_cleanup_parsed_params(&parsed_params);
    return NULL;
  }

  if (!consume(p, TOK_NEWLINE)) {
    function_cleanup_parsed_params(&parsed_params);
    return NULL;
  }

  size_t block_size = 0;
  ASTNode **block = parse_block(p, indent, &block_size);
  if (!block) {
    function_cleanup_parsed_params(&parsed_params);
    return NULL;
  }

  ASTNode *node = ast_node_new_checked(AST_FUNCTION);
  if (!node) {
    function_cleanup_parsed_params(&parsed_params);
    // Free block and its statements
    if (block) {
      for (size_t i = 0; i < block_size; i++) {
        ast_node_free(block[i]);
      }
      free(block);
    }
    return NULL;
  }
  ast_node_set_position(node, start_tok);
  node->indent = indent;
  node->as.function.name = strdup(name->text);
  if (!node->as.function.name) {
    function_cleanup_parsed_params(&parsed_params);
    // Free block and its statements
    if (block) {
      for (size_t i = 0; i < block_size; i++) {
        ast_node_free(block[i]);
      }
      free(block);
    }
    free(node);
    return NULL;
  }
  // Transfer ownership from parsed_params to node
  node->as.function.params = parsed_params.params;
  node->as.function.param_defaults = parsed_params.defaults;
  node->as.function.param_count = parsed_params.count;
  node->as.function.required_param_count = parsed_params.required_count;
  node->as.function.has_variadic = parsed_params.has_variadic;
  node->as.function.block = block;
  node->as.function.block_size = block_size;

  return node;
}

/**
 * @brief Parse anonymous function (lambda) expression
 *
 * Syntax:
 *   Single-line: function with x, y: return x plus y
 *   Multi-line:  function with x, y:
 *                    return x plus y
 *
 * @param p Parser state
 * @return AST node for the lambda, or NULL on error
 */
static ASTNode *parse_lambda(Parser *p) {
  Token *start_tok = consume(p, TOK_FUNCTION);
  if (!start_tok) {
    return NULL;
  }

  // Parse parameters with extended syntax (defaults, variadic)
  ParsedParams parsed_params;
  if (!function_parse_parameters_ext(p, &parsed_params)) {
    return NULL;
  }

  // Expect colon after parameters
  if (!consume(p, TOK_COLON)) {
    function_cleanup_parsed_params(&parsed_params);
    return NULL;
  }

  // Create the lambda node
  ASTNode *node = ast_node_new_checked(AST_LAMBDA);
  if (!node) {
    function_cleanup_parsed_params(&parsed_params);
    return NULL;
  }
  ast_node_set_position(node, start_tok);
  // Transfer ownership from parsed_params to node
  node->as.lambda.params = parsed_params.params;
  node->as.lambda.param_defaults = parsed_params.defaults;
  node->as.lambda.param_count = parsed_params.count;
  node->as.lambda.required_param_count = parsed_params.required_count;
  node->as.lambda.has_variadic = parsed_params.has_variadic;

  // Check if this is single-line or multi-line
  Token *next = peek(p, 0);
  if (next && next->type == TOK_NEWLINE) {
    // Multi-line lambda: parse block
    consume_any(p); // consume newline
    node->as.lambda.is_single_line = false;
    node->as.lambda.body_expr = NULL;

    size_t block_size = 0;
    ASTNode **block = parse_block(p, start_tok->indent_level, &block_size);
    if (!block || block_size == 0) {
      // Empty block is an error for lambdas
      if (block) {
        free(block);
      }
      parser_set_error(p, "Expected lambda body after colon");
      ast_node_free(node);
      return NULL;
    }
    node->as.lambda.block = block;
    node->as.lambda.block_size = block_size;
  } else {
    // Single-line lambda: parse expression
    node->as.lambda.is_single_line = true;
    node->as.lambda.block = NULL;
    node->as.lambda.block_size = 0;

    // For single-line, check for optional 'return' keyword
    next = peek(p, 0);
    if (next && next->type == TOK_RETURN) {
      consume_any(p); // consume "return"
    }

    // Parse the body expression
    node->as.lambda.body_expr = parse_expression(p);
    if (!node->as.lambda.body_expr) {
      ast_node_free(node);
      return NULL;
    }
  }

  return node;
}

/**
 * @brief Parse function call arguments
 *
 * Parses: "with arg1, arg2, arg3"
 * Returns false on error. On success, args array is allocated and populated.
 *
 * @param p Parser state
 * @param args Output parameter for arguments array
 * @param arg_count Output parameter for number of arguments
 * @param arg_capacity Output parameter for capacity of args array
 * @return true on success, false on error
 */
static bool call_parse_arguments(Parser *p, ASTNode ***args, char ***arg_names,
                                 size_t *arg_count, size_t *arg_capacity) {
  Token *tok = peek(p, 0);
  if (!tok || tok->type != TOK_WITH) {
    *args = NULL;
    *arg_names = NULL;
    *arg_count = 0;
    *arg_capacity = 0;
    return true; // No arguments is valid
  }

  consume_any(p);

  *arg_capacity = INITIAL_ARRAY_CAPACITY;
  *arg_count = 0;
  *args = malloc(sizeof(ASTNode *) * *arg_capacity);
  *arg_names = calloc(*arg_capacity, sizeof(char *));
  if (!*args || !*arg_names) {
    fprintf(stderr, "parse_call: failed to allocate argument arrays\n");
    free(*args);
    free(*arg_names);
    *args = NULL;
    *arg_names = NULL;
    return false;
  }

  bool seen_named_arg = false;

  // Parse first argument (may be positional or named)
  // Check for named argument: identifier followed by colon
  Token *name_tok = peek(p, 0);
  Token *colon_tok = peek(p, 1);
  if (name_tok && name_tok->type == TOK_NAME && colon_tok &&
      colon_tok->type == TOK_COLON) {
    // Named argument: name: value
    consume_any(p); // consume name
    consume_any(p); // consume colon
    seen_named_arg = true;
    (*arg_names)[0] = strdup(name_tok->text);
    if (!(*arg_names)[0]) {
      call_cleanup_arguments(*args, *arg_names, 0);
      *args = NULL;
      *arg_names = NULL;
      return false;
    }
  }

  ASTNode *arg = parse_expression(p);
  if (!arg) {
    call_cleanup_arguments(*args, *arg_names, 0);
    *args = NULL;
    *arg_names = NULL;
    return false;
  }
  (*args)[(*arg_count)++] = arg;

  while (peek(p, 0) && peek(p, 0)->type == TOK_COMMA) {
    consume_any(p);

    // Check for named argument
    char *arg_name = NULL;
    name_tok = peek(p, 0);
    colon_tok = peek(p, 1);
    if (name_tok && name_tok->type == TOK_NAME && colon_tok &&
        colon_tok->type == TOK_COLON) {
      // Named argument
      consume_any(p); // consume name
      consume_any(p); // consume colon
      arg_name = strdup(name_tok->text);
      if (!arg_name) {
        call_cleanup_arguments(*args, *arg_names, *arg_count);
        *args = NULL;
        *arg_names = NULL;
        return false;
      }
      seen_named_arg = true;
    } else if (seen_named_arg) {
      // Positional argument after named argument - error
      parser_set_error(p, "Positional argument cannot follow named argument");
      call_cleanup_arguments(*args, *arg_names, *arg_count);
      *args = NULL;
      *arg_names = NULL;
      return false;
    }

    arg = parse_expression(p);
    if (!arg) {
      free(arg_name);
      call_cleanup_arguments(*args, *arg_names, *arg_count);
      *args = NULL;
      *arg_names = NULL;
      return false;
    }

    // Grow arrays if needed
    if (*arg_count >= *arg_capacity) {
      size_t new_capacity = *arg_capacity * 2;
      ASTNode **new_args = realloc(*args, new_capacity * sizeof(ASTNode *));
      char **new_names = realloc(*arg_names, new_capacity * sizeof(char *));
      if (!new_args || !new_names) {
        fprintf(stderr, "parse_call: failed to grow argument arrays\n");
        free(arg_name);
        ast_node_free(arg);
        // Partial realloc recovery
        if (new_args)
          *args = new_args;
        if (new_names)
          *arg_names = new_names;
        call_cleanup_arguments(*args, *arg_names, *arg_count);
        *args = NULL;
        *arg_names = NULL;
        return false;
      }
      *args = new_args;
      *arg_names = new_names;
      // Initialize new slots to NULL
      for (size_t i = *arg_capacity; i < new_capacity; i++) {
        (*arg_names)[i] = NULL;
      }
      *arg_capacity = new_capacity;
    }

    (*args)[*arg_count] = arg;
    (*arg_names)[*arg_count] = arg_name;
    (*arg_count)++;
  }

  return true;
}

/**
 * @brief Cleanup function call arguments array
 *
 * Frees all argument AST nodes, argument names, and the arrays themselves.
 *
 * @param args Arguments array
 * @param arg_names Argument names array (parallel, may contain NULLs)
 * @param arg_count Number of arguments
 */
static void call_cleanup_arguments(ASTNode **args, char **arg_names,
                                   size_t arg_count) {
  if (args) {
    for (size_t i = 0; i < arg_count; i++) {
      ast_node_free(args[i]);
    }
    free(args);
  }
  if (arg_names) {
    for (size_t i = 0; i < arg_count; i++) {
      free(arg_names[i]);
    }
    free(arg_names);
  }
}

/**
 * @brief Parse a function call
 *
 * Parses: call name [with arg1, arg2, ...]
 * Can be used as a statement (indent >= 0, requires newline) or
 * as an expression (indent < 0, no newline required).
 *
 * @param p Parser state
 * @param indent Indentation level (>= 0 for statement, < 0 for expression)
 * @return AST node for the function call, or NULL on error
 */
static ASTNode *parse_call(Parser *p, int indent) {
  Token *start_tok = consume(p, TOK_CALL);
  if (!start_tok) {
    return NULL;
  }

  Token *name = peek(p, 0);
  if (!name || (name->type != TOK_NAME && name->type != TOK_MAP &&
                name->type != TOK_MATCH)) {
    parser_set_error(p, "Expected function name after 'call'");
    return NULL;
  }
  consume_any(p);

  // Preserve legacy qualified calls (`call math.sqrt with 9`) now that dots
  // are tokenized separately for postfix method syntax.
  size_t qualified_len = strlen(name->text);
  char *qualified_name = strdup(name->text);
  if (!qualified_name) {
    return NULL;
  }
  while (peek(p, 0) && peek(p, 0)->type == TOK_DOT) {
    consume_any(p);
    Token *part = peek(p, 0);
    if (!part || (part->type != TOK_NAME && part->type != TOK_MAP &&
                  part->type != TOK_MATCH)) {
      free(qualified_name);
      parser_set_error(p, "Expected function name after '.'");
      return NULL;
    }
    consume_any(p);
    size_t part_len = strlen(part->text);
    if (qualified_len > SIZE_MAX - part_len - 2) {
      free(qualified_name);
      parser_set_error(p, "Qualified function name is too long");
      return NULL;
    }
    char *grown = realloc(qualified_name, qualified_len + part_len + 2);
    if (!grown) {
      free(qualified_name);
      return NULL;
    }
    qualified_name = grown;
    qualified_name[qualified_len++] = '.';
    memcpy(qualified_name + qualified_len, part->text, part_len + 1);
    qualified_len += part_len;
  }

  // Parse arguments (including named arguments)
  size_t arg_capacity = 0;
  size_t arg_count = 0;
  ASTNode **args = NULL;
  char **arg_names = NULL;
  if (!call_parse_arguments(p, &args, &arg_names, &arg_count, &arg_capacity)) {
    free(qualified_name);
    return NULL;
  }

  // Only require newline if it's a statement (indent >= 0)
  if (indent >= 0) {
    if (!consume(p, TOK_NEWLINE)) {
      call_cleanup_arguments(args, arg_names, arg_count);
      free(qualified_name);
      return NULL;
    }
  }

  ASTNode *node = ast_node_new_checked(AST_CALL);
  if (!node) {
    call_cleanup_arguments(args, arg_names, arg_count);
    free(qualified_name);
    return NULL;
  }
  ast_node_set_position(node, start_tok);
  node->indent = indent;
  node->as.call.name = qualified_name;
  node->as.call.args = args;
  node->as.call.arg_names = arg_names;
  node->as.call.arg_count = arg_count;
  node->as.call.is_method = false;

  return node;
}

/**
 * @brief Parse a return statement
 *
 * Parses: return expression
 * Returns a value from a function.
 *
 * @param p Parser state
 * @param indent Indentation level of this statement
 * @return AST node for the return statement, or NULL on error
 */
static ASTNode *parse_return(Parser *p, int indent) {
  Token *start_tok = consume(p, TOK_RETURN);
  if (!start_tok) {
    return NULL;
  }

  // Parse first return value
  ASTNode *first_value = parse_expression(p);
  if (!first_value) {
    return NULL;
  }

  // Collect values in a dynamic array
  ASTNode **values = malloc(sizeof(ASTNode *));
  if (!values) {
    ast_node_free(first_value);
    return NULL;
  }
  values[0] = first_value;
  size_t value_count = 1;
  size_t value_capacity = 1;

  // Check for additional return values separated by commas
  Token *next = peek(p, 0);
  while (next && next->type == TOK_COMMA) {
    consume(p, TOK_COMMA);

    ASTNode *additional_value = parse_expression(p);
    if (!additional_value) {
      for (size_t i = 0; i < value_count; i++) {
        ast_node_free(values[i]);
      }
      free(values);
      return NULL;
    }

    // Grow array if needed
    if (value_count >= value_capacity) {
      size_t new_capacity = value_capacity * 2;
      ASTNode **new_values = realloc(values, new_capacity * sizeof(ASTNode *));
      if (!new_values) {
        ast_node_free(additional_value);
        for (size_t i = 0; i < value_count; i++) {
          ast_node_free(values[i]);
        }
        free(values);
        return NULL;
      }
      values = new_values;
      value_capacity = new_capacity;
    }

    values[value_count++] = additional_value;
    next = peek(p, 0);
  }

  if (!consume(p, TOK_NEWLINE)) {
    for (size_t i = 0; i < value_count; i++) {
      ast_node_free(values[i]);
    }
    free(values);
    return NULL;
  }

  ASTNode *node = ast_node_new_checked(AST_RETURN);
  if (!node) {
    for (size_t i = 0; i < value_count; i++) {
      ast_node_free(values[i]);
    }
    free(values);
    return NULL;
  }
  ast_node_set_position(node, start_tok);
  node->indent = indent;
  node->as.return_stmt.values = values;
  node->as.return_stmt.value_count = value_count;

  return node;
}

/**
 * @brief Consume an import's module name
 *
 * Module names are single identifiers. Dotted names (`import a.b`) are
 * rejected explicitly because qualified calls resolve the module at the first
 * dot, so such a module could never be called.
 *
 * @param p Parser state
 * @return Newly allocated module name, or NULL on error
 */
static char *import_parse_module_name(Parser *p) {
  Token *module_tok = consume(p, TOK_NAME);
  if (!module_tok) {
    return NULL;
  }
  if (peek(p, 0) && peek(p, 0)->type == TOK_DOT) {
    parser_set_error(p, "Dotted module names are not supported; use a single "
                        "identifier such as 'import name from \"path.kr\"'");
    return NULL;
  }
  return strdup(module_tok->text);
}

/**
 * @brief Parse an import statement
 *
 * Supports multiple import syntaxes:
 *   - import module_name
 *   - import module_name from "file.kr"
 *   - from module_name import func1, func2
 *
 * @param p Parser state
 * @param indent Indentation level of this statement
 * @return AST node for the import statement, or NULL on error
 */
static ASTNode *parse_import(Parser *p, int indent) {
  Token *start_tok = peek(p, 0);
  if (!start_tok) {
    return NULL;
  }
  Token *first = start_tok;
  bool is_from_import = (first->type == TOK_FROM);

  char *module_name = NULL;
  char *file_path = NULL;
  char **imported_names = NULL;
  size_t imported_count = 0;

  if (is_from_import) {
    // Parse: from module_name import func1, func2
    consume(p, TOK_FROM);

    module_name = import_parse_module_name(p);
    if (!module_name) {
      return NULL;
    }

    if (!consume(p, TOK_IMPORT)) {
      free(module_name);
      return NULL;
    }

    // Parse function names to import
    size_t capacity = INITIAL_ARRAY_CAPACITY;
    imported_names = malloc(sizeof(char *) * capacity);
    if (!imported_names) {
      free(module_name);
      return NULL;
    }

    // Parse first function name
    Token *func_tok = consume(p, TOK_NAME);
    if (!func_tok) {
      free(module_name);
      free(imported_names);
      return NULL;
    }
    imported_names[imported_count++] = strdup(func_tok->text);
    if (!imported_names[imported_count - 1]) {
      free(module_name);
      free(imported_names);
      return NULL;
    }

    // Parse remaining function names (comma-separated)
    while (peek(p, 0) && peek(p, 0)->type == TOK_COMMA) {
      consume_any(p); // consume comma

      if (!grow_array((void **)&imported_names, imported_count, &capacity,
                      sizeof(char *))) {
        // Cleanup
        for (size_t i = 0; i < imported_count; i++) {
          free(imported_names[i]);
        }
        free(module_name);
        free(imported_names);
        return NULL;
      }

      func_tok = consume(p, TOK_NAME);
      if (!func_tok) {
        // Cleanup
        for (size_t i = 0; i < imported_count; i++) {
          free(imported_names[i]);
        }
        free(module_name);
        free(imported_names);
        return NULL;
      }
      imported_names[imported_count++] = strdup(func_tok->text);
      if (!imported_names[imported_count - 1]) {
        // Cleanup
        for (size_t i = 0; i < imported_count - 1; i++) {
          free(imported_names[i]);
        }
        free(module_name);
        free(imported_names);
        return NULL;
      }
    }
  } else {
    // Parse: import module_name [from "file.kr"]
    consume(p, TOK_IMPORT);

    module_name = import_parse_module_name(p);
    if (!module_name) {
      return NULL;
    }

    // Check for "from" keyword
    Token *next = peek(p, 0);
    if (next && next->type == TOK_FROM) {
      consume(p, TOK_FROM);

      // Expect string literal for file path
      Token *file_tok = consume(p, TOK_STRING);
      if (!file_tok) {
        free(module_name);
        return NULL;
      }
      file_path = strdup(file_tok->text);
      if (!file_path) {
        free(module_name);
        return NULL;
      }
    }
  }

  if (!consume(p, TOK_NEWLINE)) {
    free(module_name);
    free(file_path);
    if (imported_names) {
      for (size_t i = 0; i < imported_count; i++) {
        free(imported_names[i]);
      }
      free(imported_names);
    }
    return NULL;
  }

  ASTNode *node = ast_node_new_checked(AST_IMPORT);
  if (!node) {
    free(module_name);
    free(file_path);
    if (imported_names) {
      for (size_t i = 0; i < imported_count; i++) {
        free(imported_names[i]);
      }
      free(imported_names);
    }
    return NULL;
  }
  ast_node_set_position(node, start_tok);
  node->indent = indent;
  node->as.import.module_name = module_name;
  node->as.import.file_path = file_path;
  node->as.import.imported_names = imported_names;
  node->as.import.imported_count = imported_count;
  node->as.import.is_from_import = is_from_import;

  return node;
}

/**
 * @brief Parse a type alias declaration
 *
 * Parses: type AliasName to TypeExpression
 *
 * @param p Parser state
 * @param indent Indentation level of this statement
 * @return AST node for type alias declaration, or NULL on error
 */
static ASTNode *parse_type_alias(Parser *p, int indent) {
  Token *start_tok = peek(p, 0);
  if (!start_tok || start_tok->type != TOK_NAME ||
      strcmp(start_tok->text, "type") != 0) {
    return NULL;
  }

  consume_any(p); // consume "type"

  Token *alias_name_tok = consume(p, TOK_NAME);
  if (!alias_name_tok) {
    return NULL;
  }

  if (!consume(p, TOK_TO)) {
    return NULL;
  }

  char *target_type = parse_type_expression(p);
  if (!target_type) {
    return NULL;
  }

  Token *next = peek(p, 0);
  if (next && next->type == TOK_NEWLINE) {
    consume_any(p);
  } else if (!(next && (next->type == TOK_INDENT || next->type == TOK_EOF))) {
    free(target_type);
    parser_set_error(p, "Expected newline after type alias declaration");
    return NULL;
  }

  if (!parser_add_type_alias(p, alias_name_tok->text, target_type)) {
    free(target_type);
    return NULL;
  }

  ASTNode *node = ast_node_new_checked(AST_TYPE_ALIAS);
  if (!node) {
    free(target_type);
    return NULL;
  }
  ast_node_set_position(node, start_tok);
  node->indent = indent;
  node->as.type_alias.name = strdup(alias_name_tok->text);
  node->as.type_alias.target_type = target_type;

  if (!node->as.type_alias.name || !node->as.type_alias.target_type) {
    free(node->as.type_alias.name);
    free(node->as.type_alias.target_type);
    free(node);
    parser_set_error(p, "Failed to allocate type alias AST node");
    return NULL;
  }

  return node;
}

/**
 * @brief Parse a break statement
 *
 * Parses: break
 * Breaks out of the nearest loop.
 *
 * @param p Parser state
 * @param indent Indentation level of this statement
 * @return AST node for the break statement, or NULL on error
 */
static ASTNode *parse_break(Parser *p, int indent) {
  Token *start_tok = consume(p, TOK_BREAK);
  if (!start_tok) {
    return NULL;
  }

  if (!consume(p, TOK_NEWLINE)) {
    return NULL;
  }

  ASTNode *node = ast_node_new_checked(AST_BREAK);
  if (!node) {
    return NULL;
  }
  ast_node_set_position(node, start_tok);
  node->indent = indent;

  return node;
}

/**
 * @brief Parse a continue statement
 *
 * Parses: continue
 * Continues to the next iteration of the nearest loop.
 *
 * @param p Parser state
 * @param indent Indentation level of this statement
 * @return AST node for the continue statement, or NULL on error
 */
static ASTNode *parse_continue(Parser *p, int indent) {
  Token *start_tok = consume(p, TOK_CONTINUE);
  if (!start_tok) {
    return NULL;
  }

  if (!consume(p, TOK_NEWLINE)) {
    return NULL;
  }

  ASTNode *node = ast_node_new_checked(AST_CONTINUE);
  if (!node) {
    return NULL;
  }
  ast_node_set_position(node, start_tok);
  node->indent = indent;

  return node;
}

/**
 * @brief Parse a statement
 *
 * Main entry point for parsing statements. Handles indentation and
 * dispatches to the appropriate statement parser based on the token type.
 *
 * @param p Parser state
 * @return AST node for the statement, or NULL on error
 */
static ASTNode *parse_statement(Parser *p) {
  Token *tok = peek(p, 0);
  if (!tok) {
    return NULL;
  }

  int indent = 0;
  if (tok->type == TOK_INDENT) {
    indent = tok->indent_level;
    consume_any(p);
    tok = peek(p, 0);
  }

  if (!tok) {
    return NULL;
  }

  if (tok->type == TOK_NAME && tok->text && strcmp(tok->text, "type") == 0) {
    return parse_type_alias(p, indent);
  }

  switch (tok->type) {
  case TOK_SET:
  case TOK_LET:
    return parse_assignment(p, indent);
  case TOK_PRINT:
    return parse_print(p, indent);
  case TOK_DEBUG:
    return parse_debug(p, indent);
  case TOK_IF:
    return parse_if(p, indent);
  case TOK_FOR:
    return parse_for(p, indent);
  case TOK_WHILE:
    return parse_while(p, indent);
  case TOK_FUNCTION:
    return parse_function(p, indent);
  case TOK_CALL:
    return parse_call(p, indent);
  case TOK_RETURN:
    return parse_return(p, indent);
  case TOK_IMPORT:
    return parse_import(p, indent);
  case TOK_BREAK:
    return parse_break(p, indent);
  case TOK_CONTINUE:
    return parse_continue(p, indent);
  case TOK_DELETE:
    return parse_delete(p, indent);
  case TOK_TRY:
    return parse_try(p, indent);
  case TOK_RAISE:
    return parse_raise(p, indent);
  case TOK_MATCH:
    return parse_match(p, indent);
  default:
    return NULL;
  }
}

/**
 * @brief Parse tokens into an Abstract Syntax Tree
 *
 * Main entry point for parsing. Processes all statements in the token stream
 * and builds a complete AST. Handles errors gracefully by skipping to the
 * next line on parse failures.
 *
 * @param tokens Token array to parse
 * @return AST containing all statements, or NULL on critical error
 */
AST *parse(TokenArray *tokens, ParseError **out_err) {
  // Initialize error output to NULL
  if (out_err) {
    *out_err = NULL;
  }

  Parser *p = parser_new(tokens, out_err);
  if (!p) {
    return NULL;
  }

  AST *ast = malloc(sizeof(AST));
  if (!ast) {
    parser_free(p);
    return NULL;
  }

  ast->capacity = INITIAL_ARRAY_CAPACITY * 4; // Larger initial capacity for AST
  ast->count = 0;
  ast->statements = malloc(sizeof(ASTNode *) * ast->capacity);
  if (!ast->statements) {
    free(ast);
    parser_free(p);
    return NULL;
  }

  while (p->pos < tokens->count) {
    Token *tok = peek(p, 0);
    if (!tok || tok->type == TOK_EOF) {
      break;
    }

    if (tok->type == TOK_NEWLINE) {
      consume_any(p);
      continue;
    }

    ASTNode *stmt = parse_statement(p);
    if (stmt) {
      if (!grow_array((void **)&ast->statements, ast->count, &ast->capacity,
                      sizeof(ASTNode *))) {
        // Realloc failed - free the statement and report error
        ast_node_free(stmt);
        parser_set_error(p, "Failed to grow AST statements array");
        // Free existing AST and return NULL
        for (size_t i = 0; i < ast->count; i++) {
          ast_node_free(ast->statements[i]);
        }
        free(ast->statements);
        free(ast);
        parser_free(p);
        return NULL;
      }
      ast->statements[ast->count++] = stmt;
    } else {
      // Parse error occurred - if error output is provided and not already set,
      // set it with details about the first parse error encountered
      if (out_err && *out_err == NULL) {
        Token *error_tok = peek(p, 0);
        if (error_tok) {
          char msg[256];
          snprintf(msg, sizeof(msg),
                   "Parse error: failed to parse statement starting with token "
                   "type %s",
                   token_type_name(error_tok->type));
          parser_set_error(p, msg);
        } else {
          parser_set_error(p, "Parse error: failed to parse statement "
                              "(unexpected end of input)");
        }
      }

      // Skip to next line on error (recovery mode - continue parsing)
      // This allows partial ASTs to be returned, but callers can check
      // out_err to know if the AST is incomplete due to parse errors
      while (tok && tok->type != TOK_NEWLINE && tok->type != TOK_EOF) {
        consume_any(p);
        tok = peek(p, 0);
      }
    }
  }

  // If errors occurred, the error has been set in out_err (if provided)
  // The AST is returned but may be partial - callers should check out_err
  // to determine if the AST contains all statements or if some failed to parse
  parser_free(p);
  return ast;
}

/**
 * @brief Parse a single expression from tokens (for REPL expression evaluation)
 *
 * Attempts to parse the token stream as a single expression. This is useful
 * for REPL mode where expressions like "42" or "10 plus 20" should be
 * evaluated and their results printed.
 *
 * @param tokens Token array to parse (must not be NULL)
 * @param out_err Optional pointer to receive error details on failure
 * @return AST node for the expression, or NULL on error. Caller must free
 *         with ast_node_free().
 */
ASTNode *parse_expression_only(TokenArray *tokens, ParseError **out_err) {
  // Initialize error output to NULL
  if (out_err) {
    *out_err = NULL;
  }

  Parser *p = parser_new(tokens, out_err);
  if (!p) {
    return NULL;
  }

  // Skip any leading newlines or indentation
  while (p->pos < tokens->count) {
    Token *tok = peek(p, 0);
    if (!tok || tok->type == TOK_EOF) {
      parser_free(p);
      return NULL;
    }
    if (tok->type == TOK_NEWLINE || tok->type == TOK_INDENT) {
      consume_any(p);
      continue;
    }
    break;
  }

  // Try to parse as an expression
  ASTNode *expr = parse_expression(p);

  // Check if we consumed all tokens (except trailing newlines/EOF)
  if (expr) {
    while (p->pos < tokens->count) {
      Token *tok = peek(p, 0);
      if (!tok || tok->type == TOK_EOF) {
        break;
      }
      if (tok->type == TOK_NEWLINE) {
        consume_any(p);
        continue;
      }
      // There are remaining tokens that weren't part of the expression
      // This means the input wasn't a valid single expression
      ast_node_free(expr);
      parser_free(p);
      return NULL;
    }
  }

  parser_free(p);
  return expr;
}

/**
 * @brief Free an AST node and all its children
 *
 * Recursively frees all memory associated with the node, including
 * strings, arrays, and child nodes.
 *
 * @param node Node to free (safe to pass NULL)
 */
void ast_node_free(ASTNode *node) {
  if (!node) {
    return;
  }

  switch (node->type) {
  case AST_STRING:
    free(node->as.string.value);
    break;
  case AST_NUMBER:
  case AST_BOOL:
  case AST_NULL:
    // No allocated memory
    break;
  case AST_VAR:
    free(node->as.var_name);
    break;
  case AST_ASSIGN:
    free(node->as.assign.name);
    ast_node_free(node->as.assign.value);
    free(node->as.assign.type_name);
    break;
  case AST_PRINT:
    ast_node_free(node->as.print.value);
    break;
  case AST_DEBUG:
    for (size_t i = 0; i < node->as.debug_stmt.value_count; i++) {
      ast_node_free(node->as.debug_stmt.values[i]);
    }
    free(node->as.debug_stmt.values);
    break;
  case AST_BINOP:
    ast_node_free(node->as.binop.left);
    ast_node_free(node->as.binop.right);
    break;
  case AST_IF:
    ast_node_free(node->as.if_stmt.condition);
    for (size_t i = 0; i < node->as.if_stmt.block_size; i++) {
      ast_node_free(node->as.if_stmt.block[i]);
    }
    free(node->as.if_stmt.block);
    // Free else-if chains
    for (size_t i = 0; i < node->as.if_stmt.else_if_count; i++) {
      ast_node_free(node->as.if_stmt.else_if_conditions[i]);
      for (size_t j = 0; j < node->as.if_stmt.else_if_block_sizes[i]; j++) {
        ast_node_free(node->as.if_stmt.else_if_blocks[i][j]);
      }
      free(node->as.if_stmt.else_if_blocks[i]);
    }
    free(node->as.if_stmt.else_if_conditions);
    free(node->as.if_stmt.else_if_blocks);
    free(node->as.if_stmt.else_if_block_sizes);
    // Free else block
    if (node->as.if_stmt.else_block) {
      for (size_t i = 0; i < node->as.if_stmt.else_block_size; i++) {
        ast_node_free(node->as.if_stmt.else_block[i]);
      }
      free(node->as.if_stmt.else_block);
    }
    break;
  case AST_BREAK:
  case AST_CONTINUE:
    // No allocated memory
    break;
  case AST_FOR:
    free(node->as.for_stmt.var);
    ast_node_free(node->as.for_stmt.iterable);
    if (node->as.for_stmt.end) {
      ast_node_free(node->as.for_stmt.end);
    }
    if (node->as.for_stmt.step) {
      ast_node_free(node->as.for_stmt.step);
    }
    for (size_t i = 0; i < node->as.for_stmt.block_size; i++) {
      ast_node_free(node->as.for_stmt.block[i]);
    }
    free(node->as.for_stmt.block);
    break;
  case AST_WHILE:
    ast_node_free(node->as.while_stmt.condition);
    for (size_t i = 0; i < node->as.while_stmt.block_size; i++) {
      ast_node_free(node->as.while_stmt.block[i]);
    }
    free(node->as.while_stmt.block);
    break;
  case AST_FUNCTION:
    free(node->as.function.name);
    for (size_t i = 0; i < node->as.function.param_count; i++) {
      free(node->as.function.params[i]);
    }
    free(node->as.function.params);
    // Free default value expressions
    if (node->as.function.param_defaults) {
      for (size_t i = 0; i < node->as.function.param_count; i++) {
        if (node->as.function.param_defaults[i]) {
          ast_node_free(node->as.function.param_defaults[i]);
        }
      }
      free(node->as.function.param_defaults);
    }
    for (size_t i = 0; i < node->as.function.block_size; i++) {
      ast_node_free(node->as.function.block[i]);
    }
    free(node->as.function.block);
    break;
  case AST_CALL:
    free(node->as.call.name);
    for (size_t i = 0; i < node->as.call.arg_count; i++) {
      ast_node_free(node->as.call.args[i]);
    }
    free(node->as.call.args);
    // Free argument names for named arguments
    if (node->as.call.arg_names) {
      for (size_t i = 0; i < node->as.call.arg_count; i++) {
        free(node->as.call.arg_names[i]); // NULL is safe to free
      }
      free(node->as.call.arg_names);
    }
    break;
  case AST_RETURN:
    for (size_t i = 0; i < node->as.return_stmt.value_count; i++) {
      ast_node_free(node->as.return_stmt.values[i]);
    }
    free(node->as.return_stmt.values);
    break;
  case AST_IMPORT:
    free(node->as.import.module_name);
    free(node->as.import.file_path);
    if (node->as.import.imported_names) {
      for (size_t i = 0; i < node->as.import.imported_count; i++) {
        free(node->as.import.imported_names[i]);
      }
      free(node->as.import.imported_names);
    }
    break;
  case AST_LIST:
    for (size_t i = 0; i < node->as.list.element_count; i++) {
      ast_node_free(node->as.list.elements[i]);
    }
    free(node->as.list.elements);
    break;
  case AST_LIST_COMPREHENSION:
    ast_node_free(node->as.list_comprehension.element_expr);
    free(node->as.list_comprehension.var);
    ast_node_free(node->as.list_comprehension.iterable);
    ast_node_free(node->as.list_comprehension.condition);
    break;
  case AST_RANGE:
    ast_node_free(node->as.range.start);
    ast_node_free(node->as.range.end);
    if (node->as.range.step) {
      ast_node_free(node->as.range.step);
    }
    break;
  case AST_MAP:
    for (size_t i = 0; i < node->as.map.entry_count; i++) {
      ast_node_free(node->as.map.keys[i]);
      ast_node_free(node->as.map.values[i]);
    }
    free(node->as.map.keys);
    free(node->as.map.values);
    break;
  case AST_INDEX:
    ast_node_free(node->as.index.list_expr);
    ast_node_free(node->as.index.index);
    break;
  case AST_SLICE:
    ast_node_free(node->as.slice.list_expr);
    ast_node_free(node->as.slice.start);
    ast_node_free(node->as.slice.end);
    break;
  case AST_ASSIGN_INDEX:
    ast_node_free(node->as.assign_index.target);
    ast_node_free(node->as.assign_index.index);
    ast_node_free(node->as.assign_index.value);
    break;
  case AST_DELETE:
    ast_node_free(node->as.delete_stmt.target);
    ast_node_free(node->as.delete_stmt.key);
    break;
  case AST_TRY:
    // Free try block
    for (size_t i = 0; i < node->as.try_stmt.try_block_size; i++) {
      ast_node_free(node->as.try_stmt.try_block[i]);
    }
    free(node->as.try_stmt.try_block);
    // Free catch blocks
    if (node->as.try_stmt.catch_blocks) {
      for (size_t i = 0; i < node->as.try_stmt.catch_block_count; i++) {
        free(node->as.try_stmt.catch_blocks[i].error_type);
        free(node->as.try_stmt.catch_blocks[i].catch_var);
        for (size_t j = 0;
             j < node->as.try_stmt.catch_blocks[i].catch_block_size; j++) {
          ast_node_free(node->as.try_stmt.catch_blocks[i].catch_block[j]);
        }
        free(node->as.try_stmt.catch_blocks[i].catch_block);
      }
      free(node->as.try_stmt.catch_blocks);
    }
    // Free finally block
    if (node->as.try_stmt.finally_block) {
      for (size_t i = 0; i < node->as.try_stmt.finally_block_size; i++) {
        ast_node_free(node->as.try_stmt.finally_block[i]);
      }
      free(node->as.try_stmt.finally_block);
    }
    break;
  case AST_RAISE:
    free(node->as.raise_stmt.error_type);
    ast_node_free(node->as.raise_stmt.message);
    break;
  case AST_MATCH:
    ast_node_free(node->as.match_stmt.value);
    for (size_t i = 0; i < node->as.match_stmt.case_count; i++) {
      ast_node_free(node->as.match_stmt.case_patterns[i]);
      for (size_t j = 0; j < node->as.match_stmt.case_block_sizes[i]; j++) {
        ast_node_free(node->as.match_stmt.case_blocks[i][j]);
      }
      free(node->as.match_stmt.case_blocks[i]);
    }
    free(node->as.match_stmt.case_patterns);
    free(node->as.match_stmt.case_blocks);
    free(node->as.match_stmt.case_block_sizes);
    if (node->as.match_stmt.default_block) {
      for (size_t i = 0; i < node->as.match_stmt.default_block_size; i++) {
        ast_node_free(node->as.match_stmt.default_block[i]);
      }
      free(node->as.match_stmt.default_block);
    }
    break;
  case AST_LAMBDA:
    // Free parameters
    for (size_t i = 0; i < node->as.lambda.param_count; i++) {
      free(node->as.lambda.params[i]);
    }
    free(node->as.lambda.params);
    // Free default value expressions
    if (node->as.lambda.param_defaults) {
      for (size_t i = 0; i < node->as.lambda.param_count; i++) {
        if (node->as.lambda.param_defaults[i]) {
          ast_node_free(node->as.lambda.param_defaults[i]);
        }
      }
      free(node->as.lambda.param_defaults);
    }
    // Free body (either expression or block)
    if (node->as.lambda.is_single_line) {
      ast_node_free(node->as.lambda.body_expr);
    } else {
      for (size_t i = 0; i < node->as.lambda.block_size; i++) {
        ast_node_free(node->as.lambda.block[i]);
      }
      free(node->as.lambda.block);
    }
    break;
  case AST_FSTRING:
    for (size_t i = 0; i < node->as.fstring.part_count; i++) {
      ast_node_free(node->as.fstring.parts[i]);
      free(node->as.fstring.format_specs[i]);
    }
    free(node->as.fstring.parts);
    free(node->as.fstring.format_specs);
    break;
  case AST_TUPLE:
    for (size_t i = 0; i < node->as.tuple.element_count; i++) {
      ast_node_free(node->as.tuple.elements[i]);
    }
    free(node->as.tuple.elements);
    break;
  case AST_UNPACK_ASSIGN:
    for (size_t i = 0; i < node->as.unpack_assign.name_count; i++) {
      free(node->as.unpack_assign.names[i]);
    }
    free(node->as.unpack_assign.names);
    ast_node_free(node->as.unpack_assign.value);
    break;
  case AST_TYPE_ALIAS:
    free(node->as.type_alias.name);
    free(node->as.type_alias.target_type);
    break;
  default:
    break;
  }

  free(node);
}

/**
 * @brief Free an AST and all its statements
 *
 * @param ast AST to free (safe to pass NULL)
 */
void ast_free(AST *ast) {
  if (!ast) {
    return;
  }

  for (size_t i = 0; i < ast->count; i++) {
    ast_node_free(ast->statements[i]);
  }
  free(ast->statements);
  free(ast);
}

/**
 * @brief Get a human-readable name for an AST node type
 *
 * @param type AST node type
 * @return Human-readable string name
 */
static const char *ast_node_type_name(ASTNodeType type) {
  switch (type) {
  case AST_ASSIGN:
    return "ASSIGN";
  case AST_PRINT:
    return "PRINT";
  case AST_DEBUG:
    return "DEBUG";
  case AST_IF:
    return "IF";
  case AST_FOR:
    return "FOR";
  case AST_WHILE:
    return "WHILE";
  case AST_BREAK:
    return "BREAK";
  case AST_CONTINUE:
    return "CONTINUE";
  case AST_FUNCTION:
    return "FUNCTION";
  case AST_CALL:
    return "CALL";
  case AST_RETURN:
    return "RETURN";
  case AST_IMPORT:
    return "IMPORT";
  case AST_NUMBER:
    return "NUMBER";
  case AST_STRING:
    return "STRING";
  case AST_FSTRING:
    return "FSTRING";
  case AST_BOOL:
    return "BOOL";
  case AST_NULL:
    return "NULL";
  case AST_VAR:
    return "VAR";
  case AST_BINOP:
    return "BINOP";
  case AST_LIST:
    return "LIST";
  case AST_LIST_COMPREHENSION:
    return "LIST_COMPREHENSION";
  case AST_RANGE:
    return "RANGE";
  case AST_MAP:
    return "MAP";
  case AST_INDEX:
    return "INDEX";
  case AST_SLICE:
    return "SLICE";
  case AST_ASSIGN_INDEX:
    return "ASSIGN_INDEX";
  case AST_DELETE:
    return "DELETE";
  case AST_TRY:
    return "TRY";
  case AST_RAISE:
    return "RAISE";
  case AST_MATCH:
    return "MATCH";
  case AST_TUPLE:
    return "TUPLE";
  case AST_UNPACK_ASSIGN:
    return "UNPACK_ASSIGN";
  case AST_TYPE_ALIAS:
    return "TYPE_ALIAS";
  default:
    return "UNKNOWN";
  }
}

/**
 * @brief Get a human-readable name for a binary operator
 *
 * @param op Binary operator
 * @return Human-readable string representation
 */
static const char *binop_name(BinOp op) {
  switch (op) {
  case BINOP_ADD:
    return "+";
  case BINOP_SUB:
    return "-";
  case BINOP_MUL:
    return "*";
  case BINOP_DIV:
    return "/";
  case BINOP_MOD:
    return "%";
  case BINOP_EQ:
    return "==";
  case BINOP_NEQ:
    return "!=";
  case BINOP_GT:
    return ">";
  case BINOP_LT:
    return "<";
  case BINOP_GTE:
    return ">=";
  case BINOP_LTE:
    return "<=";
  case BINOP_AND:
    return "&&";
  case BINOP_OR:
    return "||";
  case BINOP_NOT:
    return "!";
  case BINOP_NEG:
    return "-";
  default:
    return "?";
  }
}

/**
 * @brief Print indentation for pretty-printing
 *
 * @param indent Number of indentation levels
 */
static void print_indent(int indent) {
  for (int i = 0; i < indent; i++) {
    printf("  ");
  }
}

/**
 * @brief Recursively print an AST node with indentation
 *
 * @param node AST node to print (may be NULL)
 * @param indent Indentation level
 */
static void ast_node_print_recursive(ASTNode *node, int indent) {
  if (!node) {
    print_indent(indent);
    printf("NULL\n");
    return;
  }

  print_indent(indent);
  printf("%s", ast_node_type_name(node->type));

  switch (node->type) {
  case AST_NUMBER:
    printf(": %g\n", node->as.number);
    break;
  case AST_STRING:
    printf(": \"%s\"\n",
           node->as.string.value ? node->as.string.value : "(null)");
    break;
  case AST_BOOL:
    printf(": %s\n", node->as.boolean ? "true" : "false");
    break;
  case AST_NULL:
    printf("\n");
    break;
  case AST_VAR:
    printf(": %s\n", node->as.var_name ? node->as.var_name : "(null)");
    break;
  case AST_ASSIGN:
    printf(": %s %s = ", node->as.assign.is_mutable ? "let" : "set",
           node->as.assign.name ? node->as.assign.name : "(null)");
    if (node->as.assign.type_name) {
      printf("(as %s) ", node->as.assign.type_name);
    }
    printf("\n");
    ast_node_print_recursive(node->as.assign.value, indent + 1);
    break;
  case AST_TYPE_ALIAS:
    printf(": %s -> %s\n",
           node->as.type_alias.name ? node->as.type_alias.name : "(null)",
           node->as.type_alias.target_type ? node->as.type_alias.target_type
                                           : "(null)");
    break;
  case AST_PRINT:
    printf("\n");
    ast_node_print_recursive(node->as.print.value, indent + 1);
    break;
  case AST_DEBUG:
    printf(" (%zu values)\n", node->as.debug_stmt.value_count);
    for (size_t i = 0; i < node->as.debug_stmt.value_count; i++) {
      ast_node_print_recursive(node->as.debug_stmt.values[i], indent + 1);
    }
    break;
  case AST_BINOP:
    printf(": %s\n", binop_name(node->as.binop.op));
    ast_node_print_recursive(node->as.binop.left, indent + 1);
    ast_node_print_recursive(node->as.binop.right, indent + 1);
    break;
  case AST_IF:
    printf("\n");
    print_indent(indent + 1);
    printf("condition:\n");
    ast_node_print_recursive(node->as.if_stmt.condition, indent + 2);
    print_indent(indent + 1);
    printf("then:\n");
    for (size_t i = 0; i < node->as.if_stmt.block_size; i++) {
      ast_node_print_recursive(node->as.if_stmt.block[i], indent + 2);
    }
    for (size_t i = 0; i < node->as.if_stmt.else_if_count; i++) {
      print_indent(indent + 1);
      printf("else-if:\n");
      ast_node_print_recursive(node->as.if_stmt.else_if_conditions[i],
                               indent + 2);
      for (size_t j = 0; j < node->as.if_stmt.else_if_block_sizes[i]; j++) {
        ast_node_print_recursive(node->as.if_stmt.else_if_blocks[i][j],
                                 indent + 2);
      }
    }
    if (node->as.if_stmt.else_block) {
      print_indent(indent + 1);
      printf("else:\n");
      for (size_t i = 0; i < node->as.if_stmt.else_block_size; i++) {
        ast_node_print_recursive(node->as.if_stmt.else_block[i], indent + 2);
      }
    }
    break;
  case AST_FOR:
    printf(": %s in ",
           node->as.for_stmt.var ? node->as.for_stmt.var : "(null)");
    if (node->as.for_stmt.is_range) {
      printf("range\n");
      ast_node_print_recursive(node->as.for_stmt.iterable, indent + 1);
      if (node->as.for_stmt.end) {
        ast_node_print_recursive(node->as.for_stmt.end, indent + 1);
      }
      if (node->as.for_stmt.step) {
        ast_node_print_recursive(node->as.for_stmt.step, indent + 1);
      }
    } else {
      printf("\n");
      ast_node_print_recursive(node->as.for_stmt.iterable, indent + 1);
    }
    print_indent(indent + 1);
    printf("body:\n");
    for (size_t i = 0; i < node->as.for_stmt.block_size; i++) {
      ast_node_print_recursive(node->as.for_stmt.block[i], indent + 2);
    }
    break;
  case AST_WHILE:
    printf("\n");
    print_indent(indent + 1);
    printf("condition:\n");
    ast_node_print_recursive(node->as.while_stmt.condition, indent + 2);
    print_indent(indent + 1);
    printf("body:\n");
    for (size_t i = 0; i < node->as.while_stmt.block_size; i++) {
      ast_node_print_recursive(node->as.while_stmt.block[i], indent + 2);
    }
    break;
  case AST_FUNCTION:
    printf(": %s", node->as.function.name ? node->as.function.name : "(null)");
    if (node->as.function.param_count > 0) {
      printf("(");
      for (size_t i = 0; i < node->as.function.param_count; i++) {
        if (i > 0) {
          printf(", ");
        }
        printf("%s", node->as.function.params[i] ? node->as.function.params[i]
                                                 : "(null)");
      }
      printf(")");
    }
    printf("\n");
    print_indent(indent + 1);
    printf("body:\n");
    for (size_t i = 0; i < node->as.function.block_size; i++) {
      ast_node_print_recursive(node->as.function.block[i], indent + 2);
    }
    break;
  case AST_CALL:
    printf(": %s", node->as.call.name ? node->as.call.name : "(null)");
    if (node->as.call.arg_count > 0) {
      printf("(\n");
      for (size_t i = 0; i < node->as.call.arg_count; i++) {
        if (i > 0) {
          print_indent(indent + 1);
          printf(",\n");
        }
        print_indent(indent + 2);
        ast_node_print_recursive(node->as.call.args[i], indent + 2);
      }
      print_indent(indent + 1);
      printf(")\n");
    } else {
      printf("()\n");
    }
    break;
  case AST_RETURN:
    printf(" (%zu values)\n", node->as.return_stmt.value_count);
    for (size_t i = 0; i < node->as.return_stmt.value_count; i++) {
      ast_node_print_recursive(node->as.return_stmt.values[i], indent + 1);
    }
    break;
  case AST_IMPORT:
    printf(": ");
    if (node->as.import.is_from_import) {
      printf("from %s import ", node->as.import.module_name
                                    ? node->as.import.module_name
                                    : "(null)");
      if (node->as.import.imported_names) {
        for (size_t i = 0; i < node->as.import.imported_count; i++) {
          if (i > 0) {
            printf(", ");
          }
          printf("%s", node->as.import.imported_names[i]
                           ? node->as.import.imported_names[i]
                           : "(null)");
        }
      }
    } else {
      printf("import %s", node->as.import.module_name
                              ? node->as.import.module_name
                              : "(null)");
      if (node->as.import.file_path) {
        printf(" from \"%s\"", node->as.import.file_path);
      }
    }
    printf("\n");
    break;
  case AST_BREAK:
  case AST_CONTINUE:
    printf("\n");
    break;
  case AST_LIST:
    printf(": [");
    for (size_t i = 0; i < node->as.list.element_count; i++) {
      if (i > 0) {
        printf(", ");
      }
      // Print element inline for lists
      ast_node_print_recursive(node->as.list.elements[i], 0);
    }
    printf("]\n");
    break;
  case AST_LIST_COMPREHENSION:
    printf(": [\n");
    print_indent(indent + 1);
    printf("element:\n");
    ast_node_print_recursive(node->as.list_comprehension.element_expr,
                             indent + 2);
    print_indent(indent + 1);
    printf("for %s in\n",
           node->as.list_comprehension.var
               ? node->as.list_comprehension.var
               : "(null)");
    ast_node_print_recursive(node->as.list_comprehension.iterable, indent + 2);
    if (node->as.list_comprehension.condition) {
      print_indent(indent + 1);
      printf("if:\n");
      ast_node_print_recursive(node->as.list_comprehension.condition,
                               indent + 2);
    }
    print_indent(indent);
    printf("]\n");
    break;
  case AST_RANGE:
    printf(": range ");
    ast_node_print_recursive(node->as.range.start, 0);
    printf(" to ");
    ast_node_print_recursive(node->as.range.end, 0);
    if (node->as.range.step) {
      printf(" by ");
      ast_node_print_recursive(node->as.range.step, 0);
    }
    printf("\n");
    break;
  case AST_MAP:
    printf(": {");
    for (size_t i = 0; i < node->as.map.entry_count; i++) {
      if (i > 0) {
        printf(", ");
      }
      ast_node_print_recursive(node->as.map.keys[i], 0);
      printf(": ");
      ast_node_print_recursive(node->as.map.values[i], 0);
    }
    printf("}\n");
    break;
  case AST_INDEX:
    printf("\n");
    ast_node_print_recursive(node->as.index.list_expr, indent + 1);
    print_indent(indent + 1);
    printf("at index:\n");
    ast_node_print_recursive(node->as.index.index, indent + 2);
    break;
  case AST_SLICE:
    printf("\n");
    ast_node_print_recursive(node->as.slice.list_expr, indent + 1);
    print_indent(indent + 1);
    printf("from ");
    if (node->as.slice.start) {
      ast_node_print_recursive(node->as.slice.start, 0);
    } else {
      printf("start");
    }
    printf(" to ");
    if (node->as.slice.end) {
      ast_node_print_recursive(node->as.slice.end, 0);
    } else {
      printf("end");
    }
    printf("\n");
    break;
  case AST_ASSIGN_INDEX:
    printf("\n");
    ast_node_print_recursive(node->as.assign_index.target, indent + 1);
    print_indent(indent + 1);
    printf("at index:\n");
    ast_node_print_recursive(node->as.assign_index.index, indent + 2);
    print_indent(indent + 1);
    printf("= ");
    ast_node_print_recursive(node->as.assign_index.value, indent + 2);
    break;
  case AST_DELETE:
    printf("\n");
    ast_node_print_recursive(node->as.delete_stmt.target, indent + 1);
    print_indent(indent + 1);
    printf("at key:\n");
    ast_node_print_recursive(node->as.delete_stmt.key, indent + 2);
    break;
  case AST_TRY:
    printf("\n");
    print_indent(indent + 1);
    printf("try:\n");
    for (size_t i = 0; i < node->as.try_stmt.try_block_size; i++) {
      ast_node_print_recursive(node->as.try_stmt.try_block[i], indent + 2);
    }
    for (size_t i = 0; i < node->as.try_stmt.catch_block_count; i++) {
      print_indent(indent + 1);
      printf("catch");
      if (node->as.try_stmt.catch_blocks[i].error_type) {
        printf(" %s", node->as.try_stmt.catch_blocks[i].error_type);
      }
      if (node->as.try_stmt.catch_blocks[i].catch_var) {
        printf(" as %s", node->as.try_stmt.catch_blocks[i].catch_var);
      }
      printf(":\n");
      for (size_t j = 0; j < node->as.try_stmt.catch_blocks[i].catch_block_size;
           j++) {
        ast_node_print_recursive(
            node->as.try_stmt.catch_blocks[i].catch_block[j], indent + 2);
      }
    }
    if (node->as.try_stmt.finally_block) {
      print_indent(indent + 1);
      printf("finally:\n");
      for (size_t i = 0; i < node->as.try_stmt.finally_block_size; i++) {
        ast_node_print_recursive(node->as.try_stmt.finally_block[i],
                                 indent + 2);
      }
    }
    break;
  case AST_RAISE:
    printf(": ");
    if (node->as.raise_stmt.error_type) {
      printf("%s ", node->as.raise_stmt.error_type);
    }
    printf("\n");
    ast_node_print_recursive(node->as.raise_stmt.message, indent + 1);
    break;
  case AST_MATCH:
    printf("\n");
    print_indent(indent + 1);
    printf("value:\n");
    ast_node_print_recursive(node->as.match_stmt.value, indent + 2);
    for (size_t i = 0; i < node->as.match_stmt.case_count; i++) {
      print_indent(indent + 1);
      printf("case:\n");
      ast_node_print_recursive(node->as.match_stmt.case_patterns[i],
                               indent + 2);
      for (size_t j = 0; j < node->as.match_stmt.case_block_sizes[i]; j++) {
        ast_node_print_recursive(node->as.match_stmt.case_blocks[i][j],
                                 indent + 2);
      }
    }
    if (node->as.match_stmt.default_block) {
      print_indent(indent + 1);
      printf("default:\n");
      for (size_t i = 0; i < node->as.match_stmt.default_block_size; i++) {
        ast_node_print_recursive(node->as.match_stmt.default_block[i],
                                 indent + 2);
      }
    }
    break;
  case AST_FSTRING:
    printf(": f\"");
    for (size_t i = 0; i < node->as.fstring.part_count; i++) {
      ast_node_print_recursive(node->as.fstring.parts[i], 0);
    }
    printf("\"\n");
    break;
  case AST_TUPLE:
    printf(" (%zu elements)\n", node->as.tuple.element_count);
    for (size_t i = 0; i < node->as.tuple.element_count; i++) {
      ast_node_print_recursive(node->as.tuple.elements[i], indent + 1);
    }
    break;
  case AST_UNPACK_ASSIGN:
    printf(": ");
    for (size_t i = 0; i < node->as.unpack_assign.name_count; i++) {
      if (i > 0)
        printf(", ");
      printf("%s", node->as.unpack_assign.names[i]);
    }
    printf(" = %s\n", node->as.unpack_assign.is_mutable ? "(mutable)" : "");
    ast_node_print_recursive(node->as.unpack_assign.value, indent + 1);
    break;
  default:
    printf(": (unhandled type)\n");
    break;
  }
}

/**
 * @brief Debug print AST with recursive pretty-printing
 *
 * Prints the AST in a human-readable format with indentation showing
 * the structure of statements and expressions.
 *
 * @param ast AST to print (safe to pass NULL)
 */
void ast_print(AST *ast) {
  if (!ast) {
    printf("AST: NULL\n");
    return;
  }

  printf("AST with %zu statement(s):\n", ast->count);
  for (size_t i = 0; i < ast->count; i++) {
    printf("Statement %zu:\n", i);
    ast_node_print_recursive(ast->statements[i], 1);
  }
}
