# Bug: bridge returns previous request's response (1-call lag) + screenshot OOM

**Status:** FIXED 2026-04-19
**Date observed:** 2026-04-18
**Severity:** High — every meaningful bridge call needed a follow-up no-op call to fetch the real result. Compounded by `screenshot` consistently failing with "out of memory".
**Component:** `mcp/index.js` (clawssic Node bridge) and `src/script_runner.c` (in-VM)

## Fix

Landed in two commits:

- **`145532f`** `fix(screenshot): 8-bit indexed capture + eager buffer alloc` —
  `sr_screenshot.c` now renders into an 8-bit indexed GWorld and emits
  `[header + numColors + CLUT + pixels]`. `script_runner.c` allocates a
  2 MiB `gScrnBuf` up front at startup so no fragmented-heap scavenging
  happens at first-request time. `mcp/index.js` parses the variable
  header and maps indices through the CLUT to RGBA before PNG encoding.
- **`8c85b89`** `fix(bridge): serialize requests, drain buffer, correlate by id` —
  `mcp/index.js` transport rewritten as a serialized queue with a per-request
  `mode` flag ('json' | 'binary'). `processBuf` drains `recvBuf` in a loop.
  Responses are matched by `req.id` (which ScriptRunner already echoes).
  The screenshot no longer installs a parallel `'data'` listener; it's
  just another queued request with `mode: 'binary'`.

**Verified** 2026-04-19 after deploying the ScriptRunner rebuild into the VM:
sync-test calls return their own responses immediately (no drain needed),
and `screenshot` returns a clean 1024×768 PNG on first try with no OOM.

## Symptom

Every response from the MCP tools (`run_applescript`, `list_files`, `read_file`, `screenshot`, …) is the response for the *previous* request, not the current one. Lag is consistent at 1 call. `screenshot` returns `out of memory for screenshot` regardless of whether other tools work.

```
call: return "ping1"   →   "drain"           ← stale, from earlier call
call: return "ping2"   →   "ping1"
call: return "ping3"   →   "ping2"
call: return "ping4"   →   "ping3"
```

The lag started in a session right after the screenshot tool first failed with OOM, suggesting they're related.

## Root cause #1 — `mcp/index.js` data handler buffers stale lines

```js
tcpSocket.on('data', (data) => {
    recvBuf += data.toString('latin1');
    const nlIdx = recvBuf.indexOf('\n');
    if (nlIdx >= 0 && pendingResolve) {     // ← gated on pendingResolve
        const line = recvBuf.slice(0, nlIdx);
        recvBuf = recvBuf.slice(nlIdx + 1);
        try { pendingResolve(JSON.parse(line)); }
        catch (e) { pendingResolve({ ok: false, error: '...' }); }
        pendingResolve = null;
    }
});
```

Three real problems:

1. **Stale-line buffering.** If a response arrives when `pendingResolve` is `null` (e.g., after a `setTimeout` fired, or after a screenshot's local handler intercepted bytes), the `if` body is skipped and the line stays in `recvBuf` forever. The next request gets resolved with that stale line.

2. **Single-line-per-event.** The handler processes at most one newline per `'data'` event. Multiple responses arriving in one chunk will leave the second response sitting in `recvBuf` until the next `'data'` event fires — same lag mechanism.

3. **No request/response ID matching.** ScriptRunner echoes `req.id` in `json_build_ok(req.id, ...)`, but the bridge never validates it. Order-based correlation breaks the moment any single request goes out of order.

## Root cause #2 — screenshot handler installs a parallel `'data'` listener

```js
const onData = (chunk) => { /* expects "SCRN" + binary */ };
tcpSocket.on('data', onData);   // ← persistent connectTCP handler is ALSO still attached
```

While `onData` is attached, every chunk hits *both* listeners. The persistent `connectTCP` handler appends raw screenshot bytes (binary, not latin1 text) into `recvBuf`. Any `\n` (0x0A) byte in the binary pixel data is treated as a JSON-line delimiter, and the next `JSON.parse(...)` fails on garbage. Even after `tcpSocket.off('data', onData)`, `recvBuf` is left with corrupted partial data — a permanent desync.

This is the most likely explanation for *why* the lag started right after the first screenshot attempt: the OOM error response (`out of memory for screenshot` JSON line) was delivered through both handlers, but the binary-vs-JSON race left the persistent buffer in a bad state.

## Root cause #3 — ScriptRunner screenshot buffer allocation fails

`src/script_runner.c`:

```c
static char *scrn_buf = NULL;
if (!scrn_buf) {
    scrn_buf = (char *)NewPtr(4 * 1024 * 1024); /* 4MB for screen */
    if (!scrn_buf) {
        resp_len = json_build_error(req.id, "out of memory for screenshot", ...);
        ...
    }
}
```

The 4 MB allocation is requested **lazily on first screenshot call**. By the time the first screenshot is requested, ScriptRunner's heap may already be fragmented enough that no contiguous 4 MB block exists. The user's screen is 1024×768×32 = exactly 3 MiB raw, plus 12 bytes header, so 4 MB *should* fit — but only if the Memory Manager can find it.

The matter is compounded because `scrn_buf` is `static`: once the allocation fails, the pointer stays NULL and *every* subsequent screenshot also fails (it re-attempts the same NewPtr in the same fragmented heap).

ScriptRunner's SIZE resource isn't in this repo (`clawssic.r` is for the Clawssic chat client, not ScriptRunner). Whatever it is, it's likely the default ~ couple MB rather than something generous like 16 MB.

## Proposed fixes

### Fix bridge data handling (mcp/index.js)

Replace the data handler with one that:
- **Loops on newlines** to drain `recvBuf` of any complete lines.
- **Matches by request ID.** Map `id → resolve` instead of a single `pendingResolve`. Discard any line whose id doesn't match an outstanding request (with a warning).
- **Removes the screenshot's parallel listener entirely.** Either (a) gate the persistent handler on a `mode` flag (`json` vs `binary`) so it knows to forward bytes, or (b) make the screenshot path send its request through the same correlator and have `dispatch_request` queue and post the binary response back in-band on the same channel with an ID. Option (a) is the smaller change.

Sketch:

```js
let recvBuf = Buffer.alloc(0);
const pending = new Map();   // id → resolve
let mode = 'json';           // or 'binary' for screenshot
let binaryHandler = null;

tcpSocket.on('data', (chunk) => {
    recvBuf = Buffer.concat([recvBuf, chunk]);
    if (mode === 'binary') { binaryHandler(); return; }

    let nl;
    while ((nl = recvBuf.indexOf(0x0A)) >= 0) {
        const line = recvBuf.slice(0, nl).toString('latin1');
        recvBuf = recvBuf.slice(nl + 1);
        try {
            const msg = JSON.parse(line);
            const r = pending.get(msg.id);
            if (r) { pending.delete(msg.id); r(msg); }
            else   { console.error('bridge: stale response', msg.id); }
        } catch (e) {
            console.error('bridge: invalid JSON', line);
        }
    }
});
```

`sendRequest` registers `pending.set(id, resolve)` before writing. The screenshot handler flips `mode = 'binary'` for the duration of its read, then back to `'json'` — and any data left in `recvBuf` is processed correctly.

### Fix ScriptRunner screenshot allocation

Two complementary changes:

1. **Allocate `scrn_buf` once at startup** (in `main()`, before the event loop), not lazily. If the allocation fails, log and disable the screenshot tool gracefully — but at least know up front rather than on first call.

2. **Bump ScriptRunner's SIZE resource preferred/minimum heap** so 4 MB contiguous allocation is reliable. Likely 16 MB preferred / 8 MB minimum is enough headroom.

Optional follow-up: size the buffer based on actual screen geometry (`GetMainDevice()->gdPMap`) rather than hardcoding 4 MB.

## Workaround in use today

After every meaningful call, send `mcp__mac-os-9__run_applescript` with `return "drain"` to fetch the actual previous result. Cumbersome but functional. Screenshots remain unusable until the bridge is restarted *and* ScriptRunner is restarted (and even then, only the first screenshot has a chance of succeeding).

## Real-world impact

Discovered while building a Mac OS 9 calculator end-to-end via Claude Code (`SimpleCalc` project). The lag combined with the screenshot OOM made the iteration loop (build → read errors → fix → rebuild) significantly slower and required a human-in-the-loop screenshot from outside the bridge to make progress.
