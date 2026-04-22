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
    int i;
    for (i = 0; i < src_len; i++) {
        unsigned char c = (unsigned char)src[i];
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
        } else if (c < 0x20) {
            /* Escape control characters as \uXXXX */
            char ubuf[8];
            int ulen = snprintf(ubuf, sizeof(ubuf), "\\u%04x", (unsigned)c);
            if (w + ulen > out_cap) return -1;
            memcpy(out + w, ubuf, (size_t)ulen);
            w += ulen;
        } else if (c >= 0x80) {
            /* High bytes: pass through if valid UTF-8, skip if not.
             * Check for valid UTF-8 lead byte. */
            if ((c & 0xE0) == 0xC0 && i + 1 < src_len &&
                ((unsigned char)src[i+1] & 0xC0) == 0x80) {
                /* 2-byte UTF-8 */
                if (w + 2 > out_cap) return -1;
                out[w++] = src[i];
                out[w++] = src[++i];
            } else if ((c & 0xF0) == 0xE0 && i + 2 < src_len &&
                       ((unsigned char)src[i+1] & 0xC0) == 0x80 &&
                       ((unsigned char)src[i+2] & 0xC0) == 0x80) {
                /* 3-byte UTF-8 — check for surrogates (U+D800-DFFF) */
                unsigned int cp = ((c & 0x0F) << 12) |
                                  (((unsigned char)src[i+1] & 0x3F) << 6) |
                                  ((unsigned char)src[i+2] & 0x3F);
                if (cp >= 0xD800 && cp <= 0xDFFF) {
                    /* Surrogate — replace with U+FFFD */
                    if (w + 3 > out_cap) return -1;
                    out[w++] = (char)0xEF;
                    out[w++] = (char)0xBF;
                    out[w++] = (char)0xBD;
                    i += 2;
                } else {
                    if (w + 3 > out_cap) return -1;
                    out[w++] = src[i];
                    out[w++] = src[i+1];
                    out[w++] = src[i+2];
                    i += 2;
                }
            } else if ((c & 0xF8) == 0xF0 && i + 3 < src_len) {
                /* 4-byte UTF-8 */
                if (w + 4 > out_cap) return -1;
                out[w++] = src[i];
                out[w++] = src[i+1];
                out[w++] = src[i+2];
                out[w++] = src[i+3];
                i += 3;
            } else {
                /* Invalid byte — replace with ? */
                if (w + 1 > out_cap) return -1;
                out[w++] = '?';
            }
        } else {
            if (w + 1 > out_cap) return -1;
            out[w++] = (char)c;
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
                        const char *system_override,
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

    /* "system" — external override gets array form with cache_control */
    const char *sys_text = system_override ? system_override : conv->system_prompt;
    int sys_len = sys_text ? (int)strlen(sys_text) : 0;

    if (sys_len > 0) {
        if (system_override && sys_len >= 1024) {
            /* Large external prompt: use array form + ephemeral cache */
            if (wr_str(&cur, end, "  \"system\": [{\"type\": \"text\", \"text\": ") != 0) return -1;
            if (wr_json_string(&cur, end, sys_text, sys_len) != 0) return -1;
            if (wr_str(&cur, end, ", \"cache_control\": {\"type\": \"ephemeral\"}}],\n") != 0) return -1;
        } else {
            /* Short prompt: plain string, no cache */
            if (wr_str(&cur, end, "  \"system\": ") != 0) return -1;
            if (wr_json_string(&cur, end, sys_text, sys_len) != 0) return -1;
            if (wr_str(&cur, end, ",\n") != 0) return -1;
        }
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

    /* Context management: clear old tool results + compact conversation */
    if (wr_str(&cur, end,
        ",\n  \"context_management\": {\"edits\": ["
        "{\"type\": \"clear_tool_uses_20250919\","
        " \"trigger\": {\"type\": \"input_tokens\", \"value\": 30000},"
        " \"keep\": {\"type\": \"tool_uses\", \"value\": 4}},"
        "{\"type\": \"compact_20260112\","
        " \"trigger\": {\"type\": \"input_tokens\", \"value\": 50000}}"
        "]}") != 0) return -1;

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
    if (!v) return -100;
    if (*v != '[') return -101;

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
            /* Extract "input" as raw JSON object string. If extraction fails
             * for any reason (truncation, buffer too small, missing),
             * inject a sentinel that the tool executor recognizes and
             * returns as a tool_result error — so Claude can retry smaller. */
            const char *input_v = json_find_key(p, block_end, "input");
            int input_ok = 0;
            if (input_v) {
                const char *input_end = json_skip_value(input_v, block_end);
                if (input_end) {
                    size_t ilen = (size_t)(input_end - input_v);
                    if (ilen < sizeof(b->tool_input)) {
                        memcpy(b->tool_input, input_v, ilen);
                        b->tool_input[ilen] = '\0';
                        input_ok = 1;
                    } else {
                        snprintf(b->tool_input, sizeof(b->tool_input),
                                 "{\"__truncated\":true,\"__reason\":\"Your tool input was %d bytes, max is %d. Please break it into smaller calls or send a shorter script.\"}",
                                 (int)ilen, (int)sizeof(b->tool_input) - 1);
                        input_ok = 1;
                    }
                }
            }
            if (!input_ok) {
                strcpy(b->tool_input,
                       "{\"__truncated\":true,\"__reason\":\"Tool input was missing or malformed in the response. Please try again.\"}");
            }
            resp->block_count++;
        }
        /* Skip unknown block types */

        p = block_end;
    }

    return 0;
}

/* ── UTF-8 to MacRoman conversion ── */

/* Decode one UTF-8 codepoint. Returns codepoint and advances *pp.
 * Returns -1 on invalid sequence. */
static int utf8_decode(const unsigned char **pp, const unsigned char *end)
{
    const unsigned char *p = *pp;
    if (p >= end) return -1;
    unsigned char c = *p;

    if (c < 0x80) {
        *pp = p + 1;
        return c;
    }
    if ((c & 0xE0) == 0xC0) {
        /* 2-byte sequence */
        if (p + 1 >= end || (p[1] & 0xC0) != 0x80) { *pp = p + 1; return -1; }
        int cp = ((c & 0x1F) << 6) | (p[1] & 0x3F);
        *pp = p + 2;
        return cp;
    }
    if ((c & 0xF0) == 0xE0) {
        /* 3-byte sequence */
        if (p + 2 >= end || (p[1] & 0xC0) != 0x80 || (p[2] & 0xC0) != 0x80) {
            *pp = p + 1; return -1;
        }
        int cp = ((c & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
        *pp = p + 3;
        return cp;
    }
    if ((c & 0xF8) == 0xF0) {
        /* 4-byte sequence (emoji, etc.) */
        if (p + 3 >= end || (p[1] & 0xC0) != 0x80 ||
            (p[2] & 0xC0) != 0x80 || (p[3] & 0xC0) != 0x80) {
            *pp = p + 1; return -1;
        }
        int cp = ((c & 0x07) << 18) | ((p[1] & 0x3F) << 12) |
                 ((p[2] & 0x3F) << 6) | (p[3] & 0x3F);
        *pp = p + 4;
        return cp;
    }
    *pp = p + 1;
    return -1;
}

/* Map a Unicode codepoint to a MacRoman byte, or -1 if unmappable. */
static int unicode_to_macroman(int cp)
{
    if (cp < 0x80) return cp; /* ASCII */

    /* Latin-1 Supplement (U+00A0..U+00FF) — partial MacRoman mapping */
    static const unsigned char latin1_map[96] = {
        0xCA, 0xC1, 0xA2, 0xA3, 0x00, 0xB4, 0x00, 0xA4, /* A0-A7 */
        0xAC, 0xA9, 0xBB, 0xC7, 0xC2, 0x00, 0xA8, 0x00, /* A8-AF */
        0xA1, 0xB1, 0x00, 0x00, 0xAB, 0xB5, 0xA6, 0xE1, /* B0-B7 */
        0x00, 0x00, 0xBC, 0xC8, 0x00, 0x00, 0x00, 0xC0, /* B8-BF */
        0xCB, 0xE7, 0xE5, 0xCC, 0x80, 0x81, 0xAE, 0x82, /* C0-C7 */
        0xE9, 0x83, 0xE6, 0xE8, 0xED, 0xEA, 0xEB, 0xEC, /* C8-CF */
        0x00, 0x84, 0xF1, 0xEE, 0xEF, 0xCD, 0x85, 0x00, /* D0-D7 */
        0xAF, 0xF4, 0xF2, 0xF3, 0x86, 0x00, 0x00, 0xA7, /* D8-DF */
        0x88, 0x87, 0x89, 0x8B, 0x8A, 0x8C, 0xBE, 0x8D, /* E0-E7 */
        0x8F, 0x8E, 0x90, 0x91, 0x93, 0x92, 0x94, 0x95, /* E8-EF */
        0x00, 0x96, 0x98, 0x97, 0x99, 0x9B, 0x9A, 0xD6, /* F0-F7 */
        0xBF, 0x9D, 0x9C, 0x9E, 0x9F, 0x00, 0x00, 0xD8, /* F8-FF */
    };
    if (cp >= 0xA0 && cp <= 0xFF) {
        unsigned char m = latin1_map[cp - 0xA0];
        return m ? m : -1;
    }

    /* General Punctuation and common symbols */
    switch (cp) {
    case 0x2013: return 0xD0; /* en dash */
    case 0x2014: return 0xD1; /* em dash */
    case 0x2018: return 0xD4; /* left single quote */
    case 0x2019: return 0xD5; /* right single quote */
    case 0x201C: return 0xD2; /* left double quote */
    case 0x201D: return 0xD3; /* right double quote */
    case 0x2022: return 0xA5; /* bullet */
    case 0x2026: return 0xC9; /* ellipsis */
    case 0x2122: return 0xAA; /* trademark */
    case 0x00C6: return 0xAE; /* AE ligature */
    case 0x00E6: return 0xBE; /* ae ligature */
    case 0x0152: return 0xCE; /* OE ligature */
    case 0x0153: return 0xCF; /* oe ligature */
    case 0x0178: return 0xD9; /* Y diaeresis */
    case 0x0192: return 0xC4; /* f with hook */
    case 0x2020: return 0xA0; /* dagger */
    case 0x2021: return 0xE0; /* double dagger */
    case 0x2030: return 0xE4; /* per mille */
    case 0x2039: return 0xDC; /* single left guillemet */
    case 0x203A: return 0xDD; /* single right guillemet */
    case 0x2044: return 0xDA; /* fraction slash */
    case 0x20AC: return 0xDB; /* euro sign */
    default: return -1;
    }
}

int utf8_to_macroman(const char *src, int src_len, char *out, int out_cap)
{
    const unsigned char *p = (const unsigned char *)src;
    const unsigned char *end = p + src_len;
    int w = 0;

    while (p < end) {
        int cp = utf8_decode(&p, end);
        if (cp < 0) continue; /* skip invalid sequences */

        int mr = unicode_to_macroman(cp);
        if (mr < 0) continue; /* skip unmappable characters (emoji, etc.) */

        if (w + 1 >= out_cap) return -1;
        out[w++] = (char)mr;
    }
    out[w] = '\0';
    return w;
}

/* MacRoman byte → Unicode codepoint mapping for 0x80..0xFF */
static const unsigned short macroman_to_unicode[128] = {
    0x00C4, 0x00C5, 0x00C7, 0x00C9, 0x00D1, 0x00D6, 0x00DC, 0x00E1, /* 80-87 */
    0x00E0, 0x00E2, 0x00E4, 0x00E3, 0x00E5, 0x00E7, 0x00E9, 0x00E8, /* 88-8F */
    0x00EA, 0x00EB, 0x00ED, 0x00EC, 0x00EE, 0x00EF, 0x00F1, 0x00F3, /* 90-97 */
    0x00F2, 0x00F4, 0x00F6, 0x00F5, 0x00FA, 0x00F9, 0x00FB, 0x00FC, /* 98-9F */
    0x2020, 0x00B0, 0x00A2, 0x00A3, 0x00A7, 0x2022, 0x00B6, 0x00DF, /* A0-A7 */
    0x00AE, 0x00A9, 0x2122, 0x00B4, 0x00A8, 0x2260, 0x00C6, 0x00D8, /* A8-AF */
    0x221E, 0x00B1, 0x2264, 0x2265, 0x00A5, 0x00B5, 0x2202, 0x2211, /* B0-B7 */
    0x220F, 0x03C0, 0x222B, 0x00AA, 0x00BA, 0x2126, 0x00E6, 0x00F8, /* B8-BF */
    0x00BF, 0x00A1, 0x00AC, 0x221A, 0x0192, 0x2248, 0x2206, 0x00AB, /* C0-C7 */
    0x00BB, 0x2026, 0x00A0, 0x00C0, 0x00C3, 0x00D5, 0x0152, 0x0153, /* C8-CF */
    0x2013, 0x2014, 0x201C, 0x201D, 0x2018, 0x2019, 0x00F7, 0x25CA, /* D0-D7 */
    0x00FF, 0x0178, 0x2044, 0x20AC, 0x2039, 0x203A, 0xFB01, 0xFB02, /* D8-DF */
    0x2021, 0x00B7, 0x201A, 0x201E, 0x2030, 0x00C2, 0x00CA, 0x00C1, /* E0-E7 */
    0x00CB, 0x00C8, 0x00CD, 0x00CE, 0x00CF, 0x00CC, 0x00D3, 0x00D4, /* E8-EF */
    0xF8FF, 0x00D2, 0x00DA, 0x00DB, 0x00D9, 0x0131, 0x02C6, 0x02DC, /* F0-F7 */
    0x00AF, 0x02D8, 0x02D9, 0x02DA, 0x00B8, 0x02DD, 0x02DB, 0x02C7, /* F8-FF */
};

int macroman_to_utf8(const char *src, int src_len, char *out, int out_cap)
{
    const unsigned char *p = (const unsigned char *)src;
    int w = 0;

    for (int i = 0; i < src_len; i++) {
        unsigned int cp;
        if (p[i] < 0x80) {
            cp = p[i];
        } else {
            cp = macroman_to_unicode[p[i] - 0x80];
        }

        /* Encode as UTF-8 */
        if (cp < 0x80) {
            if (w + 1 >= out_cap) return -1;
            out[w++] = (char)cp;
        } else if (cp < 0x800) {
            if (w + 2 >= out_cap) return -1;
            out[w++] = (char)(0xC0 | (cp >> 6));
            out[w++] = (char)(0x80 | (cp & 0x3F));
        } else {
            if (w + 3 >= out_cap) return -1;
            out[w++] = (char)(0xE0 | (cp >> 12));
            out[w++] = (char)(0x80 | ((cp >> 6) & 0x3F));
            out[w++] = (char)(0x80 | (cp & 0x3F));
        }
    }
    out[w] = '\0';
    return w;
}

/* ── Conversation file I/O (Mac OS 9 only) ── */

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
