# Platinum Chat UI Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Rework Clawssic's UI to Platinum Appearance with custom-drawn chat message list, markdown rendering, and Cursor-style layout (dropdowns at bottom).

**Architecture:** Split the custom message renderer into `src/msglist.c`/`src/msglist.h` to keep ui.c focused on window/event management. ui.c handles layout, platinum chrome drawing, and delegates conversation rendering to msglist. Layout reorders: conversation (top) → status → input → bottom bar with labeled dropdowns.

**Tech Stack:** Mac Toolbox (QuickDraw, TextEdit, Appearance Manager), Retro68 GCC 12 PPC, C99.

---

### Task 1: Message List Data Structure (msglist.h / msglist.c)

**Files:**
- Create: `src/msglist.h`
- Create: `src/msglist.c`
- Modify: `CMakeLists.txt` — add msglist.c to sources

- [ ] **Step 1: Create `src/msglist.h`**

```c
#ifndef CLAWSSIC_MSGLIST_H
#define CLAWSSIC_MSGLIST_H

#include <Quickdraw.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    kMsgUser,
    kMsgClaude,
    kMsgToolCall
} MsgRole;

typedef struct {
    MsgRole role;
    char   *text;       /* MacRoman encoded */
    int     text_len;
    short   height;     /* cached pixel height, 0 = needs recalc */
} ChatMsg;

#define kMaxMessages 256

/* Add a message. text is copied. Returns 0 on success. */
int  msglist_add(MsgRole role, const char *text, int text_len);

/* Clear all messages. Frees text buffers. */
void msglist_clear(void);

/* Recalculate all message heights for given width. */
void msglist_layout(short width);

/* Get total pixel height of all messages. */
short msglist_total_height(void);

/* Draw visible messages into current port.
 * clip = the visible rect. scrollOffset = pixels scrolled from top. */
void msglist_draw(Rect clip, short scrollOffset);

/* Get message count. */
int  msglist_count(void);

#ifdef __cplusplus
}
#endif

#endif
```

- [ ] **Step 2: Create `src/msglist.c` with storage and add/clear**

```c
#include "msglist.h"

#include <Quickdraw.h>
#include <Fonts.h>
#include <Memory.h>
#include <string.h>
#include <stdlib.h>

/* ── Storage ── */

static ChatMsg gMessages[kMaxMessages];
static int     gMessageCount = 0;

/* ── Constants ── */

enum {
    kMsgGap       = 8,   /* vertical gap between messages */
    kLabelH       = 12,  /* role label height */
    kToolCallH    = 16,  /* tool call pill height */
    kLineH        = 12,  /* text line height */
    kBulletIndent = 12,  /* indent for bullet lines */
    kCodeFontSize = 9,
    kTextFontSize = 10
};

/* ── Add / Clear ── */

int msglist_add(MsgRole role, const char *text, int text_len)
{
    if (gMessageCount >= kMaxMessages) return -1;
    ChatMsg *m = &gMessages[gMessageCount];
    m->role = role;
    m->text = (char *)NewPtr(text_len + 1);
    if (!m->text) return -1;
    memcpy(m->text, text, (size_t)text_len);
    m->text[text_len] = '\0';
    m->text_len = text_len;
    m->height = 0; /* needs layout */
    gMessageCount++;
    return 0;
}

void msglist_clear(void)
{
    for (int i = 0; i < gMessageCount; i++) {
        if (gMessages[i].text) {
            DisposePtr(gMessages[i].text);
            gMessages[i].text = NULL;
        }
    }
    gMessageCount = 0;
}

int msglist_count(void)
{
    return gMessageCount;
}
```

- [ ] **Step 3: Add msglist.c to CMakeLists.txt**

In `CMakeLists.txt`, add `src/msglist.c` to the `add_application` source list, after `src/ui.c`:

```
add_application(Clawssic
    src/clawssic.c
    src/config.c
    src/chat.c
    src/http.c
    src/tool_files.c
    src/tool_applescript.c
    src/ui.c
    src/msglist.c
    src/clawssic.r
)
```

- [ ] **Step 4: Build to verify compilation**

Run: `cd build && cmake --build . --target Clawssic_APPL 2>&1 | tail -5`
Expected: builds clean (warnings OK, no errors)

- [ ] **Step 5: Commit**

```bash
git add src/msglist.h src/msglist.c CMakeLists.txt
git commit -m "feat: add message list data structure (msglist.h/c)"
```

---

### Task 2: Text Wrapping and Height Calculation

**Files:**
- Modify: `src/msglist.c`

- [ ] **Step 1: Add word-wrap width calculation helper**

Add to `msglist.c` after the constants:

```c
/* Count wrapped lines for text at given font/size within width.
 * Sets port font temporarily. Returns line count. */
static short count_wrapped_lines(const char *text, int len, short width,
                                  short fontID, short fontSize)
{
    short savedFont = qd.thePort->txFont;
    short savedSize = qd.thePort->txSize;
    TextFont(fontID);
    TextSize(fontSize);

    short lines = 1;
    short lineW = 0;
    const char *p = text;
    const char *end = text + len;

    while (p < end) {
        if (*p == '\r' || *p == '\n') {
            lines++;
            lineW = 0;
            p++;
            continue;
        }
        short cw = CharWidth(*p);
        if (lineW + cw > width && lineW > 0) {
            /* Word wrap: back up to last space if possible */
            lines++;
            lineW = cw;
        } else {
            lineW += cw;
        }
        p++;
    }

    TextFont(savedFont);
    TextSize(savedSize);
    return lines;
}
```

- [ ] **Step 2: Implement `msglist_layout`**

Add to `msglist.c`:

```c
void msglist_layout(short width)
{
    short textW = width - 8; /* 4px padding each side */

    for (int i = 0; i < gMessageCount; i++) {
        ChatMsg *m = &gMessages[i];

        if (m->role == kMsgToolCall) {
            m->height = kToolCallH + kMsgGap;
        } else {
            /* Role label + wrapped text */
            short lines = count_wrapped_lines(m->text, m->text_len,
                                               textW, kFontIDGeneva,
                                               kTextFontSize);
            m->height = kLabelH + (lines * kLineH) + kMsgGap;
        }
    }
}

short msglist_total_height(void)
{
    short total = 0;
    for (int i = 0; i < gMessageCount; i++) {
        total += gMessages[i].height;
    }
    return total;
}
```

- [ ] **Step 3: Build to verify**

Run: `cd build && cmake --build . --target Clawssic_APPL 2>&1 | tail -5`
Expected: builds clean

- [ ] **Step 4: Commit**

```bash
git add src/msglist.c
git commit -m "feat: text wrapping and height calculation for message list"
```

---

### Task 3: Message Drawing with Role Labels and Markdown

**Files:**
- Modify: `src/msglist.c`

- [ ] **Step 1: Add markdown text drawing helper**

Add to `msglist.c`:

```c
/* Draw text with basic markdown: **bold**, *italic*, `code`, bullet lines.
 * Draws at current pen position, wrapping within width.
 * Returns total pixel height drawn. */
static short draw_markdown_text(const char *text, int len,
                                 short left, short top, short width)
{
    short x = left;
    short y = top + kLineH; /* baseline */
    const char *p = text;
    const char *end = text + len;
    short lineW = 0;

    TextFont(kFontIDGeneva);
    TextSize(kTextFontSize);
    TextFace(0); /* plain */

    while (p < end) {
        /* Check for line break */
        if (*p == '\r' || *p == '\n') {
            y += kLineH;
            x = left;
            lineW = 0;
            p++;
            /* Check if next line is a bullet */
            if (p < end && ((*p == '\xA5' /* bullet */ ) ||
                (*p == '-' && p + 1 < end && *(p+1) == ' ') ||
                (*p == '*' && p + 1 < end && *(p+1) == ' '))) {
                x = left + kBulletIndent;
                lineW = 0;
                MoveTo(left + 2, y);
                DrawChar('\xA5'); /* MacRoman bullet */
                if (*p == '-' || *p == '*') p += 2; /* skip "- " or "* " */
                else p++; /* skip bullet char */
                if (p < end && *p == ' ') p++; /* skip space after bullet */
            }
            continue;
        }

        /* Check for **bold** */
        if (*p == '*' && p + 1 < end && *(p+1) == '*') {
            p += 2;
            TextFace(bold);
            while (p < end && !(*p == '*' && p + 1 < end && *(p+1) == '*')) {
                if (*p == '\r' || *p == '\n') break;
                short cw = CharWidth(*p);
                if (lineW + cw > width) {
                    y += kLineH;
                    x = left;
                    lineW = 0;
                }
                MoveTo(x, y);
                DrawChar(*p);
                x += cw;
                lineW += cw;
                p++;
            }
            if (p < end && *p == '*') p += 2; /* skip closing ** */
            TextFace(0);
            continue;
        }

        /* Check for *italic* (single asterisk, not double) */
        if (*p == '*' && p + 1 < end && *(p+1) != '*' && *(p+1) != ' ') {
            p++;
            TextFace(italic);
            while (p < end && *p != '*' && *p != '\r' && *p != '\n') {
                short cw = CharWidth(*p);
                if (lineW + cw > width) {
                    y += kLineH;
                    x = left;
                    lineW = 0;
                }
                MoveTo(x, y);
                DrawChar(*p);
                x += cw;
                lineW += cw;
                p++;
            }
            if (p < end && *p == '*') p++;
            TextFace(0);
            continue;
        }

        /* Check for `inline code` */
        if (*p == '`') {
            p++;
            TextFont(kFontIDMonaco);
            TextSize(kCodeFontSize);
            while (p < end && *p != '`' && *p != '\r' && *p != '\n') {
                short cw = CharWidth(*p);
                if (lineW + cw > width) {
                    y += kLineH;
                    x = left;
                    lineW = 0;
                }
                MoveTo(x, y);
                DrawChar(*p);
                x += cw;
                lineW += cw;
                p++;
            }
            if (p < end && *p == '`') p++;
            TextFont(kFontIDGeneva);
            TextSize(kTextFontSize);
            continue;
        }

        /* Plain character */
        short cw = CharWidth(*p);
        if (lineW + cw > width && lineW > 0) {
            y += kLineH;
            x = left;
            lineW = 0;
        }
        MoveTo(x, y);
        DrawChar(*p);
        x += cw;
        lineW += cw;
        p++;
    }

    TextFace(0);
    return (short)(y - top + 2); /* total height used */
}
```

- [ ] **Step 2: Add DrawMessage and msglist_draw**

Add to `msglist.c`:

```c
/* Role label colors */
static void SetUserColor(void)
{
    RGBColor c = {0, 0, 52428}; /* blue */
    RGBForeColor(&c);
}

static void SetClaudeColor(void)
{
    RGBColor c = {39321, 0, 26214}; /* purple */
    RGBForeColor(&c);
}

static void SetToolColor(void)
{
    RGBColor c = {21845, 21845, 21845}; /* grey */
    RGBForeColor(&c);
}

static void SetBlack(void)
{
    RGBColor c = {0, 0, 0};
    RGBForeColor(&c);
}

static void DrawMessage(ChatMsg *m, short left, short top, short width)
{
    short y = top;

    if (m->role == kMsgToolCall) {
        /* Grey inset pill */
        Rect pill;
        SetRect(&pill, left, y, left + width, y + kToolCallH);
        RGBColor fillC = {61166, 61166, 61166}; /* light grey */
        RGBForeColor(&fillC);
        PaintRect(&pill);
        /* Inset border */
        RGBColor borderC = {48059, 48059, 48059};
        RGBForeColor(&borderC);
        FrameRect(&pill);
        /* Text */
        SetToolColor();
        TextFont(kFontIDGeneva);
        TextSize(9);
        MoveTo(left + 4, y + 11);
        /* Draw tool name */
        {
            const char *p = m->text;
            while (*p) { DrawChar(*p); p++; }
        }
        SetBlack();
        return;
    }

    /* Role label */
    TextFont(kFontIDGeneva);
    TextSize(kTextFontSize);
    TextFace(bold);
    if (m->role == kMsgUser) {
        SetUserColor();
        MoveTo(left, y + kLineH);
        DrawString("\pYou");
    } else {
        SetClaudeColor();
        MoveTo(left, y + kLineH);
        DrawString("\pClaude");
    }
    TextFace(0);
    SetBlack();

    y += kLabelH;

    /* Message text with markdown */
    draw_markdown_text(m->text, m->text_len, left, y, width);
}

void msglist_draw(Rect clip, short scrollOffset)
{
    RgnHandle saveClip = NewRgn();
    GetClip(saveClip);

    Rect clipRect = clip;
    ClipRect(&clipRect);

    /* White background */
    RGBColor white = {65535, 65535, 65535};
    RGBBackColor(&white);
    EraseRect(&clip);

    short y = clip.top - scrollOffset;
    short contentW = clip.right - clip.left - 8; /* 4px padding each side */
    short left = clip.left + 4;

    for (int i = 0; i < gMessageCount; i++) {
        ChatMsg *m = &gMessages[i];
        short msgBottom = y + m->height;

        /* Skip if entirely above visible area */
        if (msgBottom <= clip.top) {
            y = msgBottom;
            continue;
        }
        /* Stop if entirely below visible area */
        if (y >= clip.bottom) break;

        DrawMessage(m, left, y, contentW);
        y = msgBottom;
    }

    /* Restore background and clip */
    RGBColor grey = {56797, 56797, 56797};
    RGBBackColor(&grey);
    SetClip(saveClip);
    DisposeRgn(saveClip);
}
```

- [ ] **Step 3: Build to verify**

Run: `cd build && cmake --build . --target Clawssic_APPL 2>&1 | tail -5`
Expected: builds clean

- [ ] **Step 4: Commit**

```bash
git add src/msglist.c
git commit -m "feat: message drawing with role labels and markdown"
```

---

### Task 4: Rework Layout — Bottom Bar with Labels

**Files:**
- Modify: `src/ui.c`

- [ ] **Step 1: Add new layout rects and rewrite ComputeLayout**

In `ui.c`, add a new rect for the bottom bar and rewrite `ComputeLayout` to put dropdowns at the bottom:

Replace the existing `ComputeLayout` function with:

```c
static Rect gBottomBarRect;  /* gradient bar at bottom */

static void ComputeLayout(void)
{
    short w = kWinWidth;
    short h = kWinHeight;

    /* Bottom bar (dropdowns): 22px at very bottom */
    short bbH = 22;
    SetRect(&gBottomBarRect, 0, h - bbH, w, h);

    /* Input field + Send button: above bottom bar */
    short inputTop = h - bbH - kRowGap - kInputH;
    short sendLeft = w - kPad - kButtonW;
    SetRect(&gInputRect, kPad, inputTop, sendLeft - kRowGap, inputTop + kInputH);
    SetRect(&gSendRect, sendLeft, inputTop, sendLeft + kButtonW, inputTop + kButtonH);

    /* Status line: above input */
    short statusTop = inputTop - kRowGap - kStatusH;
    SetRect(&gStatusRect, kPad, statusTop, w - kPad, statusTop + kStatusH);

    /* Conversation pane: fills remaining space at top */
    SetRect(&gConvRect, kPad, kPad, w - kPad, statusTop - kRowGap);
    gConvViewRect = gConvRect;
    gConvViewRect.right -= kScrollW;

    /* Popup rects inside bottom bar */
    {
        short y = gBottomBarRect.top + 3;
        short x = kPad;
        short labelW = 42; /* "Prompt:" */
        short promptW = 140;
        short modelLabelW = 42; /* "Model:" */
        short modelW = 100;
        short gap = 4;

        /* Prompt label drawn at (x, y) — no rect needed */
        x += labelW + gap;
        SetRect(&gPromptRect, x, y, x + promptW, y + 16);
        x = gPromptRect.right + gap + gap;

        /* Model label */
        x += modelLabelW + gap;
        SetRect(&gModelRect, x, y, x + modelW, y + 16);

        /* Conv ID: right-aligned */
        SetRect(&gConvIDRect, gModelRect.right + gap, y, w - kPad, y + 16);
    }
}
```

- [ ] **Step 2: Build to verify layout compiles**

Run: `cd build && cmake --build . --target Clawssic_APPL 2>&1 | tail -5`
Expected: builds clean

- [ ] **Step 3: Commit**

```bash
git add src/ui.c
git commit -m "feat: rework layout — dropdowns at bottom, conversation fills top"
```

---

### Task 5: Platinum Chrome Drawing

**Files:**
- Modify: `src/ui.c`

- [ ] **Step 1: Rewrite DrawChrome with Appearance Manager calls**

Replace the existing `DrawChrome`, `DrawPopup`, and `DrawPascalStr` functions:

```c
static void DrawPascalStr(short x, short y, const char *text)
{
    Str255 p;
    size_t n = strlen(text);
    if (n > 255) n = 255;
    p[0] = (unsigned char)n;
    memcpy(&p[1], text, n);
    MoveTo(x, y);
    DrawString(p);
}

static void DrawInsetFrame(const Rect *r)
{
    DrawThemeEditTextFrame(r, kThemeStateActive);
}

static void DrawPopup(const Rect *r, MenuHandle mh, short itemIndex)
{
    /* Draw themed popup button */
    ThemeButtonDrawInfo info;
    info.state = kThemeStateActive;
    info.value = kThemeButtonOn;
    info.adornment = kThemeAdornmentNone;
    DrawThemeButton(r, kThemePopupButton, &info, NULL, NULL, NULL, 0);

    /* Draw selected item text inside */
    Str255 itemText;
    itemText[0] = 0;
    if (mh) GetMenuItemText(mh, itemIndex, itemText);
    MoveTo(r->left + 16, r->bottom - 4);
    TextFont(kFontIDGeneva);
    TextSize(kTextFontSize);
    DrawString(itemText);
}

static void DrawChrome(void)
{
    /* Bottom bar: gradient header */
    DrawThemeWindowHeader(&gBottomBarRect, kThemeStateActive);

    /* Dropdown labels */
    TextFont(kFontIDGeneva);
    TextSize(kTextFontSize);
    TextFace(bold);
    {
        RGBColor labelC = {21845, 21845, 21845};
        RGBForeColor(&labelC);
    }
    MoveTo(kPad, gBottomBarRect.top + 14);
    DrawString("\pPrompt:");
    MoveTo(gPromptRect.right + 8, gBottomBarRect.top + 14);
    DrawString("\pModel:");
    TextFace(0);
    {
        RGBColor black = {0, 0, 0};
        RGBForeColor(&black);
    }

    /* Popup buttons */
    DrawPopup(&gPromptRect, gPromptMenu, gPromptIndex);
    DrawPopup(&gModelRect,  gModelMenu,  gModelIndex);

    /* Conversation ID */
    {
        RGBColor grey = {32768, 32768, 32768};
        RGBForeColor(&grey);
        DrawPascalStr(gConvIDRect.left, gConvIDRect.bottom - 4, gConvIDText);
        RGBColor black = {0, 0, 0};
        RGBForeColor(&black);
    }

    /* Separator above status */
    {
        Rect sep;
        SetRect(&sep, gStatusRect.left, gStatusRect.top - 2,
                gStatusRect.right, gStatusRect.top);
        DrawThemeSeparator(&sep, kThemeStateActive);
    }

    /* Conversation frame — inset well */
    DrawInsetFrame(&gConvRect);

    /* Draw conversation messages (custom) */
    {
        Rect convInner = gConvViewRect;
        InsetRect(&convInner, 2, 2);
        msglist_draw(convInner, gScrollOffset);
    }

    /* Status line */
    DrawPascalStr(gStatusRect.left, gStatusRect.bottom - 4, gStatusText);

    /* Input frame — inset well + focus ring */
    DrawInsetFrame(&gInputRect);
    if (gFocusedTE == gInputTE) {
        Rect focusR = gInputRect;
        InsetRect(&focusR, -3, -3);
        DrawThemeFocusRect(&focusR, true);
    }
    if (gInputTE) TEUpdate(&(*gInputTE)->viewRect, gInputTE);

    DrawControls(gWindow);
}
```

- [ ] **Step 2: Add `#include "msglist.h"` at top of ui.c, add `gScrollOffset` variable**

Add after the other includes:
```c
#include "msglist.h"
```

Add to file-scope state section (near other static variables):
```c
static short gScrollOffset = 0;
```

- [ ] **Step 3: Build to verify**

Run: `cd build && cmake --build . --target Clawssic_APPL 2>&1 | tail -5`
Expected: builds clean (may have warnings about unused gConvTE, that's fine for now)

- [ ] **Step 4: Commit**

```bash
git add src/ui.c
git commit -m "feat: platinum chrome drawing with Appearance Manager"
```

---

### Task 6: Wire Message List to Public API

**Files:**
- Modify: `src/ui.c`

- [ ] **Step 1: Replace TextEdit conversation functions with msglist calls**

Replace the bodies of `ui_append_message`, `ui_append_tool_note`, `ui_clear_conversation`:

```c
void ui_append_message(const char *role_prefix, const char *text)
{
    /* Determine role from prefix */
    MsgRole role = kMsgUser;
    if (role_prefix[0] == 'C') role = kMsgClaude; /* "Claude: " */

    /* Convert LF to CR in text */
    char buf[8192];
    int pos = 0;
    size_t tlen = strlen(text);
    if (tlen > sizeof(buf) - 1) tlen = sizeof(buf) - 1;
    for (size_t i = 0; i < tlen; i++) {
        buf[pos++] = (text[i] == '\n') ? '\r' : text[i];
    }
    buf[pos] = '\0';

    msglist_add(role, buf, pos);
    msglist_layout(gConvViewRect.right - gConvViewRect.left - 4);

    /* Scroll to bottom */
    short viewH = gConvViewRect.bottom - gConvViewRect.top - 4;
    short totalH = msglist_total_height();
    gScrollOffset = totalH > viewH ? totalH - viewH : 0;

    /* Update scrollbar */
    if (gConvScroll) {
        short maxScroll = totalH > viewH ? totalH - viewH : 0;
        SetControlMaximum(gConvScroll, maxScroll);
        SetControlValue(gConvScroll, gScrollOffset);
    }

    InvalRect(&gConvRect);
}

void ui_append_tool_note(const char *name, const char *input_summary)
{
    (void)input_summary;
    msglist_add(kMsgToolCall, name, (int)strlen(name));
    msglist_layout(gConvViewRect.right - gConvViewRect.left - 4);

    short viewH = gConvViewRect.bottom - gConvViewRect.top - 4;
    short totalH = msglist_total_height();
    gScrollOffset = totalH > viewH ? totalH - viewH : 0;

    if (gConvScroll) {
        short maxScroll = totalH > viewH ? totalH - viewH : 0;
        SetControlMaximum(gConvScroll, maxScroll);
        SetControlValue(gConvScroll, gScrollOffset);
    }

    InvalRect(&gConvRect);
}

void ui_clear_conversation(void)
{
    msglist_clear();
    gScrollOffset = 0;
    if (gConvScroll) {
        SetControlMaximum(gConvScroll, 0);
        SetControlValue(gConvScroll, 0);
    }
    InvalRect(&gConvRect);
}
```

- [ ] **Step 2: Update scrollbar action proc for pixel-based scrolling**

Replace `ScrollActionProc` and `ScrollToBottom`:

```c
static pascal void ScrollActionProc(ControlHandle c, short part)
{
    if (c != gConvScroll) return;
    short delta = 0;
    short pageH = gConvViewRect.bottom - gConvViewRect.top - 4;
    switch (part) {
    case kControlUpButtonPart:   delta = -kLineH; break;
    case kControlDownButtonPart: delta =  kLineH; break;
    case kControlPageUpPart:     delta = -(pageH > kLineH ? pageH - kLineH : kLineH); break;
    case kControlPageDownPart:   delta =  (pageH > kLineH ? pageH - kLineH : kLineH); break;
    default: return;
    }
    short maxScroll = GetControlMaximum(c);
    short newVal = GetControlValue(c) + delta;
    if (newVal < 0) newVal = 0;
    if (newVal > maxScroll) newVal = maxScroll;
    SetControlValue(c, newVal);
    gScrollOffset = newVal;
    InvalRect(&gConvRect);
}

/* kLineH is defined in msglist.c but we need it here too */
#define kLineH 12
```

- [ ] **Step 3: Remove old TextEdit conversation pane setup from ui_init**

In `ui_init`, remove the block that creates `gConvTE`:

```c
    /* OLD: Remove this block */
    /* Conversation pane — read-only scrolling TE */
    {
        Rect view = gConvViewRect;
        InsetRect(&view, 3, 2);
        Rect dest = view;
        gConvTE = TENew(&dest, &view);
    }
```

Also remove the `gConvTE` variable declaration, `TEDispose(gConvTE)` from `ui_dispose`, and the click-in-conversation TEClick handling from `ui_handle_event` (the conversation pane is no longer clickable for text selection — it's custom drawn).

Keep `gInputTE` and all input field TextEdit code unchanged.

- [ ] **Step 4: Build and verify**

Run: `cd build && cmake --build . --target Clawssic_APPL 2>&1 | tail -5`
Expected: builds clean

- [ ] **Step 5: Commit**

```bash
git add src/ui.c
git commit -m "feat: wire message list to public API, remove conversation TextEdit"
```

---

### Task 7: Build, Deploy, and Test

**Files:**
- No new files

- [ ] **Step 1: Full clean build**

Run: `cd build && cmake --build . --target Clawssic_APPL 2>&1 | tail -10`
Expected: builds clean

- [ ] **Step 2: Deploy to VM**

Follow deploy workflow:
1. Kill QEMU
2. `qemu-img convert -O raw` qcow2 to `/tmp/macos9.raw`
3. `hdiutil attach -imagekey diskimage-class=CRawDiskImage /tmp/macos9.raw`
4. Copy `build/Clawssic.bin` to `/Volumes/Macintosh HD 1/Clawssic/Clawssic.bin`
5. Detach, convert back to qcow2, remove raw
6. Relaunch QEMU

- [ ] **Step 3: Test in VM**

Verify:
- Window has platinum grey background (not white)
- Bottom bar has gradient with "Prompt:" and "Model:" labels
- Conversation area has inset well frame
- Input field has inset well frame + focus ring
- Send button has platinum styling
- Separators between conversation and status bar
- Type a message and send — verify role labels appear in color
- Tool calls appear as grey pills
- Scrollbar works for long conversations
- Dropdowns work (prompt + model selection)

- [ ] **Step 4: Commit any fixups**

```bash
git add -A
git commit -m "fix: platinum UI adjustments from testing"
```
