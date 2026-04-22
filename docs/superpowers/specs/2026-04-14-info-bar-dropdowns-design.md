# Info Bar Dropdowns: Prompt + Model Selection

Replace the static info bar text with two popup menus that let the user
swap the system prompt and Claude model at runtime, plus the conversation
ID on the right.

## UI Layout

```
[ AppleWorks ▾ ]   [ Sonnet 4.6 ▾ ]              chat-001
```

Row 1 of the Clawssic window, replacing the current one-line static text.

- **Prompt popup** (left) — current prompt name. Click shows a standard
  Mac popup menu. Contents:
  - "None" (first item)
  - Separator
  - One entry per file in the prompts folder (alphabetical)
- **Model popup** (middle) — current model's friendly name. Click shows:
  - Haiku 4.5 → `claude-haiku-4-5`
  - Sonnet 4.6 → `claude-sonnet-4-6`
  - Opus 4.6 → `claude-opus-4-6`
- **Conversation ID** (right) — read-only static text, right-aligned

Both popups follow the postman method-popup pattern: a framed Rect,
text drawn in chrome, click triggers `PopUpMenuSelect`.

## Prompts Folder

**Default path:** `Macintosh HD:Clawssic:Prompts:`

**New prefs key:** `prompts_folder` — overrides default, same HFS-path format as `chats_folder`.

**Backward compat:** existing `system_prompt_file` key still honored. On startup:
1. If `system_prompt_file` points at a file inside `prompts_folder`, that prompt is the initial selection.
2. Otherwise load the file from `system_prompt_file` and show its filename in the popup; it still appears in the menu if it's inside the folder.
3. If neither works, default to "None".

**Folder scanning:** On app launch, iterate directory via `PBGetCatInfoSync`
with increasing `ioFDirIndex` (same pattern as `tool_list_files`). Collect
file names (skip folders), sort alphabetically, cap at 32 entries.

**File format:** Plain text (same as existing System Prompt). File name =
menu label (minus `.txt` extension if present).

## Switching Behavior

**Prompt switch:**
- User picks a prompt from the popup
- New file is loaded into `gSystemPrompt` buffer (free old, alloc new)
- The next API call uses the new prompt
- Prompt cache breaks and rebuilds on the first post-switch call
- Conversation history stays

**Model switch:**
- User picks a model
- `gConfig.model` is overwritten in memory
- Next API call uses new model
- Not persisted to `Clawssic Prefs` (session-only)

**During an active request:** popups stay clickable but switches only
apply to future requests. (An in-flight request has already been sent.)

## File Structure

### `src/ui.c` / `src/ui.h` changes

New global state (file-scope in `ui.c`):
```c
static MenuHandle      gPromptMenu     = NULL;
static MenuHandle      gModelMenu      = NULL;
static Rect            gPromptRect;
static Rect            gModelRect;
static Rect            gConvIDRect;
static short           gPromptIndex    = 1;  /* 1 = "None" */
static short           gModelIndex     = 2;  /* 2 = Sonnet default */
```

New public API in `ui.h`:
```c
/* Handler called when user picks a new prompt. nameOrNull is the menu
 * label (NULL for "None"). Receiver reloads prompt from disk. */
typedef void (*PromptHandler)(const char *nameOrNull);
void ui_set_prompt_handler(PromptHandler handler);

/* Set the menu items. Pass a NUL-terminated array of strings; UI copies
 * them into the popup menu. Call once at startup after scanning folder. */
void ui_set_prompt_list(const char **names, int count);

/* Set which prompt is selected (by name match). */
void ui_set_current_prompt(const char *nameOrNull);

/* Handler called when user picks a new model. */
typedef void (*ModelHandler)(const char *modelId);
void ui_set_model_handler(ModelHandler handler);

/* Set current model (by id match). Updates popup label. */
void ui_set_current_model(const char *modelId);
```

`ui_set_info` goes away (replaced by structured widgets). `ui_init`
creates the two popup menus (IDs 131 for Prompt, 132 for Model — add to
`clawssic.r`). Mouse handler in `ui_handle_event` adds `PtInRect` checks
for `gPromptRect` / `gModelRect` (like the existing `gMethodRect` in postman).

Resource changes in `src/clawssic.r`:
- New `MENU 131 "Prompt"` (template, items filled at runtime)
- New `MENU 132 "Model"` with fixed items: Haiku 4.5, Sonnet 4.6, Opus 4.6

### `src/clawssic.c` changes

New function `scan_prompts_folder()`:
- Uses `PBGetCatInfoSync` to enumerate `gConfig.prompts_folder`
- Builds a `char prompt_names[32][64]` array
- Calls `ui_set_prompt_list(...)` with the names
- Called once in `main()` after `load_system_prompt()`

New function `load_prompt_by_name(const char *name)`:
- Builds full path: `gConfig.prompts_folder + ':' + name`
- Calls the existing prompt-loading code (dispose old buffer, alloc, read)
- If name is NULL, free buffer, set `gSystemPrompt = NULL`

Handler functions:
- `on_prompt_picked(const char *name)` → `load_prompt_by_name(name)`
- `on_model_picked(const char *modelId)` → `strncpy(gConfig.model, modelId, ...)`

Wiring in `main()`:
```c
ui_set_prompt_handler(on_prompt_picked);
ui_set_model_handler(on_model_picked);
scan_prompts_folder();
ui_set_current_prompt(<matched-or-NULL>);
ui_set_current_model(gConfig.model);
```

### `src/config.c` / `src/config.h` changes

Add `char prompts_folder[256]` to `ClawssicConfig`. Default:
`"Macintosh HD:Clawssic:Prompts"`. Parse `prompts_folder=...` in
`config_parse`.

Update `tests/host/test_config.c` to cover the new key.

## Error Handling

- Prompts folder missing / unreadable: popup shows only "None"; status bar
  shows "No prompts folder" on startup
- Prompt file fails to load on switch: keep old prompt loaded, status bar
  shows "Failed to load <name>"
- Too many prompts (>32): truncate and log warning to status
- Unknown model id (from prefs): fall back to Sonnet, warn in status

## Scope

**In scope:**
- Two popup menus in the info bar (prompt + model)
- Folder-based prompt discovery
- In-memory model override
- Backward-compatible prefs handling

**Out of scope:**
- Persisting model choice to prefs file
- Editing prompts inside the app
- Reloading the prompts folder without restart
- Appearance Manager / platinum theme (separate follow-up task)
