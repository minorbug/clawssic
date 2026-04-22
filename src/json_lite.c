/*
 * json_lite.c -- Minimal JSON parser/builder for Classic Control TCP protocol.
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
                /* Skip unicode escapes -- replace with ? */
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
    (void)end;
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
     * scan the whole JSON for the param keys -- simple and sufficient) */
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
            /* Control char -- escape as \u00XX */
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
