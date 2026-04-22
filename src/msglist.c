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
    int i;
    for (i = 0; i < gMessageCount; i++) {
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

/* ── Task 2: Text Wrapping and Height Calculation ── */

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

void msglist_layout(short width)
{
    short textW = width - 8; /* 4px padding each side */

    int i;
    for (i = 0; i < gMessageCount; i++) {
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
    int i;
    for (i = 0; i < gMessageCount; i++) {
        total += gMessages[i].height;
    }
    return total;
}

/* ── Task 3: Message Drawing with Role Labels and Markdown ── */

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
        {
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
    }

    TextFace(0);
    return (short)(y - top + 2); /* total height used */
}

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
        RGBColor fillC;
        RGBColor borderC;
        SetRect(&pill, left, y, left + width, y + kToolCallH);
        fillC.red = 61166; fillC.green = 61166; fillC.blue = 61166; /* light grey */
        RGBForeColor(&fillC);
        PaintRect(&pill);
        /* Inset border */
        borderC.red = 48059; borderC.green = 48059; borderC.blue = 48059;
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
    RGBColor white;
    short y;
    short contentW;
    short left;
    int i;

    GetClip(saveClip);

    {
        Rect clipRect = clip;
        ClipRect(&clipRect);
    }

    /* White background */
    white.red = 65535; white.green = 65535; white.blue = 65535;
    RGBBackColor(&white);
    EraseRect(&clip);

    y = clip.top - scrollOffset;
    contentW = clip.right - clip.left - 8; /* 4px padding each side */
    left = clip.left + 4;

    for (i = 0; i < gMessageCount; i++) {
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
    {
        RGBColor grey;
        grey.red = 56797; grey.green = 56797; grey.blue = 56797;
        RGBBackColor(&grey);
    }
    SetClip(saveClip);
    DisposeRgn(saveClip);
}
