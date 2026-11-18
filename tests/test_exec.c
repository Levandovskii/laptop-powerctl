#include "powerctl/exec.h"

#include "test.h"

static void testRunSuccess(void) {
    char* argv[] = {"sh", "-c", "exit 0", NULL};
    ASSERT_INT_EQ(commandRun(argv, 2000), 0);
}

static void testRunFailure(void) {
    char* argv[] = {"sh", "-c", "exit 3", NULL};
    ASSERT_INT_EQ(commandRun(argv, 2000), -1);
}

static void testRunMissingBinary(void) {
    char* argv[] = {"powerctl-definitely-missing", NULL};
    ASSERT_INT_EQ(commandRun(argv, 2000), -1);
}

static void testRunKillsStubbornChild(void) {
    char* argv[] = {"sh", "-c", "trap '' TERM; sleep 60", NULL};
    ASSERT_INT_EQ(commandRun(argv, 100), -1);
}

static void testCommandExists(void) {
    ASSERT_TRUE(commandExists("sh"));
    ASSERT_FALSE(commandExists("powerctl-definitely-missing"));
}

int main(void) {
    testRunSuccess();
    testRunFailure();
    testRunMissingBinary();
    testRunKillsStubbornChild();
    testCommandExists();
    return testReport("test_exec");
}
