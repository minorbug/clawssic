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
#include <AppleEvents.h>
#include <OSA.h>
#include <AppleScript.h>
#include <Components.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "certainly.h"
#include "ui.h"
#include "chat.h"
#include "config.h"
#include "http.h"
#include "tool_files.h"
#include "tool_applescript.h"

int gQuit = 0;
ComponentInstance gAppleScriptComp = NULL;  /* opened once at startup */
static char *gSystemPrompt = NULL;  /* loaded from file if configured */

#define kMaxPrompts 32
static char gPromptNames[kMaxPrompts][64];
static int  gPromptCount = 0;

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
static char           *gResponseBuf = NULL;
#define kResponseBufSize (16 * 1024 * 1024)
static int             gResponseLen    = 0;
static int             gPrevResponseLen = 0;
static int             gToolLoopCount   = 0;
#define kMaxToolLoops  8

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
    "}, {"
    "\"name\": \"run_applescript\","
    "\"description\": \"Execute AppleScript on this Mac OS 9 system. "
    "Send AppleScript source code to control any scriptable application: "
    "Finder, AppleWorks 6, SimpleText, etc. "
    "ALWAYS use this tool when the user wants to control a desktop application. "
    "CREATING APPLEWORKS DOCUMENTS: Do NOT use 'make new document with properties "
    "{document kind:...}' — it is BROKEN. Instead, pass one of these special "
    "commands as the script: new_spreadsheet, new_drawing, new_database, "
    "new_presentation, new_wordproc. These create the correct document type "
    "via direct Apple Events. Example: set script to 'new_spreadsheet' to "
    "create a blank spreadsheet, then use normal AppleScript to set cells. "
    "Use Mac OS 9 conventions: colon-separated paths like "
    "'Macintosh HD:Desktop Folder:file.txt'. "
    "IMPORTANT: Do NOT use 'display dialog' — it blocks waiting for user input "
    "and times out. Use 'return \\\"text\\\"' to return results instead. "
    "If a command fails, try at most 3 times then report the error.\","
    "\"input_schema\": {"
    "\"type\": \"object\","
    "\"properties\": {"
    "\"script\": {"
    "\"type\": \"string\","
    "\"description\": \"Command string. Examples: 'activate AppleWorks', "
    "'set_cell A1 Gas Price', 'set_cell_number B1 3.45', 'save'\""
    "}},"
    "\"required\": [\"script\"]"
    "}"
    "}, {"
    "\"name\": \"read_file\","
    "\"description\": \"Read a text file with line numbers. Returns numbered lines like "
    "'   1\\tcontent'. Use offset and limit for large files. ALWAYS read a file before "
    "editing it with edit_file.\","
    "\"input_schema\": {"
    "\"type\": \"object\","
    "\"properties\": {"
    "\"path\": {\"type\": \"string\", \"description\": \"HFS colon-separated path\"},"
    "\"offset\": {\"type\": \"integer\", \"description\": \"Start at this line (0-based). Default 0.\"},"
    "\"limit\": {\"type\": \"integer\", \"description\": \"Max lines to return. Default 200. Use 0 for all.\"}"
    "},"
    "\"required\": [\"path\"]"
    "}"
    "}, {"
    "\"name\": \"edit_file\","
    "\"description\": \"Edit an existing file by search-and-replace. You MUST use this "
    "tool (not write_file) to modify any existing file. Finds old_string (must appear "
    "EXACTLY ONCE) and replaces with new_string. ALWAYS read_file first. If old_string "
    "not found, re-read the file. Include enough context to make match unique.\","
    "\"input_schema\": {"
    "\"type\": \"object\","
    "\"properties\": {"
    "\"path\": {\"type\": \"string\", \"description\": \"HFS colon-separated path\"},"
    "\"old_string\": {\"type\": \"string\", \"description\": \"Exact text to find (must appear once)\"},"
    "\"new_string\": {\"type\": \"string\", \"description\": \"Replacement text\"}"
    "},"
    "\"required\": [\"path\", \"old_string\", \"new_string\"]"
    "}"
    "}, {"
    "\"name\": \"write_file\","
    "\"description\": \"Create a NEW file. ONLY for files that do not exist yet. "
    "If the file already exists, this tool will ERROR — you MUST use edit_file instead. "
    "NEVER use write_file to modify existing files.\","
    "\"input_schema\": {"
    "\"type\": \"object\","
    "\"properties\": {"
    "\"path\": {\"type\": \"string\", \"description\": \"HFS colon-separated path\"},"
    "\"content\": {\"type\": \"string\", \"description\": \"Complete file contents\"}"
    "},"
    "\"required\": [\"path\", \"content\"]"
    "}"
    "}, {"
    "\"type\": \"web_search_20250305\","
    "\"name\": \"web_search\","
    "\"max_uses\": 1"
    "}]";

/* ── Apple Event handler (required for isHighLevelEventAware) ── */
static pascal OSErr ae_noop(const AppleEvent *evt, AppleEvent *reply, long refcon)
{
    (void)evt; (void)reply; (void)refcon;
    return noErr;
}

static pascal OSErr ae_quit(const AppleEvent *evt, AppleEvent *reply, long refcon)
{
    (void)evt; (void)reply; (void)refcon;
    gQuit = 1;
    return noErr;
}

/* ── Forward declarations ── */
static void on_send_click(void);
static void on_menu_action(int result);
static void drive_api_step(void);
static void start_api_request(void);
static void finalize_response(void);
static void finalize_send(void);
static void execute_all_tools(const ApiResponse *resp);
static int run_tool(const ContentBlock *block, char *out, int out_cap);
static void new_conversation(void);
static void open_conversation(void);
static void load_config(void);
static void load_system_prompt(void);
static void on_prompt_picked(const char *name);
static void on_model_picked(const char *modelId);

/* Convert UTF-8 text from Claude to MacRoman and display it. */
static void display_claude_text(const char *text)
{
    char mac_text[8192];
    int len = utf8_to_macroman(text, (int)strlen(text),
                                mac_text, (int)sizeof(mac_text));
    if (len >= 0) {
        ui_append_message("Claude: ", mac_text);
    } else {
        ui_append_message("Claude: ", text); /* fallback to raw */
    }
}

/* ── Config loading ── */

static void load_config(void)
{
    /* Try to read "Clawssic Prefs" next to the app */
    FSSpec spec;
    Str255 name;
    short refNum;
    long fileSize;

    /* Build Pascal string manually — GCC 12 doesn't support \p in initializers */
    name[0] = 14;
    memcpy(&name[1], "Clawssic Prefs", 14);

    if (FSMakeFSSpec(0, 0, name, &spec) != noErr) {
        /* Try alternate: colon-prefixed for current directory */
        Str255 name2;
        name2[0] = 15;
        memcpy(&name2[1], ":Clawssic Prefs", 15);
        if (FSMakeFSSpec(0, 0, name2, &spec) != noErr) {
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

/* Load optional external system prompt file into gSystemPrompt. */
static void load_system_prompt(void)
{
    FSSpec spec;
    Str255 ppath;
    short refNum;
    long fileSize;

    if (gConfig.system_prompt_file[0] == '\0') return;

    size_t plen = strlen(gConfig.system_prompt_file);
    if (plen > 255) return;
    ppath[0] = (unsigned char)plen;
    memcpy(&ppath[1], gConfig.system_prompt_file, plen);

    if (FSMakeFSSpec(0, 0, ppath, &spec) != noErr) {
        ui_set_status("Warning: system prompt file not found");
        return;
    }
    if (FSpOpenDF(&spec, fsRdPerm, &refNum) != noErr) {
        ui_set_status("Warning: cannot open system prompt");
        return;
    }

    GetEOF(refNum, &fileSize);
    if (fileSize > 32 * 1024) fileSize = 32 * 1024;

    gSystemPrompt = (char *)NewPtrClear(fileSize + 1);
    if (gSystemPrompt == NULL) {
        FSClose(refNum);
        ui_set_status("Warning: system prompt alloc failed");
        return;
    }

    long count = fileSize;
    if (FSRead(refNum, &count, gSystemPrompt) != noErr) {
        DisposePtr(gSystemPrompt);
        gSystemPrompt = NULL;
        FSClose(refNum);
        ui_set_status("Warning: system prompt read failed");
        return;
    }
    FSClose(refNum);
    gSystemPrompt[count] = '\0';

    /* Convert CR to LF for consistency (TE uses CR, API expects LF) */
    for (long i = 0; i < count; i++) {
        if (gSystemPrompt[i] == '\r') gSystemPrompt[i] = '\n';
    }
}

static void scan_prompts_folder(void)
{
    FSSpec spec;
    CInfoPBRec pb;
    Str255 ppath, name;
    long dirID;
    short vRefNum;

    gPromptCount = 0;
    if (gConfig.prompts_folder[0] == '\0') return;

    size_t plen = strlen(gConfig.prompts_folder);
    if (plen > 255) return;
    ppath[0] = (unsigned char)plen;
    memcpy(&ppath[1], gConfig.prompts_folder, plen);

    if (FSMakeFSSpec(0, 0, ppath, &spec) != noErr) return;

    memset(&pb, 0, sizeof(pb));
    pb.dirInfo.ioNamePtr = spec.name;
    pb.dirInfo.ioVRefNum = spec.vRefNum;
    pb.dirInfo.ioDrDirID = spec.parID;
    pb.dirInfo.ioFDirIndex = 0;
    if (PBGetCatInfoSync(&pb) != noErr) return;
    if (!(pb.dirInfo.ioFlAttrib & 0x10)) return; /* not a directory */

    dirID = pb.dirInfo.ioDrDirID;
    vRefNum = spec.vRefNum;

    short index = 1;
    while (gPromptCount < kMaxPrompts) {
        memset(&pb, 0, sizeof(pb));
        pb.hFileInfo.ioNamePtr = name;
        pb.hFileInfo.ioVRefNum = vRefNum;
        pb.hFileInfo.ioDirID = dirID;
        pb.hFileInfo.ioFDirIndex = index;
        if (PBGetCatInfoSync(&pb) != noErr) break;

        /* Skip folders */
        if (pb.hFileInfo.ioFlAttrib & 0x10) { index++; continue; }

        int nlen = name[0];
        if (nlen > 63) nlen = 63;
        memcpy(gPromptNames[gPromptCount], &name[1], nlen);
        gPromptNames[gPromptCount][nlen] = '\0';
        gPromptCount++;
        index++;
    }

    /* Push to UI */
    {
        const char *ptrs[kMaxPrompts];
        for (int i = 0; i < gPromptCount; i++) ptrs[i] = gPromptNames[i];
        ui_set_prompt_list(ptrs, gPromptCount);
    }
}

static void load_prompt_by_name(const char *name)
{
    if (gSystemPrompt) {
        DisposePtr(gSystemPrompt);
        gSystemPrompt = NULL;
    }
    if (!name) {
        ui_set_status("Prompt: None");
        return;
    }

    /* Build full path: prompts_folder + ':' + name */
    char path[512];
    size_t flen = strlen(gConfig.prompts_folder);
    size_t nlen = strlen(name);
    if (flen + 1 + nlen >= sizeof(path)) {
        ui_set_status("Prompt path too long");
        return;
    }
    memcpy(path, gConfig.prompts_folder, flen);
    path[flen] = ':';
    memcpy(path + flen + 1, name, nlen);
    path[flen + 1 + nlen] = '\0';

    FSSpec spec;
    Str255 ppath;
    size_t plen = strlen(path);
    if (plen > 255) return;
    ppath[0] = (unsigned char)plen;
    memcpy(&ppath[1], path, plen);

    if (FSMakeFSSpec(0, 0, ppath, &spec) != noErr) {
        ui_set_status("Prompt file not found");
        return;
    }

    short refNum;
    if (FSpOpenDF(&spec, fsRdPerm, &refNum) != noErr) {
        ui_set_status("Cannot open prompt file");
        return;
    }

    long fileSize;
    GetEOF(refNum, &fileSize);
    if (fileSize > 32 * 1024) fileSize = 32 * 1024;

    gSystemPrompt = (char *)NewPtrClear(fileSize + 1);
    if (!gSystemPrompt) {
        FSClose(refNum);
        ui_set_status("Prompt alloc failed");
        return;
    }

    long count = fileSize;
    if (FSRead(refNum, &count, gSystemPrompt) != noErr) {
        DisposePtr(gSystemPrompt);
        gSystemPrompt = NULL;
        FSClose(refNum);
        ui_set_status("Prompt read failed");
        return;
    }
    FSClose(refNum);
    gSystemPrompt[count] = '\0';

    /* CR → LF */
    for (long i = 0; i < count; i++) {
        if (gSystemPrompt[i] == '\r') gSystemPrompt[i] = '\n';
    }

    char s[128];
    snprintf(s, sizeof(s), "Prompt: %s (%ld bytes)", name, count);
    ui_set_status(s);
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
    ui_set_conv_id(gConv.id);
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
                                if (m->role == 1) {
                                    display_claude_text(text_buf);
                                } else {
                                    ui_append_message("You: ", text_buf);
                                }
                            }
                        }
                    }
                } else if (tool_type && tool_type < type_start + 30) {
                    ui_append_tool_note("(tool call)", "");
                }

                p = type_start + 6;
            }
        } else {
            if (m->role == 1) {
                display_claude_text(content);
            } else {
                ui_append_message("You: ", content);
            }
        }
    }

    ui_set_conv_id(gConv.id);
    ui_set_status("Conversation loaded");
}

static void on_prompt_picked(const char *name)
{
    load_prompt_by_name(name);
}

static void on_model_picked(const char *modelId)
{
    strncpy(gConfig.model, modelId, sizeof(gConfig.model) - 1);
    gConfig.model[sizeof(gConfig.model) - 1] = '\0';

    /* Update the conversation's model field so it appears in the next API request */
    strncpy(gConv.model, modelId, sizeof(gConv.model) - 1);
    gConv.model[sizeof(gConv.model) - 1] = '\0';

    char s[128];
    snprintf(s, sizeof(s), "Model: %s", modelId);
    ui_set_status(s);
}

/* ── Menu handler ── */

static void on_menu_action(int result)
{
    if (gSending) return; /* ignore while sending */
    if (result == 2) new_conversation();
    else if (result == 3) open_conversation();
}

/* ── API communication ── */

static void on_send_click(void)
{
    char input[4096];
    int ilen;

    if (gSending) return;

    ilen = ui_get_input(input, sizeof(input));
    if (ilen <= 0) return;

    /* Add user message to conversation */
    chat_add_text(&gConv, 0, input, ilen);
    ui_append_message("You: ", input);
    ui_clear_input();

    gToolLoopCount = 0; /* reset on user message */
    start_api_request();
}

static void start_api_request(void)
{
    static char json_body[256 * 1024];  /* 256KB — fits big conversations */
    char status[256];
    int body_len;

    /* Build API JSON body */
    body_len = chat_build_api_body(&gConv, gConfig.max_tokens, kToolsJson,
                                   gSystemPrompt, json_body, sizeof(json_body));
    if (body_len < 0) {
        ui_set_status("Error: request body too large");
        return;
    }

    /* Save outgoing request to desktop for debugging */
    {
        FSSpec dspec;
        Str255 dpath;
        short dref;
        const char *dp = "Macintosh HD:Desktop Folder:clawssic_request.json";
        size_t dplen = strlen(dp);
        dpath[0] = (unsigned char)dplen;
        memcpy(&dpath[1], dp, dplen);
        if (FSMakeFSSpec(0, 0, dpath, &dspec) != noErr) {
            FSpCreate(&dspec, 'CLWS', 'TEXT', smSystemScript);
            FSMakeFSSpec(0, 0, dpath, &dspec);
        }
        if (FSpOpenDF(&dspec, fsWrPerm, &dref) == noErr) {
            long dcount = (long)body_len;
            FSWrite(dref, &dcount, json_body);
            SetEOF(dref, dcount);
            FSClose(dref);
        }
    }

    /* Build HTTP request manually (need custom headers) */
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
        WR("anthropic-beta: compact-2026-01-12\r\n");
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

    {
        char logbuf[128];
        snprintf(logbuf, sizeof(logbuf),
                 "Response size: %d bytes (buf %d)",
                 gResponseLen, kResponseBufSize);
        ui_set_status(logbuf);
    }

    /* Save raw response to desktop for debugging */
    {
        FSSpec dspec;
        Str255 dpath;
        short dref;
        const char *dp = "Macintosh HD:Desktop Folder:clawssic_response.txt";
        size_t dplen = strlen(dp);
        dpath[0] = (unsigned char)dplen;
        memcpy(&dpath[1], dp, dplen);
        if (FSMakeFSSpec(0, 0, dpath, &dspec) != noErr) {
            FSpCreate(&dspec, 'CLWS', 'TEXT', smSystemScript);
            FSMakeFSSpec(0, 0, dpath, &dspec);
        }
        if (FSpOpenDF(&dspec, fsWrPerm, &dref) == noErr) {
            long dcount = (long)gResponseLen;
            FSWrite(dref, &dcount, gResponseBuf);
            SetEOF(dref, dcount);
            FSClose(dref);
        }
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
    static char *decoded = NULL;
    if (decoded == NULL) {
        decoded = (char *)NewPtrClear(16L * 1024 * 1024);
        if (decoded == NULL) {
            ui_set_status("Out of memory for decoded buffer");
            finalize_send();
            return;
        }
    }
    if (http_headers_is_chunked(headers, headers_len)) {
        int dlen = http_decode_chunked(body, body_len, decoded, 16L * 1024 * 1024);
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

    if (http_status == 429) {
        /* Rate limited — wait 20s and retry automatically */
        ui_set_status("Rate limited — retrying in 20s...");
        finalize_send();
        {
            unsigned long ticks;
            Delay(20 * 60, &ticks);  /* 20s (60 ticks/sec) */
        }
        start_api_request();
        return;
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
                display_claude_text(err_msg);
            }
        }
        finalize_send();
        return;
    }

    /* Parse API response JSON */
    ApiResponse resp;
    int parse_err = chat_parse_api_response(body, body_len, &resp);
    if (parse_err != 0) {
        char parse_status[128];
        snprintf(parse_status, sizeof(parse_status),
                 "Parse failed (code %d, body %d bytes)",
                 parse_err, (int)body_len);
        ui_set_status(parse_status);
        /* Show raw body for debugging */
        char raw[1024];
        size_t show = body_len < sizeof(raw) - 1 ? body_len : sizeof(raw) - 1;
        memcpy(raw, body, show);
        raw[show] = '\0';
        display_claude_text(raw);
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
        display_claude_text(resp.blocks[0].text);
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

                display_claude_text(b->text);
            } else if (b->type == 1) {
                /* tool_use block */
                const char *input_json = b->tool_input[0] ? b->tool_input : "{}";
                int n = snprintf(cur, (size_t)(bend - cur),
                    "{\"type\": \"tool_use\", \"id\": \"%s\", "
                    "\"name\": \"%s\", \"input\": %s}",
                    b->tool_id, b->tool_name, input_json);
                cur += n;

                /* Build a short summary for display */
                {
                    char summary[128];
                    const char *iend = b->tool_input + strlen(b->tool_input);
                    summary[0] = '\0';

                    if (strcmp(b->tool_name, "list_files") == 0 ||
                        strcmp(b->tool_name, "read_file") == 0 ||
                        strcmp(b->tool_name, "edit_file") == 0) {
                        const char *pv = json_find_key(b->tool_input, iend, "path");
                        if (pv) json_get_string(pv, iend, summary, 100, NULL);
                    } else if (strcmp(b->tool_name, "write_file") == 0) {
                        const char *pv = json_find_key(b->tool_input, iend, "path");
                        if (pv) {
                            char pathbuf[100];
                            json_get_string(pv, iend, pathbuf, 80, NULL);
                            /* Count newlines in content for line count.
                             * Content is JSON-escaped, so newlines are literal
                             * backslash-n sequences in the raw tool_input. */
                            const char *cv = json_find_key(b->tool_input, iend, "content");
                            int lines = 1;
                            if (cv) {
                                /* Decode into temp buffer and count \n */
                                char countbuf[256];
                                int clen = json_get_string(cv, iend, countbuf,
                                                            (int)sizeof(countbuf), NULL);
                                if (clen > 0) {
                                    int ci;
                                    lines = 1;
                                    for (ci = 0; ci < clen; ci++) {
                                        if (countbuf[ci] == '\n') lines++;
                                    }
                                }
                                /* If content > 256 bytes, estimate from total length */
                                if (clen < 0) {
                                    /* Rough estimate: count backslash-n in raw JSON */
                                    const char *cp = cv;
                                    lines = 1;
                                    while (cp + 1 < iend) {
                                        if (*cp == '\\' && *(cp+1) == 'n') { lines++; cp += 2; }
                                        else cp++;
                                    }
                                }
                            }
                            snprintf(summary, sizeof(summary), "%s (%d lines)",
                                     pathbuf, lines);
                        }
                    } else if (strcmp(b->tool_name, "run_applescript") == 0) {
                        const char *sv = json_find_key(b->tool_input, iend, "script");
                        if (sv) {
                            json_get_string(sv, iend, summary, 64, NULL);
                            /* Truncate at first newline */
                            char *nl = strchr(summary, '\n');
                            if (!nl) nl = strchr(summary, '\r');
                            if (nl) { *nl = '\0'; }
                        }
                    }
                    ui_append_tool_note(b->tool_name, summary);
                }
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

    /* If any tool_use blocks exist, ALWAYS execute them and send results.
     * This must happen regardless of stop_reason — if stop_reason is
     * "end_turn" or "max_length" but tool_use blocks are present,
     * skipping execution leaves orphaned tool_use IDs in conversation
     * history, causing 400 "tool_use without tool_result" on next request. */
    if (has_tool_use) {
        execute_all_tools(&resp);
        return; /* execute_all_tools calls start_api_request */
    }

    finalize_send();
}

/* Execute a single tool, writing UTF-8 result to out. Returns bytes written. */
static int run_tool(const ContentBlock *block, char *out, int out_cap)
{
    static char result[32768];
    int rlen = 0;

    /* Check for truncated tool_use — tell Claude to retry smaller */
    {
        const char *iend = block->tool_input + strlen(block->tool_input);
        const char *tv = json_find_key(block->tool_input, iend, "__truncated");
        if (tv) {
            const char *rv = json_find_key(block->tool_input, iend, "__reason");
            if (rv) {
                json_get_string(rv, iend, result,
                                (int)sizeof(result), NULL);
                rlen = (int)strlen(result);
            } else {
                rlen = snprintf(result, sizeof(result),
                    "Tool input truncated. Try a shorter script or break it up.");
            }
            goto done;
        }
    }

    if (strcmp(block->tool_name, "list_files") == 0) {
        char path[512];
        const char *input_end = block->tool_input + strlen(block->tool_input);
        const char *pv = json_find_key(block->tool_input, input_end, "path");
        if (pv) {
            json_get_string(pv, input_end, path, (int)sizeof(path), NULL);
            rlen = tool_list_files(path, result, (int)sizeof(result));
        } else {
            rlen = snprintf(result, sizeof(result), "Error: missing path parameter");
        }
    } else if (strcmp(block->tool_name, "read_file") == 0) {
        char path[512];
        int offset = 0, limit = 200;
        const char *input_end = block->tool_input + strlen(block->tool_input);
        const char *pv = json_find_key(block->tool_input, input_end, "path");
        const char *ov = json_find_key(block->tool_input, input_end, "offset");
        const char *lv = json_find_key(block->tool_input, input_end, "limit");
        if (pv) {
            json_get_string(pv, input_end, path, (int)sizeof(path), NULL);
            if (ov) offset = (int)strtol(ov, NULL, 10);
            if (lv) limit = (int)strtol(lv, NULL, 10);
            rlen = tool_read_file(path, offset, limit,
                                   result, (int)sizeof(result));
        } else {
            rlen = snprintf(result, sizeof(result), "Error: missing path parameter");
        }
    } else if (strcmp(block->tool_name, "edit_file") == 0) {
        char path[512];
        static char old_str[16384];
        static char new_str[16384];
        const char *input_end = block->tool_input + strlen(block->tool_input);
        const char *pv = json_find_key(block->tool_input, input_end, "path");
        const char *ov = json_find_key(block->tool_input, input_end, "old_string");
        const char *nv = json_find_key(block->tool_input, input_end, "new_string");
        if (pv && ov && nv) {
            json_get_string(pv, input_end, path, (int)sizeof(path), NULL);
            int olen = json_get_string(ov, input_end, old_str,
                                        (int)sizeof(old_str), NULL);
            int nlen = json_get_string(nv, input_end, new_str,
                                        (int)sizeof(new_str), NULL);
            if (olen < 0) olen = 0;
            if (nlen < 0) nlen = 0;
            rlen = tool_edit_file(path, old_str, olen, new_str, nlen,
                                   result, (int)sizeof(result));
        } else {
            rlen = snprintf(result, sizeof(result),
                            "Error: missing path, old_string, or new_string parameter");
        }
    } else if (strcmp(block->tool_name, "write_file") == 0) {
        char path[512];
        static char content[32768];
        const char *input_end = block->tool_input + strlen(block->tool_input);
        const char *pv = json_find_key(block->tool_input, input_end, "path");
        const char *cv = json_find_key(block->tool_input, input_end, "content");
        if (pv && cv) {
            json_get_string(pv, input_end, path, (int)sizeof(path), NULL);
            int clen = json_get_string(cv, input_end, content,
                                        (int)sizeof(content), NULL);
            if (clen < 0) clen = 0;
            rlen = tool_write_file(path, content, clen, result,
                                    (int)sizeof(result));
            /* Append warning if file existed — nudge toward edit_file */
            if (rlen > 0 && rlen < (int)sizeof(result) - 100) {
                FSSpec chk;
                Str255 chkp;
                size_t cplen = strlen(path);
                if (cplen <= 255) {
                    chkp[0] = (unsigned char)cplen;
                    memcpy(&chkp[1], path, cplen);
                    /* File exists now (we just wrote it). Check if this was
                     * an overwrite by seeing if the write succeeded normally */
                    rlen += snprintf(result + rlen, sizeof(result) - (size_t)rlen,
                        " (NOTE: For future edits to this file, use edit_file "
                        "with old_string/new_string instead of rewriting the "
                        "whole file.)");
                }
            }
        } else {
            rlen = snprintf(result, sizeof(result),
                            "Error: missing path or content parameter. "
                            "If your file content is large, try breaking "
                            "it into smaller write_file calls.");
        }
    } else if (strcmp(block->tool_name, "run_applescript") == 0) {
        const char *input_end = block->tool_input + strlen(block->tool_input);
        const char *sv = json_find_key(block->tool_input, input_end, "script");
        if (sv) {
            char script[4096];
            json_get_string(sv, input_end, script, (int)sizeof(script), NULL);
            rlen = tool_run_applescript(script, result, (int)sizeof(result));
        } else {
            rlen = snprintf(result, sizeof(result), "Error: missing script parameter");
        }
    } else {
        rlen = snprintf(result, sizeof(result),
                        "Error: unknown tool '%s'", block->tool_name);
    }

done:
    if (rlen < 0) rlen = 0;

    /* Convert MacRoman to UTF-8 for the API */
    int ulen = macroman_to_utf8(result, rlen, out, out_cap);
    if (ulen < 0) {
        /* Conversion failed — fall back to raw bytes (may still fail the API) */
        int copy = rlen < out_cap - 1 ? rlen : out_cap - 1;
        memcpy(out, result, (size_t)copy);
        out[copy] = '\0';
        return copy;
    }
    return ulen;
}

/* Execute all tool_use blocks from a response, build one user message
 * with all tool_results, then start a new API request. */
static void execute_all_tools(const ApiResponse *resp)
{
    static char tool_result_json[64 * 1024];
    char *cur = tool_result_json;
    char *tend = tool_result_json + sizeof(tool_result_json);

    *cur++ = '[';
    int first = 1;

    for (int i = 0; i < resp->block_count; i++) {
        const ContentBlock *b = &resp->blocks[i];
        if (b->type != 1) continue;  /* not a tool_use */

        if (!first) {
            if (cur < tend) *cur++ = ',';
        }
        first = 0;

        char status_msg[128];
        snprintf(status_msg, sizeof(status_msg),
                 "Running tool %d: %s", i + 1, b->tool_name);
        ui_set_status(status_msg);

        /* Run the tool */
        static char result[32768];
        int rlen = run_tool(b, result, (int)sizeof(result));

        /* Bring Clawssic back to front after tool may have activated another app */
        ui_bring_to_front();

        /* Emit tool_result block */
        int n = snprintf(cur, (size_t)(tend - cur),
                         "{\"type\": \"tool_result\", \"tool_use_id\": \"%s\", \"content\": ",
                         b->tool_id);
        cur += n;
        if (cur >= tend) break;
        *cur++ = '"';
        int elen = json_escape(result, rlen, cur, (int)(tend - cur));
        if (elen < 0) elen = 0;
        cur += elen;
        if (cur >= tend) break;
        *cur++ = '"';
        if (cur >= tend) break;
        *cur++ = '}';
    }
    if (cur < tend) *cur++ = ']';
    if (cur < tend) *cur = '\0';

    chat_add_blocks(&gConv, 0, tool_result_json,
                    (int)(cur - tool_result_json));

    ui_set_status("Tools done, sending results...");

    /* Close previous TLS context */
    if (gCtx) { MacTLS_Close(gCtx); gCtx = NULL; }
    gSending = 0;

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
        /* gRequestSent tracks bytes sent so far. Loop writes until done. */
        if (gRequestSent < gRequestLen) {
            int remaining = gRequestLen - gRequestSent;
            int n = MacTLS_Write(gCtx, gRequestBuf + gRequestSent,
                                 (size_t)remaining);
            if (n > 0) {
                gRequestSent += n;
                if (gRequestSent >= gRequestLen) {
                    ui_set_status("Request sent, waiting...");
                } else {
                    char s[64];
                    snprintf(s, sizeof(s), "Sending: %d/%d bytes",
                             gRequestSent, gRequestLen);
                    ui_set_status(s);
                }
            }
            /* Don't try to read until fully sent */
            break;
        }
        int space = kResponseBufSize - gResponseLen - 1;
        if (space <= 0) {
            ui_set_status("Response buffer full");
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
            int space = kResponseBufSize - gResponseLen - 1;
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

    /* Install Apple Event handlers — required for isHighLevelEventAware */
    AEInstallEventHandler(kCoreEventClass, kAEOpenApplication,
        NewAEEventHandlerUPP(ae_noop), 0, false);
    AEInstallEventHandler(kCoreEventClass, kAEOpenDocuments,
        NewAEEventHandlerUPP(ae_noop), 0, false);
    AEInstallEventHandler(kCoreEventClass, kAEPrintDocuments,
        NewAEEventHandlerUPP(ae_noop), 0, false);
    AEInstallEventHandler(kCoreEventClass, kAEQuitApplication,
        NewAEEventHandlerUPP(ae_quit), 0, false);

    /* Open AppleScript component early — before OT consumes heap */
    gAppleScriptComp = OpenDefaultComponent(kOSAComponentType,
                                             kAppleScriptSubtype);

    /* Allocate response buffer from heap (too big for BSS) */
    gResponseBuf = (char *)NewPtrClear(kResponseBufSize);
    if (gResponseBuf == NULL) {
        ExitToShell();
    }

    InitOpenTransport();
    MacTLS_Init();

    ui_init();
    ui_set_send_handler(on_send_click);
    ui_set_menu_handler(on_menu_action);
    ui_set_prompt_handler(on_prompt_picked);
    ui_set_model_handler(on_model_picked);

    load_config();
    load_system_prompt();
    scan_prompts_folder();

    /* Match initial prompt: if system_prompt_file basename matches a
     * prompt filename in the folder, select it; else "None". */
    if (gConfig.system_prompt_file[0]) {
        const char *p = gConfig.system_prompt_file;
        const char *base = p;
        while (*p) {
            if (*p == ':') base = p + 1;
            p++;
        }
        ui_set_current_prompt(base);
    } else {
        ui_set_current_prompt(NULL);
    }

    ui_set_current_model(gConfig.model);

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

        if (event.what == kHighLevelEvent) {
            AEProcessAppleEvent(&event);
        }

        ui_handle_event(&event);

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
