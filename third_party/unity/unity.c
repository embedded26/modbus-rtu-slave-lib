/**
 * @file unity.c
 * @brief Implementation of the minimal test micro-framework (see unity.h).
 */
#include "unity.h"

int unity_tests_run = 0;
int unity_tests_failed = 0;
int unity_current_test_failed = 0;
const char *unity_current_test_name = "";

void unity_begin(void)
{
    unity_tests_run = 0;
    unity_tests_failed = 0;
    printf("\n--- Unit test run starting ---\n");
}

int unity_end(void)
{
    printf("--- %d tests, %d failed ---\n", unity_tests_run, unity_tests_failed);
    return (unity_tests_failed == 0) ? 0 : 1;
}

void unity_run_test(void (*test_func)(void), const char *name)
{
    unity_current_test_failed = 0;
    unity_current_test_name = name;
    unity_tests_run++;

    test_func();

    if (unity_current_test_failed)
    {
        unity_tests_failed++;
        printf("[FAIL] %s\n", name);
    }
    else
    {
        printf("[PASS] %s\n", name);
    }
}

void unity_fail(const char *file, int line, const char *msg)
{
    unity_current_test_failed = 1;
    printf("  %s:%d: %s\n", file, line, msg);
}

void unity_assert_equal_int_impl(long expected, long actual, const char *file, int line,
                                  const char *expected_str, const char *actual_str, int *failed_out)
{
    if (expected != actual)
    {
        printf("  %s:%d: expected <%s> (%ld) but was <%s> (%ld)\n",
               file, line, expected_str, expected, actual_str, actual);
        unity_current_test_failed = 1;
        *failed_out = 1;
    }
    else
    {
        *failed_out = 0;
    }
}
