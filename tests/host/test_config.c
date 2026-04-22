#include <stdio.h>
#include <string.h>
#include "config.h"

static int g_failures = 0;

#define ASSERT(cond, msg) \
    do { \
        if (!(cond)) { \
            printf("  FAIL: %s\n", msg); \
            g_failures++; \
        } else { \
            printf("  PASS: %s\n", msg); \
        } \
    } while (0)

/* 1. All fields populated correctly */
static void test_basic_parse(void) {
    printf("test_basic_parse\n");
    const char *cfg_text =
        "api_key=sk-ant-test-key\n"
        "model=claude-sonnet-4-6\n"
        "max_tokens=2048\n"
        "system=You are helpful.\n"
        "chats_folder=My Chats\n"
        "prompts_folder=My Prompts\n";

    ClawssicConfig cfg;
    int result = config_parse(cfg_text, strlen(cfg_text), &cfg);

    ASSERT(result == 0,                                  "returns 0 on success");
    ASSERT(strcmp(cfg.api_key, "sk-ant-test-key") == 0,  "api_key parsed");
    ASSERT(strcmp(cfg.model, "claude-sonnet-4-6") == 0,  "model parsed");
    ASSERT(cfg.max_tokens == 2048,                        "max_tokens parsed");
    ASSERT(strcmp(cfg.system, "You are helpful.") == 0,   "system parsed");
    ASSERT(strcmp(cfg.chats_folder, "My Chats") == 0,"chats_folder parsed");
    ASSERT(strcmp(cfg.prompts_folder, "My Prompts") == 0, "prompts_folder parsed");
}

/* 2. Only api_key set; verify defaults fill in */
static void test_defaults(void) {
    printf("test_defaults\n");
    const char *cfg_text = "api_key=sk-ant-defaulttest\n";

    ClawssicConfig cfg;
    int result = config_parse(cfg_text, strlen(cfg_text), &cfg);

    ASSERT(result == 0,                                                          "returns 0");
    ASSERT(strcmp(cfg.model, "claude-sonnet-4-6") == 0,                        "default model");
    ASSERT(cfg.max_tokens == 4096,                                               "default max_tokens");
    ASSERT(strcmp(cfg.system, "You are a helpful assistant running on Mac OS 9.") == 0,
                                                                                 "default system");
    ASSERT(strcmp(cfg.chats_folder, "Clawssic Chats") == 0,                      "default chats_folder");
    ASSERT(strcmp(cfg.prompts_folder, "Macintosh HD:Clawssic:Prompts") == 0, "default prompts_folder");
}

/* 3. Missing api_key returns -1 */
static void test_missing_api_key(void) {
    printf("test_missing_api_key\n");
    const char *cfg_text = "model=claude-opus-4-6\nmax_tokens=1024\n";

    ClawssicConfig cfg;
    int result = config_parse(cfg_text, strlen(cfg_text), &cfg);

    ASSERT(result == -1, "returns -1 when api_key missing");
}

/* 4. '#' lines and empty lines are skipped */
static void test_comments_and_blank_lines(void) {
    printf("test_comments_and_blank_lines\n");
    const char *cfg_text =
        "# This is a comment\n"
        "\n"
        "api_key=sk-ant-commenttest\n"
        "\n"
        "# Another comment\n"
        "model=claude-haiku-4\n";

    ClawssicConfig cfg;
    int result = config_parse(cfg_text, strlen(cfg_text), &cfg);

    ASSERT(result == 0,                                 "returns 0");
    ASSERT(strcmp(cfg.api_key, "sk-ant-commenttest") == 0, "api_key parsed despite comments");
    ASSERT(strcmp(cfg.model, "claude-haiku-4") == 0,    "model parsed despite comments");
}

/* 5. Value containing '=' characters — only split on first '=' */
static void test_value_with_equals(void) {
    printf("test_value_with_equals\n");
    const char *cfg_text = "api_key=sk-ant-key=with=equals\n";

    ClawssicConfig cfg;
    int result = config_parse(cfg_text, strlen(cfg_text), &cfg);

    ASSERT(result == 0,                                          "returns 0");
    ASSERT(strcmp(cfg.api_key, "sk-ant-key=with=equals") == 0,  "value with equals preserved");
}

/* 6. CR-only line endings (Mac OS 9 style) */
static void test_cr_line_endings(void) {
    printf("test_cr_line_endings\n");
    /* Use CR (\r) as line separator instead of LF */
    const char *cfg_text = "api_key=sk-ant-crtest\rmodel=claude-opus-4-6\r";

    ClawssicConfig cfg;
    int result = config_parse(cfg_text, strlen(cfg_text), &cfg);

    ASSERT(result == 0,                                   "returns 0");
    ASSERT(strcmp(cfg.api_key, "sk-ant-crtest") == 0,     "api_key parsed with CR endings");
    ASSERT(strcmp(cfg.model, "claude-opus-4-6") == 0,   "model parsed with CR endings");
}

int main(void) {
    test_basic_parse();
    test_defaults();
    test_missing_api_key();
    test_comments_and_blank_lines();
    test_value_with_equals();
    test_cr_line_endings();

    if (g_failures == 0) {
        printf("\nAll tests passed.\n");
        return 0;
    } else {
        printf("\n%d test(s) FAILED.\n", g_failures);
        return 1;
    }
}
