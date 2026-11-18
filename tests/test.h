#ifndef POWERCTL_TEST_H
#define POWERCTL_TEST_H

#include <stdio.h>
#include <string.h>

static int gChecks;
static int gFailures;

#define ASSERT_TRUE(cond)                                                                          \
    do {                                                                                           \
        gChecks++;                                                                                 \
        if (!(cond)) {                                                                             \
            gFailures++;                                                                           \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                        \
        }                                                                                          \
    } while (0)

#define ASSERT_FALSE(cond) ASSERT_TRUE(!(cond))

#define ASSERT_INT_EQ(actual, expected)                                                            \
    do {                                                                                           \
        long actualValue = (long)(actual);                                                         \
        long expectedValue = (long)(expected);                                                     \
        gChecks++;                                                                                 \
        if (actualValue != expectedValue) {                                                        \
            gFailures++;                                                                           \
            fprintf(stderr,                                                                        \
                    "FAIL %s:%d: %s == %ld, expected %ld\n",                                       \
                    __FILE__,                                                                      \
                    __LINE__,                                                                      \
                    #actual,                                                                       \
                    actualValue,                                                                   \
                    expectedValue);                                                                \
        }                                                                                          \
    } while (0)

#define ASSERT_STR_EQ(actual, expected)                                                            \
    do {                                                                                           \
        const char* actualValue = (actual);                                                        \
        const char* expectedValue = (expected);                                                    \
        gChecks++;                                                                                 \
        if (actualValue == NULL || strcmp(actualValue, expectedValue) != 0) {                      \
            gFailures++;                                                                           \
            fprintf(stderr,                                                                        \
                    "FAIL %s:%d: \"%s\" == \"%s\"\n",                                              \
                    __FILE__,                                                                      \
                    __LINE__,                                                                      \
                    actualValue == NULL ? "(null)" : actualValue,                                  \
                    expectedValue);                                                                \
        }                                                                                          \
    } while (0)

static int testReport(const char* name)
{
    if (gFailures == 0) {
        printf("%s: %d checks passed\n", name, gChecks);
        return 0;
    }
    printf("%s: %d of %d checks failed\n", name, gFailures, gChecks);
    return 1;
}

#endif
