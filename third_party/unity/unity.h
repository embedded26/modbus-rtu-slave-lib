/**
 * @file unity.h
 * @brief Minimal, self-contained C unit-test micro-framework.
 *
 * This is a small, from-scratch implementation that follows the same
 * well-known assertion-macro naming conventions as the popular open-source
 * "Unity" C test framework (TEST_ASSERT_*, RUN_TEST, UNITY_BEGIN/END),
 * so that test files read in a familiar, idiomatic style. It is written
 * independently for this project to guarantee the test suite builds
 * fully offline, with zero network fetches and zero external
 * dependencies beyond the C standard library.
 *
 * Supported subset: equality/inequality/boolean/NULL assertions, array
 * assertions, and a simple pass/fail/summary runner. This is sufficient
 * for the CRC, framing, dispatch, and register-map tests in test/.
 */
#ifndef UNITY_H
#define UNITY_H

#include <stdio.h>
#include <string.h>

extern int unity_tests_run;
extern int unity_tests_failed;
extern int unity_current_test_failed;
extern const char *unity_current_test_name;

void unity_begin(void);
int unity_end(void);
void unity_run_test(void (*test_func)(void), const char *name);

void unity_fail(const char *file, int line, const char *msg);

#define UNITY_BEGIN() unity_begin()
#define UNITY_END() unity_end()

#define RUN_TEST(fn) unity_run_test(fn, #fn)

#define TEST_ASSERT_TRUE(cond)                                                  \
    do {                                                                       \
        if (!(cond)) {                                                         \
            unity_fail(__FILE__, __LINE__, "Expected true: " #cond);           \
            return;                                                            \
        }                                                                      \
    } while (0)

#define TEST_ASSERT_FALSE(cond)                                                 \
    do {                                                                       \
        if ((cond)) {                                                          \
            unity_fail(__FILE__, __LINE__, "Expected false: " #cond);          \
            return;                                                            \
        }                                                                      \
    } while (0)

#define TEST_ASSERT_NULL(ptr)                                                   \
    do {                                                                       \
        if ((ptr) != NULL) {                                                   \
            unity_fail(__FILE__, __LINE__, "Expected NULL: " #ptr);            \
            return;                                                            \
        }                                                                      \
    } while (0)

#define TEST_ASSERT_NOT_NULL(ptr)                                               \
    do {                                                                       \
        if ((ptr) == NULL) {                                                  \
            unity_fail(__FILE__, __LINE__, "Expected non-NULL: " #ptr);       \
            return;                                                            \
        }                                                                      \
    } while (0)

#define TEST_ASSERT_EQUAL_INT(expected, actual) unity_assert_equal_int((long)(expected), (long)(actual), __FILE__, __LINE__, #expected, #actual)
#define TEST_ASSERT_EQUAL_UINT(expected, actual) unity_assert_equal_int((long)(expected), (long)(actual), __FILE__, __LINE__, #expected, #actual)
#define TEST_ASSERT_EQUAL_HEX16(expected, actual) unity_assert_equal_int((long)(expected), (long)(actual), __FILE__, __LINE__, #expected, #actual)
#define TEST_ASSERT_EQUAL(expected, actual) unity_assert_equal_int((long)(expected), (long)(actual), __FILE__, __LINE__, #expected, #actual)

#define TEST_ASSERT_EQUAL_MEMORY(expected, actual, len)                                                 \
    do {                                                                                                \
        if (memcmp((expected), (actual), (size_t)(len)) != 0) {                                         \
            unity_fail(__FILE__, __LINE__, "Memory mismatch: " #expected " != " #actual);               \
            return;                                                                                     \
        }                                                                                                \
    } while (0)

/* Implemented as a function (not a macro expression) so it can "return"
 * out of the calling test function on failure via the macro wrapper. */
void unity_assert_equal_int_impl(long expected, long actual, const char *file, int line,
                                  const char *expected_str, const char *actual_str, int *failed_out);

#define unity_assert_equal_int(expected, actual, file, line, expected_str, actual_str)                  \
    do {                                                                                                \
        int _unity_failed = 0;                                                                          \
        unity_assert_equal_int_impl((expected), (actual), (file), (line), (expected_str), (actual_str), &_unity_failed); \
        if (_unity_failed) {                                                                             \
            return;                                                                                     \
        }                                                                                                \
    } while (0)

#endif /* UNITY_H */
