/**
 * @file tokenizer.c
 * @brief Lexical analyzer for Kronos source code
 *
 * DESIGN DECISIONS:
 * - State machine: Tokenizer uses a state machine to recognize tokens based
 *   on character sequences. Simple and efficient for the Kronos grammar.
 * - Keyword recognition: Uses perfect hash table (gperf-generated) for O(1)
 *   keyword lookup. Keywords are case-sensitive and must match exactly.
 * - Indentation tracking: Kronos uses indentation (like Python) for blocks.
 *   Tokenizer tracks indentation levels and emits INDENT/DEDENT tokens.
 * - UTF-8 support: Identifiers can contain Unicode characters (valid UTF-8
 *   sequences). This allows non-ASCII variable names while maintaining
 *   compatibility with ASCII-only code.
 * - F-string parsing: F-strings contain embedded expressions. The tokenizer
 *   emits FSTRING tokens with the raw content; the parser re-tokenizes
 *   embedded expressions (see ROADMAP.md for optimization).
 *
 * EDGE CASES:
 * - Mixed indentation: Spaces and tabs are tracked separately (mixing causes
 *   errors). Tab width is 8 spaces (TOKENIZER_TAB_WIDTH).
 * - Invalid UTF-8: Invalid sequences are rejected (identifier parsing fails).
 * - Unterminated strings: Detected and reported as errors.
 * - Number parsing: Supports integers and floats (scientific notation not
 *   currently supported).
 * - Keyword vs identifier: Keywords are reserved and cannot be used as
 *   identifiers (case-sensitive).
 *
 * Converts Kronos source code into a stream of tokens. Handles:
 * - Keywords (set, let, if, for, while, etc.)
 * - Literals (numbers, strings, f-strings, booleans, null)
 * - Operators (plus, minus, times, divided by, is equal, etc.)
 * - Identifiers and variable names
 * - Indentation tracking (spaces and tabs)
 * - Newlines and special characters
 */

#define _POSIX_C_SOURCE 200809L
#include "tokenizer.h"
#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/**
 * Tab width in spaces for indentation calculation
 *
 * DESIGN DECISION: 8 spaces per tab (POSIX standard, matches terminal
 * defaults). Mixing tabs and spaces is an error (detected separately).
 */
#define TOKENIZER_TAB_WIDTH 8

/**
 * @brief Check if a byte is a valid UTF-8 continuation byte
 *
 * UTF-8 continuation bytes have pattern 10xxxxxx (0x80-0xBF)
 *
 * @param byte The byte to check
 * @return true if this is a valid UTF-8 continuation byte
 */
static bool is_utf8_continuation_byte(unsigned char byte) {
  return (byte >= 0x80 && byte < 0xC0);
}

/**
 * @brief Get the length of a UTF-8 sequence starting at a given byte
 *
 * @param start_byte The first byte of the UTF-8 sequence
 * @return Number of bytes in the sequence (1-4), or 0 if invalid
 */
static size_t utf8_sequence_length(unsigned char start_byte) {
  if (start_byte < 0x80) {
    return 1; // ASCII
  } else if ((start_byte & 0xE0) == 0xC0) {
    return 2; // 110xxxxx
  } else if ((start_byte & 0xF0) == 0xE0) {
    return 3; // 1110xxxx
  } else if ((start_byte & 0xF8) == 0xF0) {
    return 4; // 11110xxx
  }
  return 0; // Invalid
}

/**
 * @brief Check if a character can start an identifier
 *
 * Identifiers can start with:
 * - ASCII letters (a-z, A-Z)
 * - Underscore (_)
 * - Valid UTF-8 sequences (Unicode letters)
 *
 * @param line The line buffer
 * @param col Current column position
 * @param len Length of the line
 * @return true if this position can start an identifier
 */
static bool can_start_identifier(const char *line, size_t col, size_t len) {
  if (col >= len)
    return false;

  unsigned char byte = (unsigned char)line[col];

  // ASCII letters and underscore
  if (isalpha(byte) || byte == '_')
    return true;

  // Check for valid UTF-8 multi-byte sequence
  if (byte >= 0x80) {
    size_t seq_len = utf8_sequence_length(byte);
    if (seq_len > 0 && col + seq_len <= len) {
      // Validate continuation bytes
      for (size_t i = 1; i < seq_len; i++) {
        if (!is_utf8_continuation_byte((unsigned char)line[col + i])) {
          return false;
        }
      }
      // Accept any valid UTF-8 sequence as identifier start
      // (Unicode letters, symbols, etc.)
      return true;
    }
  }

  return false;
}

/**
 * @brief Check if a character can continue an identifier
 *
 * Identifiers can continue with:
 * - ASCII letters and digits (a-z, A-Z, 0-9)
 * - Underscore (_)
 * - Valid UTF-8 sequences (Unicode letters, digits, etc.)
 *
 * @param line The line buffer
 * @param col Current column position
 * @param len Length of the line
 * @return true if this position can continue an identifier
 */
static bool can_continue_identifier(const char *line, size_t col, size_t len) {
  if (col >= len)
    return false;

  unsigned char byte = (unsigned char)line[col];

  // ASCII alphanumeric and underscore. Dots are separate tokens so the parser
  // can distinguish qualified function names from postfix method calls.
  if (isalnum(byte) || byte == '_')
    return true;

  // Check for valid UTF-8 multi-byte sequence
  if (byte >= 0x80) {
    size_t seq_len = utf8_sequence_length(byte);
    if (seq_len > 0 && col + seq_len <= len) {
      // Validate continuation bytes
      for (size_t i = 1; i < seq_len; i++) {
        if (!is_utf8_continuation_byte((unsigned char)line[col + i])) {
          return false;
        }
      }
      // Accept any valid UTF-8 sequence as identifier continuation
      return true;
    }
  }

  return false;
}

/**
 * Token type names for debugging output
 * Must match KronosTokenType enum order exactly
 */
static const char *token_type_names[] = {
    "NUMBER",  "STRING",   "FSTRING",  "SET",      "LET",      "TO",
    "AS",      "IF",       "ELSE",     "ELSE_IF",  "FOR",      "WHILE",
    "BREAK",   "CONTINUE", "IN",       "RANGE",    "LIST",     "MAP",
    "AT",      "FROM",     "END",      "FUNCTION", "WITH",     "CALL",
    "RETURN",  "IMPORT",   "TRUE",     "FALSE",    "NULL",     "UNDEFINED",
    "IS",      "EQUAL",    "NOT",      "GREATER",  "LESS",     "THAN",
    "AND",     "OR",       "PRINT",    "DEBUG",    "PLUS",     "MINUS",
    "TIMES",
    "DIVIDED", "BY",       "MOD",      "DELETE",   "TRY",      "CATCH",
    "FINALLY", "RAISE",    "MATCH",    "CASE",     "DEFAULT",  "NAME",
    "COLON",    "COMMA",    "ELLIPSIS", "DOT",     "LPAREN", "RPAREN",
    "LBRACKET", "RBRACKET", "LANGLE",   "RANGLE",  "NEWLINE", "INDENT",
    "EOF"};

// Compile-time check to ensure array matches enum count
// This will cause a compilation error if they don't match
_Static_assert(sizeof(token_type_names) / sizeof(token_type_names[0]) ==
                   TOK_EOF + 1,
               "token_type_names array must match KronosTokenType enum count");

// Forward declarations
static void tokenizer_report_error(TokenizeError **out_err, const char *message,
                                   size_t line, size_t column);

// Static string constants for single-character/small tokens
// These are never freed, so we can use them directly without strdup()
static const char TOKEN_TEXT_COLON[] = ":";
static const char TOKEN_TEXT_COMMA[] = ",";
static const char TOKEN_TEXT_ELLIPSIS[] = "...";
static const char TOKEN_TEXT_DOT[] = ".";
static const char TOKEN_TEXT_EQUALS[] = "=";
static const char TOKEN_TEXT_MINUS[] = "minus";
static const char TOKEN_TEXT_LPAREN[] = "(";
static const char TOKEN_TEXT_RPAREN[] = ")";
static const char TOKEN_TEXT_LBRACKET[] = "[";
static const char TOKEN_TEXT_RBRACKET[] = "]";
static const char TOKEN_TEXT_LANGLE[] = "<";
static const char TOKEN_TEXT_RANGLE[] = ">";
static const char TOKEN_TEXT_NEWLINE[] = "\n";

// Token array initial capacity - starts small and grows as needed
#define TOKEN_ARRAY_INITIAL_CAPACITY 32

/**
 * @brief Check if a token text pointer points to a static string constant
 *
 * @param text Token text pointer to check
 * @return true if text points to a static constant, false if heap-allocated
 */
static bool is_static_token_text(const char *text) {
  return text == TOKEN_TEXT_COLON || text == TOKEN_TEXT_COMMA ||
         text == TOKEN_TEXT_ELLIPSIS || text == TOKEN_TEXT_EQUALS ||
         text == TOKEN_TEXT_MINUS || text == TOKEN_TEXT_NEWLINE ||
         text == TOKEN_TEXT_DOT || text == TOKEN_TEXT_LPAREN ||
         text == TOKEN_TEXT_RPAREN ||
         text == TOKEN_TEXT_LBRACKET || text == TOKEN_TEXT_RBRACKET ||
         text == TOKEN_TEXT_LANGLE || text == TOKEN_TEXT_RANGLE;
}

/**
 * @brief Allocate and initialize a new token array
 *
 * Creates a dynamically-growing array to hold tokens during tokenization.
 * Starts with capacity TOKEN_ARRAY_INITIAL_CAPACITY and grows as needed.
 *
 * @param out_err Optional pointer to receive error information
 * @return New token array, or NULL on allocation failure
 */
static TokenArray *token_array_new(TokenizeError **out_err) {
  TokenArray *arr = malloc(sizeof(TokenArray));
  if (!arr) {
    tokenizer_report_error(out_err, "Failed to allocate TokenArray structure",
                           0, 0);
    return NULL;
  }

  arr->capacity = TOKEN_ARRAY_INITIAL_CAPACITY;
  arr->count = 0;
  arr->tokens = malloc(sizeof(Token) * arr->capacity);
  if (!arr->tokens) {
    free(arr);
    tokenizer_report_error(out_err, "Failed to allocate TokenArray buffer", 0,
                           0);
    return NULL;
  }

  return arr;
}

// Forward declarations
static bool process_escape_sequence(char escaped_char, char *out_char);

/**
 * @brief Add a token to the array
 *
 * Automatically grows the array if needed. On failure, frees the token's
 * text if it was allocated.
 *
 * @param arr Token array to add to (modified)
 * @param token Token to add (text will be owned by array, passed by value)
 * @param out_err Optional pointer to receive error information
 * @param line_number Line number for error reporting (1-based)
 * @param column Column number for error reporting (1-based)
 * @return true on success, false on allocation failure
 */
static bool token_array_add(TokenArray *arr, const Token token,
                            TokenizeError **out_err, size_t line_number,
                            size_t column) {
  if (!arr)
    return false;

  if (arr->count >= arr->capacity) {
    size_t new_capacity = arr->capacity ? arr->capacity * 2 : 1;
    Token *new_tokens = realloc(arr->tokens, sizeof(Token) * new_capacity);
    if (!new_tokens) {
      tokenizer_report_error(out_err,
                             "Failed to allocate memory for token array growth",
                             line_number, column);
      // Free the token's text (we have a local copy, so this is safe)
      if (token.text)
        free((void *)token.text);
      return false;
    }
    arr->tokens = new_tokens;
    arr->capacity = new_capacity;
  }
  arr->tokens[arr->count++] = token;
  return true;
}

// Keyword entry structure (also defined in keywords_hash.c)
struct KeywordEntry {
  const char *keyword;
  KronosTokenType type;
};

// Perfect hash function generated by gperf
// Forward declaration - implementation in keywords_hash.c
const struct KeywordEntry *keyword_lookup(const char *str, unsigned int len);

/**
 * @brief Determine if a string matches a Kronos keyword
 *
 * DESIGN DECISION: gperf-generated perfect hash provides O(1) lookup with no
 * collisions (better than hash table or linear search). Generated at build
 * time.
 *
 * EDGE CASES: Non-keyword returns TOK_NAME, case-sensitive, exact match
 * required.
 *
 * @param text String to check (not null-terminated)
 * @param len Length of the string
 * @return Token type (keyword type or TOK_NAME if not a keyword)
 */
static KronosTokenType match_keyword(const char *text, size_t len) {
  const struct KeywordEntry *entry = keyword_lookup(text, (unsigned int)len);
  if (entry != NULL && entry->keyword != NULL) {
    return entry->type;
  }
  return TOK_NAME;
}

/**
 * @brief Process a single escape sequence character
 *
 * Converts escape sequence characters to their actual values.
 * Supports: \n, \t, \\, \", \', \r, \0
 *
 * @param escaped_char The character following the backslash
 * @param out_char Output parameter for the converted character
 * @return true if valid escape sequence, false otherwise
 */
static bool process_escape_sequence(char escaped_char, char *out_char) {
  switch (escaped_char) {
  case 'n':
    *out_char = '\n';
    return true;
  case 't':
    *out_char = '\t';
    return true;
  case '\\':
    *out_char = '\\';
    return true;
  case '"':
    *out_char = '"';
    return true;
  case '\'':
    *out_char = '\'';
    return true;
  case 'r':
    *out_char = '\r';
    return true;
  case '0':
    *out_char = '\0';
    return true;
  default:
    // Unknown escape sequence - return the character as-is
    *out_char = escaped_char;
    return true;
  }
}

/**
 * @brief Tokenize a single line of source code
 *
 * Processes one line, extracting all tokens. Handles:
 * - Numbers (integers and floats, with optional leading + or -)
 * - Strings and f-strings (with escape sequences)
 * - Multi-line strings with triple quotes (""" or ''')
 * - Keywords and identifiers
 * - Operators and punctuation
 * - Indentation tokens
 *
 * @param arr Token array to append tokens to
 * @param line The line to tokenize (should not include leading whitespace)
 * @param indent Indentation level in spaces (already calculated)
 * @param line_number 1-based line number for this line
 * @param full_source Complete source code (for multi-line string support)
 * @param source_pos Current position in full_source (updated when reading
 * multi-line strings)
 * @param source_len Total length of full_source
 * @param out_err Optional pointer to receive error information
 * @return true on success, false on error (e.g., unterminated string)
 */
static bool tokenize_line(TokenArray *arr, const char *line, int indent,
                          size_t line_number, const char *full_source,
                          size_t *source_pos, size_t source_len,
                          TokenizeError **out_err) {
  size_t len = strlen(line);
  size_t col = 0;

  // Skip leading whitespace to check if line is effectively empty
  size_t first_non_whitespace = 0;
  while (first_non_whitespace < len && (line[first_non_whitespace] == ' ' ||
                                        line[first_non_whitespace] == '\t')) {
    first_non_whitespace++;
  }

  // Check if line is effectively empty (only whitespace) or is a comment-only
  // line
  bool is_effectively_empty = (first_non_whitespace >= len);
  bool is_comment_only =
      (first_non_whitespace < len && line[first_non_whitespace] == '#');

  // Add indent token if line is not empty and not comment-only
  // Column is 1-based, so indent token starts at column 1
  if (len > 0 && !is_effectively_empty && !is_comment_only) {
    Token tok = {TOK_INDENT, NULL, 0, indent, line_number, 1};
    if (!token_array_add(arr, tok, out_err, line_number, 1))
      return false;
  }

  while (col < len) {
    // Skip whitespace
    while (col < len && (line[col] == ' ' || line[col] == '\t')) {
      col++;
    }

    if (col >= len)
      break;

    // Handle comments: # starts a comment that continues to end of line
    if (line[col] == '#') {
      // Skip everything from # to end of line
      col = len;
      break;
    }

    // Tokenize numbers (integers and floating-point)
    // Supports: 42, 3.14, 0.5, -42, +42, -3.14, etc.
    // Note: The negative sign (-) is part of the number literal (denotes
    // negative value), not a subtraction operator. Subtraction is handled by
    // the 'minus' keyword. Check for optional leading '+' or '-' when followed
    // by a digit
    bool has_sign = false;
    if ((line[col] == '+' || line[col] == '-') && (col + 1 < len) &&
        isdigit(line[col + 1])) {
      has_sign = true;
    }
    if (has_sign || isdigit(line[col])) {
      size_t start = col;
      if (has_sign) {
        col++; // consume sign
      }
      while (col < len && isdigit(line[col])) {
        col++;
      }
      if (col < len && line[col] == '.' && (col + 1 < len) &&
          isdigit(line[col + 1])) {
        col++; // consume '.'
        while (col < len && isdigit(line[col])) {
          col++;
        }
      }
      // Column is 1-based: indent (spaces) + position in line + 1
      size_t token_col = indent + start + 1;
      Token tok = {TOK_NUMBER, NULL, col - start, 0, line_number, token_col};
      char *text_buf = malloc(tok.length + 1);
      if (!text_buf) {
        tokenizer_report_error(out_err,
                               "Failed to allocate memory for number literal",
                               line_number, token_col);
        return false;
      }
      memcpy(text_buf, line + start, tok.length);
      text_buf[tok.length] = '\0';
      tok.text = text_buf;
      if (!token_array_add(arr, tok, out_err, line_number, token_col)) {
        free(text_buf);
        return false;
      }
      continue;
    }

    // Check for f-string prefix (f"..." or f'...' or f"""...""" or f'''...''')
    // F-strings allow embedded expressions like f"Hello {name}"
    bool is_fstring = false;
    bool is_triple_quote = false;
    if (col + 1 < len && line[col] == 'f' &&
        (line[col + 1] == '"' || line[col + 1] == '\'')) {
      is_fstring = true;
      col++; // Skip 'f'
      // Check for triple quotes
      if (col + 2 < len && line[col] == line[col + 1] &&
          line[col + 1] == line[col + 2]) {
        is_triple_quote = true;
      }
    } else if (col + 2 < len && ((line[col] == '"' && line[col + 1] == '"' &&
                                  line[col + 2] == '"') ||
                                 (line[col] == '\'' && line[col + 1] == '\'' &&
                                  line[col + 2] == '\''))) {
      is_triple_quote = true;
    }

    // Tokenize string literals (handles escape sequences and multi-line
    // strings) Supports both single and double quotes, and triple-quoted
    // multi-line strings
    if (line[col] == '"' || line[col] == '\'') {
      char quote_char = line[col];
      size_t quote_count = is_triple_quote ? 3 : 1;

      if (is_triple_quote) {
        // Multi-line string: read from full source across line boundaries
        // Calculate absolute position in full source
        size_t abs_pos = *source_pos + col;
        size_t start_pos = abs_pos + quote_count; // After opening quotes
        size_t pos = start_pos;
        bool closed = false;
        size_t escape_count = 0;

        // Read forward until we find closing triple quotes
        while (pos + 2 < source_len) {
          if (full_source[pos] == '\\') {
            // Handle escape sequences
            if (pos + 1 < source_len) {
              escape_count++;
              pos += 2; // Skip backslash and escaped char
              continue;
            } else {
              break;
            }
          } else if (full_source[pos] == quote_char &&
                     full_source[pos + 1] == quote_char &&
                     full_source[pos + 2] == quote_char) {
            closed = true;
            break;
          }
          pos++;
        }

        if (!closed) {
          size_t token_col = indent + col + 1;
          tokenizer_report_error(out_err,
                                 "Unterminated multi-line string literal",
                                 line_number, token_col);
          return false;
        }

        // Calculate content length (from start_pos to pos, excluding closing
        // quotes)
        size_t content_len = pos - start_pos;
        size_t actual_len = content_len - escape_count; // Escapes become 1 char

        size_t token_col = indent + (is_fstring ? col - 1 : col) + 1;
        Token tok = {is_fstring ? TOK_FSTRING : TOK_STRING,
                     NULL,
                     actual_len,
                     0,
                     line_number,
                     token_col};
        char *text_buf = malloc(actual_len + 1);
        if (!text_buf) {
          tokenizer_report_error(out_err,
                                 "Failed to allocate memory for string literal",
                                 line_number, token_col);
          return false;
        }

        // Copy content and process escape sequences
        size_t dest_pos = 0;
        pos = start_pos;
        while (pos < start_pos + content_len) {
          if (full_source[pos] == '\\' && pos + 1 < start_pos + content_len) {
            char converted_char;
            process_escape_sequence(full_source[pos + 1], &converted_char);
            text_buf[dest_pos++] = converted_char;
            pos += 2;
          } else {
            text_buf[dest_pos++] = full_source[pos++];
          }
        }
        text_buf[actual_len] = '\0';
        tok.text = text_buf;
        if (!token_array_add(arr, tok, out_err, line_number, token_col)) {
          free(text_buf);
          return false;
        }

        // Update source_pos to point after closing triple quotes
        *source_pos = pos + quote_count;
        // Return false to signal caller to skip to the new position
        // (The caller will need to handle this)
        return true;
      } else {
        // Single-line string: original logic
        size_t content_start = col + quote_count;
        size_t cursor = content_start;
        bool closed = false;
        size_t escape_count = 0;

        while (cursor < len) {
          if (line[cursor] == '\\') {
            cursor++;
            if (cursor < len) {
              escape_count++; // Escape sequence takes 2 chars but becomes 1
                              // char
              cursor++;
            } else {
              break;
            }
          } else if (line[cursor] == quote_char) {
            closed = true;
            break;
          } else {
            cursor++;
          }
        }

        if (!closed) {
          size_t token_col = indent + col + 1;
          tokenizer_report_error(out_err, "Unterminated string literal",
                                 line_number, token_col);
          return false;
        }

        size_t source_len = cursor - content_start;
        size_t actual_len = source_len - escape_count;

        size_t token_start_col = is_fstring ? col - 1 : col;
        size_t token_col = indent + token_start_col + 1;
        Token tok = {is_fstring ? TOK_FSTRING : TOK_STRING,
                     NULL,
                     actual_len,
                     0,
                     line_number,
                     token_col};
        char *text_buf = malloc(actual_len + 1);
        if (!text_buf) {
          tokenizer_report_error(out_err,
                                 "Failed to allocate memory for string literal",
                                 line_number, token_col);
          return false;
        }

        // Copy content and process escape sequences
        size_t dest_pos = 0;
        cursor = content_start;
        while (cursor < content_start + source_len) {
          if (line[cursor] == '\\' && cursor + 1 < content_start + source_len) {
            char converted_char;
            process_escape_sequence(line[cursor + 1], &converted_char);
            text_buf[dest_pos++] = converted_char;
            cursor += 2;
          } else {
            text_buf[dest_pos++] = line[cursor++];
          }
        }
        text_buf[actual_len] = '\0';
        tok.text = text_buf;
        if (!token_array_add(arr, tok, out_err, line_number, token_col)) {
          free(text_buf);
          return false;
        }
        col = cursor + quote_count; // Skip closing quote(s)
        continue;
      }
    }

    // Tokenize identifiers and keywords
    // Identifiers can contain letters, digits, and underscores. Dots are
    // emitted separately for qualified names and method chaining.
    // Supports UTF-8 Unicode characters in identifiers
    if (can_start_identifier(line, col, len)) {
      size_t start = col;
      // Advance past the first character (may be multi-byte UTF-8)
      unsigned char first_byte = (unsigned char)line[col];
      if (first_byte < 0x80) {
        col++; // ASCII
      } else {
        size_t seq_len = utf8_sequence_length(first_byte);
        if (seq_len > 0 && col + seq_len <= len) {
          col += seq_len;
        } else {
          col++; // Fallback: skip invalid byte
        }
      }
      // Continue reading identifier characters
      while (col < len && can_continue_identifier(line, col, len)) {
        unsigned char byte = (unsigned char)line[col];
        if (byte < 0x80) {
          col++; // ASCII
        } else {
          size_t seq_len = utf8_sequence_length(byte);
          if (seq_len > 0 && col + seq_len <= len) {
            col += seq_len;
          } else {
            col++; // Fallback: skip invalid byte
          }
        }
      }
      size_t word_len = col - start;
      KronosTokenType type = match_keyword(line + start, word_len);
      size_t token_col = indent + start + 1;
      Token tok = {type, NULL, word_len, 0, line_number, token_col};
      char *text_buf = malloc(tok.length + 1);
      if (!text_buf) {
        tokenizer_report_error(out_err,
                               "Failed to allocate memory for identifier token",
                               line_number, token_col);
        return false;
      }
      strncpy(text_buf, line + start, tok.length);
      text_buf[tok.length] = '\0';
      tok.text = text_buf;
      if (!token_array_add(arr, tok, out_err, line_number, token_col)) {
        free(text_buf);
        return false;
      }
      continue;
    }

    // Tokenize single-character punctuation
    // Colon is used for if/for/while statement headers
    if (line[col] == ':') {
      size_t token_col = indent + col + 1;
      Token tok = {TOK_COLON, TOKEN_TEXT_COLON, 1, 0, line_number, token_col};
      if (!token_array_add(arr, tok, out_err, line_number, token_col)) {
        return false;
      }
      col++;
      continue;
    }

    if (line[col] == ',') {
      size_t token_col = indent + col + 1;
      Token tok = {TOK_COMMA, TOKEN_TEXT_COMMA, 1, 0, line_number, token_col};
      if (!token_array_add(arr, tok, out_err, line_number, token_col)) {
        return false;
      }
      col++;
      continue;
    }

    // Handle ellipsis (...) for variadic parameters
    if (line[col] == '.' && col + 2 < len && line[col + 1] == '.' &&
        line[col + 2] == '.') {
      size_t token_col = indent + col + 1;
      Token tok = {TOK_ELLIPSIS, TOKEN_TEXT_ELLIPSIS, 3, 0, line_number,
                   token_col};
      if (!token_array_add(arr, tok, out_err, line_number, token_col)) {
        return false;
      }
      col += 3;
      continue;
    }

    if (line[col] == '.') {
      size_t token_col = indent + col + 1;
      Token tok = {TOK_DOT, TOKEN_TEXT_DOT, 1, 0, line_number, token_col};
      if (!token_array_add(arr, tok, out_err, line_number, token_col)) {
        return false;
      }
      col++;
      continue;
    }

    // Handle '-' as operator token when not part of a number
    // (for unary negation support)
    if (line[col] == '-') {
      size_t token_col = indent + col + 1;
      Token tok = {TOK_MINUS, TOKEN_TEXT_MINUS, 5, 0, line_number, token_col};
      if (!token_array_add(arr, tok, out_err, line_number, token_col)) {
        return false;
      }
      col++;
      continue;
    }

    // Handle parentheses for expression grouping
    if (line[col] == '(') {
      size_t token_col = indent + col + 1;
      Token tok = {TOK_LPAREN, TOKEN_TEXT_LPAREN, 1, 0, line_number, token_col};
      if (!token_array_add(arr, tok, out_err, line_number, token_col)) {
        return false;
      }
      col++;
      continue;
    }

    if (line[col] == ')') {
      size_t token_col = indent + col + 1;
      Token tok = {TOK_RPAREN, TOKEN_TEXT_RPAREN, 1, 0, line_number, token_col};
      if (!token_array_add(arr, tok, out_err, line_number, token_col)) {
        return false;
      }
      col++;
      continue;
    }

    if (line[col] == '[') {
      size_t token_col = indent + col + 1;
      Token tok = {TOK_LBRACKET, TOKEN_TEXT_LBRACKET, 1, 0, line_number,
                   token_col};
      if (!token_array_add(arr, tok, out_err, line_number, token_col)) {
        return false;
      }
      col++;
      continue;
    }

    if (line[col] == ']') {
      size_t token_col = indent + col + 1;
      Token tok = {TOK_RBRACKET, TOKEN_TEXT_RBRACKET, 1, 0, line_number,
                   token_col};
      if (!token_array_add(arr, tok, out_err, line_number, token_col)) {
        return false;
      }
      col++;
      continue;
    }

    if (line[col] == '<') {
      size_t token_col = indent + col + 1;
      Token tok = {TOK_LANGLE, TOKEN_TEXT_LANGLE, 1, 0, line_number,
                   token_col};
      if (!token_array_add(arr, tok, out_err, line_number, token_col)) {
        return false;
      }
      col++;
      continue;
    }

    if (line[col] == '>') {
      size_t token_col = indent + col + 1;
      Token tok = {TOK_RANGLE, TOKEN_TEXT_RANGLE, 1, 0, line_number,
                   token_col};
      if (!token_array_add(arr, tok, out_err, line_number, token_col)) {
        return false;
      }
      col++;
      continue;
    }

    // Handle '=' for default parameter values (e.g., function foo with x = 5:)
    if (line[col] == '=') {
      size_t token_col = indent + col + 1;
      Token tok = {TOK_EQUAL, TOKEN_TEXT_EQUALS, 1, 0, line_number, token_col};
      if (!token_array_add(arr, tok, out_err, line_number, token_col)) {
        return false;
      }
      col++;
      continue;
    }

    // Unknown character - report error
    size_t token_col = indent + col + 1;
    tokenizer_report_error(out_err, "Unknown character encountered",
                           line_number, token_col);
    return false;
  }

  // Add newline token to mark end of line (if line had content)
  // Empty lines and comment-only lines don't get newline tokens to avoid
  // clutter
  if (len > 0 && !is_effectively_empty && !is_comment_only) {
    // Newline is at the end of the line
    size_t token_col = indent + len + 1;
    Token tok = {TOK_NEWLINE, TOKEN_TEXT_NEWLINE, 1, 0, line_number, token_col};
    if (!token_array_add(arr, tok, out_err, line_number, token_col)) {
      return false;
    }
  }
  return true;
}

/**
 * @brief Free a tokenization error structure
 *
 * Releases memory allocated for an error message and the error structure
 * itself.
 *
 * @param err Error structure to free (safe to pass NULL)
 */
void tokenize_error_free(TokenizeError *err) {
  if (!err)
    return;
  free(err->message);
  free(err);
}

/**
 * @brief Report a tokenization error
 *
 * Creates and stores an error structure with message and position information.
 * Only sets the error if out_err is provided and no error is already set.
 *
 * @param out_err Pointer to error output (can be NULL to ignore)
 * @param message Error message (will be copied)
 * @param line Line number where error occurred (1-indexed)
 * @param column Column number where error occurred (1-indexed)
 */
static void tokenizer_report_error(TokenizeError **out_err, const char *message,
                                   size_t line, size_t column) {
  if (!out_err || *out_err)
    return;

  TokenizeError *err = malloc(sizeof(TokenizeError));
  if (!err)
    return;

  err->message = strdup(message ? message : "Tokenizer error");
  if (!err->message) {
    free(err);
    return;
  }
  err->line = line;
  err->column = column;
  *out_err = err;
}

/**
 * @brief Tokenize Kronos source code with configurable tab width
 *
 * Main entry point for lexical analysis. Splits source into lines, calculates
 * indentation, and tokenizes each line. Handles mixed indentation errors
 * (spaces and tabs in the same block).
 *
 * @param source Complete source code to tokenize (must not be NULL)
 * @param out_err Optional pointer to receive error information
 * @param tab_width Tab width in spaces (default: 8). Must be > 0.
 *                  If 0 is passed, defaults to 8.
 * @return Token array on success, NULL on error
 */
TokenArray *tokenize_with_tab_width(const char *source, TokenizeError **out_err,
                                    int tab_width) {
  // Use default tab width if invalid value provided
  if (tab_width <= 0) {
    tab_width = 8;
  }
  // Initialize error output
  if (out_err)
    *out_err = NULL;

  // Validate input
  if (!source) {
    tokenizer_report_error(out_err, "Source code must not be NULL", 0, 0);
    return NULL;
  }

  TokenArray *arr = token_array_new(out_err);
  if (!arr) {
    return NULL;
  }

  size_t source_len = strlen(source);
  // Process source line by line
  const char *line_start = source;
  const char *line_end;
  size_t line_number = 1;
  size_t source_pos =
      0; // Track absolute position in source for multi-line strings

  while (*line_start && source_pos < source_len) {
    // Find the end of the current line (newline or end of string)
    line_end = line_start;
    while (*line_end && *line_end != '\n') {
      line_end++;
    }

    // Calculate line length
    size_t line_len = line_end - line_start;

    // Calculate indentation level
    // Tabs are treated as TOKENIZER_TAB_WIDTH spaces
    // Mixed spaces and tabs in the same line is reported as an error but
    // tokenization continues (recovery mode)
    int indent = 0;
    bool saw_space = false;
    bool saw_tab = false;
    size_t i = 0;
    for (; i < line_len; i++) {
      char c = line_start[i];
      if (c == ' ') {
        saw_space = true;
        indent++;
      } else if (c == '\t') {
        saw_tab = true;
        indent += tab_width;
      } else {
        break; // End of leading whitespace
      }

      // Check for mixed indentation
      // Report error but continue processing (recovery mode)
      if (saw_space && saw_tab) {
        // Report error but don't abort - allow recovery
        // Use the indentation calculated so far
        tokenizer_report_error(out_err,
                               "Mixed indentation (spaces and tabs detected "
                               "on the same line)",
                               line_number, 1);
        // Continue processing with the indentation calculated so far
        break;
      }
    }

    // Extract line content (after leading whitespace)
    const char *content_start = line_start + i;
    size_t content_len = line_len - i;

    if (content_len > 0) {
      char *line = malloc(content_len + 1);
      if (!line) {
        tokenizer_report_error(out_err,
                               "Failed to allocate memory while tokenizing",
                               line_number, 1);
        token_array_free(arr);
        return NULL;
      }
      strncpy(line, content_start, content_len);
      line[content_len] = '\0';

      size_t old_source_pos = source_pos;
      if (!tokenize_line(arr, line, indent, line_number, source, &source_pos,
                         source_len, out_err)) {
        if (out_err && !*out_err) {
          tokenizer_report_error(
              out_err, "Failed to allocate memory while tokenizing line",
              line_number, 1);
        } else if (!out_err) {
          // out_err is NULL, cannot report error - this is a memory allocation
          // failure that cannot be communicated to caller
          // Free resources and return NULL
          token_array_free(arr);
          free(line);
          return NULL;
        }
        free(line);
        token_array_free(arr);
        return NULL;
      }
      free(line);

      // If source_pos advanced beyond current line, skip to that position
      // (multi-line string consumed multiple lines)
      if (source_pos > old_source_pos + line_len) {
        // Find the line that source_pos points to
        line_start = source + source_pos;
        // Find the start of the current line
        while (line_start > source && line_start[-1] != '\n') {
          line_start--;
        }
        // Count lines to update line_number
        const char *p = source;
        line_number = 1;
        while (p < line_start) {
          if (*p == '\n') {
            line_number++;
          }
          p++;
        }
        continue; // Process the new line
      }
    }

    // Move to next line
    source_pos = line_end - source;
    if (*line_end == '\n') {
      source_pos++; // Skip newline
    }
    line_start = line_end;
    if (*line_start == '\n')
      line_start++;
    line_number++;
  }

  // Add end-of-file token to mark completion
  // EOF is at the end of the last line (or line 1 if file is empty)
  size_t eof_line = line_number > 1 ? line_number - 1 : 1;
  Token eof = {TOK_EOF, NULL, 0, 0, eof_line, 1};
  if (!token_array_add(arr, eof, out_err, eof_line, 1)) {
    if (out_err && !*out_err) {
      tokenizer_report_error(out_err, "Failed to allocate memory for EOF token",
                             eof_line, 1);
    } else if (!out_err) {
      // out_err is NULL, cannot report error - this is a memory allocation
      // failure that cannot be communicated to caller
      // Free resources and return NULL
      token_array_free(arr);
      return NULL;
    }
    token_array_free(arr);
    return NULL;
  }

  return arr;
}

/**
 * @brief Tokenize Kronos source code (default tab width)
 *
 * Wrapper around tokenize_with_tab_width() that uses the default tab width
 * of 8. This maintains backward compatibility with existing code.
 *
 * @param source Complete source code to tokenize (must not be NULL)
 * @param out_err Optional pointer to receive error information
 * @return Token array on success, NULL on error
 */
TokenArray *tokenize(const char *source, TokenizeError **out_err) {
  return tokenize_with_tab_width(source, out_err, 8);
}

/**
 * @brief Free resources owned by a single token
 *
 * Releases the token's text string if it was allocated.
 *
 * @param token Token to free (safe to pass NULL)
 */
void token_free(Token *token) {
  if (!token)
    return;
  // Only free heap-allocated text, not static constants
  if (token->text && !is_static_token_text(token->text)) {
    free((char *)token->text);
  }
  token->text = NULL;
}

/**
 * @brief Free a token array and all its tokens
 *
 * Releases all token text strings and the array structure itself.
 * Uses token_free() internally to ensure consistent behavior.
 *
 * @param array Token array to free (safe to pass NULL)
 */
void token_array_free(TokenArray *array) {
  if (!array)
    return;

  // Free each token's text using token_free() for consistency
  for (size_t i = 0; i < array->count; i++) {
    token_free(&array->tokens[i]);
  }
  free(array->tokens);
  free(array);
}

/**
 * @brief Print a token for debugging
 *
 * Outputs the token type and value in a human-readable format.
 * Useful for debugging tokenization issues.
 *
 * @param token Token to print (safe to pass NULL)
 */
void token_print(Token *token) {
  if (!token)
    return;

  // Bounds check before indexing token_type_names
  const char *type_name;
  size_t type_names_count =
      sizeof(token_type_names) / sizeof(token_type_names[0]);
  if (token->type < type_names_count) {
    type_name = token_type_names[token->type];
  } else {
    type_name = "UNKNOWN";
  }

  printf("%-12s", type_name);
  if (token->type == TOK_INDENT) {
    printf(" (indent=%d)", token->indent_level);
  } else if (token->text) {
    printf(" '%s'", token->text);
  }
  printf("\n");
}
