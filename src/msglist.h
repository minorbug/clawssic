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
