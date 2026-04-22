/*
 * ui.c — Window, controls, and event dispatch for Clawssic.
 */

#include "ui.h"
#include "msglist.h"

#include <Quickdraw.h>
#include <Fonts.h>
#include <Windows.h>
#include <Controls.h>
#include <ControlDefinitions.h>
#include <TextEdit.h>
#include <Scrap.h>
#include <Menus.h>
#include <ToolUtils.h>
#include <Appearance.h>
#include <MacWindows.h>
#include <string.h>
#include <stdio.h>

/* ── Layout constants ── */
enum {
    kWinLeft    = 20,
    kWinTop     = 40,
    kWinWidth   = 480,
    kWinHeight  = 360,

    kPad        = 8,
    kInfoH      = 16,
    kStatusH    = 16,
    kInputH     = 48,
    kButtonW    = 60,
    kButtonH    = 20,
    kScrollW    = 15,
    kRowGap     = 4,
    kTextFontSize = 10
};

#define kLineH 12

/* ── File-scope state ── */
static WindowPtr       gWindow          = NULL;

static Rect            gPromptRect;        /* Prompt popup */
static Rect            gModelRect;         /* Model popup */
static Rect            gConvIDRect;        /* Conversation id label */
static Rect            gBottomBarRect;     /* gradient bar at bottom */
static MenuHandle      gPromptMenu        = NULL;
static MenuHandle      gModelMenu         = NULL;
static short           gPromptIndex       = 1;   /* 1 = "None" */
static short           gModelIndex        = 2;   /* 2 = Sonnet default */
static PromptHandler   gPromptHandler     = NULL;
static ModelHandler    gModelHandler      = NULL;
static char            gConvIDText[64]    = "";
static Rect            gConvRect;        /* includes scrollbar column */
static Rect            gConvViewRect;    /* minus scrollbar */
static Rect            gStatusRect;
static Rect            gInputRect;
static Rect            gSendRect;

static TEHandle        gInputTE         = NULL;
static TEHandle        gFocusedTE       = NULL;

static ControlHandle   gSendBtn         = NULL;
static ControlHandle   gConvScroll      = NULL;
static ControlActionUPP gScrollActionUPP = NULL;

static SendHandler     gSendHandler     = NULL;
static MenuHandler     gMenuHandler     = NULL;

static MenuHandle      gAppleMenu       = NULL;
static MenuHandle      gFileMenu        = NULL;
static MenuHandle      gEditMenu        = NULL;

static char            gStatusText[256] = "Idle";

static short           gScrollOffset    = 0;

/* ── Forward declarations ── */
static void ComputeLayout(void);
static void DrawChrome(void);
static pascal void ScrollActionProc(ControlHandle c, short part);

static void focus_set(TEHandle te)
{
    if (gFocusedTE == te) return;
    if (gFocusedTE) TEDeactivate(gFocusedTE);
    gFocusedTE = te;
    if (gFocusedTE) TEActivate(gFocusedTE);
}

/* ── Public API ── */

void ui_init(void)
{
    RegisterAppearanceClient();
    InitFloatingWindows();

    gAppleMenu = GetMenu(128);
    if (gAppleMenu) {
        AppendResMenu(gAppleMenu, 'DRVR');
        InsertMenu(gAppleMenu, 0);
    }
    gFileMenu = GetMenu(129);
    if (gFileMenu) InsertMenu(gFileMenu, 0);
    gEditMenu = GetMenu(130);
    if (gEditMenu) InsertMenu(gEditMenu, 0);
    gPromptMenu = GetMenu(131);
    if (gPromptMenu) InsertMenu(gPromptMenu, -1);
    gModelMenu  = GetMenu(132);
    if (gModelMenu)  InsertMenu(gModelMenu, -1);
    DrawMenuBar();

    Rect bounds;
    SetRect(&bounds, kWinLeft, kWinTop,
            kWinLeft + kWinWidth, kWinTop + kWinHeight);

    {
        OSStatus werr = CreateNewWindow(
            kFloatingWindowClass,
            kWindowCloseBoxAttribute | kWindowCollapseBoxAttribute,
            &bounds, &gWindow);
        if (werr != noErr || gWindow == NULL) return;
    }
    SetWTitle(gWindow, "\pClawssic");
    SetThemeWindowBackground(gWindow, kThemeBrushUtilityWindowBackgroundActive, true);
    ShowWindow(gWindow);
    SetPort(gWindow);
    UseThemeFont(kThemeSmallSystemFont, smSystemScript);

    ComputeLayout();

    /* Send button */
    gSendBtn = NewControl(gWindow, &gSendRect, "\pSend",
                          true, 0, 0, 1, pushButProc, 0);

    /* Scrollbar */
    {
        Rect sb;
        sb.top    = gConvRect.top;
        sb.bottom = gConvRect.bottom;
        sb.right  = gConvRect.right + 1;
        sb.left   = sb.right - (kScrollW + 1);
        gConvScroll = NewControl(gWindow, &sb, "\p",
                                 true, 0, 0, 0,
                                 scrollBarProc, 0);
    }
    gScrollActionUPP = NewControlActionUPP(ScrollActionProc);

    /* Input field */
    {
        Rect view = gInputRect;
        InsetRect(&view, 3, 2);
        Rect dest = view;
        gInputTE = TENew(&dest, &view);
        TEAutoView(true, gInputTE);
    }

    focus_set(gInputTE);
}

void ui_dispose(void)
{
    if (gInputTE)  { TEDispose(gInputTE);  gInputTE  = NULL; }
    if (gSendBtn)  { DisposeControl(gSendBtn); gSendBtn = NULL; }
    if (gConvScroll) {
        DisposeControl(gConvScroll);
        gConvScroll = NULL;
    }
    if (gScrollActionUPP) {
        DisposeControlActionUPP(gScrollActionUPP);
        gScrollActionUPP = NULL;
    }
    if (gEditMenu)  { DeleteMenu(130); DisposeMenu(gEditMenu);  gEditMenu  = NULL; }
    if (gPromptMenu) { DeleteMenu(131); DisposeMenu(gPromptMenu); gPromptMenu = NULL; }
    if (gModelMenu)  { DeleteMenu(132); DisposeMenu(gModelMenu);  gModelMenu  = NULL; }
    if (gFileMenu)  { DeleteMenu(129); DisposeMenu(gFileMenu);  gFileMenu  = NULL; }
    if (gAppleMenu) { DeleteMenu(128); DisposeMenu(gAppleMenu); gAppleMenu = NULL; }
    if (gWindow) {
        DisposeWindow(gWindow);
        gWindow = NULL;
    }
    UnregisterAppearanceClient();
}

void ui_handle_event(const EventRecord *event)
{
    switch (event->what) {
    case updateEvt:
        if ((WindowPtr)event->message == gWindow) {
            SetPort(gWindow);
            BeginUpdate(gWindow);
            /* Re-apply themed background before erase so EraseRect
             * uses the platinum grey, not default white */
            SetThemeWindowBackground(gWindow,
                kThemeBrushUtilityWindowBackgroundActive, false);
            EraseRect(&gWindow->portRect);
            DrawChrome();
            EndUpdate(gWindow);
        }
        break;

    case mouseDown: {
        WindowPtr which;
        short part = FindWindow(event->where, &which);
        if (part == inMenuBar) {
            long choice = MenuSelect(event->where);
            int result = ui_handle_menu(choice);
            HiliteMenu(0);
            if (result == 1) {
                extern int gQuit;
                gQuit = 1;
            } else if (result > 1 && gMenuHandler) {
                gMenuHandler(result);
            }
            break;
        }
        if (which != gWindow) break;
        if (part == inDrag) {
            Rect screen = (*GetGrayRgn())->rgnBBox;
            DragWindow(gWindow, event->where, &screen);
            break;
        }
        if (part != inContent) break;

        SetPort(gWindow);
        Point local = event->where;
        GlobalToLocal(&local);

        /* Send button */
        if (gSendBtn) {
            ControlHandle ctl = NULL;
            short cpart = FindControl(local, gWindow, &ctl);
            if (cpart && ctl == gSendBtn) {
                if (TrackControl(ctl, local, NULL) == kControlButtonPart &&
                    gSendHandler) {
                    gSendHandler();
                }
                break;
            }
        }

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

        /* Conversation scrollbar */
        if (gConvScroll) {
            ControlHandle ctl = NULL;
            short cpart = FindControl(local, gWindow, &ctl);
            if (cpart && ctl == gConvScroll) {
                if (cpart == kControlIndicatorPart) {
                    short before = GetControlValue(ctl);
                    TrackControl(ctl, local, NULL);
                    short after = GetControlValue(ctl);
                    if (after != before) {
                        gScrollOffset = after;
                        InvalRect(&gConvRect);
                    }
                } else {
                    TrackControl(ctl, local, gScrollActionUPP);
                }
                break;
            }
        }

        /* Click in input TE */
        if (gInputTE && PtInRect(local, &(*gInputTE)->viewRect)) {
            focus_set(gInputTE);
            TEClick(local, (event->modifiers & shiftKey) != 0, gInputTE);
        }
        break;
    }

    case keyDown:
    case autoKey: {
        char c = (char)(event->message & charCodeMask);
        if (event->modifiers & cmdKey) {
            long choice = MenuKey(c);
            if (HiWord(choice) != 0) {
                int result = ui_handle_menu(choice);
                HiliteMenu(0);
                if (result == 1) {
                    extern int gQuit;
                    gQuit = 1;
                } else if (result > 1 && gMenuHandler) {
                    gMenuHandler(result);
                }
                break;
            }
        }
        /* Enter or Return in input field triggers send */
        if ((c == 0x0D || c == 0x03) && gFocusedTE == gInputTE) {
            if (gSendHandler) gSendHandler();
            break;
        }
        if (gFocusedTE == gInputTE) {
            TEKey(c, gFocusedTE);
            TESelView(gFocusedTE);
        }
        break;
    }

    case activateEvt: {
        int active = (event->modifiers & activeFlag) != 0;
        if (gFocusedTE) {
            if (active) TEActivate(gFocusedTE);
            else        TEDeactivate(gFocusedTE);
        }
        break;
    }

    case osEvt: {
        unsigned char evtType = (unsigned char)((event->message >> 24) & 0xFF);
        if (evtType == suspendResumeMessage) {
            if (event->message & resumeFlag) {
                ShowFloatingWindows();
                if (gFocusedTE) TEActivate(gFocusedTE);
            } else {
                HideFloatingWindows();
                if (gFocusedTE) TEDeactivate(gFocusedTE);
            }
        }
        break;
    }

    default:
        break;
    }

    if (gInputTE) TEIdle(gInputTE);
}

/* ── Layout ── */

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

/* ── Drawing ── */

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

/* ── Scrollbar ── */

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

/* ── Public setters ── */

void ui_set_send_handler(SendHandler handler) { gSendHandler = handler; }

void ui_set_menu_handler(MenuHandler handler) { gMenuHandler = handler; }

void ui_set_send_enabled(int enabled)
{
    if (gSendBtn) HiliteControl(gSendBtn, enabled ? 0 : 255);
}

int ui_get_input(char *buf, size_t cap)
{
    if (!gInputTE) return -1;
    CharsHandle h = TEGetText(gInputTE);
    if (!h) return -1;
    long n = (*gInputTE)->teLength;
    if ((size_t)(n + 1) > cap) return -1;
    HLock((Handle)h);
    memcpy(buf, *h, (size_t)n);
    HUnlock((Handle)h);
    buf[n] = '\0';
    return (int)n;
}

void ui_clear_input(void)
{
    if (!gInputTE) return;
    TESetText("", 0, gInputTE);
    InvalRect(&gInputRect);
}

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
    /* Build "tool_name: summary" for display */
    char display[192];
    int n;
    if (input_summary && input_summary[0]) {
        n = snprintf(display, sizeof(display), "%s: %s", name, input_summary);
    } else {
        n = snprintf(display, sizeof(display), "%s", name);
    }
    if (n < 0) n = 0;
    if (n >= (int)sizeof(display)) n = (int)sizeof(display) - 1;
    msglist_add(kMsgToolCall, display, n);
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

void ui_set_status(const char *text)
{
    size_t n = strlen(text);
    if (n >= sizeof(gStatusText)) n = sizeof(gStatusText) - 1;
    memcpy(gStatusText, text, n);
    gStatusText[n] = '\0';
    InvalRect(&gStatusRect);
}


int ui_handle_menu(long menuChoice)
{
    short menuID = HiWord(menuChoice);
    short item   = LoWord(menuChoice);

    switch (menuID) {
    case 129: /* File */
        switch (item) {
        case 1: return 2; /* New Conversation */
        case 2: return 3; /* Open Conversation */
        case 4: return 1; /* Quit */
        }
        break;

    case 128: /* Apple */
        break;

    case 130: /* Edit */
        if (gFocusedTE) {
            switch (item) {
            case 3:  /* Cut — only in input */
                if (gFocusedTE == gInputTE) {
                    ZeroScrap(); TECut(gFocusedTE); TEToScrap();
                }
                break;
            case 4:  /* Copy */
                ZeroScrap(); TECopy(gFocusedTE); TEToScrap();
                break;
            case 5:  /* Paste — only in input */
                if (gFocusedTE == gInputTE) {
                    TEFromScrap(); TEPaste(gFocusedTE);
                }
                break;
            case 6:  /* Clear — only in input */
                if (gFocusedTE == gInputTE) TEDelete(gFocusedTE);
                break;
            }
        }
        break;
    }
    return 0;
}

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

void ui_bring_to_front(void)
{
    if (!gWindow) return;
    ShowFloatingWindows();
    SelectWindow(gWindow);
    SetPort(gWindow);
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
