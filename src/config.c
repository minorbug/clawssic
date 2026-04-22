#include "config.h"

#include <stdlib.h>
#include <string.h>

/* Trim trailing whitespace (spaces, tabs, CR, LF) in-place. */
static void trim_trailing(char *s) {
    size_t len = strlen(s);
    while (len > 0) {
        char c = s[len - 1];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            s[--len] = '\0';
        } else {
            break;
        }
    }
}

int config_parse(const char *text, size_t len, ClawssicConfig *cfg) {
    /* Set defaults */
    cfg->api_key[0]              = '\0';
    cfg->system_prompt_file[0]   = '\0';
    cfg->max_tokens              = 32000;
    strncpy(cfg->model,        "claude-sonnet-4-6",                          sizeof(cfg->model) - 1);
    strncpy(cfg->system,       "You are a helpful assistant running on Mac OS 9.", sizeof(cfg->system) - 1);
    strncpy(cfg->chats_folder, "Clawssic Chats",                             sizeof(cfg->chats_folder) - 1);
    strncpy(cfg->prompts_folder, "Macintosh HD:Clawssic:Prompts",
            sizeof(cfg->prompts_folder) - 1);
    cfg->prompts_folder[sizeof(cfg->prompts_folder) - 1] = '\0';
    cfg->model[sizeof(cfg->model) - 1]               = '\0';
    cfg->system[sizeof(cfg->system) - 1]             = '\0';
    cfg->chats_folder[sizeof(cfg->chats_folder) - 1] = '\0';

    const char *p   = text;
    const char *end = text + len;

    while (p < end) {
        /* Find end of line — handle LF, CR, CRLF */
        const char *line_start = p;
        const char *line_end   = p;
        while (line_end < end && *line_end != '\n' && *line_end != '\r') {
            line_end++;
        }

        /* Copy line into a local buffer for manipulation */
        size_t line_len = (size_t)(line_end - line_start);
        char line[1024];
        if (line_len >= sizeof(line)) {
            line_len = sizeof(line) - 1;
        }
        memcpy(line, line_start, line_len);
        line[line_len] = '\0';

        /* Advance p past the line ending(s) */
        p = line_end;
        if (p < end && *p == '\r') p++;
        if (p < end && *p == '\n') p++;

        /* Skip blank lines and comments */
        if (line[0] == '\0' || line[0] == '#') {
            continue;
        }

        /* Split on FIRST '=' only */
        char *eq = strchr(line, '=');
        if (!eq) {
            continue;
        }

        *eq = '\0';
        char *key   = line;
        char *value = eq + 1;

        trim_trailing(key);
        trim_trailing(value);

        if (strcmp(key, "api_key") == 0) {
            strncpy(cfg->api_key, value, sizeof(cfg->api_key) - 1);
            cfg->api_key[sizeof(cfg->api_key) - 1] = '\0';
        } else if (strcmp(key, "model") == 0) {
            strncpy(cfg->model, value, sizeof(cfg->model) - 1);
            cfg->model[sizeof(cfg->model) - 1] = '\0';
        } else if (strcmp(key, "max_tokens") == 0) {
            cfg->max_tokens = (int)strtol(value, NULL, 10);
        } else if (strcmp(key, "system") == 0) {
            strncpy(cfg->system, value, sizeof(cfg->system) - 1);
            cfg->system[sizeof(cfg->system) - 1] = '\0';
        } else if (strcmp(key, "system_prompt_file") == 0) {
            strncpy(cfg->system_prompt_file, value, sizeof(cfg->system_prompt_file) - 1);
            cfg->system_prompt_file[sizeof(cfg->system_prompt_file) - 1] = '\0';
        } else if (strcmp(key, "prompts_folder") == 0) {
            strncpy(cfg->prompts_folder, value, sizeof(cfg->prompts_folder) - 1);
            cfg->prompts_folder[sizeof(cfg->prompts_folder) - 1] = '\0';
        } else if (strcmp(key, "chats_folder") == 0) {
            strncpy(cfg->chats_folder, value, sizeof(cfg->chats_folder) - 1);
            cfg->chats_folder[sizeof(cfg->chats_folder) - 1] = '\0';
        }
    }

    if (cfg->api_key[0] == '\0') {
        return -1;
    }
    return 0;
}
