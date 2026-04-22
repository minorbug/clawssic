# Clawssic

Claude chat client for Mac OS 9, targeting PowerBook G4 era hardware.

## Architecture

- **Retro68** (GCC 12 PowerPC) Toolbox app — talks to Anthropic API via Certainly TLS library
- **Classic Control** (CodeWarrior-compiled helper, creator `'CwSR'` retained for compat) — bridges OSADoScript calls that Retro68 can't make
- **QEMU** qemu-system-ppc mac99 with 512MB RAM, running OS 9.2.2

## Building

```bash
cd build && cmake --build . --target Clawssic_APPL
```

Toolchain: `~/Development/Retro68-build/build/toolchain/powerpc-apple-macos/cmake/retroppc.toolchain.cmake`

## Deploying to VM

The .dsk from Retro68 has no partition map — OS 9 won't mount it. Deploy by:
1. Kill QEMU
2. `qemu-img convert -O raw` the qcow2
3. `hdiutil attach -imagekey diskimage-class=CRawDiskImage` the raw image
4. Copy Clawssic.bin + prompt files to `/Volumes/Macintosh HD 1/Clawssic/`
5. `hdiutil detach`, convert back to qcow2, relaunch QEMU
6. In OS 9, decode Clawssic.bin via StuffIt Expander

## Key conventions

- C89/C99 compatible (Retro68 GCC 12)
- HFS colon-separated paths: `"Macintosh HD:Desktop Folder:file.txt"`
- MacRoman encoding for display, UTF-8 for API
- CR line endings in TextEdit, LF for API
- Memory model: SIZE resource 128MB preferred / 64MB minimum

## AppleWorks 6 scripting gotchas

- `make new document with properties {document kind:spreadsheet}` → BROKEN (-1753)
- `make new document with properties {document kind:spreadsheet document}` → WORKS (two words!)
- `set text style of cell ...` → BROKEN
- `set style of cell ... to {on styles:{bold}, off styles:{}}` → WORKS
- Built-in commands `new_spreadsheet`, `new_drawing` etc. bypass AppleScript via raw Apple Events

## Window / Appearance Manager

- `RegisterAppearanceClient()` + `InitFloatingWindows()` required
- `CreateNewWindow(kFloatingWindowClass, ...)` for themed floating window
- `SetThemeWindowBackground(gWindow, kThemeBrushUtilityWindowBackgroundActive, true)` for platinum bg
- `UseThemeFont(kThemeSmallSystemFont, smSystemScript)` for system font
- Floating windows hide on app suspend — handle `osEvt` with `ShowFloatingWindows()`/`HideFloatingWindows()`
- `kUtilityWindowClass` (system-wide float) is Carbon-only, not available in classic Toolbox

## Prompt files

Located in `data/prompts/` and deployed to `Macintosh HD:Clawssic:Prompts:`. One per target app:
- AppleWorks.txt, Finder.txt, CodeWarrior.txt, FileMaker.txt
