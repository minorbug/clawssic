# Platinum Chat UI Design

## Goal

Rework Clawssic's UI to look like a native Mac OS 9 Platinum Appearance app with a modern LLM chat UX (Cursor-style layout). Replace the current flat TextEdit-based conversation pane with a custom-drawn message list supporting colored role labels, styled tool call pills, and basic markdown rendering.

## Architecture

The UI overhaul has two parts: (1) Platinum chrome for all window elements, and (2) a custom message renderer replacing TextEdit for the conversation pane. The layout changes from info-bar-on-top to dropdowns-on-bottom.

## Layout (top to bottom)

1. **Conversation pane** — white inset well, fills available space. Custom-drawn message list with scrollbar.
2. **Status bar** — single line, theme separator above, shows token counts / state.
3. **Input field** — TextEdit in a platinum inset well. Keeps TERecord for text editing (cursor, selection, clipboard).
4. **Bottom bar** — gradient header strip containing labeled dropdowns: "Prompt: [dropdown]  Model: [dropdown]  chat-NNN"

## Platinum Chrome Elements

All 6 elements from the brainstorm:

### 1. Inset text fields
Conversation pane and input field use the Platinum "well" look: `DrawThemeEditTextFrame` or manual 3D border (dark top-left: #666, light bottom-right: #DDD) with white interior. Background set via `SetThemeWindowBackground(kThemeBrushUtilityWindowBackgroundActive)`.

### 2. Gradient bottom bar
`DrawThemeWindowHeader` across the bottom bar rect. Contains the Prompt and Model dropdowns with labels.

### 3. Themed popup buttons
Prompt and Model dropdowns drawn with `DrawThemeButton(kThemePopupButton)` or manual platinum beveled rendering. Each has a text label before it ("Prompt:", "Model:") drawn in `kThemeSmallSystemFont` bold.

### 4. Theme separators
`DrawThemeSeparator` between conversation and status bar, between status bar and input field.

### 5. Platinum grey background
Already set via `SetThemeWindowBackground(kThemeBrushUtilityWindowBackgroundActive, true)`. `EraseRect` in update handler fills with themed background.

### 6. Focus ring
`DrawThemeFocusRect` around the active text area (input field). Only the input field gets a focus ring since the conversation pane is read-only and uses custom drawing.

## Custom Message List

Replaces `gConvTE` (TextEdit) for the conversation pane.

### Message storage

```c
typedef enum {
    kMsgUser,       /* User message */
    kMsgClaude,     /* Claude response */
    kMsgToolCall    /* Tool use notification */
} MsgRole;

typedef struct {
    MsgRole role;
    char   *text;       /* message text (MacRoman) */
    int     text_len;
    short   height;     /* cached drawn height in pixels */
} ChatMsg;

#define kMaxMessages 256
static ChatMsg  gMessages[kMaxMessages];
static int      gMessageCount = 0;
static short    gScrollOffset = 0;  /* pixels scrolled from top */
static short    gTotalHeight  = 0;  /* sum of all message heights */
```

### Drawing

Each message is drawn by `DrawMessage(ChatMsg *msg, short x, short y, short width)`:

- **User messages**: Role label "You" in bold Geneva 10, color {0, 0, 52428} (blue). Text below in Geneva 10 black.
- **Claude messages**: Role label "Claude" in bold Geneva 10, color {39321, 0, 26214} (purple). Text below with basic markdown rendering.
- **Tool calls**: Small grey inset rect, Geneva 9, color #555. Format: "⚙ tool_name" (gear character is MacRoman 0xE2 or similar, or just use plain text "[tool_name]").

Messages are separated by 8px vertical gap. No divider lines between messages.

### Basic Markdown

Parse Claude's response text for a practical subset:

- `**bold**` or `__bold__` → `TextFace(bold)` then `TextFace(0)` after
- `*italic*` or `_italic_` → `TextFace(italic)`
- `` `inline code` `` → switch to Monaco 9, draw text, switch back to Geneva 10
- Lines starting with `• `, `- `, or `* ` → indent 12px, draw bullet character (MacRoman 0xA5 = •)
- Everything else renders as plain text

No headings, links, tables, images, or fenced code blocks. Those render as plain text.

### Scrolling

- `gScrollOffset` tracks pixel offset from top
- Scrollbar (`gConvScroll`) maps to `gScrollOffset` range `[0, gTotalHeight - viewHeight]`
- Drawing clips to the conversation rect via `ClipRect`
- `ScrollToBottom` sets `gScrollOffset = max(0, gTotalHeight - viewHeight)`

### Text wrapping

Each message's text is wrapped to the available width. During height calculation and drawing, walk the text character by character using `CharWidth` to find line breaks. Cache the computed height in `msg->height` and invalidate when the window resizes.

## Input Field

Keeps TextEdit (`gInputTE`) — no change to input handling. Text editing (cursor, selection, copy/paste, keyboard) all work via TERecord as before. The input field gets a platinum inset frame drawn around it and a focus ring via `DrawThemeFocusRect`.

## Send Button

Stays as a standard `pushButProc` control. Appearance Manager automatically renders it with platinum styling since we called `RegisterAppearanceClient`.

## Files Changed

- **Modify: `src/ui.c`** — major rewrite of layout, drawing, and message management
- **Modify: `src/ui.h`** — update `ui_append_message` and `ui_append_tool_note` signatures if needed
- **No other files change** — clawssic.c calls the same public API

## What NOT to change

- Input field stays as TextEdit
- Scrollbar stays as standard `scrollBarProc` control (gets platinum look from Appearance Manager)
- Send button stays as `pushButProc`
- Menu bar untouched
- Event handling structure unchanged
- All public API signatures in ui.h stay compatible
