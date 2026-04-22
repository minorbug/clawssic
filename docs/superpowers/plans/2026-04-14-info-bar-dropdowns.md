# Info Bar Dropdowns Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace the static info bar with two popup menus (prompt + model) and a conversation ID label, letting the user swap system prompts and Claude models at runtime.

**Architecture:** Follows the Certainly postman example's method-popup pattern. Prompt menu is populated at startup by scanning a folder via `PBGetCatInfoSync`. Model menu has three fixed entries. Switching applies to the next API call — in-flight requests are untouched. Config gets a new `prompts_folder` key.

**Tech Stack:** C99, Retro68 (GCC 12), Mac Toolbox Menus/Controls/Files APIs.

---

## File Structure

| File | Change | Responsibility |
|------|--------|---------------|
| `src/config.h` | Modify | Add `prompts_folder[256]` to `ClawssicConfig` |
| `src/config.c` | Modify | Parse new `prompts_folder=` key with default |
| `tests/host/test_config.c` | Modify | Cover new key |
| `src/clawssic.r` | Modify | Add `MENU 131 "Prompt"` template + `MENU 132 "Model"` fixed |
| `src/ui.h` | Modify | Replace `ui_set_info` with `ui_set_prompt_list`, `ui_set_current_prompt`, `ui_set_current_model`, add handler typedefs |
| `src/ui.c` | Modify | Layout rects, popup menus, draw labels, click dispatch |
| `src/clawssic.c` | Modify | Scan folder, load prompt by name, wire handlers, remove `ui_set_info` call |

---

### Task 1: Config support for `prompts_folder`

**Files:**
- Modify: `src/config.h`
- Modify: `src/config.c`
- Modify: `tests/host/test_config.c`

- [ ] **Step 1: Write failing test for `prompts_folder` default**

Edit `tests/host/test_config.c`. In `test_defaults`, after the existing
`chats_folder` assertion, add:

```c
    ASSERT(strcmp(cfg.prompts_folder, "Macintosh HD:Clawssic:Prompts") == 0, "default prompts_folder");
```

- [ ] **Step 2: Write failing test for `prompts_folder` parsing**

In `tests/host/test_config.c`, in `test_basic_parse`, update the config
text to include the new key:

```c
    const char *text =
        "api_key=sk-ant-test-key\n"
        "model=claude-sonnet-4-6\n"
        "max_tokens=2048\n"
        "system=You are helpful.\n"
        "chats_folder=My Chats\n"
        "prompts_folder=My Prompts\n";
```

And add an assertion near the chats_folder one:

```c
    ASSERT(strcmp(cfg.prompts_folder, "My Prompts") == 0, "prompts_folder parsed");
```

- [ ] **Step 3: Run tests to verify they fail**

```bash
cd /Users/mattbaker/Development/clawssic/tests/host && make clean && make test
```

Expected: compile errors — `prompts_folder` is not a field of `ClawssicConfig`.

- [ ] **Step 4: Add field to the struct**

Edit `src/config.h`. Add `prompts_folder[256]` right after `system_prompt_file`:

```c
typedef struct {
    char api_key[256];
    char model[64];
    int  max_tokens;
    char system[512];
    char system_prompt_file[256];
    char prompts_folder[256];
    char chats_folder[256];
} ClawssicConfig;
```

- [ ] **Step 5: Add default and parser branch in `config.c`**

Edit `src/config.c`. In the defaults block near the top of `config_parse`,
after the existing defaults add:

```c
    strncpy(cfg->prompts_folder, "Macintosh HD:Clawssic:Prompts",
            sizeof(cfg->prompts_folder) - 1);
    cfg->prompts_folder[sizeof(cfg->prompts_folder) - 1] = '\0';
```

Then in the parser's key dispatch chain, add a branch. Find the existing
`system_prompt_file` branch and add after it:

```c
        } else if (strcmp(key, "prompts_folder") == 0) {
            strncpy(cfg->prompts_folder, value, sizeof(cfg->prompts_folder) - 1);
            cfg->prompts_folder[sizeof(cfg->prompts_folder) - 1] = '\0';
```

- [ ] **Step 6: Run tests to verify they pass**

```bash
cd /Users/mattbaker/Development/clawssic/tests/host && make clean && make test
```

Expected: all tests pass (existing + two new assertions).

- [ ] **Step 7: Commit**

```bash
cd /Users/mattbaker/Development/clawssic
git add src/config.h src/config.c tests/host/test_config.c
git commit -m "feat: add prompts_folder config key"
```

---

### Task 2: Add MENU resources

**Files:**
- Modify: `src/clawssic.r`

- [ ] **Step 1: Add MENU 131 (Prompt) and MENU 132 (Model)**

Append to `src/clawssic.r` after the existing Edit menu (MENU 130):

```c
/* Prompt popup — items filled at runtime by scanning prompts folder.
 * Initially contains only "None" + placeholder items that will be
 * deleted and replaced on startup. */
resource 'MENU' (131, "Prompt") {
    131,
    textMenuProc,
    0x7FFFFFFF,
    enabled,
    "Prompt",
    {
        "None", noIcon, noKey, noMark, plain;
    }
};

/* Model popup — fixed entries */
resource 'MENU' (132, "Model") {
    132,
    textMenuProc,
    0x7FFFFFFF,
    enabled,
    "Model",
    {
        "Haiku 4.5",  noIcon, noKey, noMark, plain;
        "Sonnet 4.6", noIcon, noKey, noMark, plain;
        "Opus 4.6",   noIcon, noKey, noMark, plain;
    }
};
```

- [ ] **Step 2: Build to verify resource file compiles**

```bash
cd /Users/mattbaker/Development/clawssic/build
rm -f Clawssic.dsk Clawssic.xcoff Clawssic.pef
make Clawssic_APPL 2>&1 | tail -5
```

Expected: build succeeds, `Clawssic.dsk` generated.

- [ ] **Step 3: Commit**

```bash
cd /Users/mattbaker/Development/clawssic
git add src/clawssic.r
git commit -m "feat: add Prompt and Model MENU resources"
```

---

### Task 3: UI public API changes

**Files:**
- Modify: `src/ui.h`

- [ ] **Step 1: Replace `ui_set_info` with the new API**

Edit `src/ui.h`. Remove this line:

```c
/* Set the info bar text (conversation name + model). */
void ui_set_info(const char *text);
```

Add the new public API. Insert these declarations in the section near the
other `ui_set_*` functions (before the menu handler):

```c
/* Set the conversation ID label (rightmost widget on info bar). */
void ui_set_conv_id(const char *text);

/* Called when user picks a new prompt from the Prompt popup.
 * `name` is the selected menu item text, or NULL for "None". */
typedef void (*PromptHandler)(const char *name);
void ui_set_prompt_handler(PromptHandler handler);

/* Populate the Prompt popup with items from the prompts folder.
 * Pass an array of `count` NUL-terminated names. Display order is
 * "None", then a separator, then the supplied names in order. */
void ui_set_prompt_list(const char * const *names, int count);

/* Set which prompt is currently selected by name match. Pass NULL for "None". */
void ui_set_current_prompt(const char *name);

/* Called when user picks a new model. `modelId` is one of:
 *   "claude-haiku-4-5", "claude-sonnet-4-6", "claude-opus-4-6" */
typedef void (*ModelHandler)(const char *modelId);
void ui_set_model_handler(ModelHandler handler);

/* Set current model by id. */
void ui_set_current_model(const char *modelId);
```

- [ ] **Step 2: Build to verify header compiles alone**

Header-only edit; compilation happens later. Just inspect it visually.

- [ ] **Step 3: Commit**

```bash
cd /Users/mattbaker/Development/clawssic
git add src/ui.h
git commit -m "feat: add prompt/model dropdown API to ui.h"
```

---

### Task 4: UI implementation — state, layout, drawing

**Files:**
- Modify: `src/ui.c`

- [ ] **Step 1: Replace the old info bar state with new widgets**

Edit `src/ui.c`. Find the file-scope state declarations. Replace these:

```c
static Rect            gInfoRect;
```

with:

```c
static Rect            gPromptRect;        /* Prompt popup */
static Rect            gModelRect;         /* Model popup */
static Rect            gConvIDRect;        /* Conversation id label */
static MenuHandle      gPromptMenu        = NULL;
static MenuHandle      gModelMenu         = NULL;
static short           gPromptIndex       = 1;   /* 1 = "None" */
static short           gModelIndex        = 2;   /* 2 = Sonnet default */
static PromptHandler   gPromptHandler     = NULL;
static ModelHandler    gModelHandler      = NULL;
static char            gConvIDText[64]    = "";
```

Also find and delete:

```c
static char            gInfoText[256]   = "";
```

- [ ] **Step 2: Update layout constants and `ComputeLayout()`**

Find `ComputeLayout()` in `src/ui.c`. Replace the info bar rect computation:

```c
    /* Info bar */
    SetRect(&gInfoRect, kPad, y, kWinWidth - kPad, y + kInfoH);
    y += kInfoH + kRowGap;
```

With three-widget layout:

```c
    /* Info bar: [Prompt popup] [Model popup]  ...ConvID (right) */
    {
        short infoY = y;
        short promptW = 140;
        short modelW = 110;
        short gap = 6;
        SetRect(&gPromptRect, kPad, infoY,
                kPad + promptW, infoY + kInfoH);
        SetRect(&gModelRect,  gPromptRect.right + gap, infoY,
                gPromptRect.right + gap + modelW, infoY + kInfoH);
        SetRect(&gConvIDRect, gModelRect.right + gap, infoY,
                kWinWidth - kPad, infoY + kInfoH);
    }
    y += kInfoH + kRowGap;
```

- [ ] **Step 3: Create Prompt and Model menus in `ui_init()`**

In `ui_init()`, after `InsertMenu(gEditMenu, 0);` add the popup menus
(they go in the hierarchical/pop-up list, not the menu bar):

```c
    gPromptMenu = GetMenu(131);
    if (gPromptMenu) InsertMenu(gPromptMenu, -1);
    gModelMenu  = GetMenu(132);
    if (gModelMenu)  InsertMenu(gModelMenu, -1);
```

In `ui_dispose()`, after the Edit menu cleanup add:

```c
    if (gPromptMenu) { DeleteMenu(131); DisposeMenu(gPromptMenu); gPromptMenu = NULL; }
    if (gModelMenu)  { DeleteMenu(132); DisposeMenu(gModelMenu);  gModelMenu  = NULL; }
```

- [ ] **Step 4: Replace info bar drawing with popup labels + conv id**

Find `DrawChrome()` in `src/ui.c`. Replace the info bar drawing:

```c
    /* Info bar */
    DrawPascalStr(gInfoRect.left, gInfoRect.bottom - 4, gInfoText);
```

With helper-based drawing of all three widgets. Add a helper function
above `DrawChrome`:

```c
static void DrawPopup(const Rect *r, MenuHandle mh, short itemIndex)
{
    FrameRect(r);
    Str255 itemText;
    itemText[0] = 0;
    if (mh) GetMenuItemText(mh, itemIndex, itemText);

    /* Truncate if needed to fit inside the rect minus 14px for arrow */
    MoveTo(r->left + 4, r->bottom - 5);
    DrawString(itemText);

    /* Disclosure arrow (matches postman's Method popup style) */
    MoveTo(r->right - 10, r->bottom - 7);
    DrawChar('v');
}
```

Then in `DrawChrome()`, replace the removed info bar line with:

```c
    DrawPopup(&gPromptRect, gPromptMenu, gPromptIndex);
    DrawPopup(&gModelRect,  gModelMenu,  gModelIndex);
    {
        Str255 p;
        size_t n = strlen(gConvIDText);
        if (n > 255) n = 255;
        p[0] = (unsigned char)n;
        memcpy(&p[1], gConvIDText, n);
        MoveTo(gConvIDRect.left, gConvIDRect.bottom - 4);
        DrawString(p);
    }
```

- [ ] **Step 5: Verify build**

```bash
cd /Users/mattbaker/Development/clawssic/build
rm -f CMakeFiles/Clawssic.dir/src/ui.c.obj Clawssic.dsk Clawssic.xcoff Clawssic.pef
make Clawssic_APPL 2>&1 | tail -5
```

Expected: compile errors about missing handler state, unused `gInfoText`
variable gone, but build should mostly succeed. If there are unresolved
symbols (`ui_set_info`, `ui_set_conv_id`, etc.), that's expected — they're
fixed in the next steps.

- [ ] **Step 6: Commit work in progress**

```bash
cd /Users/mattbaker/Development/clawssic
git add src/ui.c
git commit -m "wip: ui.c state + layout + drawing for dropdown info bar"
```

---

### Task 5: UI implementation — click handling

**Files:**
- Modify: `src/ui.c`

- [ ] **Step 1: Add popup click handlers in `ui_handle_event`**

Find the `mouseDown` case in `ui_handle_event()`. After the `Send button`
click check but before the conversation scrollbar check, add popup hit
testing:

```c
        /* Prompt popup */
        if (PtInRect(local, &gPromptRect)) {
            Point anchor;
            anchor.v = gPromptRect.bottom;
            anchor.h = gPromptRect.left;
            LocalToGlobal(&anchor);
            long chosen = PopUpMenuSelect(gPromptMenu,
                                          anchor.v, anchor.h, gPromptIndex);
            short item = LoWord(chosen);
            if (item >= 1) {
                gPromptIndex = item;
                InvalRect(&gPromptRect);
                if (gPromptHandler) {
                    if (item == 1) {
                        gPromptHandler(NULL);  /* None */
                    } else {
                        Str255 name;
                        GetMenuItemText(gPromptMenu, item, name);
                        char cstr[64];
                        size_t n = name[0];
                        if (n > 63) n = 63;
                        memcpy(cstr, &name[1], n);
                        cstr[n] = '\0';
                        gPromptHandler(cstr);
                    }
                }
            }
            break;
        }

        /* Model popup */
        if (PtInRect(local, &gModelRect)) {
            Point anchor;
            anchor.v = gModelRect.bottom;
            anchor.h = gModelRect.left;
            LocalToGlobal(&anchor);
            long chosen = PopUpMenuSelect(gModelMenu,
                                          anchor.v, anchor.h, gModelIndex);
            short item = LoWord(chosen);
            if (item >= 1 && item <= 3) {
                gModelIndex = item;
                InvalRect(&gModelRect);
                if (gModelHandler) {
                    const char *ids[4] = {
                        NULL,
                        "claude-haiku-4-5",
                        "claude-sonnet-4-6",
                        "claude-opus-4-6"
                    };
                    gModelHandler(ids[item]);
                }
            }
            break;
        }
```

- [ ] **Step 2: Remove the `ui_set_info` function**

Find and delete the whole function in `src/ui.c`:

```c
void ui_set_info(const char *text)
{
    size_t n = strlen(text);
    if (n >= sizeof(gInfoText)) n = sizeof(gInfoText) - 1;
    memcpy(gInfoText, text, n);
    gInfoText[n] = '\0';
    InvalRect(&gInfoRect);
}
```

- [ ] **Step 3: Add the new public setters**

Append these functions to the end of `src/ui.c`:

```c
void ui_set_conv_id(const char *text)
{
    size_t n = strlen(text);
    if (n >= sizeof(gConvIDText)) n = sizeof(gConvIDText) - 1;
    memcpy(gConvIDText, text, n);
    gConvIDText[n] = '\0';
    InvalRect(&gConvIDRect);
}

void ui_set_prompt_handler(PromptHandler handler) { gPromptHandler = handler; }
void ui_set_model_handler(ModelHandler handler)   { gModelHandler  = handler; }

void ui_set_prompt_list(const char * const *names, int count)
{
    if (!gPromptMenu) return;

    /* Clear everything except item 1 ("None"). Iterate from CountMItems
     * down to 2 and delete each — deleting shifts indices, so deleting
     * from the end backward is safe. */
    short total = CountMItems(gPromptMenu);
    while (total > 1) {
        DeleteMenuItem(gPromptMenu, total);
        total--;
    }

    /* Add separator */
    AppendMenu(gPromptMenu, "\p(-");

    /* Add each name. AppendMenu interprets '-', '/' and other chars
     * specially, so we append a dummy then SetMenuItemText to be safe. */
    int cap = count > 32 ? 32 : count;
    for (int i = 0; i < cap; i++) {
        AppendMenu(gPromptMenu, "\px");
        Str255 p;
        size_t n = strlen(names[i]);
        if (n > 255) n = 255;
        p[0] = (unsigned char)n;
        memcpy(&p[1], names[i], n);
        SetMenuItemText(gPromptMenu, CountMItems(gPromptMenu), p);
    }
    InvalRect(&gPromptRect);
}

void ui_set_current_prompt(const char *name)
{
    if (!gPromptMenu) return;
    if (!name) { gPromptIndex = 1; InvalRect(&gPromptRect); return; }

    short total = CountMItems(gPromptMenu);
    for (short i = 1; i <= total; i++) {
        Str255 p;
        GetMenuItemText(gPromptMenu, i, p);
        size_t n = p[0];
        if (n == strlen(name) && memcmp(&p[1], name, n) == 0) {
            gPromptIndex = i;
            InvalRect(&gPromptRect);
            return;
        }
    }
    /* Not found — leave current selection */
}

void ui_set_current_model(const char *modelId)
{
    if (!modelId) return;
    if (strcmp(modelId, "claude-haiku-4-5") == 0)  gModelIndex = 1;
    else if (strcmp(modelId, "claude-sonnet-4-6") == 0) gModelIndex = 2;
    else if (strcmp(modelId, "claude-opus-4-6") == 0)   gModelIndex = 3;
    else gModelIndex = 2;  /* fallback */
    InvalRect(&gModelRect);
}
```

- [ ] **Step 4: Build**

```bash
cd /Users/mattbaker/Development/clawssic/build
rm -f CMakeFiles/Clawssic.dir/src/ui.c.obj Clawssic.dsk Clawssic.xcoff Clawssic.pef
make Clawssic_APPL 2>&1 | tail -10
```

Expected: Linker error about `ui_set_info` being referenced from `clawssic.c`
(we delete the call in Task 6). All `ui.c` should compile clean otherwise.

- [ ] **Step 5: Commit**

```bash
cd /Users/mattbaker/Development/clawssic
git add src/ui.c
git commit -m "feat: popup menu click handling and new ui setters"
```

---

### Task 6: clawssic.c — folder scan + handlers + wiring

**Files:**
- Modify: `src/clawssic.c`

- [ ] **Step 1: Add global state for the prompts folder scan**

Edit `src/clawssic.c`. Near the other file-scope globals (`gSystemPrompt`,
etc.), add:

```c
#define kMaxPrompts 32
static char gPromptNames[kMaxPrompts][64];
static int  gPromptCount = 0;
```

- [ ] **Step 2: Add `scan_prompts_folder` function**

Add this function to `src/clawssic.c`, right after `load_system_prompt()`:

```c
static void scan_prompts_folder(void)
{
    FSSpec spec;
    CInfoPBRec pb;
    Str255 ppath, name;
    long dirID;
    short vRefNum;

    gPromptCount = 0;
    if (gConfig.prompts_folder[0] == '\0') return;

    size_t plen = strlen(gConfig.prompts_folder);
    if (plen > 255) return;
    ppath[0] = (unsigned char)plen;
    memcpy(&ppath[1], gConfig.prompts_folder, plen);

    if (FSMakeFSSpec(0, 0, ppath, &spec) != noErr) return;

    memset(&pb, 0, sizeof(pb));
    pb.dirInfo.ioNamePtr = spec.name;
    pb.dirInfo.ioVRefNum = spec.vRefNum;
    pb.dirInfo.ioDrDirID = spec.parID;
    pb.dirInfo.ioFDirIndex = 0;
    if (PBGetCatInfoSync(&pb) != noErr) return;
    if (!(pb.dirInfo.ioFlAttrib & 0x10)) return; /* not a directory */

    dirID = pb.dirInfo.ioDrDirID;
    vRefNum = spec.vRefNum;

    short index = 1;
    while (gPromptCount < kMaxPrompts) {
        memset(&pb, 0, sizeof(pb));
        pb.hFileInfo.ioNamePtr = name;
        pb.hFileInfo.ioVRefNum = vRefNum;
        pb.hFileInfo.ioDirID = dirID;
        pb.hFileInfo.ioFDirIndex = index;
        if (PBGetCatInfoSync(&pb) != noErr) break;

        /* Skip folders */
        if (pb.hFileInfo.ioFlAttrib & 0x10) { index++; continue; }

        int nlen = name[0];
        if (nlen > 63) nlen = 63;
        memcpy(gPromptNames[gPromptCount], &name[1], nlen);
        gPromptNames[gPromptCount][nlen] = '\0';
        gPromptCount++;
        index++;
    }

    /* Push to UI */
    {
        const char *ptrs[kMaxPrompts];
        for (int i = 0; i < gPromptCount; i++) ptrs[i] = gPromptNames[i];
        ui_set_prompt_list(ptrs, gPromptCount);
    }
}
```

- [ ] **Step 3: Add `load_prompt_by_name` function**

Add this function right after `scan_prompts_folder`:

```c
static void load_prompt_by_name(const char *name)
{
    if (gSystemPrompt) {
        DisposePtr(gSystemPrompt);
        gSystemPrompt = NULL;
    }
    if (!name) {
        ui_set_status("Prompt: None");
        return;
    }

    /* Build full path: prompts_folder + ':' + name */
    char path[512];
    size_t flen = strlen(gConfig.prompts_folder);
    size_t nlen = strlen(name);
    if (flen + 1 + nlen >= sizeof(path)) {
        ui_set_status("Prompt path too long");
        return;
    }
    memcpy(path, gConfig.prompts_folder, flen);
    path[flen] = ':';
    memcpy(path + flen + 1, name, nlen);
    path[flen + 1 + nlen] = '\0';

    FSSpec spec;
    Str255 ppath;
    size_t plen = strlen(path);
    if (plen > 255) return;
    ppath[0] = (unsigned char)plen;
    memcpy(&ppath[1], path, plen);

    if (FSMakeFSSpec(0, 0, ppath, &spec) != noErr) {
        ui_set_status("Prompt file not found");
        return;
    }

    short refNum;
    if (FSpOpenDF(&spec, fsRdPerm, &refNum) != noErr) {
        ui_set_status("Cannot open prompt file");
        return;
    }

    long fileSize;
    GetEOF(refNum, &fileSize);
    if (fileSize > 32 * 1024) fileSize = 32 * 1024;

    gSystemPrompt = (char *)NewPtrClear(fileSize + 1);
    if (!gSystemPrompt) {
        FSClose(refNum);
        ui_set_status("Prompt alloc failed");
        return;
    }

    long count = fileSize;
    if (FSRead(refNum, &count, gSystemPrompt) != noErr) {
        DisposePtr(gSystemPrompt);
        gSystemPrompt = NULL;
        FSClose(refNum);
        ui_set_status("Prompt read failed");
        return;
    }
    FSClose(refNum);
    gSystemPrompt[count] = '\0';

    /* CR → LF */
    for (long i = 0; i < count; i++) {
        if (gSystemPrompt[i] == '\r') gSystemPrompt[i] = '\n';
    }

    char s[128];
    snprintf(s, sizeof(s), "Prompt: %s (%ld bytes)", name, count);
    ui_set_status(s);
}
```

- [ ] **Step 4: Add handler callbacks**

Add these above `main()` (near `on_send_click`):

```c
static void on_prompt_picked(const char *name)
{
    load_prompt_by_name(name);
}

static void on_model_picked(const char *modelId)
{
    strncpy(gConfig.model, modelId, sizeof(gConfig.model) - 1);
    gConfig.model[sizeof(gConfig.model) - 1] = '\0';

    /* Update the conversation's model field so it appears in the next API request */
    strncpy(gConv.model, modelId, sizeof(gConv.model) - 1);
    gConv.model[sizeof(gConv.model) - 1] = '\0';

    char s[128];
    snprintf(s, sizeof(s), "Model: %s", modelId);
    ui_set_status(s);
}
```

- [ ] **Step 5: Wire up in `main()`**

In `main()`, find the line `ui_set_menu_handler(on_menu_action);` and
AFTER it, add:

```c
    ui_set_prompt_handler(on_prompt_picked);
    ui_set_model_handler(on_model_picked);
```

After `load_system_prompt();` in `main()`, add:

```c
    scan_prompts_folder();

    /* Match initial prompt: if system_prompt_file basename matches a
     * prompt filename in the folder, select it; else "None". */
    if (gConfig.system_prompt_file[0]) {
        const char *p = gConfig.system_prompt_file;
        const char *base = p;
        while (*p) {
            if (*p == ':') base = p + 1;
            p++;
        }
        ui_set_current_prompt(base);
    } else {
        ui_set_current_prompt(NULL);
    }

    ui_set_current_model(gConfig.model);
```

- [ ] **Step 6: Remove the old `ui_set_info` call**

Search `src/clawssic.c` for `ui_set_info(` and delete the call. There's
typically one in `update_info_bar()` — delete the whole `update_info_bar`
function and its declaration. Find all call sites (`new_conversation`,
`open_conversation`) and replace `update_info_bar();` with:

```c
    ui_set_conv_id(gConv.id);
```

Remove the forward declaration of `update_info_bar` at the top of the file too.

- [ ] **Step 7: Build**

```bash
cd /Users/mattbaker/Development/clawssic/build
rm -f CMakeFiles/Clawssic.dir/src/clawssic.c.obj Clawssic.dsk Clawssic.xcoff Clawssic.pef
make Clawssic_APPL 2>&1 | tail -10
```

Expected: clean build. If there are errors about `FSSpec` or `CInfoPBRec`,
ensure `<Files.h>` is already included at the top (it should be).

- [ ] **Step 8: Commit**

```bash
cd /Users/mattbaker/Development/clawssic
git add src/clawssic.c
git commit -m "feat: wire prompt/model dropdowns to folder scan + handlers"
```

---

### Task 7: Host tests green + emulator smoke test

**Files:**
- Verify only

- [ ] **Step 1: Run host tests**

```bash
cd /Users/mattbaker/Development/clawssic/tests/host && make clean && make test
```

Expected: all config + chat tests pass.

- [ ] **Step 2: Full clean build**

```bash
cd /Users/mattbaker/Development/clawssic/build
rm -rf CMakeFiles Clawssic.dsk Clawssic.xcoff Clawssic.pef Clawssic.bin
cmake ..
make Clawssic_APPL 2>&1 | tail -5
```

Expected: clean build, `Clawssic.dsk` and `Clawssic.bin` generated.

- [ ] **Step 3: Rebuild CD image**

```bash
cp /Users/mattbaker/Development/clawssic/build/Clawssic.bin /tmp/clawssic-cd/
hdiutil makehybrid -o /tmp/clawssic-cd.iso /tmp/clawssic-cd -hfs -iso -ov 2>&1 | tail -1
```

Expected: hybrid image created.

- [ ] **Step 4: Manual emulator test checklist**

Boot QEMU, copy over the new Clawssic.bin and decode with StuffIt, then:

1. Create `Macintosh HD:Clawssic:Prompts:` folder
2. Drop a few `.txt` files in it (e.g., copy the existing System Prompt as
   "AppleWorks" and make a stub "Finder Only" with trivial content)
3. Update `Clawssic Prefs` to add `prompts_folder=Macintosh HD:Clawssic:Prompts`
4. Launch Clawssic
5. Verify info bar shows: `[Prompt popup] [Model popup]   conv-id`
6. Click Prompt popup — should see "None", separator, then file names
7. Pick a prompt — status bar shows "Prompt: <name> (N bytes)"
8. Click Model popup — should see Haiku 4.5, Sonnet 4.6, Opus 4.6
9. Pick Opus — status bar shows "Model: claude-opus-4-6"
10. Send a message, verify the selected model is used (response from Opus
    is recognizably different; or check the saved request JSON on the
    shared image to confirm `"model": "claude-opus-4-6"`)

- [ ] **Step 5: Commit if any final fixes needed**

If smoke test revealed bugs, fix them in one commit with a descriptive
message. If everything worked, no final commit needed.

---

## Self-Review

**1. Spec coverage:**

| Spec requirement | Task |
|------------------|------|
| Info bar three-widget layout | Task 4 |
| Prompt popup with "None" + separator + folder items | Task 5 (`ui_set_prompt_list`) |
| Model popup with Haiku/Sonnet/Opus | Task 2 (MENU 132), Task 4 (popup), Task 5 (handler) |
| Conv id widget | Task 4 (layout), Task 5 (`ui_set_conv_id`) |
| `prompts_folder` prefs key | Task 1 |
| Backward compat with `system_prompt_file` | Task 6 (matching logic in main) |
| Folder scan via `PBGetCatInfoSync` | Task 6 |
| Prompt switch reloads into `gSystemPrompt` | Task 6 (`load_prompt_by_name`) |
| Model switch updates `gConfig.model` in-memory | Task 6 (`on_model_picked`) |
| Changes apply on next API call | By construction — `start_api_request` reads current globals |
| MENU 131 + 132 resources | Task 2 |
| `ui_set_prompt_handler`/`ui_set_model_handler`/etc. public API | Task 3 |

All covered.

**2. Placeholder scan:** No TBDs, TODOs, or "handle errors" stubs. Every step has concrete code.

**3. Type consistency:** `PromptHandler`/`ModelHandler` typedefs match between header (Task 3) and implementation (Tasks 4–5). `gPromptIndex` / `gModelIndex` used consistently. `kMaxPrompts` is defined in Task 6 where it's first used.
