# MCP Bridge Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Enable Claude Code on a modern Mac to control Mac OS 9 (real PowerBook or QEMU) via an MCP bridge — reading/writing files, executing AppleScript, and driving IDEs like CodeWarrior.

**Architecture:** ScriptRunner 2.0 on OS 9 adds a TCP server alongside its existing Apple Event handler. A Node.js MCP server on the host translates Claude Code's MCP tool calls into TCP JSON-line requests. File tools (read/write/edit/list) and AppleScript execution run natively on OS 9. The TCP protocol is newline-delimited JSON.

**Tech Stack:** OS 9 side: C89 (CodeWarrior Pro 7), Open Transport TCP, Mac File Manager, OSA. Host side: Node.js, MCP SDK (`@modelcontextprotocol/sdk`).

---

### Task 1: TCP Server Module for OS 9

**Files:**
- Create: `src/tcp_server.h`
- Create: `src/tcp_server.c`

This module handles OT TCP server lifecycle: bind, listen, accept, read, write, close. It does NOT parse JSON or dispatch tools — that's Task 3. The API is simple: init, pump (call from event loop), check for data, read line, write line, close client.

- [ ] **Step 1: Create `src/tcp_server.h`**

```c
#ifndef CLAWSSIC_TCP_SERVER_H
#define CLAWSSIC_TCP_SERVER_H

#include <OpenTransport.h>
#include <OpenTptInternet.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize the TCP server. Call after InitOpenTransport.
 * Returns 0 on success, -1 on error. */
int tcp_server_init(unsigned short port);

/* Pump the TCP server. Call from main event loop on every iteration.
 * Accepts connections, reads data, etc. Non-blocking. */
void tcp_server_pump(void);

/* Check if a complete line (ending in \n) is available.
 * Returns 1 if a line is ready, 0 if not. */
int tcp_server_has_line(void);

/* Read one line into buf (up to cap bytes). Strips trailing \n.
 * Returns bytes read, or -1 if no line available. */
int tcp_server_read_line(char *buf, int cap);

/* Write a line to the connected client. Appends \n automatically.
 * Returns 0 on success, -1 on error. */
int tcp_server_write_line(const char *buf, int len);

/* Check if a client is connected. */
int tcp_server_is_connected(void);

/* Shut down the TCP server. */
void tcp_server_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif
```

- [ ] **Step 2: Create `src/tcp_server.c`**

```c
/*
 * tcp_server.c — Open Transport TCP server for ScriptRunner.
 *
 * Listens on a port, accepts one client at a time, provides
 * line-buffered read/write. Uses async OT with notifier + pump
 * pattern (same as certainly's ot_transport.c but server-side).
 */

#include "tcp_server.h"
#include <OpenTransport.h>
#include <OpenTptInternet.h>
#include <Memory.h>
#include <string.h>

/* States */
typedef enum {
    kTCP_Idle,
    kTCP_Listening,
    kTCP_Connected,
    kTCP_Error
} TCPState;

/* Read buffer — accumulates incoming data until \n */
#define kRecvBufSize  (64 * 1024)
#define kSendBufSize  (64 * 1024)

static EndpointRef  gListenEP    = NULL;
static EndpointRef  gAcceptEP    = NULL;
static TCPState     gState       = kTCP_Idle;
static unsigned short gPort      = 0;

/* Notifier flags */
static volatile Boolean gListenReady    = false;
static volatile Boolean gDataAvailable  = false;
static volatile Boolean gDisconnected   = false;
static volatile Boolean gOrdRelReceived = false;

/* Buffers */
static char *gRecvBuf     = NULL;
static int   gRecvLen     = 0;

/* Notifier callback — runs at interrupt time */
static pascal void tcp_notifier(void *context, OTEventCode event,
                                OTResult result, void *cookie)
{
    (void)context; (void)result; (void)cookie;
    switch (event) {
    case T_LISTEN:
        gListenReady = true;
        break;
    case T_DATA:
    case T_EXDATA:
        gDataAvailable = true;
        break;
    case T_ORDREL:
        gOrdRelReceived = true;
        break;
    case T_DISCONNECT:
        gDisconnected = true;
        break;
    default:
        break;
    }
}

static void close_client(void)
{
    if (gAcceptEP) {
        OTSndDisconnect(gAcceptEP, NULL);
        OTCloseProvider(gAcceptEP);
        gAcceptEP = NULL;
    }
    gRecvLen = 0;
    gDataAvailable = false;
    gDisconnected = false;
    gOrdRelReceived = false;
    gState = kTCP_Listening;
}

int tcp_server_init(unsigned short port)
{
    OSStatus err;
    OTConfigurationRef config;
    TBind bindReq;
    InetAddress addr;

    gPort = port;

    /* Allocate receive buffer */
    gRecvBuf = (char *)NewPtrClear(kRecvBufSize);
    if (!gRecvBuf) return -1;

    /* Create listening endpoint with qlen > 0 */
    config = OTCreateConfiguration("tilisten,tcp");
    if (!config) return -1;

    gListenEP = OTOpenEndpoint(config, 0, NULL, &err);
    if (err != noErr) return -1;

    OTInstallNotifier(gListenEP, tcp_notifier, NULL);
    OTSetAsynchronous(gListenEP);
    OTSetNonBlocking(gListenEP);

    /* Bind to port with listen queue of 1 */
    OTInitInetAddress(&addr, port, 0);
    bindReq.addr.maxlen = sizeof(addr);
    bindReq.addr.len    = sizeof(addr);
    bindReq.addr.buf    = (unsigned char *)&addr;
    bindReq.qlen        = 1;

    err = OTBind(gListenEP, &bindReq, NULL);
    if (err != noErr && err != kOTNoDataErr) return -1;

    gState = kTCP_Listening;
    return 0;
}

void tcp_server_pump(void)
{
    OSStatus err;

    if (gState == kTCP_Listening && gListenReady) {
        /* Accept incoming connection */
        TCall call;
        InetAddress clientAddr;
        OTConfigurationRef accConfig;

        call.addr.maxlen = sizeof(clientAddr);
        call.addr.len    = 0;
        call.addr.buf    = (unsigned char *)&clientAddr;
        call.opt.maxlen  = 0;
        call.opt.len     = 0;
        call.opt.buf     = NULL;
        call.udata.maxlen = 0;
        call.udata.len   = 0;
        call.udata.buf   = NULL;

        err = OTListen(gListenEP, &call);
        if (err != noErr) {
            gListenReady = false;
            return;
        }

        /* Create endpoint for accepted connection */
        accConfig = OTCreateConfiguration("tcp");
        if (!accConfig) {
            OTSndDisconnect(gListenEP, &call);
            gListenReady = false;
            return;
        }
        gAcceptEP = OTOpenEndpoint(accConfig, 0, NULL, &err);
        if (err != noErr) {
            OTSndDisconnect(gListenEP, &call);
            gListenReady = false;
            return;
        }

        OTInstallNotifier(gAcceptEP, tcp_notifier, NULL);
        OTSetAsynchronous(gAcceptEP);
        OTSetNonBlocking(gAcceptEP);

        /* Bind accept endpoint */
        {
            TBind abind;
            InetAddress aaddr;
            OTInitInetAddress(&aaddr, 0, 0);
            abind.addr.maxlen = sizeof(aaddr);
            abind.addr.len    = sizeof(aaddr);
            abind.addr.buf    = (unsigned char *)&aaddr;
            abind.qlen        = 0;
            OTBind(gAcceptEP, &abind, NULL);
        }

        err = OTAccept(gListenEP, gAcceptEP, &call);
        if (err != noErr && err != kOTNoDataErr) {
            OTCloseProvider(gAcceptEP);
            gAcceptEP = NULL;
            gListenReady = false;
            return;
        }

        gListenReady = false;
        gState = kTCP_Connected;
        gRecvLen = 0;
    }

    if (gState == kTCP_Connected) {
        /* Check for disconnect */
        if (gDisconnected || gOrdRelReceived) {
            close_client();
            return;
        }

        /* Read available data */
        if (gDataAvailable) {
            gDataAvailable = false;
            while (gRecvLen < kRecvBufSize - 1) {
                OTFlags flags = 0;
                OTResult n = OTRcv(gAcceptEP,
                                   gRecvBuf + gRecvLen,
                                   (size_t)(kRecvBufSize - 1 - gRecvLen),
                                   &flags);
                if (n > 0) {
                    gRecvLen += (int)n;
                } else {
                    break;
                }
            }
        }
    }
}

int tcp_server_has_line(void)
{
    int i;
    if (gState != kTCP_Connected || gRecvLen == 0) return 0;
    for (i = 0; i < gRecvLen; i++) {
        if (gRecvBuf[i] == '\n') return 1;
    }
    return 0;
}

int tcp_server_read_line(char *buf, int cap)
{
    int i;
    int lineLen;

    if (gState != kTCP_Connected || gRecvLen == 0) return -1;

    /* Find newline */
    lineLen = -1;
    for (i = 0; i < gRecvLen; i++) {
        if (gRecvBuf[i] == '\n') {
            lineLen = i;
            break;
        }
    }
    if (lineLen < 0) return -1;

    /* Copy line (without \n) */
    if (lineLen >= cap) lineLen = cap - 1;
    memcpy(buf, gRecvBuf, (size_t)lineLen);
    buf[lineLen] = '\0';

    /* Shift remaining data */
    {
        int remaining = gRecvLen - (i + 1);
        if (remaining > 0) {
            memmove(gRecvBuf, gRecvBuf + i + 1, (size_t)remaining);
        }
        gRecvLen = remaining;
    }

    return lineLen;
}

int tcp_server_write_line(const char *buf, int len)
{
    OTResult n;
    int sent;

    if (gState != kTCP_Connected || !gAcceptEP) return -1;

    /* Send data */
    sent = 0;
    while (sent < len) {
        n = OTSnd(gAcceptEP, (void *)(buf + sent),
                  (size_t)(len - sent), 0);
        if (n > 0) {
            sent += (int)n;
        } else if (n == kOTFlowErr) {
            /* Flow control — yield and retry */
            continue;
        } else {
            return -1;
        }
    }

    /* Send newline */
    {
        char nl = '\n';
        n = OTSnd(gAcceptEP, &nl, 1, 0);
        if (n < 0 && n != kOTFlowErr) return -1;
    }

    return 0;
}

int tcp_server_is_connected(void)
{
    return gState == kTCP_Connected;
}

void tcp_server_shutdown(void)
{
    if (gAcceptEP) {
        OTCloseProvider(gAcceptEP);
        gAcceptEP = NULL;
    }
    if (gListenEP) {
        OTCloseProvider(gListenEP);
        gListenEP = NULL;
    }
    if (gRecvBuf) {
        DisposePtr(gRecvBuf);
        gRecvBuf = NULL;
    }
    gState = kTCP_Idle;
}
```

Note: The `tilisten,tcp` configuration string tells OT to create a listening TCP endpoint. This is the server-side counterpart to Certainly's `tcp` client configuration. The `qlen = 1` in the bind request sets the listen backlog to 1 connection.

- [ ] **Step 3: Build to verify compilation**

ScriptRunner is a CodeWarrior project, not a cmake project. For now, verify the code compiles by checking syntax only:

Run: `cd /Users/mattbaker/Development/clawssic && powerpc-apple-macos-gcc -fsyntax-only -I../certainly/include -Isrc src/tcp_server.c 2>&1 | head -20`

If GCC can't find OT headers, that's OK — the real build happens in CodeWarrior on OS 9. The syntax check validates C89 compatibility.

- [ ] **Step 4: Commit**

```bash
git add src/tcp_server.h src/tcp_server.c
git commit -m "feat: add TCP server module for ScriptRunner (Open Transport)"
```

---

### Task 2: JSON Parser for TCP Protocol

**Files:**
- Create: `src/json_lite.h`
- Create: `src/json_lite.c`

Minimal JSON parser for the TCP protocol. Extracts `id`, `tool`, and named string/int params from a JSON request line. Also builds JSON response lines. Does NOT use Clawssic's chat.c JSON helpers (ScriptRunner is a separate CodeWarrior project with its own source files).

- [ ] **Step 1: Create `src/json_lite.h`**

```c
#ifndef CLAWSSIC_JSON_LITE_H
#define CLAWSSIC_JSON_LITE_H

#ifdef __cplusplus
extern "C" {
#endif

/* Parsed request from TCP client */
typedef struct {
    char id[64];          /* request ID for matching */
    char tool[64];        /* tool name */
    char path[512];       /* "path" param if present */
    char old_string[16384]; /* "old_string" param */
    int  old_string_len;
    char new_string[16384]; /* "new_string" param */
    int  new_string_len;
    char content[32768];  /* "content" param (write_file) */
    int  content_len;
    char script[8192];    /* "script" param (run_applescript) */
    int  script_len;
    int  offset;          /* "offset" param (read_file) */
    int  limit;           /* "limit" param (read_file) */
} TCPRequest;

/* Parse a JSON request line into a TCPRequest struct.
 * Returns 0 on success, -1 on parse error. */
int json_parse_request(const char *json, int json_len, TCPRequest *req);

/* Build a JSON success response line.
 * Writes: {"id":"...","ok":true,"result":"..."}\n
 * Returns bytes written. */
int json_build_ok(const char *id, const char *result, int result_len,
                  char *out, int out_cap);

/* Build a JSON error response line.
 * Writes: {"id":"...","ok":false,"error":"..."}\n
 * Returns bytes written. */
int json_build_error(const char *id, const char *error,
                     char *out, int out_cap);

/* JSON-escape a string. Returns bytes written. */
int json_lite_escape(const char *src, int src_len, char *out, int out_cap);

#ifdef __cplusplus
}
#endif

#endif
```

- [ ] **Step 2: Create `src/json_lite.c`**

```c
/*
 * json_lite.c — Minimal JSON parser/builder for ScriptRunner TCP protocol.
 *
 * Only handles the specific JSON shapes used by the MCP bridge.
 * Not a general-purpose JSON library.
 */

#include "json_lite.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

/* Find a key in JSON and return pointer to the value start.
 * Looks for "key": and returns pointer after the colon + whitespace.
 * Returns NULL if not found. */
static const char *find_key(const char *json, const char *end,
                             const char *key)
{
    int klen = (int)strlen(key);
    const char *p = json;

    while (p < end - klen - 3) {
        if (*p == '"' && memcmp(p + 1, key, (size_t)klen) == 0 &&
            p[klen + 1] == '"') {
            p += klen + 2;
            while (p < end && (*p == ' ' || *p == ':')) p++;
            return p;
        }
        p++;
    }
    return NULL;
}

/* Extract a JSON string value starting at p (which points to opening ").
 * Handles escape sequences. Returns decoded length, or -1 on error. */
static int extract_string(const char *p, const char *end,
                           char *out, int out_cap)
{
    int w = 0;
    if (p >= end || *p != '"') return -1;
    p++; /* skip opening quote */

    while (p < end && *p != '"') {
        if (*p == '\\' && p + 1 < end) {
            p++;
            switch (*p) {
            case '"':  if (w < out_cap) out[w++] = '"';  break;
            case '\\': if (w < out_cap) out[w++] = '\\'; break;
            case 'n':  if (w < out_cap) out[w++] = '\n'; break;
            case 'r':  if (w < out_cap) out[w++] = '\r'; break;
            case 't':  if (w < out_cap) out[w++] = '\t'; break;
            case '/':  if (w < out_cap) out[w++] = '/';  break;
            case 'u':
                /* Skip unicode escapes — replace with ? */
                if (w < out_cap) out[w++] = '?';
                if (p + 4 < end) p += 4;
                break;
            default:
                if (w < out_cap) out[w++] = *p;
                break;
            }
        } else {
            if (w < out_cap) out[w++] = *p;
        }
        p++;
    }
    if (w < out_cap) out[w] = '\0';
    return w;
}

/* Extract an integer value starting at p. */
static int extract_int(const char *p, const char *end)
{
    return (int)strtol(p, NULL, 10);
}

int json_parse_request(const char *json, int json_len, TCPRequest *req)
{
    const char *end = json + json_len;
    const char *v;

    /* Zero out */
    memset(req, 0, sizeof(TCPRequest));
    req->limit = 200; /* default */

    /* id */
    v = find_key(json, end, "id");
    if (v) extract_string(v, end, req->id, sizeof(req->id));

    /* tool */
    v = find_key(json, end, "tool");
    if (v) extract_string(v, end, req->tool, sizeof(req->tool));
    if (req->tool[0] == '\0') return -1; /* tool is required */

    /* Extract params (they live inside "params":{...} but we just
     * scan the whole JSON for the param keys — simple and sufficient) */
    v = find_key(json, end, "path");
    if (v) extract_string(v, end, req->path, sizeof(req->path));

    v = find_key(json, end, "old_string");
    if (v) req->old_string_len = extract_string(v, end, req->old_string,
                                                  sizeof(req->old_string));

    v = find_key(json, end, "new_string");
    if (v) req->new_string_len = extract_string(v, end, req->new_string,
                                                  sizeof(req->new_string));

    v = find_key(json, end, "content");
    if (v) req->content_len = extract_string(v, end, req->content,
                                               sizeof(req->content));

    v = find_key(json, end, "script");
    if (v) req->script_len = extract_string(v, end, req->script,
                                              sizeof(req->script));

    v = find_key(json, end, "offset");
    if (v) req->offset = extract_int(v, end);

    v = find_key(json, end, "limit");
    if (v) req->limit = extract_int(v, end);

    return 0;
}

int json_lite_escape(const char *src, int src_len, char *out, int out_cap)
{
    int w = 0;
    int i;
    for (i = 0; i < src_len; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c == '"') {
            if (w + 2 > out_cap) return -1;
            out[w++] = '\\'; out[w++] = '"';
        } else if (c == '\\') {
            if (w + 2 > out_cap) return -1;
            out[w++] = '\\'; out[w++] = '\\';
        } else if (c == '\n') {
            if (w + 2 > out_cap) return -1;
            out[w++] = '\\'; out[w++] = 'n';
        } else if (c == '\r') {
            if (w + 2 > out_cap) return -1;
            out[w++] = '\\'; out[w++] = 'r';
        } else if (c == '\t') {
            if (w + 2 > out_cap) return -1;
            out[w++] = '\\'; out[w++] = 't';
        } else if (c < 0x20) {
            /* Control char — escape as \u00XX */
            char ubuf[8];
            int ulen = snprintf(ubuf, sizeof(ubuf), "\\u%04x", (unsigned)c);
            if (w + ulen > out_cap) return -1;
            memcpy(out + w, ubuf, (size_t)ulen);
            w += ulen;
        } else {
            if (w + 1 > out_cap) return -1;
            out[w++] = (char)c;
        }
    }
    return w;
}

int json_build_ok(const char *id, const char *result, int result_len,
                  char *out, int out_cap)
{
    int w = 0;
    int n;

    n = snprintf(out, (size_t)out_cap, "{\"id\":\"");
    w += n;
    n = (int)strlen(id);
    if (w + n >= out_cap) return -1;
    memcpy(out + w, id, (size_t)n);
    w += n;

    n = snprintf(out + w, (size_t)(out_cap - w), "\",\"ok\":true,\"result\":\"");
    w += n;

    n = json_lite_escape(result, result_len, out + w, out_cap - w);
    if (n < 0) return -1;
    w += n;

    n = snprintf(out + w, (size_t)(out_cap - w), "\"}");
    w += n;

    return w;
}

int json_build_error(const char *id, const char *error,
                     char *out, int out_cap)
{
    int w = 0;
    int n;
    int elen = (int)strlen(error);

    n = snprintf(out, (size_t)out_cap, "{\"id\":\"");
    w += n;
    n = (int)strlen(id);
    if (w + n >= out_cap) return -1;
    memcpy(out + w, id, (size_t)n);
    w += n;

    n = snprintf(out + w, (size_t)(out_cap - w), "\",\"ok\":false,\"error\":\"");
    w += n;

    n = json_lite_escape(error, elen, out + w, out_cap - w);
    if (n < 0) return -1;
    w += n;

    n = snprintf(out + w, (size_t)(out_cap - w), "\"}");
    w += n;

    return w;
}
```

- [ ] **Step 3: Commit**

```bash
git add src/json_lite.h src/json_lite.c
git commit -m "feat: add JSON parser/builder for TCP protocol"
```

---

### Task 3: ScriptRunner 2.0 — TCP Dispatch + File Tools

**Files:**
- Modify: `src/script_runner.c` — add TCP server integration and tool dispatch

ScriptRunner's `main()` event loop gets TCP pump calls. When a JSON line arrives, it parses the request, dispatches to the right tool handler, and sends the response.

File tool implementations (read/write/edit/list) are copied from `src/tool_files.c` into ScriptRunner directly. ScriptRunner is a separate CodeWarrior project — it doesn't link against Clawssic's cmake build. The functions are identical but live in ScriptRunner's source tree.

- [ ] **Step 1: Add file tool implementations to ScriptRunner**

Create `src/sr_file_tools.h` and `src/sr_file_tools.c` — exact copies of `tool_files.h` and `tool_files.c` but with the header guard renamed to `SCRIPTRUNNER_FILE_TOOLS_H`. The function signatures are identical:

```c
int tool_list_files(const char *hfs_path, char *out, int out_cap);
int tool_read_file(const char *hfs_path, int offset, int limit, char *out, int out_cap);
int tool_write_file(const char *hfs_path, const char *content, int content_len, char *out, int out_cap);
int tool_edit_file(const char *hfs_path, const char *old_str, int old_len, const char *new_str, int new_len, char *out, int out_cap);
```

Copy `src/tool_files.c` to `src/sr_file_tools.c` and `src/tool_files.h` to `src/sr_file_tools.h`. Change the header guard. No other changes needed.

- [ ] **Step 2: Add TCP dispatch to ScriptRunner main**

Modify `src/script_runner.c` — add includes, TCP init, and dispatch loop:

```c
/* Add at top, after existing includes: */
#include "tcp_server.h"
#include "json_lite.h"
#include "sr_file_tools.h"
#include <OpenTransport.h>
#include <OpenTptInternet.h>

/* Add dispatch function before main(): */
static void dispatch_request(const char *line, int line_len)
{
    TCPRequest req;
    static char result[64 * 1024];
    static char response[64 * 1024];
    int rlen = 0;
    int resp_len;

    if (json_parse_request(line, line_len, &req) != 0) {
        resp_len = json_build_error("", "invalid JSON request",
                                     response, sizeof(response));
        if (resp_len > 0) tcp_server_write_line(response, resp_len);
        return;
    }

    if (strcmp(req.tool, "list_files") == 0) {
        rlen = tool_list_files(req.path, result, sizeof(result));
    }
    else if (strcmp(req.tool, "read_file") == 0) {
        rlen = tool_read_file(req.path, req.offset, req.limit,
                               result, sizeof(result));
    }
    else if (strcmp(req.tool, "write_file") == 0) {
        rlen = tool_write_file(req.path, req.content, req.content_len,
                                result, sizeof(result));
    }
    else if (strcmp(req.tool, "edit_file") == 0) {
        rlen = tool_edit_file(req.path,
                               req.old_string, req.old_string_len,
                               req.new_string, req.new_string_len,
                               result, sizeof(result));
    }
    else if (strcmp(req.tool, "run_applescript") == 0) {
        /* Use existing OSADoScript path */
        if (gOSAComp) {
            AEDesc sourceDesc, resultDesc;
            OSAError osaErr;

            AECreateDesc(typeChar, req.script, (Size)req.script_len,
                         &sourceDesc);
            resultDesc.descriptorType = typeNull;
            resultDesc.dataHandle = NULL;

            osaErr = OSADoScript(gOSAComp, &sourceDesc, kOSANullScript,
                                 typeChar, kOSAModeNull, &resultDesc);
            AEDisposeDesc(&sourceDesc);

            if (osaErr != noErr) {
                AEDesc errDesc;
                errDesc.descriptorType = typeNull;
                errDesc.dataHandle = NULL;
                OSAScriptError(gOSAComp, kOSAErrorMessage, typeChar,
                               &errDesc);
                if (errDesc.dataHandle) {
                    Size esize = GetHandleSize(errDesc.dataHandle);
                    if (esize > 0 && esize < (Size)sizeof(result) - 32) {
                        int n = snprintf(result, sizeof(result),
                                         "Error (%d): ", (int)osaErr);
                        HLock(errDesc.dataHandle);
                        memcpy(result + n, *errDesc.dataHandle, (size_t)esize);
                        HUnlock(errDesc.dataHandle);
                        rlen = n + (int)esize;
                        result[rlen] = '\0';
                    }
                    AEDisposeDesc(&errDesc);
                } else {
                    rlen = snprintf(result, sizeof(result),
                                    "Error (%d)", (int)osaErr);
                }
                resp_len = json_build_error(req.id, result,
                                             response, sizeof(response));
                if (resp_len > 0) tcp_server_write_line(response, resp_len);
                return;
            }

            if (resultDesc.dataHandle) {
                Size rsize = GetHandleSize(resultDesc.dataHandle);
                if (rsize > 0 && rsize < (Size)sizeof(result)) {
                    HLock(resultDesc.dataHandle);
                    memcpy(result, *resultDesc.dataHandle, (size_t)rsize);
                    HUnlock(resultDesc.dataHandle);
                    rlen = (int)rsize;
                }
                AEDisposeDesc(&resultDesc);
            }
            if (rlen == 0) {
                rlen = snprintf(result, sizeof(result), "(ok)");
            }
        } else {
            rlen = snprintf(result, sizeof(result),
                            "Error: OSA component not available");
            resp_len = json_build_error(req.id, result,
                                         response, sizeof(response));
            if (resp_len > 0) tcp_server_write_line(response, resp_len);
            return;
        }
    }
    else if (strcmp(req.tool, "get_system_info") == 0) {
        /* Minimal system info */
        rlen = snprintf(result, sizeof(result),
            "{\"os\":\"Mac OS 9\",\"app\":\"ScriptRunner 2.0\"}");
    }
    else {
        rlen = snprintf(result, sizeof(result),
                        "Unknown tool: %s", req.tool);
        resp_len = json_build_error(req.id, result,
                                     response, sizeof(response));
        if (resp_len > 0) tcp_server_write_line(response, resp_len);
        return;
    }

    /* Success response */
    if (rlen < 0) rlen = 0;
    result[rlen] = '\0';
    resp_len = json_build_ok(req.id, result, rlen,
                              response, sizeof(response));
    if (resp_len > 0) tcp_server_write_line(response, resp_len);
}
```

- [ ] **Step 3: Modify main() event loop**

Replace the existing `main()` in `script_runner.c`:

```c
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

    /* Apple Event handlers (Clawssic compatibility) */
    AEInstallEventHandler(kCoreEventClass, kAEOpenApplication,
        NewAEEventHandlerUPP(handle_oapp), 0, false);
    AEInstallEventHandler(kCoreEventClass, kAEQuitApplication,
        NewAEEventHandlerUPP(handle_quit), 0, false);
    AEInstallEventHandler('misc', 'dosc',
        NewAEEventHandlerUPP(handle_dosc), 0, false);

    /* OSA component */
    gOSAComp = OpenDefaultComponent(kOSAComponentType,
                                     kAppleScriptSubtype);

    /* Initialize Open Transport and TCP server */
    InitOpenTransport();
    if (tcp_server_init(9900) != 0) {
        /* TCP init failed — still work as AE-only ScriptRunner */
    }

    while (!gQuit) {
        WaitNextEvent(everyEvent, &event, 1, NULL);

        if (event.what == kHighLevelEvent) {
            AEProcessAppleEvent(&event);
        }

        /* Pump TCP server */
        tcp_server_pump();

        /* Process any pending TCP request */
        if (tcp_server_has_line()) {
            static char line[64 * 1024];
            int len = tcp_server_read_line(line, sizeof(line));
            if (len > 0) {
                dispatch_request(line, len);
            }
        }
    }

    tcp_server_shutdown();
    CloseOpenTransport();
    if (gOSAComp) CloseComponent(gOSAComp);

    return 0;
}
```

- [ ] **Step 4: Commit**

```bash
git add src/script_runner.c src/sr_file_tools.h src/sr_file_tools.c
git commit -m "feat: ScriptRunner 2.0 — TCP dispatch with file tools and AppleScript"
```

---

### Task 4: Node.js MCP Server (host side)

**Files:**
- Create: `mcp/package.json`
- Create: `mcp/index.js`

- [ ] **Step 1: Create `mcp/package.json`**

```json
{
  "name": "@clawssic/mcp",
  "version": "0.1.0",
  "description": "MCP server bridging Claude Code to Mac OS 9 via ScriptRunner",
  "bin": {
    "clawssic-mcp": "./index.js"
  },
  "dependencies": {
    "@modelcontextprotocol/sdk": "^1.0.0"
  },
  "engines": {
    "node": ">=18"
  }
}
```

- [ ] **Step 2: Create `mcp/index.js`**

```javascript
#!/usr/bin/env node

const net = require('net');
const { Server } = require('@modelcontextprotocol/sdk/server/index.js');
const { StdioServerTransport } = require('@modelcontextprotocol/sdk/server/stdio.js');

// Parse args
const args = process.argv.slice(2);
let host = 'localhost';
let port = 9900;
for (let i = 0; i < args.length; i++) {
  if (args[i] === '--host' && args[i+1]) host = args[++i];
  if (args[i] === '--port' && args[i+1]) port = parseInt(args[++i]);
}

// TCP connection to ScriptRunner
let tcpSocket = null;
let reqId = 0;
let pendingResolve = null;
let recvBuf = '';

function connectTCP() {
  return new Promise((resolve, reject) => {
    tcpSocket = net.createConnection({ host, port }, () => resolve());
    tcpSocket.on('error', reject);
    tcpSocket.on('data', (data) => {
      recvBuf += data.toString('latin1');
      const nlIdx = recvBuf.indexOf('\n');
      if (nlIdx >= 0 && pendingResolve) {
        const line = recvBuf.slice(0, nlIdx);
        recvBuf = recvBuf.slice(nlIdx + 1);
        try {
          pendingResolve(JSON.parse(line));
        } catch (e) {
          pendingResolve({ ok: false, error: 'Invalid JSON from ScriptRunner' });
        }
        pendingResolve = null;
      }
    });
    tcpSocket.on('close', () => { tcpSocket = null; });
  });
}

async function sendRequest(tool, params) {
  if (!tcpSocket) {
    try { await connectTCP(); }
    catch (e) { return { ok: false, error: `Cannot connect to ScriptRunner at ${host}:${port}: ${e.message}` }; }
  }

  const id = `req-${++reqId}`;
  const req = JSON.stringify({ id, tool, params });

  return new Promise((resolve) => {
    pendingResolve = resolve;
    // Convert content to MacRoman-compatible (strip high Unicode)
    tcpSocket.write(req + '\n', 'latin1');

    // Timeout after 120s
    setTimeout(() => {
      if (pendingResolve === resolve) {
        pendingResolve = null;
        resolve({ ok: false, error: 'Request timed out (120s)' });
      }
    }, 120000);
  });
}

// MCP Server
const server = new Server(
  { name: 'clawssic-mcp', version: '0.1.0' },
  { capabilities: { tools: {} } }
);

// Tool definitions
const TOOLS = [
  {
    name: 'read_file',
    description: 'Read a text file on Mac OS 9 with line numbers. ALWAYS read a file before editing it with edit_file.',
    inputSchema: {
      type: 'object',
      properties: {
        path: { type: 'string', description: 'HFS colon-separated path (e.g. "Macintosh HD:Projects:main.c")' },
        offset: { type: 'integer', description: 'Start at this line (0-based). Default 0.' },
        limit: { type: 'integer', description: 'Max lines to return. Default 200.' }
      },
      required: ['path']
    }
  },
  {
    name: 'edit_file',
    description: 'Edit an existing file on Mac OS 9 by search-and-replace. You MUST use this (not write_file) to modify existing files. old_string must appear EXACTLY ONCE. ALWAYS read_file first. Include enough context to make the match unique.',
    inputSchema: {
      type: 'object',
      properties: {
        path: { type: 'string', description: 'HFS colon-separated path' },
        old_string: { type: 'string', description: 'Exact text to find (must appear once)' },
        new_string: { type: 'string', description: 'Replacement text' }
      },
      required: ['path', 'old_string', 'new_string']
    }
  },
  {
    name: 'write_file',
    description: 'Create a NEW file on Mac OS 9. For modifying existing files, use edit_file instead.',
    inputSchema: {
      type: 'object',
      properties: {
        path: { type: 'string', description: 'HFS colon-separated path' },
        content: { type: 'string', description: 'Complete file contents' }
      },
      required: ['path', 'content']
    }
  },
  {
    name: 'list_files',
    description: 'List files and folders in a directory on Mac OS 9. Returns tab-separated lines: name, type, size.',
    inputSchema: {
      type: 'object',
      properties: {
        path: { type: 'string', description: 'HFS colon-separated path to directory' }
      },
      required: ['path']
    }
  },
  {
    name: 'run_applescript',
    description: 'Execute AppleScript on the Mac OS 9 system. Controls any scriptable application: CodeWarrior, ToolServer, HyperCard, Finder, AppleWorks. Use HFS colon paths. Do NOT use display dialog (blocks). End with "return X" to get results.',
    inputSchema: {
      type: 'object',
      properties: {
        script: { type: 'string', description: 'AppleScript source code' }
      },
      required: ['script']
    }
  },
  {
    name: 'get_system_info',
    description: 'Get information about the Mac OS 9 system (OS version, available apps, disk names).',
    inputSchema: { type: 'object', properties: {} }
  }
];

server.setRequestHandler({ method: 'tools/list' }, async () => ({
  tools: TOOLS
}));

server.setRequestHandler({ method: 'tools/call' }, async (request) => {
  const { name, arguments: args } = request.params;
  const resp = await sendRequest(name, args || {});

  if (resp.ok) {
    return { content: [{ type: 'text', text: resp.result }] };
  } else {
    return { content: [{ type: 'text', text: `Error: ${resp.error}` }], isError: true };
  }
});

// Start
async function main() {
  const transport = new StdioServerTransport();
  await server.connect(transport);
  process.stderr.write(`clawssic-mcp connected, bridging to ${host}:${port}\n`);
}

main().catch(console.error);
```

- [ ] **Step 3: Test MCP server starts**

Run: `cd mcp && npm install && node index.js --host localhost --port 9900 2>&1 | head -5`

Expected: starts and prints connection message to stderr. Will fail to connect since ScriptRunner isn't running — that's fine, it reconnects on first tool call.

- [ ] **Step 4: Commit**

```bash
git add mcp/
git commit -m "feat: add clawssic-mcp Node.js MCP server"
```

---

### Task 5: CodeWarrior Prompt File

**Files:**
- Create: `prompts/codewarrior.md`

This is the CLAUDE.md-compatible instruction file that tells Claude Code how to use the MCP tools to drive CodeWarrior on Mac OS 9.

- [ ] **Step 1: Create `prompts/codewarrior.md`**

```markdown
# CodeWarrior Development via MCP Bridge

You are controlling a Mac OS 9 system running CodeWarrior Pro 7 via the clawssic-mcp bridge.

## Available Tools

- `read_file` — read source files with line numbers
- `edit_file` — modify existing files (search-and-replace, ALWAYS read first)
- `write_file` — create NEW files only
- `list_files` — browse directories
- `run_applescript` — control CodeWarrior IDE and other apps

## File Paths

All paths use HFS colon-separated format:
- `Macintosh HD:Projects:MyApp:main.c`
- `Macintosh HD:Desktop Folder:output.txt`
Never use forward slashes.

## CodeWarrior IDE Scripting

App name: "CodeWarrior IDE 4.2.5"

If the IDE isn't running, launch via Finder:
```
tell application "Finder" to open application file id "CWIE"
delay 3
```

### Open a project:
```
tell application "CodeWarrior IDE 4.2.5"
  open file "Macintosh HD:Projects:MyApp:MyApp.mcp"
end tell
```

### Build:
```
tell application "CodeWarrior IDE 4.2.5"
  Make project document 1
end tell
```

### Get build errors (structured):
```
tell application "CodeWarrior IDE 4.2.5"
  set errs to {}
  repeat with m in every message of message window
    if message type of m is error then
      set end of errs to (file name of m) & ":" & (line number of m) & ": " & (message text of m)
    end if
  end repeat
  if (count errs) is 0 then return "Build OK"
  return errs
end tell
```

### Run the built app:
```
tell application "CodeWarrior IDE 4.2.5"
  Run project document 1
end tell
```

### Add a file to the project:
```
tell application "CodeWarrior IDE 4.2.5"
  Add Files to project document 1 with files {alias "Macintosh HD:Projects:MyApp:new.c"}
end tell
```

## Workflow

1. Use `list_files` to explore the project
2. Use `read_file` to read source code
3. Use `write_file` to create new source files
4. Use `edit_file` to modify existing source files (ALWAYS read first)
5. Use `run_applescript` to open project, add files, build
6. Use `run_applescript` to get build errors
7. Use `read_file` + `edit_file` to fix errors
8. Repeat 5-7 until build succeeds
9. Use `run_applescript` to run the app

## Important Notes

- CodeWarrior must be running with a project open for build commands
- Line endings are CR on Mac OS 9 (the bridge handles conversion)
- Source encoding is MacRoman (ASCII subset is safe)
- Build errors come back as structured lists — parse file:line: message
- Max file size for read/write: 256KB
```

- [ ] **Step 2: Commit**

```bash
git add prompts/codewarrior.md
git commit -m "feat: add CodeWarrior prompt file for Claude Code"
```

---

### Task 6: Screenshot Tool

**Files:**
- Create: `src/sr_screenshot.h`
- Create: `src/sr_screenshot.c`
- Modify: `src/script_runner.c` — add screenshot dispatch
- Modify: `mcp/index.js` — add screenshot tool + binary response handling

The screenshot tool captures the OS 9 screen and sends raw pixel data over TCP. The MCP server converts to PNG.

- [ ] **Step 1: Create `src/sr_screenshot.h`**

```c
#ifndef SCRIPTRUNNER_SCREENSHOT_H
#define SCRIPTRUNNER_SCREENSHOT_H

#ifdef __cplusplus
extern "C" {
#endif

/* Capture the main screen to a buffer.
 * Writes an 8-byte header: [width:u16][height:u16][depth:u16][rowBytes:u16]
 * followed by raw pixel data (rowBytes * height bytes).
 * Returns total bytes written (header + pixels), or -1 on error. */
long screenshot_capture(char *out, long out_cap);

#ifdef __cplusplus
}
#endif

#endif
```

- [ ] **Step 2: Create `src/sr_screenshot.c`**

```c
/*
 * sr_screenshot.c — Screen capture for ScriptRunner.
 *
 * Captures the main screen via CopyBits to an offscreen GWorld,
 * then returns raw pixel data with a small header.
 */

#include "sr_screenshot.h"
#include <Quickdraw.h>
#include <QDOffscreen.h>
#include <Devices.h>
#include <Memory.h>

long screenshot_capture(char *out, long out_cap)
{
    GDHandle mainDev;
    PixMapHandle screenPM;
    PixMapPtr pm;
    GWorldPtr offscreen;
    PixMapHandle offPM;
    Ptr rawPixels;
    Rect bounds;
    short width, height, depth, rowBytes;
    long pixelBytes, totalBytes;
    unsigned short hdr[4];
    OSErr err;
    CGrafPtr savedPort;
    GDHandle savedDev;

    mainDev = GetMainDevice();
    if (!mainDev) return -1;

    screenPM = (*mainDev)->gdPMap;
    pm = *screenPM;

    bounds = pm->bounds;
    width = bounds.right - bounds.left;
    height = bounds.bottom - bounds.top;
    depth = pm->pixelSize;
    rowBytes = pm->rowBytes & 0x3FFF;

    pixelBytes = (long)rowBytes * height;
    totalBytes = 8 + pixelBytes; /* 8-byte header + pixels */

    if (totalBytes > out_cap) return -1;

    /* Create offscreen GWorld to safely copy pixels */
    err = NewGWorld(&offscreen, depth, &bounds, NULL, NULL, 0);
    if (err != noErr) return -1;

    offPM = GetGWorldPixMap(offscreen);
    if (!LockPixels(offPM)) {
        DisposeGWorld(offscreen);
        return -1;
    }

    /* CopyBits from screen to offscreen */
    GetGWorld(&savedPort, &savedDev);
    SetGWorld(offscreen, NULL);

    CopyBits((BitMap *)*screenPM,
             (BitMap *)*offPM,
             &bounds, &bounds,
             srcCopy, NULL);

    SetGWorld(savedPort, savedDev);

    /* Write header */
    hdr[0] = (unsigned short)width;
    hdr[1] = (unsigned short)height;
    hdr[2] = (unsigned short)depth;
    hdr[3] = (unsigned short)((*offPM)->rowBytes & 0x3FFF);

    memcpy(out, hdr, 8);

    /* Write raw pixels */
    rawPixels = GetPixBaseAddr(offPM);
    memcpy(out + 8, rawPixels, (size_t)pixelBytes);

    UnlockPixels(offPM);
    DisposeGWorld(offscreen);

    return totalBytes;
}
```

- [ ] **Step 3: Add screenshot dispatch to ScriptRunner**

In `script_runner.c`, add to the `dispatch_request` function's tool dispatch chain:

```c
    else if (strcmp(req.tool, "screenshot") == 0) {
        /* Screenshot uses binary protocol — send "SCRN" magic + raw data
         * instead of JSON response */
        static char *scrn_buf = NULL;
        long scrn_len;

        if (!scrn_buf) {
            scrn_buf = (char *)NewPtr(4 * 1024 * 1024); /* 4MB for screen */
            if (!scrn_buf) {
                resp_len = json_build_error(req.id, "out of memory for screenshot",
                                             response, sizeof(response));
                if (resp_len > 0) tcp_server_write_line(response, resp_len);
                return;
            }
        }

        /* Write "SCRN" magic at start */
        memcpy(scrn_buf, "SCRN", 4);
        scrn_len = screenshot_capture(scrn_buf + 4, 4 * 1024 * 1024 - 4);
        if (scrn_len < 0) {
            resp_len = json_build_error(req.id, "screenshot capture failed",
                                         response, sizeof(response));
            if (resp_len > 0) tcp_server_write_line(response, resp_len);
            return;
        }

        /* Send raw binary (not JSON, not newline-delimited) */
        tcp_server_write_raw(scrn_buf, scrn_len + 4);
        return;
    }
```

Add `tcp_server_write_raw` to `tcp_server.h` and `tcp_server.c`:

```c
/* In tcp_server.h: */
int tcp_server_write_raw(const char *buf, long len);

/* In tcp_server.c: */
int tcp_server_write_raw(const char *buf, long len)
{
    long sent = 0;
    OTResult n;

    if (gState != kTCP_Connected || !gAcceptEP) return -1;

    while (sent < len) {
        n = OTSnd(gAcceptEP, (void *)(buf + sent),
                  (size_t)(len - sent > 32768 ? 32768 : len - sent), 0);
        if (n > 0) {
            sent += n;
        } else if (n == kOTFlowErr) {
            continue;
        } else {
            return -1;
        }
    }
    return 0;
}
```

- [ ] **Step 4: Add screenshot to MCP server**

In `mcp/index.js`, add the screenshot tool definition and binary response handling:

```javascript
// Add to TOOLS array:
{
  name: 'screenshot',
  description: 'Capture the Mac OS 9 screen. Returns a PNG image. Use this to see what is currently displayed — after building, running apps, or to verify UI state.',
  inputSchema: { type: 'object', properties: {} }
}

// Add to tools/call handler, before the generic sendRequest:
if (name === 'screenshot') {
  // Screenshot uses binary protocol
  if (!tcpSocket) {
    try { await connectTCP(); }
    catch (e) { return { content: [{ type: 'text', text: `Cannot connect: ${e.message}` }], isError: true }; }
  }

  const reqLine = JSON.stringify({ id: `req-${++reqId}`, tool: 'screenshot', params: {} });
  tcpSocket.write(reqLine + '\n', 'latin1');

  // Read binary response: "SCRN" + 8-byte header + pixels
  const chunks = [];
  const result = await new Promise((resolve) => {
    const onData = (chunk) => {
      chunks.push(chunk);
      const buf = Buffer.concat(chunks);
      // Check for SCRN magic
      if (buf.length >= 4 && buf.toString('ascii', 0, 4) === 'SCRN') {
        if (buf.length >= 12) {
          const width = buf.readUInt16BE(4);
          const height = buf.readUInt16BE(6);
          const depth = buf.readUInt16BE(8);
          const rowBytes = buf.readUInt16BE(10);
          const expectedSize = 12 + rowBytes * height;
          if (buf.length >= expectedSize) {
            tcpSocket.off('data', onData);
            resolve({ magic: true, width, height, depth, rowBytes, pixels: buf.slice(12, expectedSize) });
          }
        }
      } else {
        // JSON error response
        const str = buf.toString('latin1');
        const nlIdx = str.indexOf('\n');
        if (nlIdx >= 0) {
          tcpSocket.off('data', onData);
          try { resolve(JSON.parse(str.slice(0, nlIdx))); }
          catch (e) { resolve({ ok: false, error: 'Invalid response' }); }
        }
      }
    };
    tcpSocket.on('data', onData);
    setTimeout(() => {
      tcpSocket.off('data', onData);
      resolve({ ok: false, error: 'Screenshot timed out' });
    }, 30000);
  });

  if (result.magic) {
    // Convert raw pixels to PNG using sharp
    const sharp = require('sharp');
    let rawBuf = result.pixels;

    // Handle 32-bit: 0x00RRGGBB → RGBA
    if (result.depth === 32) {
      const rgba = Buffer.alloc(result.width * result.height * 4);
      for (let y = 0; y < result.height; y++) {
        for (let x = 0; x < result.width; x++) {
          const srcOff = y * result.rowBytes + x * 4;
          const dstOff = (y * result.width + x) * 4;
          rgba[dstOff]     = rawBuf[srcOff + 1]; // R
          rgba[dstOff + 1] = rawBuf[srcOff + 2]; // G
          rgba[dstOff + 2] = rawBuf[srcOff + 3]; // B
          rgba[dstOff + 3] = 255;                 // A
        }
      }
      rawBuf = rgba;
    }

    const png = await sharp(rawBuf, {
      raw: { width: result.width, height: result.height, channels: 4 }
    }).png().toBuffer();

    return {
      content: [{
        type: 'image',
        data: png.toString('base64'),
        mimeType: 'image/png'
      }]
    };
  }

  return { content: [{ type: 'text', text: `Error: ${result.error}` }], isError: true };
}
```

Add `sharp` to `mcp/package.json` dependencies:
```json
"dependencies": {
  "@modelcontextprotocol/sdk": "^1.0.0",
  "sharp": "^0.33.0"
}
```

- [ ] **Step 5: Commit**

```bash
git add src/sr_screenshot.h src/sr_screenshot.c src/script_runner.c src/tcp_server.h src/tcp_server.c mcp/
git commit -m "feat: add screenshot tool — captures OS 9 screen, converts to PNG"
```

---

### Task 7: Integration Testing

**Files:**
- No new files — testing the full pipeline

- [ ] **Step 1: Build ScriptRunner 2.0 in CodeWarrior**

On the Mac OS 9 VM:
1. Open the ScriptRunner CodeWarrior project
2. Add the new source files: `tcp_server.c`, `json_lite.c`, `sr_file_tools.c`
3. Add OpenTransportLib and OpenTptInternetLib to the project libraries
4. Build — fix any CodeWarrior-specific compilation issues

- [ ] **Step 2: Launch ScriptRunner and test TCP from host**

On the Mac OS 9 VM, launch the built ScriptRunner.

From the modern Mac, test the TCP connection:

```bash
# Test basic connectivity
echo '{"id":"t1","tool":"list_files","params":{"path":"Macintosh HD:"}}' | nc localhost 9900

# Expected: {"id":"t1","ok":true,"result":"Applications (Mac OS 9)\tfolder\t0\n..."}
```

- [ ] **Step 3: Test MCP server end-to-end**

Add to `.mcp.json`:
```json
{
  "mcpServers": {
    "mac-os-9": {
      "command": "node",
      "args": ["/Users/mattbaker/Development/clawssic/mcp/index.js", "--host", "localhost", "--port", "9900"]
    }
  }
}
```

Restart Claude Code. Use the tools:
- `list_files` on `Macintosh HD:`
- `read_file` on a known file
- `write_file` to create a test file
- `edit_file` to modify it
- `run_applescript` to get Finder info

- [ ] **Step 4: Test CodeWarrior workflow**

Ask Claude Code: "Open the SwayCalc project in CodeWarrior, build it, and show me any errors"

Verify:
- Claude Code uses `run_applescript` to launch CodeWarrior and open project
- Uses `run_applescript` to build
- Parses structured error output
- Uses `read_file` + `edit_file` to fix any issues
- Rebuilds successfully

- [ ] **Step 5: Commit any integration fixes**

```bash
git add -A
git commit -m "fix: integration test fixes for MCP bridge"
```
