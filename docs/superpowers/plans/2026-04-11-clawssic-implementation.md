# Clawssic Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build a Mac OS 9 Claude chat client with conversation persistence and a Finder file-listing tool.

**Architecture:** Three-layer monolithic app following the Certainly postman example pattern. Source files split by responsibility: main/state-machine, UI, chat/JSON, config, HTTP helpers, tool execution. Non-blocking event loop drives TLS via Certainly library. Portable code (config, JSON) tested on the host; UI and Mac APIs tested in the emulator.

**Tech Stack:** C99, Retro68 (GCC 12), Certainly TLS library, Mac Toolbox (TextEdit, Controls, Menus, Files), Open Transport.

**Reference code:** The Certainly postman example at `~/Development/certainly/examples/postman/` is the canonical reference for UI patterns, event handling, HTTP processing, and TLS pumping. Read those files before implementing any task.

---

## File Structure

```
src/
  clawssic.c      — main(), Toolbox init, event loop, API state machine, tool dispatch
  clawssic.r      — SIZE and MENU Rez resources
  ui.c            — window creation, layout, controls, event dispatch, text display
  ui.h            — public UI interface
  chat.c          — conversation struct, message management, JSON write/read, file I/O
  chat.h          — public chat interface
  config.c        — key=value prefs file parser
  config.h        — public config interface
  http.c          — copied from certainly/examples/postman/http.c (parse URL, build request,
                     split response, decode chunked)
  http.h          — copied from certainly/examples/postman/http.h
  tool_files.c    — list_files tool: PBGetCatInfoSync directory enumeration
  tool_files.h    — public tool interface
tests/host/
  Makefile         — host-side test build (native cc, no Retro68)
  test_config.c    — config parser tests
  test_chat.c      — JSON write/read and message management tests
CMakeLists.txt     — Retro68 cross build
```

The spec described three source files; this plan refines that into six focused files.
Config and HTTP helpers are cleanly separable. `chat.c` remains the largest file,
handling JSON utilities, message management, and file I/O.

Host-testable code uses `#ifdef HOST_BUILD` guards around Mac-specific includes
and file I/O. The host test Makefile passes `-DHOST_BUILD`.

---

### Task 1: Project Scaffolding

**Files:**
- Create: `CMakeLists.txt`
- Create: `src/clawssic.r`
- Create: `src/clawssic.c` (minimal main)

- [ ] **Step 1: Create CMakeLists.txt**

```cmake
cmake_minimum_required(VERSION 3.12)
project(Clawssic C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wno-unused-parameter)

# Certainly library from sibling directory
set(CERTAINLY_DIR "${CMAKE_SOURCE_DIR}/../certainly")
add_subdirectory(${CERTAINLY_DIR} certainly_build)

add_application(Clawssic
    src/clawssic.c
    src/clawssic.r
)

target_include_directories(Clawssic PRIVATE
    ${CERTAINLY_DIR}/include
    src
)

target_link_libraries(Clawssic certainly)
```

- [ ] **Step 2: Create resource file `src/clawssic.r`**

```c
#include "Processes.r"
#include "SysTypes.r"
#include "Menus.r"

resource 'SIZE' (-1) {
    reserved,
    acceptSuspendResumeEvents,
    reserved,
    canBackground,
    doesActivateOnFGSwitch,
    backgroundAndForeground,
    dontGetFrontClicks,
    ignoreChildDiedEvents,
    is32BitCompatible,
    notHighLevelEventAware,
    onlyLocalHLEvents,
    notStationeryAware,
    dontUseTextEditServices,
    reserved,
    reserved,
    reserved,
    2 * 1024 * 1024,
    1 * 1024 * 1024
};

resource 'MENU' (128, "Apple") {
    128,
    textMenuProc,
    0x7FFFFFFD,
    enabled,
    apple,
    {
        "About Clawssic\0xC9", noIcon, noKey, noMark, plain;
        "-",                   noIcon, noKey, noMark, plain;
    }
};

resource 'MENU' (129, "File") {
    129,
    textMenuProc,
    allEnabled,
    enabled,
    "File",
    {
        "New Conversation",  noIcon, "N", noMark, plain;
        "Open Conversation", noIcon, "O", noMark, plain;
        "-",                 noIcon, noKey, noMark, plain;
        "Quit",              noIcon, "Q", noMark, plain;
    }
};

resource 'MENU' (130, "Edit") {
    130,
    textMenuProc,
    0x0000007D,
    enabled,
    "Edit",
    {
        "Undo",  noIcon, "Z", noMark, plain;
        "-",     noIcon, noKey, noMark, plain;
        "Cut",   noIcon, "X", noMark, plain;
        "Copy",  noIcon, "C", noMark, plain;
        "Paste", noIcon, "V", noMark, plain;
        "Clear", noIcon, noKey, noMark, plain;
    }
};
```

- [ ] **Step 3: Create minimal `src/clawssic.c`**

```c
/*
 * clawssic.c — Claude chat client for Mac OS 9.
 */

#include <Quickdraw.h>
#include <Fonts.h>
#include <Windows.h>
#include <Menus.h>
#include <TextEdit.h>
#include <Dialogs.h>
#include <Events.h>
#include <OpenTransport.h>

#include "certainly.h"

static int gQuit = 0;

int main(void)
{
    EventRecord event;

    InitGraf(&qd.thePort);
    InitFonts();
    InitWindows();
    InitMenus();
    TEInit();
    InitDialogs(NULL);
    InitCursor();

    InitOpenTransport();
    MacTLS_Init();

    while (!gQuit) {
        WaitNextEvent(everyEvent, &event, 10, NULL);
        if (event.what == keyDown &&
            (event.modifiers & cmdKey) &&
            (char)(event.message & charCodeMask) == 'q') {
            gQuit = 1;
        }
    }

    MacTLS_Shutdown();
    CloseOpenTransport();
    return 0;
}
```

- [ ] **Step 4: Build with Retro68**

```bash
cd /Users/mattbaker/Development/clawssic
mkdir -p build && cd build
cmake -DCMAKE_TOOLCHAIN_FILE=$RETRO68/cmake/retro68.toolchain.cmake ..
make
```

Expected: compiles successfully, produces `Clawssic.dsk`.

- [ ] **Step 5: Commit**

```bash
git add CMakeLists.txt src/clawssic.c src/clawssic.r
git commit -m "scaffold: minimal Clawssic app that compiles with Retro68"
```

---

### Task 2: Config Parser

**Files:**
- Create: `src/config.h`
- Create: `src/config.c`
- Create: `tests/host/test_config.c`
- Create: `tests/host/Makefile`

- [ ] **Step 1: Create `src/config.h`**

```c
#ifndef CLAWSSIC_CONFIG_H
#define CLAWSSIC_CONFIG_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char api_key[256];
    char model[64];
    int  max_tokens;
    char system[512];
    char chats_folder[256];
} ClawssicConfig;

/*
 * Parse a key=value config string into cfg. Fills defaults for
 * optional fields. Returns 0 on success, -1 if api_key is missing.
 *
 * The input is a NUL-terminated string (file contents). Lines
 * starting with '#' are comments. Keys are split on the first '='.
 */
int config_parse(const char *text, size_t len, ClawssicConfig *cfg);

#ifdef __cplusplus
}
#endif

#endif
```

- [ ] **Step 2: Write failing test `tests/host/test_config.c`**

```c
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "config.h"

static int tests_run = 0;
static int tests_passed = 0;

#define ASSERT(cond, msg) do { \
    tests_run++; \
    if (!(cond)) { printf("FAIL: %s\n", msg); } \
    else { tests_passed++; } \
} while(0)

static void test_basic_parse(void)
{
    ClawssicConfig cfg;
    const char *text =
        "api_key=sk-ant-test-key\n"
        "model=claude-sonnet-4-6\n"
        "max_tokens=2048\n"
        "system=You are helpful.\n"
        "chats_folder=My Chats\n";

    int rc = config_parse(text, strlen(text), &cfg);
    ASSERT(rc == 0, "basic parse returns 0");
    ASSERT(strcmp(cfg.api_key, "sk-ant-test-key") == 0, "api_key parsed");
    ASSERT(strcmp(cfg.model, "claude-sonnet-4-6") == 0, "model parsed");
    ASSERT(cfg.max_tokens == 2048, "max_tokens parsed");
    ASSERT(strcmp(cfg.system, "You are helpful.") == 0, "system parsed");
    ASSERT(strcmp(cfg.chats_folder, "My Chats") == 0, "chats_folder parsed");
}

static void test_defaults(void)
{
    ClawssicConfig cfg;
    const char *text = "api_key=sk-ant-test-key\n";
    int rc = config_parse(text, strlen(text), &cfg);
    ASSERT(rc == 0, "defaults parse returns 0");
    ASSERT(strcmp(cfg.model, "claude-sonnet-4-6") == 0, "default model");
    ASSERT(cfg.max_tokens == 4096, "default max_tokens");
    ASSERT(strlen(cfg.system) > 0, "default system not empty");
    ASSERT(strcmp(cfg.chats_folder, "Clawssic Chats") == 0, "default chats_folder");
}

static void test_missing_api_key(void)
{
    ClawssicConfig cfg;
    const char *text = "model=claude-sonnet-4-6\n";
    int rc = config_parse(text, strlen(text), &cfg);
    ASSERT(rc == -1, "missing api_key returns -1");
}

static void test_comments_and_blank_lines(void)
{
    ClawssicConfig cfg;
    const char *text =
        "# This is a comment\n"
        "\n"
        "api_key=sk-ant-test-key\n"
        "# Another comment\n"
        "model=claude-haiku-4-5\n";
    int rc = config_parse(text, strlen(text), &cfg);
    ASSERT(rc == 0, "comments parse returns 0");
    ASSERT(strcmp(cfg.api_key, "sk-ant-test-key") == 0, "api_key with comments");
    ASSERT(strcmp(cfg.model, "claude-haiku-4-5") == 0, "model with comments");
}

static void test_value_with_equals(void)
{
    ClawssicConfig cfg;
    const char *text = "api_key=sk-ant-key=with=equals\n";
    int rc = config_parse(text, strlen(text), &cfg);
    ASSERT(rc == 0, "value with equals parses");
    ASSERT(strcmp(cfg.api_key, "sk-ant-key=with=equals") == 0, "equals in value preserved");
}

static void test_cr_line_endings(void)
{
    ClawssicConfig cfg;
    const char *text = "api_key=sk-ant-test-key\rmodel=claude-sonnet-4-6\r";
    int rc = config_parse(text, strlen(text), &cfg);
    ASSERT(rc == 0, "CR line endings parse");
    ASSERT(strcmp(cfg.api_key, "sk-ant-test-key") == 0, "api_key with CR");
    ASSERT(strcmp(cfg.model, "claude-sonnet-4-6") == 0, "model with CR");
}

int main(void)
{
    test_basic_parse();
    test_defaults();
    test_missing_api_key();
    test_comments_and_blank_lines();
    test_value_with_equals();
    test_cr_line_endings();

    printf("%d/%d tests passed\n", tests_passed, tests_run);
    return tests_passed == tests_run ? 0 : 1;
}
```

- [ ] **Step 3: Create `tests/host/Makefile`**

```makefile
CC = cc
CFLAGS = -Wall -Wextra -std=c99 -DHOST_BUILD -I../../src

TESTS = test_config

all: $(TESTS)
	@for t in $(TESTS); do echo "=== $$t ==="; ./$$t || exit 1; done

test_config: test_config.c ../../src/config.c
	$(CC) $(CFLAGS) -o $@ $^

clean:
	rm -f $(TESTS)

test: all

.PHONY: all test clean
```

- [ ] **Step 4: Run test to verify it fails**

```bash
cd tests/host && make test
```

Expected: FAIL — `config.c` does not exist yet.

- [ ] **Step 5: Implement `src/config.c`**

```c
#include "config.h"
#include <string.h>
#include <stdlib.h>

static void trim_trailing(char *s)
{
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' ||
                     s[n - 1] == '\r' || s[n - 1] == '\n')) {
        s[--n] = '\0';
    }
}

static const char *skip_ws(const char *p)
{
    while (*p == ' ' || *p == '\t') p++;
    return p;
}

int config_parse(const char *text, size_t len, ClawssicConfig *cfg)
{
    /* Set defaults */
    memset(cfg, 0, sizeof(*cfg));
    strncpy(cfg->model, "claude-sonnet-4-6", sizeof(cfg->model) - 1);
    cfg->max_tokens = 4096;
    strncpy(cfg->system,
            "You are a helpful assistant running on Mac OS 9.",
            sizeof(cfg->system) - 1);
    strncpy(cfg->chats_folder, "Clawssic Chats",
            sizeof(cfg->chats_folder) - 1);

    const char *p = text;
    const char *end = text + len;

    while (p < end) {
        /* Find end of line */
        const char *line_end = p;
        while (line_end < end && *line_end != '\n' && *line_end != '\r')
            line_end++;

        size_t line_len = (size_t)(line_end - p);

        /* Skip blank lines and comments */
        const char *trimmed = skip_ws(p);
        if (line_len > 0 && *trimmed != '#' && trimmed < line_end) {
            /* Find first '=' */
            const char *eq = trimmed;
            while (eq < line_end && *eq != '=') eq++;

            if (eq < line_end) {
                /* Extract key */
                char key[64];
                size_t klen = (size_t)(eq - trimmed);
                if (klen >= sizeof(key)) klen = sizeof(key) - 1;
                memcpy(key, trimmed, klen);
                key[klen] = '\0';
                trim_trailing(key);

                /* Extract value */
                const char *val_start = skip_ws(eq + 1);
                size_t vlen = (size_t)(line_end - val_start);

                if (strcmp(key, "api_key") == 0 && vlen < sizeof(cfg->api_key)) {
                    memcpy(cfg->api_key, val_start, vlen);
                    cfg->api_key[vlen] = '\0';
                    trim_trailing(cfg->api_key);
                } else if (strcmp(key, "model") == 0 && vlen < sizeof(cfg->model)) {
                    memcpy(cfg->model, val_start, vlen);
                    cfg->model[vlen] = '\0';
                    trim_trailing(cfg->model);
                } else if (strcmp(key, "max_tokens") == 0) {
                    char tmp[32];
                    if (vlen < sizeof(tmp)) {
                        memcpy(tmp, val_start, vlen);
                        tmp[vlen] = '\0';
                        cfg->max_tokens = atoi(tmp);
                    }
                } else if (strcmp(key, "system") == 0 && vlen < sizeof(cfg->system)) {
                    memcpy(cfg->system, val_start, vlen);
                    cfg->system[vlen] = '\0';
                    trim_trailing(cfg->system);
                } else if (strcmp(key, "chats_folder") == 0 && vlen < sizeof(cfg->chats_folder)) {
                    memcpy(cfg->chats_folder, val_start, vlen);
                    cfg->chats_folder[vlen] = '\0';
                    trim_trailing(cfg->chats_folder);
                }
            }
        }

        /* Advance past line ending (CR, LF, or CRLF) */
        if (line_end < end && *line_end == '\r') line_end++;
        if (line_end < end && *line_end == '\n') line_end++;
        p = line_end;
    }

    if (cfg->api_key[0] == '\0') return -1;
    return 0;
}
```

- [ ] **Step 6: Run tests to verify they pass**

```bash
cd tests/host && make test
```

Expected: all 6 tests pass (all ASSERT conditions green).

- [ ] **Step 7: Add config.c to CMakeLists.txt**

Add `src/config.c` to the `add_application` source list in `CMakeLists.txt`.

- [ ] **Step 8: Commit**

```bash
git add src/config.h src/config.c tests/host/Makefile tests/host/test_config.c CMakeLists.txt
git commit -m "feat: add config file parser with host tests"
```

---

### Task 3: HTTP Helpers

**Files:**
- Create: `src/http.c` (copied from `~/Development/certainly/examples/postman/http.c`)
- Create: `src/http.h` (copied from `~/Development/certainly/examples/postman/http.h`)
- Modify: `CMakeLists.txt`

- [ ] **Step 1: Copy HTTP files from postman**

```bash
cp ~/Development/certainly/examples/postman/http.c src/http.c
cp ~/Development/certainly/examples/postman/http.h src/http.h
```

These files are self-contained (depend only on `<stdio.h>`, `<string.h>`,
`<stddef.h>`, `<stdint.h>`). No modifications needed.

- [ ] **Step 2: Add http.c to CMakeLists.txt**

Add `src/http.c` to the `add_application` source list.

- [ ] **Step 3: Build to verify compilation**

```bash
cd build && make
```

Expected: compiles without errors.

- [ ] **Step 4: Commit**

```bash
git add src/http.c src/http.h CMakeLists.txt
git commit -m "feat: copy HTTP helpers from certainly postman example"
```

---

### Task 4: Chat Data Structures and JSON Writer

**Files:**
- Create: `src/chat.h`
- Create: `src/chat.c`
- Create: `tests/host/test_chat.c`
- Modify: `tests/host/Makefile`

- [ ] **Step 1: Create `src/chat.h`**

```c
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
    int type;          /* 0=text, 1=tool_use */
    /* For text blocks: */
    char text[8192];
    /* For tool_use blocks: */
    char tool_id[64];
    char tool_name[64];
    char tool_input[4096]; /* raw JSON object string */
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
```

- [ ] **Step 2: Write failing tests `tests/host/test_chat.c`**

```c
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
    ASSERT(n == 4, "get_string_escaped length");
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
    Conversation conv;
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
    Conversation conv;
    chat_init(&conv, "test-1", "claude-sonnet-4-6", "Be helpful.");
    chat_add_text(&conv, 0, "Hi", 2);

    char out[4096];
    int n = chat_build_api_body(&conv, 4096, NULL, out, sizeof(out));
    ASSERT(n > 0, "build_api_body returns positive length");

    /* Verify key fragments are present */
    ASSERT(strstr(out, "\"model\": \"claude-sonnet-4-6\"") != NULL, "model in output");
    ASSERT(strstr(out, "\"system\": \"Be helpful.\"") != NULL, "system in output");
    ASSERT(strstr(out, "\"role\": \"user\"") != NULL, "user role in output");
    ASSERT(strstr(out, "\"content\": \"Hi\"") != NULL, "content in output");
}

static void test_chat_build_api_body_with_blocks(void)
{
    Conversation conv;
    chat_init(&conv, "test-1", "claude-sonnet-4-6", "Be helpful.");
    chat_add_text(&conv, 0, "Hello", 5);

    const char *blocks = "[{\"type\": \"text\", \"text\": \"I'll help.\"}]";
    chat_add_blocks(&conv, 1, blocks, (int)strlen(blocks));

    char out[4096];
    int n = chat_build_api_body(&conv, 4096, NULL, out, sizeof(out));
    ASSERT(n > 0, "build with blocks returns positive length");
    ASSERT(strstr(out, "\"role\": \"assistant\"") != NULL, "assistant role");
    /* Blocks content should be emitted raw, not quoted */
    ASSERT(strstr(out, "\"content\": [{\"type\"") != NULL, "blocks emitted raw");
}

static void test_chat_build_api_body_with_tools(void)
{
    Conversation conv;
    chat_init(&conv, "test-1", "claude-sonnet-4-6", "Be helpful.");
    chat_add_text(&conv, 0, "Hi", 2);

    const char *tools = "[{\"name\": \"list_files\"}]";
    char out[4096];
    int n = chat_build_api_body(&conv, 4096, tools, out, sizeof(out));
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

    printf("%d/%d tests passed\n", tests_passed, tests_run);
    return tests_passed == tests_run ? 0 : 1;
}
```

- [ ] **Step 3: Update `tests/host/Makefile`**

Add the test_chat target:

```makefile
TESTS = test_config test_chat

test_chat: test_chat.c ../../src/chat.c
	$(CC) $(CFLAGS) -o $@ $^
```

- [ ] **Step 4: Run tests to verify they fail**

```bash
cd tests/host && make test
```

Expected: FAIL — `chat.c` does not exist.

- [ ] **Step 5: Implement `src/chat.c` — JSON utilities section**

```c
/*
 * chat.c — Conversation management, JSON read/write, file I/O.
 */

#include "chat.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

/* ── JSON escape ── */

int json_escape(const char *src, int src_len, char *out, int out_cap)
{
    int w = 0;
    for (int i = 0; i < src_len; i++) {
        char c = src[i];
        const char *esc = NULL;
        switch (c) {
        case '"':  esc = "\\\""; break;
        case '\\': esc = "\\\\"; break;
        case '\n': esc = "\\n";  break;
        case '\r': esc = "\\r";  break;
        case '\t': esc = "\\t";  break;
        default: break;
        }
        if (esc) {
            int elen = (int)strlen(esc);
            if (w + elen > out_cap) return -1;
            memcpy(out + w, esc, (size_t)elen);
            w += elen;
        } else {
            if (w + 1 > out_cap) return -1;
            out[w++] = c;
        }
    }
    return w;
}

/* ── JSON reader utilities ── */

const char *json_skip_ws(const char *p, const char *end)
{
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r'))
        p++;
    return p;
}

const char *json_skip_value(const char *p, const char *end)
{
    p = json_skip_ws(p, end);
    if (p >= end) return NULL;

    if (*p == '"') {
        /* String — skip to unescaped closing quote */
        p++;
        while (p < end) {
            if (*p == '\\') { p += 2; continue; }
            if (*p == '"') return p + 1;
            p++;
        }
        return NULL;
    }

    if (*p == '{') {
        /* Object — match braces */
        int depth = 1;
        p++;
        while (p < end && depth > 0) {
            if (*p == '"') {
                p++;
                while (p < end) {
                    if (*p == '\\') { p += 2; continue; }
                    if (*p == '"') { p++; break; }
                    p++;
                }
                continue;
            }
            if (*p == '{') depth++;
            else if (*p == '}') depth--;
            p++;
        }
        return depth == 0 ? p : NULL;
    }

    if (*p == '[') {
        /* Array — match brackets */
        int depth = 1;
        p++;
        while (p < end && depth > 0) {
            if (*p == '"') {
                p++;
                while (p < end) {
                    if (*p == '\\') { p += 2; continue; }
                    if (*p == '"') { p++; break; }
                    p++;
                }
                continue;
            }
            if (*p == '[') depth++;
            else if (*p == ']') depth--;
            if (*p == '{') depth++;
            else if (*p == '}') depth--;
            p++;
        }
        return depth == 0 ? p : NULL;
    }

    /* Number, true, false, null — read until delimiter */
    while (p < end && *p != ',' && *p != '}' && *p != ']' &&
           *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r')
        p++;
    return p;
}

const char *json_find_key(const char *p, const char *end, const char *key)
{
    size_t klen = strlen(key);
    p = json_skip_ws(p, end);
    if (p >= end || *p != '{') return NULL;
    p++; /* skip '{' */

    while (p < end) {
        p = json_skip_ws(p, end);
        if (p >= end) return NULL;
        if (*p == '}') return NULL; /* end of object, key not found */

        /* Expect a string key */
        if (*p != '"') return NULL;
        p++;
        const char *ks = p;
        while (p < end && *p != '"') {
            if (*p == '\\') { p++; }
            p++;
        }
        if (p >= end) return NULL;
        size_t found_len = (size_t)(p - ks);
        p++; /* skip closing quote */

        /* Skip colon */
        p = json_skip_ws(p, end);
        if (p >= end || *p != ':') return NULL;
        p++;
        p = json_skip_ws(p, end);

        /* Check if this is our key */
        if (found_len == klen && memcmp(ks, key, klen) == 0) {
            return p; /* pointer to the value */
        }

        /* Not our key — skip the value */
        p = json_skip_value(p, end);
        if (p == NULL) return NULL;

        /* Skip comma if present */
        p = json_skip_ws(p, end);
        if (p < end && *p == ',') p++;
    }
    return NULL;
}

int json_get_string(const char *p, const char *end,
                    char *out, int out_cap, const char **after)
{
    if (p >= end || *p != '"') return -1;
    p++; /* skip opening quote */

    int w = 0;
    while (p < end && *p != '"') {
        if (*p == '\\') {
            p++;
            if (p >= end) return -1;
            char c;
            switch (*p) {
            case '"':  c = '"';  break;
            case '\\': c = '\\'; break;
            case 'n':  c = '\n'; break;
            case 'r':  c = '\r'; break;
            case 't':  c = '\t'; break;
            case '/':  c = '/';  break;
            default:   c = *p;   break;
            }
            if (w + 1 >= out_cap) return -1;
            out[w++] = c;
            p++;
        } else {
            if (w + 1 >= out_cap) return -1;
            out[w++] = *p;
            p++;
        }
    }
    if (p >= end) return -1;
    out[w] = '\0';
    if (after) *after = p + 1; /* past closing quote */
    return w;
}

int json_get_int(const char *p, const char *end, const char **after)
{
    int sign = 1;
    if (p < end && *p == '-') { sign = -1; p++; }
    int val = 0;
    while (p < end && *p >= '0' && *p <= '9') {
        val = val * 10 + (*p - '0');
        p++;
    }
    if (after) *after = p;
    return val * sign;
}

/* ── Conversation management ── */

void chat_init(Conversation *conv, const char *id, const char *model,
               const char *system_prompt)
{
    memset(conv, 0, sizeof(*conv));
    strncpy(conv->id, id, sizeof(conv->id) - 1);
    strncpy(conv->model, model, sizeof(conv->model) - 1);
    strncpy(conv->system_prompt, system_prompt,
            sizeof(conv->system_prompt) - 1);
}

int chat_add_text(Conversation *conv, int role, const char *text, int text_len)
{
    if (conv->count >= kMaxMessages) return -1;
    if (conv->content_used + text_len + 1 > kContentBufSize) return -1;

    ChatMessage *m = &conv->messages[conv->count];
    m->role = role;
    m->content_offset = conv->content_used;
    m->content_len = text_len;
    m->is_blocks = 0;

    memcpy(conv->content + conv->content_used, text, (size_t)text_len);
    conv->content[conv->content_used + text_len] = '\0';
    conv->content_used += text_len + 1;
    conv->count++;
    return 0;
}

int chat_add_blocks(Conversation *conv, int role, const char *json, int json_len)
{
    if (conv->count >= kMaxMessages) return -1;
    if (conv->content_used + json_len + 1 > kContentBufSize) return -1;

    ChatMessage *m = &conv->messages[conv->count];
    m->role = role;
    m->content_offset = conv->content_used;
    m->content_len = json_len;
    m->is_blocks = 1;

    memcpy(conv->content + conv->content_used, json, (size_t)json_len);
    conv->content[conv->content_used + json_len] = '\0';
    conv->content_used += json_len + 1;
    conv->count++;
    return 0;
}

const char *chat_msg_content(const Conversation *conv, int index)
{
    if (index < 0 || index >= conv->count) return NULL;
    return conv->content + conv->messages[index].content_offset;
}

/* ── JSON writer: build API request body ── */

/* Internal: append a NUL-terminated string to a write cursor. */
static int wr_str(char **cur, char *end, const char *s)
{
    size_t n = strlen(s);
    if ((size_t)(end - *cur) < n) return -1;
    memcpy(*cur, s, n);
    *cur += n;
    return 0;
}

/* Internal: append raw bytes. */
static int wr_bytes(char **cur, char *end, const char *s, size_t n)
{
    if ((size_t)(end - *cur) < n) return -1;
    memcpy(*cur, s, n);
    *cur += n;
    return 0;
}

/* Internal: append a JSON-quoted string. */
static int wr_json_string(char **cur, char *end, const char *s, int slen)
{
    if (wr_str(cur, end, "\"") != 0) return -1;
    /* Escape into remaining space */
    int cap = (int)(end - *cur);
    int elen = json_escape(s, slen, *cur, cap);
    if (elen < 0) return -1;
    *cur += elen;
    if (wr_str(cur, end, "\"") != 0) return -1;
    return 0;
}

int chat_build_api_body(const Conversation *conv,
                        int max_tokens,
                        const char *tools_json,
                        char *out, size_t out_cap)
{
    char *cur = out;
    char *end = out + out_cap;
    char tmp[64];

    if (wr_str(&cur, end, "{\n") != 0) return -1;

    /* "model": "..." */
    if (wr_str(&cur, end, "  \"model\": ") != 0) return -1;
    if (wr_json_string(&cur, end, conv->model, (int)strlen(conv->model)) != 0) return -1;
    if (wr_str(&cur, end, ",\n") != 0) return -1;

    /* "max_tokens": N */
    snprintf(tmp, sizeof(tmp), "  \"max_tokens\": %d,\n", max_tokens);
    if (wr_str(&cur, end, tmp) != 0) return -1;

    /* "system": "..." */
    if (conv->system_prompt[0]) {
        if (wr_str(&cur, end, "  \"system\": ") != 0) return -1;
        if (wr_json_string(&cur, end, conv->system_prompt,
                           (int)strlen(conv->system_prompt)) != 0) return -1;
        if (wr_str(&cur, end, ",\n") != 0) return -1;
    }

    /* "messages": [...] */
    if (wr_str(&cur, end, "  \"messages\": [\n") != 0) return -1;
    for (int i = 0; i < conv->count; i++) {
        const ChatMessage *m = &conv->messages[i];
        const char *content = conv->content + m->content_offset;

        if (wr_str(&cur, end, "    {\"role\": ") != 0) return -1;
        const char *role_str = m->role == 0 ? "user" : "assistant";
        if (wr_json_string(&cur, end, role_str, (int)strlen(role_str)) != 0) return -1;
        if (wr_str(&cur, end, ", \"content\": ") != 0) return -1;

        if (m->is_blocks) {
            /* Raw JSON array — emit as-is */
            if (wr_bytes(&cur, end, content, (size_t)m->content_len) != 0) return -1;
        } else {
            /* Plain text — emit as a JSON string */
            if (wr_json_string(&cur, end, content, m->content_len) != 0) return -1;
        }

        if (wr_str(&cur, end, "}") != 0) return -1;
        if (i + 1 < conv->count) {
            if (wr_str(&cur, end, ",") != 0) return -1;
        }
        if (wr_str(&cur, end, "\n") != 0) return -1;
    }
    if (wr_str(&cur, end, "  ]") != 0) return -1;

    /* "tools": [...] */
    if (tools_json) {
        if (wr_str(&cur, end, ",\n  \"tools\": ") != 0) return -1;
        if (wr_str(&cur, end, tools_json) != 0) return -1;
    }

    if (wr_str(&cur, end, "\n}\n") != 0) return -1;

    /* NUL-terminate */
    if (cur >= end) return -1;
    *cur = '\0';
    return (int)(cur - out);
}

/* ── API response parsing ── */

int chat_parse_api_response(const char *json, size_t json_len, ApiResponse *resp)
{
    const char *end = json + json_len;
    memset(resp, 0, sizeof(*resp));

    /* Find "stop_reason" */
    const char *v = json_find_key(json, end, "stop_reason");
    if (v) {
        json_get_string(v, end, resp->stop_reason,
                        (int)sizeof(resp->stop_reason), NULL);
    }

    /* Find "usage" */
    v = json_find_key(json, end, "usage");
    if (v) {
        const char *u_end = json_skip_value(v, end);
        if (u_end) {
            const char *it = json_find_key(v, u_end, "input_tokens");
            if (it) resp->input_tokens = json_get_int(it, u_end, NULL);
            it = json_find_key(v, u_end, "output_tokens");
            if (it) resp->output_tokens = json_get_int(it, u_end, NULL);
        }
    }

    /* Find "content" array */
    v = json_find_key(json, end, "content");
    if (!v || *v != '[') return -1;

    /* Iterate content blocks */
    const char *p = v + 1; /* skip '[' */
    while (resp->block_count < 8) {
        p = json_skip_ws(p, end);
        if (p >= end || *p == ']') break;

        if (*p != '{') { p++; continue; } /* skip comma etc */

        const char *block_end = json_skip_value(p, end);
        if (!block_end) break;

        ContentBlock *b = &resp->blocks[resp->block_count];

        /* Get "type" */
        char type_str[32];
        const char *tv = json_find_key(p, block_end, "type");
        if (!tv) { p = block_end; continue; }
        json_get_string(tv, block_end, type_str, (int)sizeof(type_str), NULL);

        if (strcmp(type_str, "text") == 0) {
            b->type = 0;
            const char *text_v = json_find_key(p, block_end, "text");
            if (text_v) {
                json_get_string(text_v, block_end, b->text,
                                (int)sizeof(b->text), NULL);
            }
            resp->block_count++;
        } else if (strcmp(type_str, "tool_use") == 0) {
            b->type = 1;
            const char *id_v = json_find_key(p, block_end, "id");
            if (id_v) {
                json_get_string(id_v, block_end, b->tool_id,
                                (int)sizeof(b->tool_id), NULL);
            }
            const char *name_v = json_find_key(p, block_end, "name");
            if (name_v) {
                json_get_string(name_v, block_end, b->tool_name,
                                (int)sizeof(b->tool_name), NULL);
            }
            /* Extract "input" as raw JSON object string */
            const char *input_v = json_find_key(p, block_end, "input");
            if (input_v) {
                const char *input_end = json_skip_value(input_v, block_end);
                if (input_end) {
                    size_t ilen = (size_t)(input_end - input_v);
                    if (ilen < sizeof(b->tool_input)) {
                        memcpy(b->tool_input, input_v, ilen);
                        b->tool_input[ilen] = '\0';
                    }
                }
            }
            resp->block_count++;
        }
        /* Skip unknown block types */

        p = block_end;
    }

    return 0;
}

/* ── Conversation file I/O (Mac OS 9 only) ── */

#ifndef HOST_BUILD
/* File I/O implementation goes here — see Task 7 */
#endif
```

- [ ] **Step 6: Run tests to verify they pass**

```bash
cd tests/host && make test
```

Expected: all tests pass (config + chat tests).

- [ ] **Step 7: Add chat.c to CMakeLists.txt**

Add `src/chat.c` to the `add_application` source list.

- [ ] **Step 8: Commit**

```bash
git add src/chat.h src/chat.c tests/host/test_chat.c tests/host/Makefile CMakeLists.txt
git commit -m "feat: add chat module with JSON read/write and host tests"
```

---

### Task 5: UI Module

**Files:**
- Create: `src/ui.h`
- Create: `src/ui.c`
- Modify: `CMakeLists.txt`

- [ ] **Step 1: Create `src/ui.h`**

```c
#ifndef CLAWSSIC_UI_H
#define CLAWSSIC_UI_H

#include <Windows.h>
#include <Events.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Called once at app startup after Toolbox init. Creates window and controls. */
void ui_init(void);

/* Called once before app exits. */
void ui_dispose(void);

/* Handle one event from WaitNextEvent. */
void ui_handle_event(const EventRecord *event);

/* Called when Send is clicked or Enter is pressed in the input field. */
typedef void (*SendHandler)(void);
void ui_set_send_handler(SendHandler handler);

/* Enable/disable Send button. */
void ui_set_send_enabled(int enabled);

/* Get the input field text. Returns byte length, or -1 on overflow. */
int ui_get_input(char *buf, size_t cap);

/* Clear the input field. */
void ui_clear_input(void);

/* Append a message to the conversation pane. role_prefix is "You: " or
 * "Claude: ". text is the message body. Converts LF to CR for TERec. */
void ui_append_message(const char *role_prefix, const char *text);

/* Append a tool call note to the conversation pane.
 * Shown as: [Tool: name — input_summary] */
void ui_append_tool_note(const char *name, const char *input_summary);

/* Clear the conversation pane (for new conversation). */
void ui_clear_conversation(void);

/* Set the status line text. */
void ui_set_status(const char *text);

/* Set the info bar text (conversation name + model). */
void ui_set_info(const char *text);

/* Handle a menu item selection. Returns: 0=nothing, 1=quit,
 * 2=new conversation, 3=open conversation. */
int ui_handle_menu(long menuChoice);

#ifdef __cplusplus
}
#endif

#endif
```

- [ ] **Step 2: Create `src/ui.c`**

This follows the postman `ui.c` pattern closely. Key differences:
- No URL/Headers/Body fields — replaced with a single input TEHandle
- No method popup — replaced with an info bar
- Conversation pane is the main area (like postman's response pane)
- Enter key triggers send instead of Tab cycling

```c
/*
 * ui.c — Window, controls, and event dispatch for Clawssic.
 */

#include "ui.h"

#include <Quickdraw.h>
#include <Fonts.h>
#include <Windows.h>
#include <Controls.h>
#include <ControlDefinitions.h>
#include <TextEdit.h>
#include <Scrap.h>
#include <Menus.h>
#include <ToolUtils.h>
#include <string.h>

/* ── Layout constants ── */
enum {
    kWinLeft    = 20,
    kWinTop     = 40,
    kWinWidth   = 480,
    kWinHeight  = 360,

    kPad        = 8,
    kInfoH      = 16,
    kStatusH    = 16,
    kInputH     = 48,
    kButtonW    = 60,
    kButtonH    = 20,
    kScrollW    = 15,
    kRowGap     = 4
};

/* ── File-scope state ── */
static WindowPtr       gWindow          = NULL;

static Rect            gInfoRect;
static Rect            gConvRect;        /* includes scrollbar column */
static Rect            gConvViewRect;    /* minus scrollbar */
static Rect            gStatusRect;
static Rect            gInputRect;
static Rect            gSendRect;

static TEHandle        gConvTE          = NULL;
static TEHandle        gInputTE         = NULL;
static TEHandle        gFocusedTE       = NULL;

static ControlHandle   gSendBtn         = NULL;
static ControlHandle   gConvScroll      = NULL;
static ControlActionUPP gScrollActionUPP = NULL;

static SendHandler     gSendHandler     = NULL;

static MenuHandle      gAppleMenu       = NULL;
static MenuHandle      gFileMenu        = NULL;
static MenuHandle      gEditMenu        = NULL;

static char            gInfoText[256]   = "";
static char            gStatusText[256] = "Idle";

/* ── Forward declarations ── */
static void ComputeLayout(void);
static void DrawChrome(void);
static pascal void ScrollActionProc(ControlHandle c, short part);

static void focus_set(TEHandle te)
{
    if (gFocusedTE == te) return;
    if (gFocusedTE) TEDeactivate(gFocusedTE);
    gFocusedTE = te;
    if (gFocusedTE) TEActivate(gFocusedTE);
}

/* ── Public API ── */

void ui_init(void)
{
    gAppleMenu = GetMenu(128);
    if (gAppleMenu) {
        AppendResMenu(gAppleMenu, 'DRVR');
        InsertMenu(gAppleMenu, 0);
    }
    gFileMenu = GetMenu(129);
    if (gFileMenu) InsertMenu(gFileMenu, 0);
    gEditMenu = GetMenu(130);
    if (gEditMenu) InsertMenu(gEditMenu, 0);
    DrawMenuBar();

    Rect bounds;
    SetRect(&bounds, kWinLeft, kWinTop,
            kWinLeft + kWinWidth, kWinTop + kWinHeight);

    gWindow = NewCWindow(NULL, &bounds, "\pClawssic",
                         true, documentProc,
                         (WindowPtr)-1L, false, 0);
    if (gWindow == NULL) return;
    SetPort(gWindow);
    TextFont(kFontIDGeneva);
    TextSize(10);

    ComputeLayout();

    /* Send button */
    gSendBtn = NewControl(gWindow, &gSendRect, "\pSend",
                          true, 0, 0, 1, pushButProc, 0);

    /* Conversation pane — read-only scrolling TE */
    {
        Rect view = gConvViewRect;
        InsetRect(&view, 3, 2);
        Rect dest = view;
        gConvTE = TENew(&dest, &view);
    }

    /* Scrollbar */
    {
        Rect sb;
        sb.top    = gConvRect.top;
        sb.bottom = gConvRect.bottom;
        sb.right  = gConvRect.right + 1;
        sb.left   = sb.right - (kScrollW + 1);
        gConvScroll = NewControl(gWindow, &sb, "\p",
                                 true, 0, 0, 0,
                                 scrollBarProc, 0);
    }
    gScrollActionUPP = NewControlActionUPP(ScrollActionProc);

    /* Input field */
    {
        Rect view = gInputRect;
        InsetRect(&view, 3, 2);
        Rect dest = view;
        gInputTE = TENew(&dest, &view);
        TEAutoView(true, gInputTE);
    }

    focus_set(gInputTE);
}

void ui_dispose(void)
{
    if (gInputTE)  { TEDispose(gInputTE);  gInputTE  = NULL; }
    if (gConvTE)   { TEDispose(gConvTE);   gConvTE   = NULL; }
    if (gSendBtn)  { DisposeControl(gSendBtn); gSendBtn = NULL; }
    if (gConvScroll) {
        DisposeControl(gConvScroll);
        gConvScroll = NULL;
    }
    if (gScrollActionUPP) {
        DisposeControlActionUPP(gScrollActionUPP);
        gScrollActionUPP = NULL;
    }
    if (gEditMenu)  { DeleteMenu(130); DisposeMenu(gEditMenu);  gEditMenu  = NULL; }
    if (gFileMenu)  { DeleteMenu(129); DisposeMenu(gFileMenu);  gFileMenu  = NULL; }
    if (gAppleMenu) { DeleteMenu(128); DisposeMenu(gAppleMenu); gAppleMenu = NULL; }
    if (gWindow) {
        DisposeWindow(gWindow);
        gWindow = NULL;
    }
}

void ui_handle_event(const EventRecord *event)
{
    switch (event->what) {
    case updateEvt:
        if ((WindowPtr)event->message == gWindow) {
            SetPort(gWindow);
            BeginUpdate(gWindow);
            EraseRect(&gWindow->portRect);
            DrawChrome();
            EndUpdate(gWindow);
        }
        break;

    case mouseDown: {
        WindowPtr which;
        short part = FindWindow(event->where, &which);
        if (part == inMenuBar) {
            long choice = MenuSelect(event->where);
            int result = ui_handle_menu(choice);
            HiliteMenu(0);
            if (result == 1) {
                extern int gQuit;
                gQuit = 1;
            }
            break;
        }
        if (which != gWindow) break;
        if (part == inDrag) {
            Rect screen = (*GetGrayRgn())->rgnBBox;
            DragWindow(gWindow, event->where, &screen);
            break;
        }
        if (part != inContent) break;

        SetPort(gWindow);
        Point local = event->where;
        GlobalToLocal(&local);

        /* Send button */
        if (gSendBtn) {
            ControlHandle ctl = NULL;
            short cpart = FindControl(local, gWindow, &ctl);
            if (cpart && ctl == gSendBtn) {
                if (TrackControl(ctl, local, NULL) == kControlButtonPart &&
                    gSendHandler) {
                    gSendHandler();
                }
                break;
            }
        }

        /* Conversation scrollbar */
        if (gConvScroll) {
            ControlHandle ctl = NULL;
            short cpart = FindControl(local, gWindow, &ctl);
            if (cpart && ctl == gConvScroll) {
                if (cpart == kControlIndicatorPart) {
                    short before = GetControlValue(ctl);
                    TrackControl(ctl, local, NULL);
                    short after = GetControlValue(ctl);
                    if (after != before && gConvTE) {
                        TEScroll(0, (short)(before - after), gConvTE);
                    }
                } else {
                    TrackControl(ctl, local, gScrollActionUPP);
                }
                break;
            }
        }

        /* Click in input TE */
        if (gInputTE && PtInRect(local, &(*gInputTE)->viewRect)) {
            focus_set(gInputTE);
            TEClick(local, (event->modifiers & shiftKey) != 0, gInputTE);
        }
        /* Click in conversation TE — allow text selection for copy */
        else if (gConvTE && PtInRect(local, &(*gConvTE)->viewRect)) {
            focus_set(gConvTE);
            TEClick(local, (event->modifiers & shiftKey) != 0, gConvTE);
        }
        break;
    }

    case keyDown:
    case autoKey: {
        char c = (char)(event->message & charCodeMask);
        if (event->modifiers & cmdKey) {
            long choice = MenuKey(c);
            if (HiWord(choice) != 0) {
                int result = ui_handle_menu(choice);
                HiliteMenu(0);
                if (result == 1) {
                    extern int gQuit;
                    gQuit = 1;
                }
                break;
            }
        }
        /* Enter or Return in input field triggers send */
        if ((c == 0x0D || c == 0x03) && gFocusedTE == gInputTE) {
            if (gSendHandler) gSendHandler();
            break;
        }
        if (gFocusedTE == gInputTE) {
            TEKey(c, gFocusedTE);
            TESelView(gFocusedTE);
        }
        break;
    }

    case activateEvt: {
        int active = (event->modifiers & activeFlag) != 0;
        if (gFocusedTE) {
            if (active) TEActivate(gFocusedTE);
            else        TEDeactivate(gFocusedTE);
        }
        break;
    }

    default:
        break;
    }

    if (gInputTE) TEIdle(gInputTE);
}

/* ── Layout ── */

static void ComputeLayout(void)
{
    short y = kPad;

    /* Info bar */
    SetRect(&gInfoRect, kPad, y, kWinWidth - kPad, y + kInfoH);
    y += kInfoH + kRowGap;

    /* Conversation pane — takes remaining space minus status, input, button */
    short convBottom = kWinHeight - kPad - kButtonH - kRowGap
                       - kInputH - kRowGap - kStatusH - kRowGap;
    SetRect(&gConvRect, kPad, y, kWinWidth - kPad, convBottom);
    gConvViewRect = gConvRect;
    gConvViewRect.right -= kScrollW;
    y = convBottom + kRowGap;

    /* Status line */
    SetRect(&gStatusRect, kPad, y, kWinWidth - kPad, y + kStatusH);
    y += kStatusH + kRowGap;

    /* Input field + Send button */
    short sendLeft = kWinWidth - kPad - kButtonW;
    SetRect(&gInputRect, kPad, y, sendLeft - kRowGap, y + kInputH);
    SetRect(&gSendRect, sendLeft, y, sendLeft + kButtonW, y + kButtonH);
}

/* ── Drawing ── */

static void DrawPascalStr(short x, short y, const char *text)
{
    Str255 p;
    size_t n = strlen(text);
    if (n > 255) n = 255;
    p[0] = (unsigned char)n;
    memcpy(&p[1], text, n);
    MoveTo(x, y);
    DrawString(p);
}

static void DrawChrome(void)
{
    /* Info bar */
    DrawPascalStr(gInfoRect.left, gInfoRect.bottom - 4, gInfoText);

    /* Conversation frame */
    FrameRect(&gConvRect);
    if (gConvTE) TEUpdate(&(*gConvTE)->viewRect, gConvTE);

    /* Status line */
    DrawPascalStr(gStatusRect.left, gStatusRect.bottom - 4, gStatusText);

    /* Input field frame */
    FrameRect(&gInputRect);
    if (gInputTE) TEUpdate(&(*gInputTE)->viewRect, gInputTE);

    DrawControls(gWindow);
}

/* ── Scrollbar ── */

static short ConvLineHeight(void)
{
    if (!gConvTE) return 12;
    short lh = (*gConvTE)->lineHeight;
    return lh > 0 ? lh : 12;
}

static short ComputeMaxScroll(void)
{
    if (!gConvTE) return 0;
    short lh = ConvLineHeight();
    short nLines = (*gConvTE)->nLines;
    Rect view = (*gConvTE)->viewRect;
    short visible = (view.bottom - view.top) / lh;
    short excess = nLines - visible;
    return excess > 0 ? (short)(excess * lh) : 0;
}

static short ClampScroll(short v)
{
    if (!gConvScroll) return 0;
    short max = GetControlMaximum(gConvScroll);
    if (v < 0) v = 0;
    if (v > max) v = max;
    return v;
}

static pascal void ScrollActionProc(ControlHandle c, short part)
{
    if (c != gConvScroll) return;
    short lh = ConvLineHeight();
    short delta = 0;
    switch (part) {
    case kControlUpButtonPart:   delta = -lh; break;
    case kControlDownButtonPart: delta =  lh; break;
    case kControlPageUpPart: {
        Rect v = (*gConvTE)->viewRect;
        short visible = (v.bottom - v.top) / lh;
        delta = -(visible > 1 ? (short)((visible - 1) * lh) : lh);
        break;
    }
    case kControlPageDownPart: {
        Rect v = (*gConvTE)->viewRect;
        short visible = (v.bottom - v.top) / lh;
        delta = visible > 1 ? (short)((visible - 1) * lh) : lh;
        break;
    }
    default: return;
    }
    short before = GetControlValue(c);
    short after = ClampScroll(before + delta);
    if (after == before) return;
    SetControlValue(c, after);
    TEScroll(0, (short)(before - after), gConvTE);
}

static void ScrollToBottom(void)
{
    if (!gConvTE || !gConvScroll) return;
    short max = ComputeMaxScroll();
    SetControlMaximum(gConvScroll, max);
    short cur = GetControlValue(gConvScroll);
    if (max != cur) {
        SetControlValue(gConvScroll, max);
        TEScroll(0, (short)(cur - max), gConvTE);
    }
}

/* ── Public setters ── */

void ui_set_send_handler(SendHandler handler) { gSendHandler = handler; }

void ui_set_send_enabled(int enabled)
{
    if (gSendBtn) HiliteControl(gSendBtn, enabled ? 0 : 255);
}

int ui_get_input(char *buf, size_t cap)
{
    if (!gInputTE) return -1;
    CharsHandle h = TEGetText(gInputTE);
    if (!h) return -1;
    long n = (*gInputTE)->teLength;
    if ((size_t)(n + 1) > cap) return -1;
    HLock((Handle)h);
    memcpy(buf, *h, (size_t)n);
    HUnlock((Handle)h);
    buf[n] = '\0';
    return (int)n;
}

void ui_clear_input(void)
{
    if (!gInputTE) return;
    TESetText("", 0, gInputTE);
    InvalRect(&gInputRect);
}

void ui_append_message(const char *role_prefix, const char *text)
{
    if (!gConvTE) return;

    /* Build display string: "You: text\r\r" — CR is TERec line sep */
    char buf[8192];
    int pos = 0;
    size_t plen = strlen(role_prefix);
    size_t tlen = strlen(text);

    if (plen + tlen + 4 > sizeof(buf)) tlen = sizeof(buf) - plen - 4;
    memcpy(buf + pos, role_prefix, plen); pos += (int)plen;

    /* Convert LF to CR in the text */
    for (size_t i = 0; i < tlen && pos < (int)sizeof(buf) - 2; i++) {
        buf[pos++] = (text[i] == '\n') ? '\r' : text[i];
    }
    buf[pos++] = '\r';
    buf[pos++] = '\r';

    /* Append to end of TE */
    long end_pos = (*gConvTE)->teLength;
    TESetSelect(end_pos, end_pos, gConvTE);
    TEInsert(buf, (long)pos, gConvTE);

    ScrollToBottom();
    InvalRect(&gConvRect);
}

void ui_append_tool_note(const char *name, const char *input_summary)
{
    if (!gConvTE) return;
    char buf[512];
    int n = snprintf(buf, sizeof(buf), "[Tool: %s", name);
    if (input_summary && input_summary[0]) {
        n += snprintf(buf + n, sizeof(buf) - (size_t)n,
                      " \xD1 %s", input_summary);  /* \xD1 = em dash on Mac */
    }
    n += snprintf(buf + n, sizeof(buf) - (size_t)n, "]\r\r");

    long end_pos = (*gConvTE)->teLength;
    TESetSelect(end_pos, end_pos, gConvTE);
    TEInsert(buf, (long)n, gConvTE);

    ScrollToBottom();
    InvalRect(&gConvRect);
}

void ui_clear_conversation(void)
{
    if (!gConvTE) return;
    TESetText("", 0, gConvTE);
    if (gConvScroll) {
        SetControlMaximum(gConvScroll, 0);
        SetControlValue(gConvScroll, 0);
    }
    InvalRect(&gConvRect);
}

void ui_set_status(const char *text)
{
    size_t n = strlen(text);
    if (n >= sizeof(gStatusText)) n = sizeof(gStatusText) - 1;
    memcpy(gStatusText, text, n);
    gStatusText[n] = '\0';
    InvalRect(&gStatusRect);
}

void ui_set_info(const char *text)
{
    size_t n = strlen(text);
    if (n >= sizeof(gInfoText)) n = sizeof(gInfoText) - 1;
    memcpy(gInfoText, text, n);
    gInfoText[n] = '\0';
    InvalRect(&gInfoRect);
}

int ui_handle_menu(long menuChoice)
{
    short menuID = HiWord(menuChoice);
    short item   = LoWord(menuChoice);

    switch (menuID) {
    case 129: /* File */
        switch (item) {
        case 1: return 2; /* New Conversation */
        case 2: return 3; /* Open Conversation */
        case 4: return 1; /* Quit */
        }
        break;

    case 128: /* Apple */
        break;

    case 130: /* Edit */
        if (gFocusedTE) {
            switch (item) {
            case 3:  /* Cut — only in input */
                if (gFocusedTE == gInputTE) {
                    ZeroScrap(); TECut(gFocusedTE); TEToScrap();
                }
                break;
            case 4:  /* Copy */
                ZeroScrap(); TECopy(gFocusedTE); TEToScrap();
                break;
            case 5:  /* Paste — only in input */
                if (gFocusedTE == gInputTE) {
                    TEFromScrap(); TEPaste(gFocusedTE);
                }
                break;
            case 6:  /* Clear — only in input */
                if (gFocusedTE == gInputTE) TEDelete(gFocusedTE);
                break;
            }
        }
        break;
    }
    return 0;
}
```

- [ ] **Step 3: Add ui.c to CMakeLists.txt**

Add `src/ui.c` to the `add_application` source list.

- [ ] **Step 4: Build to verify compilation**

```bash
cd build && cmake .. && make
```

Expected: compiles without errors. The `extern int gQuit` references `clawssic.c`.

- [ ] **Step 5: Commit**

```bash
git add src/ui.h src/ui.c CMakeLists.txt
git commit -m "feat: add UI module with conversation pane, input field, scrollbar"
```

---

### Task 6: Conversation File I/O

**Files:**
- Modify: `src/chat.c` (add file I/O in the `#ifndef HOST_BUILD` section)

- [ ] **Step 1: Implement `chat_save` and `chat_load` in `src/chat.c`**

Add this inside the `#ifndef HOST_BUILD` block at the end of `chat.c`:

```c
#ifndef HOST_BUILD

#include <Files.h>
#include <TextUtils.h>

/* Convert a C string path to an FSSpec. HFS colon-separated path.
 * Returns 0 on success, -1 on error. */
static int path_to_fsspec(const char *path, FSSpec *spec)
{
    Str255 ppath;
    size_t len = strlen(path);
    if (len > 255) return -1;
    ppath[0] = (unsigned char)len;
    memcpy(&ppath[1], path, len);
    return FSMakeFSSpec(0, 0, ppath, spec) == noErr ? 0 : -1;
}

int chat_save(const Conversation *conv, const char *path)
{
    FSSpec spec;
    short refNum;
    long count;

    /* Build JSON string */
    static char buf[128 * 1024];
    char *cur = buf;
    char *end = buf + sizeof(buf);

    if (wr_str(&cur, end, "{\n") != 0) return -1;

    /* "id" */
    if (wr_str(&cur, end, "  \"id\": ") != 0) return -1;
    if (wr_json_string(&cur, end, conv->id, (int)strlen(conv->id)) != 0) return -1;
    if (wr_str(&cur, end, ",\n") != 0) return -1;

    /* "model" */
    if (wr_str(&cur, end, "  \"model\": ") != 0) return -1;
    if (wr_json_string(&cur, end, conv->model, (int)strlen(conv->model)) != 0) return -1;
    if (wr_str(&cur, end, ",\n") != 0) return -1;

    /* "system" */
    if (wr_str(&cur, end, "  \"system\": ") != 0) return -1;
    if (wr_json_string(&cur, end, conv->system_prompt,
                       (int)strlen(conv->system_prompt)) != 0) return -1;
    if (wr_str(&cur, end, ",\n") != 0) return -1;

    /* "messages" */
    if (wr_str(&cur, end, "  \"messages\": [\n") != 0) return -1;
    for (int i = 0; i < conv->count; i++) {
        const ChatMessage *m = &conv->messages[i];
        const char *content = conv->content + m->content_offset;

        if (wr_str(&cur, end, "    {\"role\": ") != 0) return -1;
        const char *role_str = m->role == 0 ? "user" : "assistant";
        if (wr_json_string(&cur, end, role_str, (int)strlen(role_str)) != 0) return -1;
        if (wr_str(&cur, end, ", \"content\": ") != 0) return -1;

        if (m->is_blocks) {
            if (wr_bytes(&cur, end, content, (size_t)m->content_len) != 0) return -1;
        } else {
            if (wr_json_string(&cur, end, content, m->content_len) != 0) return -1;
        }

        if (wr_str(&cur, end, "}") != 0) return -1;
        if (i + 1 < conv->count) {
            if (wr_str(&cur, end, ",") != 0) return -1;
        }
        if (wr_str(&cur, end, "\n") != 0) return -1;
    }
    if (wr_str(&cur, end, "  ]\n}\n") != 0) return -1;
    *cur = '\0';

    /* Write to file */
    if (path_to_fsspec(path, &spec) != 0) {
        /* File might not exist yet — create it */
        Str255 ppath;
        size_t plen = strlen(path);
        if (plen > 255) return -1;
        ppath[0] = (unsigned char)plen;
        memcpy(&ppath[1], path, plen);

        FSpCreate(&spec, 'CLWS', 'TEXT', smSystemScript);
        if (FSMakeFSSpec(0, 0, ppath, &spec) != noErr) return -1;
    }

    if (FSpOpenDF(&spec, fsWrPerm, &refNum) != noErr) return -1;
    count = (long)(cur - buf);
    if (FSWrite(refNum, &count, buf) != noErr) {
        FSClose(refNum);
        return -1;
    }
    SetEOF(refNum, count);
    FSClose(refNum);
    return 0;
}

int chat_load(Conversation *conv, const char *path)
{
    FSSpec spec;
    short refNum;
    long fileSize;

    if (path_to_fsspec(path, &spec) != 0) return -1;
    if (FSpOpenDF(&spec, fsRdPerm, &refNum) != noErr) return -1;
    GetEOF(refNum, &fileSize);

    if (fileSize > kContentBufSize) {
        FSClose(refNum);
        return -1;
    }

    static char fileBuf[128 * 1024];
    long count = fileSize;
    if (FSRead(refNum, &count, fileBuf) != noErr) {
        FSClose(refNum);
        return -1;
    }
    FSClose(refNum);
    fileBuf[count] = '\0';

    /* Parse JSON */
    const char *end = fileBuf + count;
    memset(conv, 0, sizeof(*conv));

    /* "id" */
    const char *v = json_find_key(fileBuf, end, "id");
    if (v) json_get_string(v, end, conv->id, (int)sizeof(conv->id), NULL);

    /* "model" */
    v = json_find_key(fileBuf, end, "model");
    if (v) json_get_string(v, end, conv->model, (int)sizeof(conv->model), NULL);

    /* "system" */
    v = json_find_key(fileBuf, end, "system");
    if (v) json_get_string(v, end, conv->system_prompt,
                           (int)sizeof(conv->system_prompt), NULL);

    /* "messages" array */
    v = json_find_key(fileBuf, end, "messages");
    if (!v || *v != '[') return -1;

    const char *p = v + 1; /* skip '[' */
    while (conv->count < kMaxMessages) {
        p = json_skip_ws(p, end);
        if (p >= end || *p == ']') break;
        if (*p == ',') { p++; continue; }
        if (*p != '{') break;

        const char *msg_end = json_skip_value(p, end);
        if (!msg_end) break;

        /* Get role */
        char role_str[16];
        const char *rv = json_find_key(p, msg_end, "role");
        if (!rv) { p = msg_end; continue; }
        json_get_string(rv, msg_end, role_str, (int)sizeof(role_str), NULL);
        int role = strcmp(role_str, "assistant") == 0 ? 1 : 0;

        /* Get content */
        const char *cv = json_find_key(p, msg_end, "content");
        if (!cv) { p = msg_end; continue; }

        cv = json_skip_ws(cv, end);
        if (*cv == '"') {
            /* Plain text content */
            char text_buf[8192];
            int tlen = json_get_string(cv, msg_end, text_buf,
                                       (int)sizeof(text_buf), NULL);
            if (tlen >= 0) {
                chat_add_text(conv, role, text_buf, tlen);
            }
        } else if (*cv == '[') {
            /* JSON blocks array — store raw */
            const char *arr_end = json_skip_value(cv, msg_end);
            if (arr_end) {
                int alen = (int)(arr_end - cv);
                chat_add_blocks(conv, role, cv, alen);
            }
        }

        p = msg_end;
    }

    return 0;
}

#endif /* HOST_BUILD */
```

Note: `wr_str`, `wr_bytes`, and `wr_json_string` are the static functions already defined
earlier in `chat.c` for `chat_build_api_body`. They are reused here. If the compiler
complains about them being unused in `HOST_BUILD` mode, add `__attribute__((unused))` or
just accept the warning — host tests don't exercise file I/O anyway.

- [ ] **Step 2: Build with Retro68**

```bash
cd build && make
```

Expected: compiles without errors.

- [ ] **Step 3: Commit**

```bash
git add src/chat.c
git commit -m "feat: add conversation file save/load using Mac File Manager"
```

---

### Task 7: list_files Tool

**Files:**
- Create: `src/tool_files.h`
- Create: `src/tool_files.c`
- Modify: `CMakeLists.txt`

- [ ] **Step 1: Create `src/tool_files.h`**

```c
#ifndef CLAWSSIC_TOOL_FILES_H
#define CLAWSSIC_TOOL_FILES_H

#ifdef __cplusplus
extern "C" {
#endif

/*
 * List files in a directory given an HFS colon-separated path.
 * Writes tab-separated lines to out: "name\ttype\tsize\n"
 * Returns bytes written, or -1 on error (writes error message to out).
 */
int tool_list_files(const char *hfs_path, char *out, int out_cap);

#ifdef __cplusplus
}
#endif

#endif
```

- [ ] **Step 2: Create `src/tool_files.c`**

```c
/*
 * tool_files.c — Finder file listing tool for Clawssic.
 */

#include "tool_files.h"

#include <Files.h>
#include <TextUtils.h>
#include <string.h>
#include <stdio.h>

int tool_list_files(const char *hfs_path, char *out, int out_cap)
{
    FSSpec spec;
    CInfoPBRec pb;
    Str255 ppath;
    Str255 name;
    int written = 0;

    /* Convert HFS path to FSSpec */
    size_t plen = strlen(hfs_path);
    if (plen > 255) {
        return snprintf(out, (size_t)out_cap, "Error: path too long");
    }
    ppath[0] = (unsigned char)plen;
    memcpy(&ppath[1], hfs_path, plen);

    OSErr err = FSMakeFSSpec(0, 0, ppath, &spec);
    if (err != noErr && err != fnfErr) {
        return snprintf(out, (size_t)out_cap,
                        "Error: cannot resolve path (err %d)", (int)err);
    }

    /* Get the directory ID */
    memset(&pb, 0, sizeof(pb));
    pb.dirInfo.ioNamePtr = spec.name;
    pb.dirInfo.ioVRefNum = spec.vRefNum;
    pb.dirInfo.ioDrDirID = spec.parID;
    pb.dirInfo.ioFDirIndex = 0;

    err = PBGetCatInfoSync(&pb);
    if (err != noErr) {
        return snprintf(out, (size_t)out_cap,
                        "Error: cannot get info (err %d)", (int)err);
    }

    /* Verify it's a directory */
    if (!(pb.dirInfo.ioFlAttrib & 0x10)) {
        return snprintf(out, (size_t)out_cap,
                        "Error: not a directory");
    }

    long dirID = pb.dirInfo.ioDrDirID;
    short vRefNum = spec.vRefNum;

    /* Enumerate directory entries */
    short index = 1;
    for (;;) {
        memset(&pb, 0, sizeof(pb));
        pb.hFileInfo.ioNamePtr = name;
        pb.hFileInfo.ioVRefNum = vRefNum;
        pb.hFileInfo.ioDirID = dirID;
        pb.hFileInfo.ioFDirIndex = index;

        err = PBGetCatInfoSync(&pb);
        if (err != noErr) break; /* fnfErr = no more entries */

        /* Convert Pascal name to C string */
        char cname[256];
        int nlen = name[0];
        memcpy(cname, &name[1], (size_t)nlen);
        cname[nlen] = '\0';

        /* Determine type string and size */
        const char *type_str;
        long size;
        char type_buf[8];

        if (pb.hFileInfo.ioFlAttrib & 0x10) {
            /* Directory */
            type_str = "folder";
            size = 0;
        } else {
            OSType ftype = pb.hFileInfo.ioFlFndrInfo.fdType;
            if (ftype == 'APPL') {
                type_str = "APPL";
            } else {
                /* Four-char type code */
                type_buf[0] = (char)((ftype >> 24) & 0xFF);
                type_buf[1] = (char)((ftype >> 16) & 0xFF);
                type_buf[2] = (char)((ftype >> 8) & 0xFF);
                type_buf[3] = (char)(ftype & 0xFF);
                type_buf[4] = '\0';
                type_str = type_buf;
            }
            size = pb.hFileInfo.ioFlLgLen; /* data fork logical size */
        }

        int n = snprintf(out + written, (size_t)(out_cap - written),
                         "%s\t%s\t%ld\n", cname, type_str, size);
        if (n < 0 || written + n >= out_cap) break;
        written += n;

        index++;
    }

    if (written > 0) {
        out[written] = '\0';
    } else {
        written = snprintf(out, (size_t)out_cap, "(empty directory)");
    }

    return written;
}
```

- [ ] **Step 3: Add tool_files.c to CMakeLists.txt**

Add `src/tool_files.c` to the `add_application` source list.

- [ ] **Step 4: Build to verify compilation**

```bash
cd build && cmake .. && make
```

Expected: compiles without errors.

- [ ] **Step 5: Commit**

```bash
git add src/tool_files.h src/tool_files.c CMakeLists.txt
git commit -m "feat: add list_files tool using PBGetCatInfoSync"
```

---

### Task 8: API State Machine and Main Integration

**Files:**
- Modify: `src/clawssic.c` (full rewrite of the minimal main)

This is the largest task. It wires everything together: config loading, UI setup,
the API state machine (connect → handshake → send → receive → parse → tool loop),
and conversation management.

- [ ] **Step 1: Rewrite `src/clawssic.c`**

```c
/*
 * clawssic.c — Claude chat client for Mac OS 9.
 *
 * Main event loop, API state machine, tool dispatch, conversation
 * management. Follows the certainly/examples/postman pattern.
 */

#include <Quickdraw.h>
#include <Fonts.h>
#include <Windows.h>
#include <Menus.h>
#include <TextEdit.h>
#include <Dialogs.h>
#include <Events.h>
#include <Sound.h>
#include <OpenTransport.h>
#include <Files.h>
#include <StandardFile.h>
#include <stdio.h>
#include <string.h>

#include "certainly.h"
#include "ui.h"
#include "chat.h"
#include "config.h"
#include "http.h"
#include "tool_files.h"

int gQuit = 0;

/* ── App state ── */
static ClawssicConfig gConfig;
static Conversation    gConv;
static char            gConvPath[256] = "";

/* ── API state machine ── */
typedef enum {
    kAppIdle,
    kAppConnecting,
    kAppHandshaking,
    kAppSendingRequest,
    kAppReceivingResponse,
    kAppParsingResponse,
    kAppExecutingTool,
    kAppError
} AppState;

static AppState        gAppState       = kAppIdle;
static MacTLS_Context *gCtx            = NULL;
static int             gSending        = 0;
static int             gRequestSent    = 0;
static char            gRequestBuf[65536];
static int             gRequestLen     = 0;
static char            gResponseBuf[65536];
static int             gResponseLen    = 0;
static int             gPrevResponseLen = 0;

/* ── Tools JSON (constant) ── */
static const char *kToolsJson =
    "[{"
    "\"name\": \"list_files\","
    "\"description\": \"List files and folders at a path on this Mac OS 9 "
    "system. Returns tab-separated lines: name, type, size. Use HFS "
    "colon-separated paths like 'Macintosh HD:Desktop Folder'.\","
    "\"input_schema\": {"
    "\"type\": \"object\","
    "\"properties\": {"
    "\"path\": {"
    "\"type\": \"string\","
    "\"description\": \"HFS colon-separated path\""
    "}},"
    "\"required\": [\"path\"]"
    "}"
    "}]";

/* ── Forward declarations ── */
static void on_send_click(void);
static void drive_api_step(void);
static void start_api_request(void);
static void finalize_response(void);
static void finalize_send(void);
static void execute_tool(const ContentBlock *block);
static void new_conversation(void);
static void open_conversation(void);
static void update_info_bar(void);
static void load_config(void);

/* ── Config loading ── */

static void load_config(void)
{
    /* Try to read "Clawssic Prefs" next to the app */
    FSSpec spec;
    Str255 name = "\pClawssic Prefs";
    short refNum;
    long fileSize;

    if (FSMakeFSSpec(0, 0, name, &spec) != noErr) {
        /* Try alternate: colon-prefixed for current directory */
        Str255 name2 = "\p:Clawssic Prefs";
        if (FSMakeFSSpec(0, 0, name2, &spec) != noErr) {
            StopAlert(128, NULL); /* "Config file not found" alert */
            /* We don't have an alert resource, so just set a message */
            ui_set_status("Error: Clawssic Prefs not found");
            return;
        }
    }

    if (FSpOpenDF(&spec, fsRdPerm, &refNum) != noErr) {
        ui_set_status("Error: cannot open Clawssic Prefs");
        return;
    }

    GetEOF(refNum, &fileSize);
    if (fileSize > 8192) fileSize = 8192;

    char buf[8192];
    long count = fileSize;
    FSRead(refNum, &count, buf);
    FSClose(refNum);
    buf[count] = '\0';

    if (config_parse(buf, (size_t)count, &gConfig) != 0) {
        ui_set_status("Error: api_key missing in Clawssic Prefs");
    }
}

/* ── Conversation management ── */

static void generate_conv_id(char *out, size_t cap)
{
    /* Simple sequential ID: chat-NNN */
    static int counter = 1;
    snprintf(out, cap, "chat-%03d", counter++);
}

static void new_conversation(void)
{
    char id[64];
    generate_conv_id(id, sizeof(id));
    chat_init(&gConv, id, gConfig.model, gConfig.system);

    /* Build path */
    snprintf(gConvPath, sizeof(gConvPath), ":%s:%s.json",
             gConfig.chats_folder, id);

    ui_clear_conversation();
    update_info_bar();
    ui_set_status("New conversation");
}

static void open_conversation(void)
{
    SFTypeList types;
    types[0] = 'TEXT';
    StandardFileReply reply;

    StandardGetFile(NULL, 1, types, &reply);
    if (!reply.sfGood) return;

    /* Get the full path from the FSSpec */
    /* For simplicity, reconstruct the path from the reply */
    char name[256];
    int nlen = reply.sfFile.name[0];
    memcpy(name, &reply.sfFile.name[1], (size_t)nlen);
    name[nlen] = '\0';

    snprintf(gConvPath, sizeof(gConvPath), ":%s:%s",
             gConfig.chats_folder, name);

    if (chat_load(&gConv, gConvPath) != 0) {
        ui_set_status("Error loading conversation");
        return;
    }

    /* Rebuild display from loaded messages */
    ui_clear_conversation();
    for (int i = 0; i < gConv.count; i++) {
        const ChatMessage *m = &gConv.messages[i];
        const char *content = chat_msg_content(&gConv, i);

        if (m->is_blocks) {
            /* Parse blocks to extract displayable text */
            const char *bend = content + m->content_len;
            /* Simple scan for "text" blocks */
            const char *p = content;
            while (p < bend) {
                const char *type_start = strstr(p, "\"type\"");
                if (!type_start || type_start >= bend) break;

                /* Check if it's a text block */
                const char *text_type = strstr(type_start, "\"text\"");
                const char *tool_type = strstr(type_start, "\"tool_use\"");
                const char *result_type = strstr(type_start, "\"tool_result\"");

                if (text_type && text_type < type_start + 30) {
                    /* Find the "text" value */
                    const char *tv = strstr(text_type + 6, "\"text\"");
                    if (tv && tv < bend) {
                        tv += 6; /* skip "text" */
                        tv = json_skip_ws(tv, bend);
                        if (tv < bend && *tv == ':') {
                            tv++;
                            tv = json_skip_ws(tv, bend);
                            char text_buf[8192];
                            int tlen = json_get_string(tv, bend, text_buf,
                                                       (int)sizeof(text_buf), NULL);
                            if (tlen >= 0) {
                                ui_append_message(
                                    m->role == 0 ? "You: " : "Claude: ",
                                    text_buf);
                            }
                        }
                    }
                } else if (tool_type && tool_type < type_start + 30) {
                    ui_append_tool_note("(tool call)", "");
                }

                p = type_start + 6;
            }
        } else {
            ui_append_message(
                m->role == 0 ? "You: " : "Claude: ",
                content);
        }
    }

    update_info_bar();
    ui_set_status("Conversation loaded");
}

static void update_info_bar(void)
{
    char info[256];
    snprintf(info, sizeof(info), "%s  |  %s", gConv.id, gConv.model);
    ui_set_info(info);
}

/* ── API communication ── */

static void on_send_click(void)
{
    char input[4096];
    int ilen;
    char status[256];

    if (gSending) return;

    ilen = ui_get_input(input, sizeof(input));
    if (ilen <= 0) return;

    /* Add user message to conversation */
    chat_add_text(&gConv, 0, input, ilen);
    ui_append_message("You: ", input);
    ui_clear_input();

    start_api_request();
}

static void start_api_request(void)
{
    char json_body[65536];
    char status[256];
    int body_len;

    /* Build API JSON body */
    body_len = chat_build_api_body(&gConv, gConfig.max_tokens, kToolsJson,
                                   json_body, sizeof(json_body));
    if (body_len < 0) {
        ui_set_status("Error: request body too large");
        return;
    }

    /* Build HTTP request */
    gRequestLen = http_build_request(
        "POST", "api.anthropic.com", "/v1/messages",
        "x-api-key: ", 0,  /* placeholder — we build headers manually */
        NULL, 0,
        gRequestBuf, sizeof(gRequestBuf));

    /* Actually, http_build_request from postman builds the full request.
     * We need custom headers. Let's build the HTTP request manually. */
    {
        char *cur = gRequestBuf;
        char *end = gRequestBuf + sizeof(gRequestBuf);
        char cl[32];

        #define WR(s) do { \
            size_t _n = strlen(s); \
            if ((size_t)(end - cur) < _n) { ui_set_status("Request too large"); return; } \
            memcpy(cur, s, _n); cur += _n; \
        } while(0)

        WR("POST /v1/messages HTTP/1.1\r\n");
        WR("Host: api.anthropic.com\r\n");
        WR("x-api-key: "); WR(gConfig.api_key); WR("\r\n");
        WR("anthropic-version: 2023-06-01\r\n");
        WR("Content-Type: application/json\r\n");
        WR("Connection: close\r\n");
        WR("User-Agent: Clawssic/0.1\r\n");
        snprintf(cl, sizeof(cl), "Content-Length: %d\r\n", body_len);
        WR(cl);
        WR("\r\n");
        if ((size_t)(end - cur) < (size_t)body_len) {
            ui_set_status("Request too large");
            return;
        }
        memcpy(cur, json_body, (size_t)body_len);
        cur += body_len;
        *cur = '\0';
        gRequestLen = (int)(cur - gRequestBuf);

        #undef WR
    }

    /* Reset response state */
    gResponseLen = 0;
    gPrevResponseLen = 0;
    gRequestSent = 0;

    /* Create TLS context */
    gCtx = MacTLS_Create("api.anthropic.com", 443);
    if (gCtx == NULL) {
        ui_set_status("TLS init failed: alloc");
        return;
    }
    if (MacTLS_GetState(gCtx) == kMacTLS_Error) {
        snprintf(status, sizeof(status), "TLS error: code=%d",
                 MacTLS_GetError(gCtx));
        ui_set_status(status);
        MacTLS_Close(gCtx);
        gCtx = NULL;
        return;
    }

    gSending = 1;
    gAppState = kAppConnecting;
    ui_set_send_enabled(0);
    ui_set_status("Connecting to api.anthropic.com...");
}

static void finalize_send(void)
{
    if (gCtx) { MacTLS_Close(gCtx); gCtx = NULL; }
    gSending = 0;
    gRequestSent = 0;
    gRequestLen = 0;
    gPrevResponseLen = 0;
    gAppState = kAppIdle;
    ui_set_send_enabled(1);
}

static void finalize_response(void)
{
    const char *status_line; size_t status_len;
    const char *headers;     size_t headers_len;
    const char *body;        size_t body_len;
    char        status[256];

    if (gResponseLen == 0) {
        ui_set_status("Empty response");
        finalize_send();
        return;
    }

    gResponseBuf[gResponseLen] = '\0';

    /* Split HTTP response */
    if (http_split_response(gResponseBuf, (size_t)gResponseLen,
                            &status_line, &status_len,
                            &headers, &headers_len,
                            &body, &body_len) != 0) {
        ui_set_status("Malformed HTTP response");
        /* Show raw bytes for debugging */
        int show = gResponseLen > 256 ? 256 : gResponseLen;
        gResponseBuf[show] = '\0';
        ui_append_message("Claude: ", gResponseBuf);
        finalize_send();
        return;
    }

    /* Decode chunked if needed */
    static char decoded[65536];
    if (http_headers_is_chunked(headers, headers_len)) {
        int dlen = http_decode_chunked(body, body_len, decoded, sizeof(decoded));
        if (dlen >= 0) {
            body = decoded;
            body_len = (size_t)dlen;
        }
    }

    /* Check HTTP status */
    /* Status line is like "HTTP/1.1 200 OK" */
    int http_status = 0;
    {
        const char *sp = status_line;
        while (sp < status_line + status_len && *sp != ' ') sp++;
        if (sp < status_line + status_len) {
            sp++;
            http_status = atoi(sp);
        }
    }

    if (http_status != 200) {
        /* Show error */
        memcpy(status, status_line,
               status_len < sizeof(status) - 1 ? status_len : sizeof(status) - 1);
        status[status_len < sizeof(status) - 1 ? status_len : sizeof(status) - 1] = '\0';
        ui_set_status(status);

        /* Try to extract error message from JSON body */
        char err_msg[512];
        const char *err_val = json_find_key(body, body + body_len, "error");
        if (err_val) {
            const char *msg_val = json_find_key(err_val,
                                                body + body_len, "message");
            if (msg_val) {
                json_get_string(msg_val, body + body_len, err_msg,
                                (int)sizeof(err_msg), NULL);
                ui_append_message("Claude: ", err_msg);
            }
        }
        finalize_send();
        return;
    }

    /* Parse API response JSON */
    ApiResponse resp;
    if (chat_parse_api_response(body, body_len, &resp) != 0) {
        ui_set_status("Error parsing API response");
        /* Show raw body for debugging */
        char raw[1024];
        size_t show = body_len < sizeof(raw) - 1 ? body_len : sizeof(raw) - 1;
        memcpy(raw, body, show);
        raw[show] = '\0';
        ui_append_message("Claude: ", raw);
        finalize_send();
        return;
    }

    /* Display token usage */
    snprintf(status, sizeof(status), "Done (%d in / %d out tokens)",
             resp.input_tokens, resp.output_tokens);
    ui_set_status(status);

    /* Process content blocks */
    int has_tool_use = 0;
    ContentBlock *tool_block = NULL;

    /* Build the assistant message content for storage */
    if (resp.block_count == 1 && resp.blocks[0].type == 0) {
        /* Simple text response — store as plain text */
        chat_add_text(&gConv, 1, resp.blocks[0].text,
                      (int)strlen(resp.blocks[0].text));
        ui_append_message("Claude: ", resp.blocks[0].text);
    } else {
        /* Multiple blocks or tool_use — store as JSON blocks array */
        char blocks_json[16384];
        char *cur = blocks_json;
        char *bend = blocks_json + sizeof(blocks_json);

        *cur++ = '[';
        for (int i = 0; i < resp.block_count; i++) {
            ContentBlock *b = &resp.blocks[i];
            if (i > 0) *cur++ = ',';

            if (b->type == 0) {
                /* Text block */
                int n = snprintf(cur, (size_t)(bend - cur),
                                 "{\"type\": \"text\", \"text\": ");
                cur += n;
                /* Quoted-escaped text */
                *cur++ = '"';
                int elen = json_escape(b->text, (int)strlen(b->text),
                                       cur, (int)(bend - cur));
                if (elen < 0) break;
                cur += elen;
                *cur++ = '"';
                *cur++ = '}';

                ui_append_message("Claude: ", b->text);
            } else if (b->type == 1) {
                /* tool_use block */
                int n = snprintf(cur, (size_t)(bend - cur),
                    "{\"type\": \"tool_use\", \"id\": \"%s\", "
                    "\"name\": \"%s\", \"input\": %s}",
                    b->tool_id, b->tool_name, b->tool_input);
                cur += n;

                ui_append_tool_note(b->tool_name, b->tool_input);
                has_tool_use = 1;
                tool_block = b;
            }
        }
        *cur++ = ']';
        *cur = '\0';

        chat_add_blocks(&gConv, 1, blocks_json, (int)(cur - blocks_json));
    }

    /* Save conversation */
    if (gConvPath[0]) {
        chat_save(&gConv, gConvPath);
    }

    /* If tool_use, execute the tool and loop */
    if (has_tool_use && strcmp(resp.stop_reason, "tool_use") == 0 && tool_block) {
        execute_tool(tool_block);
        return; /* execute_tool will call start_api_request */
    }

    finalize_send();
}

static void execute_tool(const ContentBlock *block)
{
    char result[8192];
    int rlen = 0;

    if (strcmp(block->tool_name, "list_files") == 0) {
        /* Extract "path" from tool_input JSON */
        char path[512];
        const char *input_end = block->tool_input + strlen(block->tool_input);
        const char *pv = json_find_key(block->tool_input, input_end, "path");
        if (pv) {
            json_get_string(pv, input_end, path, (int)sizeof(path), NULL);
            rlen = tool_list_files(path, result, (int)sizeof(result));
        } else {
            rlen = snprintf(result, sizeof(result), "Error: missing path parameter");
        }
    } else {
        rlen = snprintf(result, sizeof(result),
                        "Error: unknown tool '%s'", block->tool_name);
    }

    if (rlen < 0) rlen = 0;

    /* Build tool_result message as JSON blocks */
    char tool_result_json[16384];
    char *cur = tool_result_json;
    char *tend = tool_result_json + sizeof(tool_result_json);

    int n = snprintf(cur, (size_t)(tend - cur),
                     "[{\"type\": \"tool_result\", \"tool_use_id\": \"%s\", "
                     "\"content\": ",
                     block->tool_id);
    cur += n;

    /* JSON-quoted result string */
    *cur++ = '"';
    int elen = json_escape(result, rlen, cur, (int)(tend - cur));
    if (elen < 0) elen = 0;
    cur += elen;
    *cur++ = '"';

    n = snprintf(cur, (size_t)(tend - cur), "}]");
    cur += n;
    *cur = '\0';

    chat_add_blocks(&gConv, 0, tool_result_json,
                    (int)(cur - tool_result_json));

    ui_set_status("Executing tool, sending result...");

    /* Close previous TLS context */
    if (gCtx) { MacTLS_Close(gCtx); gCtx = NULL; }
    gSending = 0;

    /* Start a new API request with the updated conversation */
    start_api_request();
}

static void drive_api_step(void)
{
    MacTLS_State state;
    char status[256];

    if (!gSending || !gCtx) return;

    state = MacTLS_Pump(gCtx);

    switch (state) {
    case kMacTLS_Connecting:
        break;

    case kMacTLS_Handshaking:
        ui_set_status("TLS handshake...");
        break;

    case kMacTLS_Connected: {
        if (!gRequestSent) {
            MacTLS_Write(gCtx, gRequestBuf, (size_t)gRequestLen);
            gRequestSent = 1;
            ui_set_status("Sending request...");
        }
        int space = (int)sizeof(gResponseBuf) - gResponseLen - 1;
        if (space <= 0) {
            ui_set_status("Response buffer full (64KB)");
            finalize_response();
            return;
        }
        int n = MacTLS_Read(gCtx, gResponseBuf + gResponseLen, (size_t)space);
        if (n > 0) {
            gResponseLen += n;
            if ((gResponseLen & ~1023) != (gPrevResponseLen & ~1023)) {
                snprintf(status, sizeof(status),
                         "Receiving... (%d bytes)", gResponseLen);
                ui_set_status(status);
                gPrevResponseLen = gResponseLen;
            }
        }
        break;
    }

    case kMacTLS_Closed:
        for (;;) {
            int space = (int)sizeof(gResponseBuf) - gResponseLen - 1;
            if (space <= 0) break;
            int n = MacTLS_Read(gCtx, gResponseBuf + gResponseLen, (size_t)space);
            if (n <= 0) break;
            gResponseLen += n;
        }
        finalize_response();
        return;

    case kMacTLS_Error:
        snprintf(status, sizeof(status), "TLS error: code=%d bssl=%d OT=%ld",
                 MacTLS_GetError(gCtx),
                 MacTLS_GetBearSSLError(gCtx),
                 (long)MacTLS_GetOTError(gCtx));
        ui_set_status(status);
        finalize_send();
        return;

    default:
        break;
    }
}

/* ── Main ── */

int main(void)
{
    EventRecord event;

    InitGraf(&qd.thePort);
    InitFonts();
    InitWindows();
    InitMenus();
    TEInit();
    InitDialogs(NULL);
    InitCursor();

    InitOpenTransport();
    MacTLS_Init();

    ui_init();
    ui_set_send_handler(on_send_click);

    load_config();
    new_conversation();

    /* Create chats folder if needed */
    {
        Str255 folder;
        size_t flen = strlen(gConfig.chats_folder);
        if (flen > 0 && flen < 255) {
            folder[0] = (unsigned char)(flen + 1);
            folder[1] = ':';
            memcpy(&folder[2], gConfig.chats_folder, flen);

            long dirID;
            FSSpec fspec;
            FSMakeFSSpec(0, 0, folder, &fspec);
            FSpDirCreate(&fspec, smSystemScript, &dirID);
        }
    }

    while (!gQuit) {
        WaitNextEvent(everyEvent, &event, gSending ? 1 : 10, NULL);
        ui_handle_event(&event);

        /* Check menu results from ui_handle_event */
        /* (ui_handle_event handles quit internally via extern gQuit;
         *  menu results 2 and 3 need to be handled here) */

        if (gSending) drive_api_step();
    }

    /* Save current conversation if it has messages */
    if (gConv.count > 0 && gConvPath[0]) {
        chat_save(&gConv, gConvPath);
    }

    ui_dispose();
    MacTLS_Shutdown();
    CloseOpenTransport();
    return 0;
}
```

- [ ] **Step 2: Wire up menu results for New/Open conversation**

The `ui_handle_menu` returns 2 for New and 3 for Open, but the calling code
in `ui_handle_event` only checks for 1 (quit). We need to propagate menu
results to `clawssic.c`.

Add a callback mechanism: in `ui.h`, add:

```c
typedef void (*MenuHandler)(int result);
void ui_set_menu_handler(MenuHandler handler);
```

In `ui.c`, store the handler and call it from `ui_handle_event` for results 2 and 3:

```c
static MenuHandler gMenuHandler = NULL;

void ui_set_menu_handler(MenuHandler handler) { gMenuHandler = handler; }
```

In the mouseDown and keyDown menu handling in `ui_handle_event`, after calling
`ui_handle_menu`, check the result:

```c
int result = ui_handle_menu(choice);
if (result == 1) { extern int gQuit; gQuit = 1; }
else if (result > 1 && gMenuHandler) { gMenuHandler(result); }
```

In `clawssic.c`, register the handler in `main()`:

```c
static void on_menu_action(int result)
{
    if (gSending) return; /* ignore while sending */
    if (result == 2) new_conversation();
    else if (result == 3) open_conversation();
}

/* in main(), after ui_init(): */
ui_set_menu_handler(on_menu_action);
```

- [ ] **Step 3: Build with Retro68**

```bash
cd build && cmake .. && make
```

Expected: compiles without errors, produces `Clawssic.dsk`.

- [ ] **Step 4: Commit**

```bash
git add src/clawssic.c src/ui.h src/ui.c
git commit -m "feat: wire up API state machine, tool dispatch, and conversation management"
```

---

### Task 9: Host Tests Green Check

**Files:**
- Verify: `tests/host/Makefile`

- [ ] **Step 1: Run all host tests**

```bash
cd tests/host && make clean && make test
```

Expected: all config and chat tests pass. If any fail due to interface
changes from earlier tasks, fix the test or implementation to match.

- [ ] **Step 2: Commit any fixes**

```bash
git add -A tests/host/ src/
git commit -m "fix: ensure all host tests pass after integration"
```

---

### Task 10: Emulator Smoke Test

**Files:**
- Create: a `Clawssic Prefs` file on the Mac OS 9 disk image (manual step)
- No code changes

- [ ] **Step 1: Build final disk image**

```bash
cd /Users/mattbaker/Development/clawssic/build
cmake -DCMAKE_TOOLCHAIN_FILE=$RETRO68/cmake/retro68.toolchain.cmake ..
make
```

- [ ] **Step 2: Launch in SheepShaver**

Use the `run-sheepshaver.sh` script from certainly, mounting `Clawssic.dsk`
alongside the Mac OS 9 image. Create a `Clawssic Prefs` text file in the
same folder as the Clawssic application with a real API key.

- [ ] **Step 3: Verify basic operation**

Test checklist (manual, in emulator):
1. App launches, window appears with info bar, conversation pane, status, input field
2. Type a message in the input field
3. Press Enter or click Send
4. Status line shows: Connecting → TLS handshake → Sending → Receiving
5. Claude's response appears in the conversation pane
6. Send another message — conversation history is maintained
7. Cmd-Q quits cleanly

- [ ] **Step 4: Verify tool calling**

1. Type: "What files are on the startup disk? Try listing Macintosh HD:"
2. Claude should call list_files tool
3. Status shows "Executing tool, sending result..."
4. Tool note appears in conversation: [Tool: list_files — ...]
5. Claude summarizes the directory listing

- [ ] **Step 5: Verify conversation persistence**

1. Quit the app
2. Reopen it
3. Use File → Open Conversation to reload the previous chat
4. All messages should appear in the conversation pane

- [ ] **Step 6: Note any issues for follow-up**

Document any bugs or issues discovered during testing. These become
follow-up tasks, not blockers for the initial implementation.

---

### Final CMakeLists.txt

After all tasks, `CMakeLists.txt` should look like:

```cmake
cmake_minimum_required(VERSION 3.12)
project(Clawssic C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wno-unused-parameter)

set(CERTAINLY_DIR "${CMAKE_SOURCE_DIR}/../certainly")
add_subdirectory(${CERTAINLY_DIR} certainly_build)

add_application(Clawssic
    src/clawssic.c
    src/clawssic.r
    src/ui.c
    src/chat.c
    src/config.c
    src/http.c
    src/tool_files.c
)

target_include_directories(Clawssic PRIVATE
    ${CERTAINLY_DIR}/include
    src
)

target_link_libraries(Clawssic certainly)
```
