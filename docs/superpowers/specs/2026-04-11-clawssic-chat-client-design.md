# Clawssic — Claude Chat Client for Mac OS 9

A Mac OS 9 chat client that talks to the Claude API via the Certainly TLS
library. Phase one: working chat UI with conversation persistence and a
Finder file-listing tool.

## Architecture

Three source files plus resources, following the Certainly postman example
pattern:

| File | Responsibility |
|------|---------------|
| `clawssic.c` | Main event loop, Toolbox init, API state machine |
| `ui.c` | Window, TextEdit panes, scrollbar, controls, event dispatch |
| `chat.c` | Conversation file I/O, JSON request building, JSON response parsing |
| `clawssic.r` | SIZE, MENU resources |

Built with Retro68 (GCC 12, C99). Links against `libcertainly.a` from
`~/Development/certainly`. Produces a `.dsk` image for SheepShaver/QEMU.

## UI Layout

Single document window, approximately 480 x 360 pixels.

Top to bottom:
1. **Info bar** — static text showing current conversation name and model
   (e.g. `chat-20260411-001 | claude-sonnet-4-6`)
2. **Conversation pane** — large scrolling read-only TEHandle with vertical
   scrollbar control. All messages rendered as plain text:
   - User messages prefixed with `"You: "`
   - Assistant messages prefixed with `"Claude: "`
   - Tool calls shown as `[Tool: list_files — path: "..."]`
   - Tool results not shown directly (Claude summarizes them)
3. **Status line** — single static text line showing connection state:
   `"Idle"`, `"Connecting..."`, `"TLS handshake..."`, `"Sending request..."`,
   `"Receiving..."`, or error messages
4. **Input field** — editable TEHandle for composing messages
5. **Send button** — standard push button, disabled during active requests

### Controls and Behavior

- Enter key in the input field triggers send (same as clicking Send)
- Tab does nothing (single input field)
- Conversation pane scrollbar follows postman's scroll pattern:
  `ScrollActionProc` for arrows/page, thumb reconciliation post-tracking
- `TEIdle` called every event iteration for caret blinking in the input field
- Window drag, grow, and zoom handled via standard Toolbox calls
- Edit menu (Cut/Copy/Paste/Clear) wired to input TE when focused,
  conversation TE supports Copy only

### Menus

- **Apple menu** — About Clawssic, desk accessories
- **File menu** — New Conversation, Open Conversation, Quit
- **Edit menu** — Undo, Cut, Copy, Paste, Clear

New Conversation: creates a new conversation file with a generated name
(`chat-YYYYMMDD-NNN`), clears the conversation pane, resets state.

Open Conversation: standard file dialog (`StandardGetFile`) filtered to
`.json` files in the chats folder. Loads the conversation, populates the
conversation pane with all messages.

## Event Loop and State Machine

```
while (!gQuit) {
    WaitNextEvent(everyEvent, &event, gSending ? 1 : 10, NULL);
    ui_handle_event(&event);
    if (gSending) drive_api_step();
}
```

WaitNextEvent timeout: 1ms while sending (aggressive TLS pumping), 10ms
when idle.

### API State Machine

```
kIdle
  → user clicks Send
kConnecting
  → MacTLS_Create("api.anthropic.com", 443)
  → MacTLS_Pump returns kMacTLS_Connecting
kHandshaking
  → MacTLS_Pump returns kMacTLS_Handshaking
kSendingRequest
  → MacTLS_Pump returns kMacTLS_Connected
  → MacTLS_Write(request)
kReceivingResponse
  → MacTLS_Read into response buffer
  → accumulate until kMacTLS_Closed
kParsingResponse
  → http_split_response (reused from certainly/examples/postman)
  → chat_parse_response to extract content
  → if stop_reason == "tool_use": goto kExecutingTool
  → if stop_reason == "end_turn": append to conversation, save, goto kIdle
kExecutingTool
  → execute tool locally (e.g. list_files)
  → append assistant message and tool_result to conversation
  → build new API request with updated messages
  → goto kConnecting (new TLS connection for next round)
kError
  → display error in status line, goto kIdle
```

The tool call loop (kExecutingTool → kConnecting → ... → kParsingResponse)
runs without user interaction until Claude returns `"end_turn"`.

## Conversation File Format

One JSON file per conversation, stored in the chats folder. The file
contains the complete messages array that maps directly to the Claude API
request format.

### File Location

Default: `Clawssic Chats` folder next to the application. Configurable
via `chats_folder` in the prefs file. Created automatically if missing.

### Format

```json
{
  "id": "chat-20260411-001",
  "created": "2026-04-11T14:30:00",
  "model": "claude-sonnet-4-6",
  "system": "You are a helpful assistant running on Mac OS 9.",
  "messages": [
    {
      "role": "user",
      "content": "What files are on the desktop?"
    },
    {
      "role": "assistant",
      "content": [
        {"type": "text", "text": "I'll check the desktop for you."},
        {
          "type": "tool_use",
          "id": "toolu_01abc",
          "name": "list_files",
          "input": {"path": "Macintosh HD:Desktop Folder"}
        }
      ]
    },
    {
      "role": "user",
      "content": [
        {
          "type": "tool_result",
          "tool_use_id": "toolu_01abc",
          "content": "ReadMe\tSimpleText\t2048\nSystem Folder\tfolder\t0"
        }
      ]
    },
    {
      "role": "assistant",
      "content": [
        {
          "type": "text",
          "text": "Here's what I found on your desktop:\n- ReadMe (SimpleText document, 2 KB)\n- System Folder (folder)"
        }
      ]
    }
  ]
}
```

### Design Decisions

- **Messages stored as the API expects them** — content is either a plain
  string (user text) or an array of typed content blocks (tool_use,
  tool_result, text). Minimizes transformation when building API requests.
- **File written after every completed assistant response** — survives crashes.
- **Tool use round-trips stored verbatim** — the assistant's tool_use block
  and the subsequent user tool_result are both in the array, preserving the
  exact sequence the API needs on reload.
- **Metadata at top level** — `id`, `created`, `model`, `system` are for the
  app's use (listing, display, and populating API request fields).

### JSON Handling

No JSON library. The structures are predictable enough for:
- **Writing**: `sprintf`-style formatting. Messages are iterated and written
  field by field. String values are escaped (backslash, quotes, control chars).
- **Reading**: minimal hand-rolled parser. Needs to find top-level fields
  (`id`, `model`, `system`, `messages`), iterate the messages array, and
  extract `role`, `content`, `type`, `id`, `name`, `input`, `tool_use_id`
  fields from each message/block.

The parser does not need to handle arbitrary JSON — only the specific
shapes this app writes and the Claude API returns.

## API Communication

### Endpoint

`POST https://api.anthropic.com/v1/messages` via Certainly TLS to
`api.anthropic.com:443`.

### Request

HTTP request built by `chat_build_request`:

```
POST /v1/messages HTTP/1.1
Host: api.anthropic.com
x-api-key: <from config>
anthropic-version: 2023-06-01
Content-Type: application/json
Connection: close
Content-Length: <calculated>
```

Body:

```json
{
  "model": "<from config>",
  "max_tokens": <from config>,
  "system": "<from conversation file>",
  "messages": [ ... ],
  "tools": [
    {
      "name": "list_files",
      "description": "List files and folders at a path on this Mac OS 9 system. Returns tab-separated lines: name, type, size.",
      "input_schema": {
        "type": "object",
        "properties": {
          "path": {
            "type": "string",
            "description": "HFS colon-separated path, e.g. 'Macintosh HD:' or 'Macintosh HD:System Folder'"
          }
        },
        "required": ["path"]
      }
    }
  ]
}
```

### Response Handling

- Non-streaming. Accumulate full response into a 32KB buffer.
- On `kMacTLS_Closed`: drain residual bytes, then parse.
- `http_split_response` (from certainly postman) splits status/headers/body.
- If `Transfer-Encoding: chunked`, decode with `http_decode_chunked`.
- Parse JSON body to extract:
  - `content` array — iterate blocks, collect `text` and `tool_use` blocks
  - `stop_reason` — `"end_turn"`, `"tool_use"`, or `"max_tokens"`
  - `usage` — `input_tokens`, `output_tokens` (displayed in status bar)

### Error Handling

- HTTP non-200: extract error message from response body JSON (`error.message`
  field), display in status line and append to conversation pane.
- TLS errors: display `MacTLS_GetError` code and `MacTLS_GetBearSSLError` /
  `MacTLS_GetOTError` details in status line.
- JSON parse failure: display raw response text in conversation pane for
  debugging.
- Response buffer overflow (>32KB): truncate, display warning in status
  line. Future enhancement: dynamic buffer allocation.

## Config File

Plain text file named `Clawssic Prefs` in the same directory as the
application.

```
api_key=sk-ant-api03-...
model=claude-sonnet-4-6
max_tokens=4096
system=You are a helpful assistant running on Mac OS 9.
chats_folder=Clawssic Chats
```

### Parsing

- Read line by line. Split on first `=`. Trim leading/trailing whitespace
  from key and value.
- Lines starting with `#` are comments.
- Unknown keys are ignored.

### Required vs Optional

| Key | Required | Default |
|-----|----------|---------|
| `api_key` | Yes | — (alert and quit if missing) |
| `model` | No | `claude-sonnet-4-6` |
| `max_tokens` | No | `4096` |
| `system` | No | `You are a helpful assistant running on Mac OS 9.` |
| `chats_folder` | No | `Clawssic Chats` (relative to app) |

## Finder File List Tool

The phase one tool. Lets Claude explore the Mac's filesystem.

### Implementation

Uses `PBGetCatInfoSync` to enumerate directory entries at a given HFS
path. For each entry, returns:
- Name (Str255 → C string)
- Type: `"folder"`, `"app"` (if creator type is `APPL`), or the file's
  four-character type code (e.g. `TEXT`, `PICT`)
- Size in bytes (`ioFlLgLen` — data fork logical size)

Output format: tab-separated lines, one per entry.

```
ReadMe	TEXT	2048
System Folder	folder	0
Clawssic	APPL	184320
SimpleText	APPL	94208
```

### Path Resolution

The `path` input from Claude is an HFS colon-separated path
(e.g. `Macintosh HD:Desktop Folder`). Convert to an `FSSpec` via
`FSMakeFSSpec`, then open as a directory for enumeration.

If the path is invalid or not a directory, return an error string as
the tool result content (not `is_error: true` — let Claude read the error
and adapt).

## Build

CMakeLists.txt in the clawssic project root:

```cmake
cmake_minimum_required(VERSION 3.12)
project(Clawssic C)

# Certainly library from sibling directory
set(CERTAINLY_DIR "${CMAKE_SOURCE_DIR}/../certainly")
add_subdirectory(${CERTAINLY_DIR} certainly_build)

add_application(Clawssic
    src/clawssic.c
    src/ui.c
    src/chat.c
    src/clawssic.r
)

target_include_directories(Clawssic PRIVATE
    ${CERTAINLY_DIR}/include
)

target_link_libraries(Clawssic certainly)
```

Source files in `src/`. Headers in `src/` alongside their `.c` files
(no separate `include/` directory — this is an app, not a library).

Build:
```sh
mkdir -p build && cd build
cmake -DCMAKE_TOOLCHAIN_FILE=$RETRO68/cmake/retro68.toolchain.cmake ..
make
```

Produces `Clawssic.dsk` for mounting in SheepShaver.

## Scope Boundaries

### In scope (phase one)

- Chat UI with conversation display and input
- Non-streaming Claude API communication via Certainly
- Conversation persistence as JSON files
- Config file for API key and settings
- `list_files` tool with automatic tool call loop
- New/Open conversation via File menu
- Copy `http_split_response` and `http_decode_chunked` from certainly's
  postman example (`examples/postman/http.c`) into clawssic's `chat.c`

### Out of scope (future phases)

- Streaming responses
- AppleScript/AppleEvent tool
- Multiple tool definitions beyond `list_files`
- Conversation search or management UI
- Styled text in conversation pane
- Image content blocks
- Token counting or context window management
- Dynamic buffer allocation beyond 32KB
