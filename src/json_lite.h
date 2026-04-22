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
