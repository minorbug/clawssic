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
    char system_prompt_file[256];
    char prompts_folder[256];
    char chats_folder[256];
} ClawssicConfig;

/*
 * Parse a key=value config string into cfg. Fills defaults for
 * optional fields. Returns 0 on success, -1 if api_key is missing.
 */
int config_parse(const char *text, size_t len, ClawssicConfig *cfg);

#ifdef __cplusplus
}
#endif

#endif
