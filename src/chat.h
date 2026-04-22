#ifndef CLAWSSIC_CHAT_H
#define CLAWSSIC_CHAT_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define kMaxMessages    200
#define kContentBufSize (128 * 1024)

/*
 * In-memory conversation representation.
 *
 * Messages store their content as offsets into a shared content buffer.
 * For plain user text messages, the content is the raw text string.
 * For messages with content blocks (tool_use, tool_result), the content
 * is a JSON array string ready for the API, e.g.:
 *   [{"type":"text","text":"..."},{"type":"tool_use",...}]
 */
typedef struct {
    int role;             /* 0 = user, 1 = assistant */
    int content_offset;   /* offset into Conversation.content */
    int content_len;      /* byte length of content */
    int is_blocks;        /* 0 = plain text, 1 = JSON blocks array */
} ChatMessage;

typedef struct {
    char id[64];
    char model[64];
    char system_prompt[512];
    ChatMessage messages[kMaxMessages];
    int count;
    char content[kContentBufSize];
    int content_used;
} Conversation;

/* Initialize a new empty conversation with defaults. */
void chat_init(Conversation *conv, const char *id, const char *model,
               const char *system_prompt);

/* Add a plain text message. Returns 0 on success, -1 if full. */
int chat_add_text(Conversation *conv, int role, const char *text, int text_len);

/* Add a message with raw JSON blocks content. Returns 0 on success, -1 if full. */
int chat_add_blocks(Conversation *conv, int role, const char *json, int json_len);

/* Get a message's content as a pointer. */
const char *chat_msg_content(const Conversation *conv, int index);

/* ── JSON writing ── */

/* Escape a string for JSON output. Writes to out, returns bytes written
 * (not including NUL), or -1 on overflow. Does NOT write surrounding quotes. */
int json_escape(const char *src, int src_len, char *out, int out_cap);

/* Build the full API request JSON body. Returns bytes written, or -1 on overflow.
 * tools_json is the JSON array string for the tools parameter (can be NULL).
 * max_tokens is emitted as-is into the JSON body. */
int chat_build_api_body(const Conversation *conv,
                        int max_tokens,
                        const char *tools_json,
                        const char *system_override,
                        char *out, size_t out_cap);

/* ── JSON reading ── */

/* Skip whitespace. Returns pointer to first non-whitespace char. */
const char *json_skip_ws(const char *p, const char *end);

/* Skip a complete JSON value (string, number, object, array, true, false, null).
 * Returns pointer past the value, or NULL on error. */
const char *json_skip_value(const char *p, const char *end);

/* Find a key in the current JSON object scope. p should point at '{'.
 * Returns pointer to the value after "key":, or NULL if not found. */
const char *json_find_key(const char *p, const char *end, const char *key);

/* Extract a JSON string value. p should point at the opening '"'.
 * Writes unescaped content to out (NUL-terminated). Returns length,
 * or -1 on error. *after is set to point past the closing '"'. */
int json_get_string(const char *p, const char *end,
                    char *out, int out_cap, const char **after);

/* Extract a JSON integer value. p should point at the first digit or '-'.
 * *after is set to point past the number. Returns the integer value. */
int json_get_int(const char *p, const char *end, const char **after);

/* ── API response parsing ── */

/* Parsed content block from an API response. */
typedef struct {
    int type;          /* 0=text, 1=tool_use, -1=invalid/truncated */
    /* For text blocks: */
    char text[16384];
    /* For tool_use blocks: */
    char tool_id[64];
    char tool_name[64];
    char tool_input[32768]; /* raw JSON object string */
} ContentBlock;

/* Parsed API response. */
typedef struct {
    ContentBlock blocks[8];
    int block_count;
    char stop_reason[32];
    int input_tokens;
    int output_tokens;
} ApiResponse;

/* Parse a Claude API response JSON body. Returns 0 on success, -1 on error. */
int chat_parse_api_response(const char *json, size_t json_len, ApiResponse *resp);

/* ── Text encoding ── */

/*
 * Convert UTF-8 text to MacRoman for display in TERec.
 * Maps common Unicode codepoints (smart quotes, em-dash, bullet, etc.)
 * to their MacRoman equivalents. Strips emoji and unmappable characters.
 * Returns bytes written (NUL-terminated), or -1 on overflow.
 */
int utf8_to_macroman(const char *src, int src_len, char *out, int out_cap);

/*
 * Convert MacRoman text to UTF-8 for sending back to the API.
 * Returns bytes written (NUL-terminated), or -1 on overflow.
 */
int macroman_to_utf8(const char *src, int src_len, char *out, int out_cap);

/* ── Conversation file I/O ── */

/* Save conversation to a file. path is an HFS colon-separated path.
 * Returns 0 on success, -1 on error. Only available in non-HOST_BUILD. */
#ifndef HOST_BUILD
int chat_save(const Conversation *conv, const char *path);
int chat_load(Conversation *conv, const char *path);
#endif

#ifdef __cplusplus
}
#endif

#endif
