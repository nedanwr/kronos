#define _POSIX_C_SOURCE 200809L
#include "../../src/compiler/compiler.h"
#include "../../src/core/gc.h"
#include "../../src/frontend/parser.h"
#include "../../src/frontend/tokenizer.h"
#include "../../src/vm/vm.h"
#include "../framework/test_framework.h"
#include <math.h>
#include <time.h>

static Bytecode *compile_string(const char *source) {
  TokenizeError *error = NULL;
  TokenArray *tokens = tokenize(source, &error);
  if (error || !tokens) {
    tokenize_error_free(error);
    token_array_free(tokens);
    return NULL;
  }
  AST *ast = parse(tokens, NULL);
  token_array_free(tokens);
  if (!ast)
    return NULL;
  const char *compile_error = NULL;
  Bytecode *bytecode = compile(ast, &compile_error);
  ast_free(ast);
  if (compile_error) {
    bytecode_free(bytecode);
    return NULL;
  }
  return bytecode;
}

TEST(vm_date_bounded_inputs_and_cleanup) {
  const char *sources[] = {
      "set result to call parse_date with text, pattern\n",
      "import time\nset result to call time.parse_date with text, pattern\n",
      "set result to text.parse_date(pattern)\n",
  };
  const char text[] = "2024-02-29 23:59:59";
  const char pattern[] = "%Y-%m-%d %H:%M:%S";
  for (size_t form = 0; form < sizeof(sources) / sizeof(sources[0]); form++) {
    Bytecode *bytecode = compile_string(sources[form]);
    ASSERT_PTR_NOT_NULL(bytecode);
    /* Test every prefix of both buffers, including their embedded NULs. */
    for (size_t n = 0; n <= sizeof(text); n++) {
      for (size_t f = 0; f <= sizeof(pattern); f++) {
        size_t before = gc_get_object_count();
        KronosVM *vm = vm_new();
        ASSERT_PTR_NOT_NULL(vm);
        KronosValue *input = value_new_string(text, n);
        KronosValue *format = value_new_string(pattern, f);
        ASSERT_PTR_NOT_NULL(input);
        ASSERT_PTR_NOT_NULL(format);
        ASSERT_INT_EQ(vm_set_global(vm, "text", input, false, NULL), 0);
        ASSERT_INT_EQ(vm_set_global(vm, "pattern", format, false, NULL), 0);
        value_release(input);
        value_release(format);
        bool valid = (n == 10 && f == 8) || (n == 11 && f == 9) ||
                     (n == 13 && f == 11) || (n == 14 && f == 12) ||
                     (n == 16 && f == 14) || (n == 17 && f == 15) ||
                     (n == 19 && f == 17);
        int status = vm_execute(vm, bytecode);
        if (valid) {
          ASSERT_INT_EQ(status, 0);
          ASSERT_PTR_NOT_NULL(vm_get_global(vm, "result"));
          ASSERT_INT_EQ(vm_get_global(vm, "result")->type, VAL_NUMBER);
        } else {
          ASSERT_TRUE(status != 0);
          ASSERT_INT_EQ(vm->last_error_code, KRONOS_ERR_RUNTIME);
        }
        vm_free(vm);
        ASSERT_EQ(gc_get_object_count(), before);
      }
    }
    bytecode_free(bytecode);
  }
}

/* Each test restores the process zone so the full unit suite is unaffected. */
static void date_set_zone(const char *zone) {
#ifdef _WIN32
  _putenv_s("TZ", zone ? zone : "");
  _tzset();
#else
  if (zone)
    setenv("TZ", zone, 1);
  else
    unsetenv("TZ");
  tzset();
#endif
}

static bool date_case(Bytecode *bytecode, const char *text, const char *pattern,
                      bool valid, double expected, double alternative,
                      const char *formatted) {
  size_t before = gc_get_object_count();
  KronosVM *vm = vm_new();
  if (!vm)
    return false;
  KronosValue *input = value_new_string(text, strlen(text));
  KronosValue *format = value_new_string(pattern, strlen(pattern));
  bool ok = input && format &&
            vm_set_global(vm, "text", input, false, NULL) == 0 &&
            vm_set_global(vm, "pattern", format, false, NULL) == 0;
  value_release(input);
  value_release(format);
  if (ok) {
    int status = vm_execute(vm, bytecode);
    KronosValue *result = vm_get_global(vm, "result");
    KronosValue *output = vm_get_global(vm, "formatted");
    if (valid) {
      ok = status == 0 && result && result->type == VAL_NUMBER &&
           (result->as.number == expected || result->as.number == alternative) &&
           output && output->type == VAL_STRING &&
           strcmp(output->as.string.data, formatted) == 0;
      if (!ok && result && result->type == VAL_NUMBER)
        fprintf(stderr, "Timestamp %.0f, expected %.0f or %.0f\n",
                result->as.number, expected, alternative);
    } else {
      ok = status != 0 && vm->last_error_code == KRONOS_ERR_RUNTIME;
    }
  }
  if (!ok)
    fprintf(stderr, "Date case failed: %s / %s (%s)\n", text, pattern,
            vm->last_error_message ? vm->last_error_message : "unexpected result");
  vm_free(vm);
  return ok && gc_get_object_count() == before;
}

TEST(vm_date_calendar_and_local_time_all_call_forms) {
  const char *zone = getenv("TZ");
  char *saved_zone = zone ? strdup(zone) : NULL;
  const char *sources[] = {
      "set result to call parse_date with text, pattern\n",
      "import time\nset result to call time.parse_date with text, pattern\n",
      "set result to text.parse_date(pattern)\n",
  };
  const struct {
    const char *text;
    const char *pattern;
    double timestamp;
    const char *formatted;
  } cases[] = {
      {"1970-01-01", "%Y-%m-%d", 0, "1970-01-01 00:00:00"},
      {"2000-02-29", "%Y-%m-%d", 951782400, "2000-02-29 00:00:00"},
      {"2024-02-29 23:59:59", "%Y-%m-%d %H:%M:%S", 1709251199,
       "2024-02-29 23:59:59"},
      {"2038-01-19 03:14:08", "%Y-%m-%d %H:%M:%S", 2147483648.0,
       "2038-01-19 03:14:08"},
      {"2100-03-01", "%Y-%m-%d", 4107542400.0, "2100-03-01 00:00:00"},
      {"2400-02-29", "%Y-%m-%d", 13574563200.0, "2400-02-29 00:00:00"},
      {"3000-12-31 23:59:59", "%Y-%m-%d %H:%M:%S", 32535215999.0,
       "3000-12-31 23:59:59"},
      {"%2026/09/23%", "%%%Y/%m/%d%%", 1790121600, "2026-09-23 00:00:00"},
      {"23092026T081509", "%d%m%YT%H%M%S", 1790151309, "2026-09-23 08:15:09"},
  };
  const char *invalid[] = {
      "0000-01-01", "1900-02-29", "2100-02-29", "2026-02-29", "2026-04-31",
      "2026-00-01", "2026-13-01", "2026-01-00", "2026-01-32", "2026-1-01",
      "2026-01-1", "2026-01-01x", "2026-01-01 ", " 2026-01-01",
  };
  bool ok = true;
  for (size_t form = 0; ok && form < sizeof(sources) / sizeof(sources[0]); form++) {
    char source[256];
    snprintf(source, sizeof(source), "%s%s", sources[form],
             "set formatted to result.format_date(\"%Y-%m-%d %H:%M:%S\")\n");
    Bytecode *bytecode = compile_string(source);
    if (!bytecode) {
      ok = false;
      break;
    }
    date_set_zone("UTC0");
    for (size_t i = 0; ok && i < sizeof(cases) / sizeof(cases[0]); i++)
      ok = date_case(bytecode, cases[i].text, cases[i].pattern, true,
                     cases[i].timestamp, cases[i].timestamp, cases[i].formatted);
    for (size_t i = 0; ok && i < sizeof(invalid) / sizeof(invalid[0]); i++)
      ok = date_case(bytecode, invalid[i], "%Y-%m-%d", false, 0, 0, NULL);
#ifdef _WIN32
    /* The UCRT represents UTC timestamps 0 through _MAX__TIME64_T
     * (32536799999, 3001-01-19 07:59:59 UTC). */
    if (ok)
      ok = date_case(bytecode, "1969-12-31 23:59:59", "%Y-%m-%d %H:%M:%S",
                     false, 0, 0, NULL);
    if (ok)
      ok = date_case(bytecode, "1970-01-01 00:00:00", "%Y-%m-%d %H:%M:%S",
                     true, 0, 0, "1970-01-01 00:00:00");
    if (ok)
      ok = date_case(bytecode, "3001-01-19 07:59:59", "%Y-%m-%d %H:%M:%S",
                     true, 32536799999.0, 32536799999.0,
                     "3001-01-19 07:59:59");
    if (ok)
      ok = date_case(bytecode, "3001-01-19 08:00:00", "%Y-%m-%d %H:%M:%S",
                     false, 0, 0, NULL);
#else
    if (ok)
      ok = date_case(bytecode, "1969-12-31 23:59:59", "%Y-%m-%d %H:%M:%S",
                     true, -1, -1, "1969-12-31 23:59:59");
    if (ok)
      ok = date_case(bytecode, "3001-01-19 08:00:00", "%Y-%m-%d %H:%M:%S",
                     true, 32536800000.0, 32536800000.0,
                     "3001-01-19 08:00:00");
#endif
    date_set_zone("EST5EDT");
#ifdef _WIN32
    /* The same UTC limits apply to local times, shifted by the zone offset. */
    if (ok)
      ok = date_case(bytecode, "1969-12-31 18:59:59", "%Y-%m-%d %H:%M:%S",
                     false, 0, 0, NULL);
    if (ok)
      ok = date_case(bytecode, "1969-12-31 19:00:00", "%Y-%m-%d %H:%M:%S",
                     true, 0, 0, "1969-12-31 19:00:00");
    if (ok)
      ok = date_case(bytecode, "3001-01-19 02:59:59", "%Y-%m-%d %H:%M:%S",
                     true, 32536799999.0, 32536799999.0,
                     "3001-01-19 02:59:59");
    if (ok)
      ok = date_case(bytecode, "3001-01-19 03:00:00", "%Y-%m-%d %H:%M:%S",
                     false, 0, 0, NULL);
#endif
    if (ok)
      ok = date_case(bytecode, "2026-01-15 12:00:00", "%Y-%m-%d %H:%M:%S",
                     true, 1768496400, 1768496400, "2026-01-15 12:00:00");
    if (ok)
      ok = date_case(bytecode, "2026-07-15 12:00:00", "%Y-%m-%d %H:%M:%S",
                     true, 1784131200, 1784131200, "2026-07-15 12:00:00");
    if (ok)
      ok = date_case(bytecode, "2026-03-08 02:30:00", "%Y-%m-%d %H:%M:%S",
                     false, 0, 0, NULL);
    if (ok)
      ok = date_case(bytecode, "2026-11-01 01:30:00", "%Y-%m-%d %H:%M:%S",
                     true, 1793511000, 1793514600, "2026-11-01 01:30:00");
    bytecode_free(bytecode);
  }
  date_set_zone(saved_zone);
  free(saved_zone);
  ASSERT_TRUE(ok);
}
/* Runs format_date in every call form; returns NULL when it raises. */
static char *format_date_result(const char *source, double stamp, bool *failed) {
  size_t before = gc_get_object_count();
  *failed = true;
  Bytecode *bytecode = compile_string(source);
  KronosVM *vm = bytecode ? vm_new() : NULL;
  KronosValue *value = value_new_number(stamp);
  char *formatted = NULL;
  if (vm && value && vm_set_global(vm, "stamp", value, false, NULL) == 0) {
    int status = vm_execute(vm, bytecode);
    KronosValue *result = vm_get_global(vm, "result");
    if (status == 0 && result && result->type == VAL_STRING)
      formatted = strdup(result->as.string.data);
    else if (status != 0 && vm->last_error_code == KRONOS_ERR_RUNTIME &&
             vm->last_error_message &&
             strcmp(vm->last_error_message, "Invalid date value") == 0)
      *failed = false;
    if (formatted)
      *failed = false;
  }
  value_release(value);
  vm_free(vm);
  bytecode_free(bytecode);
  if (gc_get_object_count() != before) {
    free(formatted);
    *failed = true;
    return NULL;
  }
  return formatted;
}

TEST(vm_format_date_unrepresentable_and_fractional_timestamps) {
  const char *zone = getenv("TZ");
  char *saved_zone = zone ? strdup(zone) : NULL;
  date_set_zone("UTC0");
  const char *sources[] = {
      "set result to call format_date with stamp, \"%Y-%m-%d %H:%M:%S\"\n",
      "import time\nset result to call time.format_date with stamp, \"%Y-%m-%d %H:%M:%S\"\n",
      "set result to stamp.format_date(\"%Y-%m-%d %H:%M:%S\")\n",
  };
  /* Each would make the time_t conversion undefined without a range check. */
  const double invalid[] = {
      NAN, INFINITY, -INFINITY, 1e300, -1e300, 9223372036854775808.0,
      -9223372036854775808.0,
      -9223372036854777856.0, 1e17, -1e17,
  };
  bool ok = true;
  for (size_t form = 0; ok && form < sizeof(sources) / sizeof(sources[0]); form++) {
    bool failed;
    for (size_t i = 0; ok && i < sizeof(invalid) / sizeof(invalid[0]); i++) {
      char *formatted = format_date_result(sources[form], invalid[i], &failed);
      if (failed || formatted)
        fprintf(stderr, "format_date accepted or mishandled %g\n", invalid[i]);
      ok = !failed && !formatted;
      free(formatted);
    }
    /* Fractions floor to the second that contains them. */
    const struct {
      double stamp;
      const char *expected;
    } fractional[] = {
        {0.0, "1970-01-01 00:00:00"},
        {0.999, "1970-01-01 00:00:00"},
        {1.5, "1970-01-01 00:00:01"},
        {1790151309.75, "2026-09-23 08:15:09"},
#ifndef _WIN32
        {-0.5, "1969-12-31 23:59:59"},
        {-1.0, "1969-12-31 23:59:59"},
        {-1.5, "1969-12-31 23:59:58"},
#endif
    };
    for (size_t i = 0; ok && i < sizeof(fractional) / sizeof(fractional[0]); i++) {
      char *formatted = format_date_result(sources[form], fractional[i].stamp,
                                           &failed);
      ok = !failed && formatted && strcmp(formatted, fractional[i].expected) == 0;
      if (!ok)
        fprintf(stderr, "format_date %.3f gave %s, expected %s\n",
                fractional[i].stamp, formatted ? formatted : "an error",
                fractional[i].expected);
      free(formatted);
    }
#ifdef _WIN32
    /* The UCRT cannot represent any instant before the epoch. */
    const double before_epoch[] = {-0.5, -1.0};
    for (size_t i = 0; ok && i < 2; i++) {
      char *formatted = format_date_result(sources[form], before_epoch[i], &failed);
      ok = !failed && !formatted;
      free(formatted);
    }
#endif
  }
  date_set_zone(saved_zone);
  free(saved_zone);
  ASSERT_TRUE(ok);
}

TEST(vm_date_argument_errors_and_recovery) {
  const char *expressions[] = {
      "call parse_date", "call parse_date with \"2026-01-01\"",
      "call parse_date with \"2026-01-01\", \"%Y-%m-%d\", 1",
      "call time.parse_date", "call time.parse_date with \"2026-01-01\"",
      "\"2026-01-01\".parse_date()",
      "\"2026-01-01\".parse_date(\"%Y-%m-%d\", 1)",
      "call parse_date with 42, \"%Y-%m-%d\"",
      "call time.parse_date with \"2026-01-01\", null",
      "42.parse_date(\"%Y-%m-%d\")",
      "\"2026-01-01\".parse_date([])",
      "\"2026-01-01 24:00:00\".parse_date(\"%Y-%m-%d %H:%M:%S\")",
      "\"2026-01-01 00:60:00\".parse_date(\"%Y-%m-%d %H:%M:%S\")",
      "\"2026-01-01 00:00:60\".parse_date(\"%Y-%m-%d %H:%M:%S\")",
      "\"2026-01-01\".parse_date(\"%F\")",
      "\"2026-01-01 2026\".parse_date(\"%Y-%m-%d %Y\")",
  };
  for (size_t i = 0; i < sizeof(expressions) / sizeof(expressions[0]); i++) {
    size_t before = gc_get_object_count();
    char source[512];
    snprintf(source, sizeof(source),
             "import time\nlet caught to 0\nfor i in range 1 to 100:\n"
             "    try:\n        print %s\n    catch err:\n"
             "        let caught to caught plus 1\n"
             "set result to \"2026-01-01\".parse_date(\"%%Y-%%m-%%d\")"
             ".format_date(\"%%Y-%%m-%%d\")\n", expressions[i]);
    Bytecode *bytecode = compile_string(source);
    ASSERT_PTR_NOT_NULL(bytecode);
    KronosVM *vm = vm_new();
    ASSERT_PTR_NOT_NULL(vm);
    ASSERT_INT_EQ(vm_execute(vm, bytecode), 0);
    if (vm_get_global(vm, "caught")->as.number != 100)
      fprintf(stderr, "Failed repeated catch: %s\n", expressions[i]);
    ASSERT_DOUBLE_EQ(vm_get_global(vm, "caught")->as.number, 100);
    ASSERT_STR_EQ(vm_get_global(vm, "result")->as.string.data, "2026-01-01");
    ASSERT_EQ(vm->exception_handler_count, 0);
    vm_free(vm);
    bytecode_free(bytecode);
    ASSERT_EQ(gc_get_object_count(), before);
  }
}
