#ifndef CLAWSSIC_TOOL_APPLESCRIPT_H
#define CLAWSSIC_TOOL_APPLESCRIPT_H

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Execute an AppleScript via OSADoScript. script_utf8 is UTF-8 text
 * from the Claude API — it is converted to MacRoman before execution.
 * Writes the result (or error message) to out.
 * Returns bytes written, or -1 on internal error.
 */
int tool_run_applescript(const char *script_utf8, char *out, int out_cap);

#ifdef __cplusplus
}
#endif

#endif
