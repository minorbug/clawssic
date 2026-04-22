# System Prompt Loader + Caveman Skills

Add a loadable system prompt from a prefs-specified file, with
caveman-compressed AppleScript knowledge for Excel 2001,
PowerPoint 2001, Finder, and FileMaker Pro 6.

Enables prompt caching for cost/speed win on repeat turns.

## Prefs Loader

### New prefs key

```
system_prompt_file=Macintosh HD:Clawssic:System Prompt
```

- HFS colon-separated path to a plain text file
- Optional — if missing, use built-in default
- File read at startup, held in global buffer for app lifetime

### Config changes

`src/config.h`:
```c
typedef struct {
    char api_key[256];
    char model[64];
    int  max_tokens;
    char system[512];           /* inline default (unchanged) */
    char system_prompt_file[256]; /* new: path to external prompt */
    char chats_folder[256];
} ClawssicConfig;
```

`src/config.c`: add parsing for `system_prompt_file` key.

### Startup loader

In `clawssic.c`, after `load_config()`, add `load_system_prompt()`:

1. If `cfg.system_prompt_file[0] == '\0'`, use inline `cfg.system`
2. Otherwise: `FSMakeFSSpec` + `FSpOpenDF` + read into heap-allocated buffer
3. Global `char *gSystemPrompt` points to buffer (or `cfg.system` fallback)
4. File size limit: 32KB (heap allocated via `NewPtr`)
5. On error: status line warning, fall back to inline `cfg.system`

## API Request Change

`chat_build_api_body` currently emits:
```json
"system": "You are helpful..."
```

New form when using external prompt:
```json
"system": [
  {
    "type": "text",
    "text": "...",
    "cache_control": {"type": "ephemeral"}
  }
]
```

Cache control attaches to the prompt so Anthropic caches it for 5 min.
Subsequent turns hit the cache — much cheaper + faster.

Changes:
- `chat_build_api_body` takes an extra `const char *system_override` param
- If non-NULL and > 1024 bytes: emit as array block with cache_control
- Else: keep existing string form (no caching benefit below cache floor)
- Caller (`clawssic.c`) passes `gSystemPrompt` if loaded

## Caveman Skills Content

Single file, roughly 3-4KB, covering four apps. Research first via subagent
to get real Apple Event / AppleScript vocabulary for each app version.

### Structure

```
# Mac OS 9.2.2 app control reference

## Finder (creator MACS)
...caveman AppleScript examples...

## Microsoft Excel 2001 (creator XCEL)
...creator code, workbook/sheet/cell classes...
...sample scripts: new workbook, set cell, format...

## Microsoft PowerPoint 2001 (creator PPT3)
...slide/presentation classes, add slide, set text...

## FileMaker Pro 6 (creator FMP6)
...database/layout/record/field classes...
...find/show records, set field, RAG-style text search...
```

### Caveman format rules

- cut articles, prepositions, filler
- preserve: code, 4-char codes, exact API names, paths
- no redundant phrasing
- examples > descriptions
- fragments ok if meaning clear

Example:
```
# Excel 2001 — creator XCEL

new workbook:
  tell app "Microsoft Excel" to make new workbook

set cell:
  tell app "Microsoft Excel"
    set value of cell "A1" of active sheet to "text"
  end tell

save as:
  save workbook 1 in file "HD:Desktop Folder:out.xls"

bold cell:
  set bold of font object of cell "A1" of active sheet to true
```

### Research plan

Subagent searches for:
- Excel 2001 Mac aete dictionary / AppleScript
- PowerPoint 2001 Mac aete dictionary
- Finder 9.2.2 AppleScript
- FileMaker Pro 6 AppleScript
- Common scripts, gotchas, classic Mac quirks

## Distribution

Add `System Prompt` file to the CD image alongside Clawssic.bin and
Clawssic Prefs. User drags to hard drive, sets path in prefs.

Build-time: include the prompt file in the CD-building script.

## Scope

**In scope:**
- `system_prompt_file` prefs key + loader
- Array-form system parameter with `cache_control`
- Caveman-compressed System Prompt file with 4 apps
- CD distribution

**Out of scope (future):**
- Screenshot tool (own project)
- Additional apps (Word, AppleWorks — easy to add later by editing prompt file)
- Per-conversation system prompts
- Remote fetching of the system prompt
