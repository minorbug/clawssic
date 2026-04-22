#ifndef CLAWSSIC_UI_H
#define CLAWSSIC_UI_H

#include <Windows.h>
#include <Events.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Called once at app startup after Toolbox init. Creates window and controls. */
void ui_init(void);

/* Called once before app exits. */
void ui_dispose(void);

/* Handle one event from WaitNextEvent. */
void ui_handle_event(const EventRecord *event);

/* Called when Send is clicked or Enter is pressed in the input field. */
typedef void (*SendHandler)(void);
void ui_set_send_handler(SendHandler handler);

/* Enable/disable Send button. */
void ui_set_send_enabled(int enabled);

/* Get the input field text. Returns byte length, or -1 on overflow. */
int ui_get_input(char *buf, size_t cap);

/* Clear the input field. */
void ui_clear_input(void);

/* Append a message to the conversation pane. role_prefix is "You: " or
 * "Claude: ". text is the message body. Converts LF to CR for TERec. */
void ui_append_message(const char *role_prefix, const char *text);

/* Append a tool call note to the conversation pane.
 * Shown as: [Tool: name — input_summary] */
void ui_append_tool_note(const char *name, const char *input_summary);

/* Clear the conversation pane (for new conversation). */
void ui_clear_conversation(void);

/* Set the status line text. */
void ui_set_status(const char *text);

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

/* Bring Clawssic window to front (float layer). Call after tool
 * execution to keep window visible over activated apps. */
void ui_bring_to_front(void);

/* Handle a menu item selection. Returns: 0=nothing, 1=quit,
 * 2=new conversation, 3=open conversation. */
int ui_handle_menu(long menuChoice);

/* Called when a menu action with result > 1 occurs (new/open conversation). */
typedef void (*MenuHandler)(int result);
void ui_set_menu_handler(MenuHandler handler);

#ifdef __cplusplus
}
#endif

#endif
