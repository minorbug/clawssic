#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "chat.h"

static int tests_run = 0;
static int tests_passed = 0;

#define ASSERT(cond, msg) do { \
    tests_run++; \
    if (!(cond)) { printf("FAIL: %s\n", msg); } \
    else { tests_passed++; } \
} while(0)

/* ── json_escape tests ── */

static void test_escape_plain(void)
{
    char out[64];
    int n = json_escape("hello", 5, out, sizeof(out));
    ASSERT(n == 5, "escape plain length");
    ASSERT(memcmp(out, "hello", 5) == 0, "escape plain content");
}

static void test_escape_special(void)
{
    char out[64];
    int n = json_escape("a\"b\\c\nd\te", 9, out, sizeof(out));
    ASSERT(n == 13, "escape special length");
    ASSERT(memcmp(out, "a\\\"b\\\\c\\nd\\te", 13) == 0, "escape special content");
}

static void test_escape_cr(void)
{
    char out[64];
    int n = json_escape("line\r\n", 6, out, sizeof(out));
    ASSERT(n == 8, "escape CR+LF length");
    ASSERT(memcmp(out, "line\\r\\n", 8) == 0, "escape CR+LF content");
}

static void test_escape_overflow(void)
{
    char out[4];
    int n = json_escape("hello", 5, out, sizeof(out));
    ASSERT(n == -1, "escape overflow returns -1");
}

/* ── JSON skip/find tests ── */

static void test_skip_string(void)
{
    const char *s = "\"hello\" rest";
    const char *end = s + strlen(s);
    const char *after = json_skip_value(s, end);
    ASSERT(after != NULL, "skip string not null");
    ASSERT(after == s + 7, "skip string position");
}

static void test_skip_object(void)
{
    const char *s = "{\"a\": 1, \"b\": {\"c\": 2}} rest";
    const char *end = s + strlen(s);
    const char *after = json_skip_value(s, end);
    ASSERT(after != NULL, "skip object not null");
    ASSERT(*after == ' ', "skip object lands at space");
}

static void test_skip_array(void)
{
    const char *s = "[1, \"two\", {\"three\": 3}] rest";
    const char *end = s + strlen(s);
    const char *after = json_skip_value(s, end);
    ASSERT(after != NULL, "skip array not null");
    ASSERT(*after == ' ', "skip array lands at space");
}

static void test_find_key(void)
{
    const char *s = "{\"name\": \"claude\", \"age\": 2}";
    const char *end = s + strlen(s);
    const char *v = json_find_key(s, end, "name");
    ASSERT(v != NULL, "find key 'name'");
    ASSERT(*v == '"', "name value starts with quote");

    v = json_find_key(s, end, "age");
    ASSERT(v != NULL, "find key 'age'");
    ASSERT(*v == '2', "age value is 2");

    v = json_find_key(s, end, "missing");
    ASSERT(v == NULL, "missing key returns NULL");
}

static void test_get_string(void)
{
    const char *s = "\"hello world\" rest";
    const char *end = s + strlen(s);
    char out[64];
    const char *after;
    int n = json_get_string(s, end, out, sizeof(out), &after);
    ASSERT(n == 11, "get_string length");
    ASSERT(strcmp(out, "hello world") == 0, "get_string content");
}

static void test_get_string_escaped(void)
{
    const char *s = "\"a\\\"b\\nc\" rest";
    const char *end = s + strlen(s);
    char out[64];
    const char *after;
    int n = json_get_string(s, end, out, sizeof(out), &after);
    ASSERT(n == 5, "get_string_escaped length");
    ASSERT(out[0] == 'a' && out[1] == '"' && out[2] == 'b' &&
           out[3] == '\n' && out[4] == 'c', "get_string_escaped content");
}

static void test_get_int(void)
{
    const char *s = "42 rest";
    const char *end = s + strlen(s);
    const char *after;
    int v = json_get_int(s, end, &after);
    ASSERT(v == 42, "get_int value");
    ASSERT(*after == ' ', "get_int position");
}

/* ── Conversation and API body tests ── */

static void test_chat_add_text(void)
{
    static Conversation conv;
    chat_init(&conv, "test-1", "claude-sonnet-4-6", "Be helpful.");
    int rc = chat_add_text(&conv, 0, "Hello!", 6);
    ASSERT(rc == 0, "add_text returns 0");
    ASSERT(conv.count == 1, "count is 1");
    ASSERT(conv.messages[0].role == 0, "role is user");
    ASSERT(conv.messages[0].is_blocks == 0, "is plain text");
    const char *c = chat_msg_content(&conv, 0);
    ASSERT(c != NULL && strcmp(c, "Hello!") == 0, "content is Hello!");
}

static void test_chat_build_api_body_simple(void)
{
    static Conversation conv;
    chat_init(&conv, "test-1", "claude-sonnet-4-6", "Be helpful.");
    chat_add_text(&conv, 0, "Hi", 2);

    char out[4096];
    int n = chat_build_api_body(&conv, 4096, NULL, NULL, out, sizeof(out));
    ASSERT(n > 0, "build_api_body returns positive length");

    /* Verify key fragments are present */
    ASSERT(strstr(out, "\"model\": \"claude-sonnet-4-6\"") != NULL, "model in output");
    ASSERT(strstr(out, "\"system\": \"Be helpful.\"") != NULL, "system in output");
    ASSERT(strstr(out, "\"role\": \"user\"") != NULL, "user role in output");
    ASSERT(strstr(out, "\"content\": \"Hi\"") != NULL, "content in output");
}

static void test_chat_build_api_body_with_blocks(void)
{
    static Conversation conv;
    chat_init(&conv, "test-1", "claude-sonnet-4-6", "Be helpful.");
    chat_add_text(&conv, 0, "Hello", 5);

    const char *blocks = "[{\"type\": \"text\", \"text\": \"I'll help.\"}]";
    chat_add_blocks(&conv, 1, blocks, (int)strlen(blocks));

    char out[4096];
    int n = chat_build_api_body(&conv, 4096, NULL, NULL, out, sizeof(out));
    ASSERT(n > 0, "build with blocks returns positive length");
    ASSERT(strstr(out, "\"role\": \"assistant\"") != NULL, "assistant role");
    /* Blocks content should be emitted raw, not quoted */
    ASSERT(strstr(out, "\"content\": [{\"type\"") != NULL, "blocks emitted raw");
}

static void test_chat_build_api_body_with_tools(void)
{
    static Conversation conv;
    chat_init(&conv, "test-1", "claude-sonnet-4-6", "Be helpful.");
    chat_add_text(&conv, 0, "Hi", 2);

    const char *tools = "[{\"name\": \"list_files\"}]";
    char out[4096];
    int n = chat_build_api_body(&conv, 4096, tools, NULL, out, sizeof(out));
    ASSERT(n > 0, "build with tools returns positive length");
    ASSERT(strstr(out, "\"tools\": [{\"name\"") != NULL, "tools in output");
}

/* ── API response parsing tests ── */

static void test_parse_text_response(void)
{
    const char *json =
        "{"
        "  \"content\": [{\"type\": \"text\", \"text\": \"Hello from Claude!\"}],"
        "  \"stop_reason\": \"end_turn\","
        "  \"usage\": {\"input_tokens\": 10, \"output_tokens\": 5}"
        "}";
    ApiResponse resp;
    int rc = chat_parse_api_response(json, strlen(json), &resp);
    ASSERT(rc == 0, "parse text response returns 0");
    ASSERT(resp.block_count == 1, "one block");
    ASSERT(resp.blocks[0].type == 0, "block type is text");
    ASSERT(strcmp(resp.blocks[0].text, "Hello from Claude!") == 0, "text content");
    ASSERT(strcmp(resp.stop_reason, "end_turn") == 0, "stop reason");
    ASSERT(resp.input_tokens == 10, "input tokens");
    ASSERT(resp.output_tokens == 5, "output tokens");
}

static void test_parse_tool_use_response(void)
{
    const char *json =
        "{"
        "  \"content\": ["
        "    {\"type\": \"text\", \"text\": \"Let me check.\"},"
        "    {\"type\": \"tool_use\", \"id\": \"toolu_abc\", \"name\": \"list_files\","
        "     \"input\": {\"path\": \"Macintosh HD:\"}}"
        "  ],"
        "  \"stop_reason\": \"tool_use\","
        "  \"usage\": {\"input_tokens\": 20, \"output_tokens\": 15}"
        "}";
    ApiResponse resp;
    int rc = chat_parse_api_response(json, strlen(json), &resp);
    ASSERT(rc == 0, "parse tool_use response returns 0");
    ASSERT(resp.block_count == 2, "two blocks");
    ASSERT(resp.blocks[0].type == 0, "first block is text");
    ASSERT(strcmp(resp.blocks[0].text, "Let me check.") == 0, "text content");
    ASSERT(resp.blocks[1].type == 1, "second block is tool_use");
    ASSERT(strcmp(resp.blocks[1].tool_id, "toolu_abc") == 0, "tool id");
    ASSERT(strcmp(resp.blocks[1].tool_name, "list_files") == 0, "tool name");
    ASSERT(strstr(resp.blocks[1].tool_input, "Macintosh HD:") != NULL, "tool input has path");
    ASSERT(strcmp(resp.stop_reason, "tool_use") == 0, "stop reason tool_use");
}

/* ── UTF-8 to MacRoman tests ── */

static void test_utf8_ascii_passthrough(void)
{
    char out[64];
    int n = utf8_to_macroman("Hello world", 11, out, sizeof(out));
    ASSERT(n == 11, "ascii passthrough length");
    ASSERT(strcmp(out, "Hello world") == 0, "ascii passthrough content");
}

static void test_utf8_smart_quotes(void)
{
    /* U+201C U+201D = left/right double quotes = \xe2\x80\x9c \xe2\x80\x9d */
    const char *src = "\xe2\x80\x9cHello\xe2\x80\x9d";
    char out[64];
    int n = utf8_to_macroman(src, (int)strlen(src), out, sizeof(out));
    ASSERT(n == 7, "smart quotes length");
    ASSERT((unsigned char)out[0] == 0xD2, "left double quote = 0xD2");
    ASSERT((unsigned char)out[6] == 0xD3, "right double quote = 0xD3");
    ASSERT(memcmp(out + 1, "Hello", 5) == 0, "content between quotes");
}

static void test_utf8_emoji_stripped(void)
{
    /* U+1F4C1 = file folder emoji = \xf0\x9f\x93\x81 */
    const char *src = "\xf0\x9f\x93\x81 Files";
    char out[64];
    int n = utf8_to_macroman(src, (int)strlen(src), out, sizeof(out));
    ASSERT(n == 6, "emoji stripped length");
    ASSERT(strcmp(out, " Files") == 0, "emoji stripped content");
}

static void test_utf8_em_dash(void)
{
    /* U+2014 = em dash = \xe2\x80\x94 */
    const char *src = "a\xe2\x80\x94" "b";
    char out[64];
    int n = utf8_to_macroman(src, (int)strlen(src), out, sizeof(out));
    ASSERT(n == 3, "em dash length");
    ASSERT(out[0] == 'a', "before em dash");
    ASSERT((unsigned char)out[1] == 0xD1, "em dash = 0xD1");
    ASSERT(out[2] == 'b', "after em dash");
}

static void test_utf8_accented(void)
{
    /* U+00E9 = e acute = \xc3\xa9 (MacRoman 0x8E) */
    const char *src = "caf\xc3\xa9";
    char out[64];
    int n = utf8_to_macroman(src, (int)strlen(src), out, sizeof(out));
    ASSERT(n == 4, "accented length");
    ASSERT(memcmp(out, "caf", 3) == 0, "accented prefix");
    ASSERT((unsigned char)out[3] == 0x8E, "e acute = 0x8E");
}

static void test_utf8_bullet(void)
{
    /* U+2022 = bullet = \xe2\x80\xa2 (MacRoman 0xA5) */
    const char *src = "\xe2\x80\xa2 item";
    char out[64];
    int n = utf8_to_macroman(src, (int)strlen(src), out, sizeof(out));
    ASSERT(n == 6, "bullet length");
    ASSERT((unsigned char)out[0] == 0xA5, "bullet = 0xA5");
}

int main(void)
{
    test_escape_plain();
    test_escape_special();
    test_escape_cr();
    test_escape_overflow();
    test_skip_string();
    test_skip_object();
    test_skip_array();
    test_find_key();
    test_get_string();
    test_get_string_escaped();
    test_get_int();
    test_chat_add_text();
    test_chat_build_api_body_simple();
    test_chat_build_api_body_with_blocks();
    test_chat_build_api_body_with_tools();
    test_parse_text_response();
    test_parse_tool_use_response();
    test_utf8_ascii_passthrough();
    test_utf8_smart_quotes();
    test_utf8_emoji_stripped();
    test_utf8_em_dash();
    test_utf8_accented();
    test_utf8_bullet();

    printf("%d/%d tests passed\n", tests_passed, tests_run);
    return tests_passed == tests_run ? 0 : 1;
}
