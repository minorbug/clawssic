# Clawssic Phase 2 — AppleScript Tool

Add a `run_applescript` tool so Claude can control Mac OS 9 applications
via the Open Scripting Architecture.

## Tool Definition

```json
{
  "name": "run_applescript",
  "description": "Execute an AppleScript on this Mac OS 9 system. Returns the script's result as text. Use this to control applications like Finder, SimpleText, etc.",
  "input_schema": {
    "type": "object",
    "properties": {
      "script": {
        "type": "string",
        "description": "AppleScript source code to execute"
      }
    },
    "required": ["script"]
  }
}
```

## Implementation

### New files

- `src/tool_applescript.h` — declares `tool_run_applescript`
- `src/tool_applescript.c` — implements via `OSADoScript`

### Function signature

```c
int tool_run_applescript(const char *script_utf8, char *out, int out_cap);
```

Takes UTF-8 script text (from Claude API), converts to MacRoman via
`utf8_to_macroman`, executes via `OSADoScript`, writes result to `out`.
Returns bytes written, or -1 on internal error.

### OSA usage

```c
ComponentInstance comp = OpenDefaultComponent(kOSAComponentType,
                                              kAppleScriptSubtype);
AEDesc source, result;
OSAError err;

/* Build source descriptor from MacRoman script text */
AECreateDesc(typeChar, script_mac, script_len, &source);

/* Execute — kOSAModeNull means no special flags */
err = OSADoScript(comp, &source, kOSANullScript, typeChar,
                  kOSAModeNull, &result);

/* Extract result text from AEDesc */
/* On success: copy result descriptor data to out buffer */
/* On error: format "Error (code N): <message>" into out buffer,
   using OSAScriptError to get the error message */

AEDisposeDesc(&source);
AEDisposeDesc(&result);
CloseComponent(comp);
```

### Text encoding

- Script input: UTF-8 from Claude API → convert to MacRoman via
  `utf8_to_macroman` before passing to OSA
- Script result: MacRoman from OSA → returned as-is in the tool result.
  The display path in `clawssic.c` already applies `utf8_to_macroman` to
  Claude's summary of the result, not the raw tool output.

### Error handling

- `OpenDefaultComponent` returns NULL if AppleScript is not installed:
  return `"Error: AppleScript not available"`
- `OSADoScript` returns non-zero `OSAError` on script errors:
  use `OSAScriptError(comp, kOSAErrorMessage, typeChar, &errDesc)` to get
  the human-readable error message, format as
  `"Error (code N): message text"`
- Result descriptor empty or non-text: return `"(no result)"`

### Integration in clawssic.c

Add the tool to `kToolsJson`:

```c
static const char *kToolsJson =
    "[{"
    "\"name\": \"list_files\","
    /* ... existing ... */
    "}, {"
    "\"name\": \"run_applescript\","
    "\"description\": \"Execute an AppleScript on this Mac OS 9 system. "
    "Returns the script result as text. Use this to control Finder, "
    "SimpleText, and other scriptable applications.\","
    "\"input_schema\": {"
    "\"type\": \"object\","
    "\"properties\": {"
    "\"script\": {"
    "\"type\": \"string\","
    "\"description\": \"AppleScript source code to execute\""
    "}},"
    "\"required\": [\"script\"]"
    "}"
    "}]";
```

Add a case in `execute_tool()`:

```c
if (strcmp(block->tool_name, "run_applescript") == 0) {
    const char *input_end = block->tool_input + strlen(block->tool_input);
    const char *sv = json_find_key(block->tool_input, input_end, "script");
    if (sv) {
        char script[4096];
        json_get_string(sv, input_end, script, (int)sizeof(script), NULL);
        rlen = tool_run_applescript(script, result, (int)sizeof(result));
    } else {
        rlen = snprintf(result, sizeof(result),
                        "Error: missing script parameter");
    }
}
```

### Build

Add `src/tool_applescript.c` to `CMakeLists.txt` source list.

OSA headers are part of Universal Interfaces 3.4 (included with Retro68):
`#include <OSA.h>` and `#include <AppleScript.h>`.

### Web Search (server-side tool)

Add the Anthropic server-side web search tool to `kToolsJson`. This
requires no client-side implementation — the API handles the search
and returns results as part of Claude's response.

```json
{"type": "web_search_20250305", "name": "web_search"}
```

The response may include `web_search_tool_result` content blocks.
The existing parser skips unknown block types, so no parsing changes
are needed. Claude summarizes search results in its text output.

### Scope

**In scope:**
- `run_applescript` tool that executes arbitrary AppleScript
- UTF-8 → MacRoman script conversion
- Error reporting with OSA error messages
- Server-side web search via Anthropic API

**Out of scope:**
- Persistent script component (open/close per execution is fine)
- Script compilation caching
- AppleEvent-level tool
- Script timeout/cancellation
