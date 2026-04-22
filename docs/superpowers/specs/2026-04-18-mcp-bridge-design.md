# Clawssic MCP Bridge Design

## Goal

Enable Claude Code on a modern Mac to write, build, and debug classic Mac applications on a Mac OS 9 machine (real PowerBook G3/G4 or QEMU) via an MCP bridge. One app on OS 9, one npm package on the host, minimal install steps.

## Architecture

```
Modern Mac (host)                    Mac OS 9 (PowerBook or QEMU)
┌──────────────┐                     ┌───────────────────────┐
│  Claude Code  │                     │   ScriptRunner 2.0    │
│      ↕ MCP    │                     │                       │
│ clawssic-mcp  │◄──── TCP ─────────►│  TCP listener (:9900) │
│  (npx/npm)    │    JSON lines      │  File tools (native)  │
└──────────────┘                     │  AppleScript (OSA)    │
                                     │  AE handler (legacy)  │
                                     └───────────────────────┘
                                               ↕ Apple Events
                                     CodeWarrior 7 / ToolServer
                                     HyperCard / REALbasic
```

### Networking

**QEMU**: Launch with `-netdev user,id=mynet,hostfwd=tcp::9900-:9900` to forward host port 9900 to guest port 9900. MCP server connects to `localhost:9900`.

**Real hardware**: PowerBook on same LAN. MCP server connects to PowerBook's IP (e.g., `192.168.1.50:9900`). OS 9 TCP/IP configured via TCP/IP control panel (Ethernet + manual IP or DHCP).

## ScriptRunner 2.0 (OS 9 side)

Single CodeWarrior-compiled application. Creator code `'CwSR'`. Combines:

1. **TCP server** (Open Transport) — listens on port 9900, accepts one connection at a time, reads newline-delimited JSON requests, sends newline-delimited JSON responses
2. **File tools** — read, write, edit, list files via Mac File Manager (FSSpec/FSRead/FSWrite). No AppleScript needed for file operations.
3. **AppleScript execution** — executes scripts via OSADoScript, returns results or errors. Controls any scriptable application: CodeWarrior, ToolServer, HyperCard, Finder, etc.
4. **Apple Event handler** — keeps existing `misc`/`dosc` handler so Clawssic can still use ScriptRunner as before. TCP and AE listeners coexist in the same event loop.

### TCP Protocol

Newline-delimited JSON. One request per line, one response per line. No HTTP, no framing, no chunking.

Request format:
```json
{"id":"req-1","tool":"read_file","params":{"path":"Macintosh HD:Projects:main.c","offset":0,"limit":200}}
```

Response format (success):
```json
{"id":"req-1","ok":true,"result":"   1\t#include <Quickdraw.h>\n   2\t..."}
```

Response format (error):
```json
{"id":"req-1","ok":false,"error":"file not found (-43)"}
```

The `id` field lets the MCP server match responses to requests. ScriptRunner processes requests sequentially (single-threaded, cooperative multitasking).

### TCP Implementation

Uses Open Transport (OT) — the same networking stack Certainly uses for TLS. ScriptRunner doesn't need TLS since it's on a local network.

Event loop structure:
```
while (!gQuit) {
    WaitNextEvent(everyEvent, &event, 1, NULL);

    if (event.what == kHighLevelEvent)
        AEProcessAppleEvent(&event);   /* Clawssic compatibility */

    tcp_check_for_connections();       /* Accept new TCP client */
    tcp_read_and_dispatch();           /* Read JSON, execute tool, send response */
}
```

OT endpoint in asynchronous mode. Accept one client at a time. Read until newline, parse JSON, dispatch to tool handler, write response + newline. Close connection on client disconnect, accept next.

### File Tools

All tools operate on HFS colon-separated paths. All text is MacRoman on disk, returned as-is to the MCP server (which converts to UTF-8 for Claude Code).

#### read_file
- **Params**: `path` (string), `offset` (int, 0-based line, default 0), `limit` (int, max lines, default 200)
- **Returns**: Line-numbered text: `"   1\tline content\n   2\t..."`
- **Truncation**: If file has more lines than limit, appends `"[... N more lines. Use offset=M to continue]"`
- **Max file size**: 256KB. Returns error for larger files.

#### write_file
- **Params**: `path` (string), `content` (string)
- **Returns**: `"Wrote N bytes to path"`
- **Creates file** if it doesn't exist (creator `'CwSR'`, type `'TEXT'`). Overwrites if it does.
- **Note**: MCP server converts content from UTF-8 to MacRoman before sending to ScriptRunner. Line endings converted LF → CR.

#### edit_file
- **Params**: `path` (string), `old_string` (string), `new_string` (string)
- **Returns**: `"Edited path (replaced N bytes with M bytes)"`
- **Matching**: `old_string` must appear exactly once in the file. Returns error if not found or if ambiguous (multiple matches).
- **Error guidance**: "old_string not found. Use read_file to check current contents." / "old_string appears multiple times. Include more context to make it unique."

#### list_files
- **Params**: `path` (string)
- **Returns**: Tab-separated lines: `"name\ttype\tsize\n"` for each entry. Directories show type `folder`.

### AppleScript Execution

#### run_applescript
- **Params**: `script` (string)
- **Returns**: Script result as text, or error with OSA error code and message.
- **Encoding**: MCP server converts UTF-8 → MacRoman before sending. ScriptRunner converts result MacRoman → response (MCP server converts back to UTF-8).
- **Line endings**: MCP server converts LF → CR in script text before sending.
- **Timeout**: ScriptRunner passes 120-second timeout to OSADoScript.
- **Built-in commands**: Same as current ScriptRunner — `new_spreadsheet`, `new_drawing`, etc. bypass AppleScript for AppleWorks document creation.

#### get_system_info
- **Params**: none
- **Returns**: JSON object with system information:
  ```json
  {
    "os": "Mac OS 9.2.2",
    "machine": "PowerBook G4",
    "disks": ["Macintosh HD"],
    "apps": ["CodeWarrior IDE 4.2.5", "HyperCard 2.4.1", "ToolServer"]
  }
  ```
  Collected via Gestalt calls (OS version, machine type) and Finder Apple Events (disk list, running apps).

#### screenshot
- **Params**: none
- **Returns**: Raw pixel data with binary header, sent as a special binary response over TCP.

OS 9 side implementation:
1. Get main screen device: `GetMainDevice()`
2. CopyBits from screen PixMap to an offscreen GWorld (required for safe pixel access on real hardware)
3. LockPixels on the offscreen GWorld
4. Send binary header: `[width:u16][height:u16][depth:u16][rowBytes:u16]` (8 bytes)
5. Send raw pixel bytes: `rowBytes * height` bytes
6. UnlockPixels, DisposeGWorld

Pixel format at 32-bit depth: `0x00RRGGBB` per pixel. At 16-bit: `0b0RRRRRGGGGGBBBBB` (5-5-5 RGB).

The TCP response for screenshot uses a special format: instead of JSON, the response starts with a 4-byte magic `"SCRN"` followed by the binary header and pixels. The MCP server on the host detects this and converts to PNG using the `sharp` npm package before returning to Claude Code as a base64-encoded image content block.

Force 32-bit depth in QEMU (`-g 1024x768x32`) for simplest conversion.

## clawssic-mcp (host side)

Node.js MCP server. Installed via `npx @clawssic/mcp` or `npm install -g @clawssic/mcp`.

### Configuration

```bash
# QEMU (default)
npx @clawssic/mcp --host localhost --port 9900

# Real PowerBook
npx @clawssic/mcp --host 192.168.1.50 --port 9900
```

### Claude Code MCP config

In `.mcp.json`:
```json
{
  "mcpServers": {
    "mac-os-9": {
      "command": "npx",
      "args": ["@clawssic/mcp", "--host", "localhost", "--port", "9900"]
    }
  }
}
```

### What it does

1. Accepts MCP tool calls from Claude Code
2. Opens TCP connection to ScriptRunner on OS 9
3. Translates MCP JSON → ScriptRunner JSON line
4. Reads response JSON line
5. Returns MCP tool result

The MCP server handles:
- **UTF-8 ↔ MacRoman conversion** for file content and AppleScript
- **LF ↔ CR conversion** for line endings
- **Connection management** — reconnects if TCP drops, reports connection errors as tool errors

### MCP Tool Definitions

Six tools exposed to Claude Code:

```typescript
read_file(path: string, offset?: number, limit?: number): string
edit_file(path: string, old_string: string, new_string: string): string
write_file(path: string, content: string): string
list_files(path: string): string
run_applescript(script: string): string
get_system_info(): object
```

Tool descriptions follow the patterns from the coding agent research:
- `edit_file`: "You MUST use this to modify existing files. ALWAYS read_file first."
- `write_file`: "Create NEW files only. For existing files, use edit_file."
- `read_file`: "ALWAYS read a file before editing it."

## IDE Prompt Files

Claude Code uses CLAUDE.md or custom instructions to know how to drive each IDE. These live in the project repo (not in ScriptRunner).

### CodeWarrior 7 (`codewarrior.md`)
- How to open projects, build, get errors
- Structured error parsing via AppleScript
- Stationery-based project creation
- Get/Set Preferences for compiler flags

### ToolServer / MPW (`toolserver.md`)
- Headless compilation via `DoScript`
- `MrC` for PPC, `SC` for 68k, `Rez` for resources, `PPCLink` for linking
- MPW shell syntax (`{Variable}`, `If {Status} != 0`, etc.)
- Error format: `File "f"; Line N # message`

### HyperCard 2.4 (`hypercard.md`)
- `do script` for HyperTalk execution
- Creating stacks, cards, buttons, fields
- Setting scripts on objects
- `userLevel 5` required for object creation
- Navigation and visual effects

## What stays the same

- **Clawssic** continues to work as a standalone chat client on OS 9, talking to ScriptRunner via Apple Events
- **ScriptRunner** keeps its existing Apple Event handler — Clawssic doesn't need TCP
- **File format**: all files on OS 9 are MacRoman/CR. Conversion happens at the MCP boundary.

## Project structure

```
clawssic/
  src/
    script_runner.c     ← enhanced with TCP server + file tools
    clawssic.c          ← unchanged (standalone client)
    ...
  mcp/
    index.js            ← MCP server (Node.js)
    package.json
  prompts/
    codewarrior.md      ← Claude Code instructions per IDE
    toolserver.md
    hypercard.md
```

ScriptRunner 2.0 is compiled with CodeWarrior on OS 9 (or cross-compiled if we can get the CodeWarrior project building from MPW/ToolServer). The MCP server is a standard npm package developed on the modern Mac.

## Scope for v1

- ScriptRunner 2.0 with TCP + file tools + AppleScript
- clawssic-mcp npm package
- CodeWarrior 7 prompt file
- Works on QEMU with hostfwd
- Works on real PowerBook G3/G4 via Ethernet

## Scope for v1

- ScriptRunner 2.0 with TCP + file tools + AppleScript + screenshot
- clawssic-mcp npm package (with sharp for screenshot conversion)
- CodeWarrior 7 prompt file
- Works on QEMU with hostfwd
- Works on real PowerBook G3/G4 via Ethernet

## Follow-up (v2)

- ToolServer / MPW prompt file
- HyperCard prompt file
- Desktop control tools (click, type, key — Computer Use style)
- Multiple simultaneous TCP clients
