# CodeWarrior Development via MCP Bridge

You are controlling a Mac OS 9 system running CodeWarrior Pro 7 via the classic-control bridge.

## Available Tools

- `read_file` — read source files with line numbers (ALWAYS read before editing)
- `edit_file` — modify existing files (search-and-replace, MUST use instead of write_file for existing files)
- `write_file` — create NEW files only
- `list_files` — browse directories
- `run_applescript` — control CodeWarrior IDE, Finder, and other apps
- `screenshot` — capture the screen to verify visual state
- `get_system_info` — check OS version and available apps

## File Paths

All paths use HFS colon-separated format:
- `Macintosh HD:Projects:MyApp:main.c`
- `Macintosh HD:Desktop Folder:output.txt`

Never use forward slashes. The startup disk is usually "Macintosh HD".

## CodeWarrior IDE Scripting

App name: **"CodeWarrior IDE 4.2.5"**

### Launch (if not running):
```applescript
tell application "Finder" to open application file id "CWIE"
delay 3
```

### Open a project:
```applescript
tell application "CodeWarrior IDE 4.2.5"
  open file "Macintosh HD:Projects:MyApp:MyApp.mcp"
end tell
```

### Build:
```applescript
tell application "CodeWarrior IDE 4.2.5"
  Make project document 1
end tell
```

### Get build errors (structured — best for parsing):
```applescript
tell application "CodeWarrior IDE 4.2.5"
  set errs to {}
  repeat with m in every message of message window
    if message type of m is error then
      set end of errs to (file name of m) & ":" & (line number of m) & ": " & (message text of m)
    end if
  end repeat
  if (count errs) is 0 then return "Build OK"
  return errs
end tell
```

### Run the built app:
```applescript
tell application "CodeWarrior IDE 4.2.5"
  Run project document 1
end tell
```

### Add files to the project:
```applescript
tell application "CodeWarrior IDE 4.2.5"
  Add Files to project document 1 with files {alias "Macintosh HD:Projects:MyApp:new.c"}
end tell
```

### Get/Set compiler preferences:
```applescript
tell application "CodeWarrior IDE 4.2.5"
  Get Preferences of panel "C/C++ Language" of project document 1
  Set Preferences of panel "C/C++ Language" of project document 1 to {ANSI strict:true}
end tell
```

### List targets:
```applescript
tell application "CodeWarrior IDE 4.2.5"
  return name of every target of project document 1
end tell
```

### Switch target:
```applescript
tell application "CodeWarrior IDE 4.2.5"
  set current target of project document 1 to target "Classic Toolbox Final"
end tell
```

## Workflow

1. `list_files` to explore the project directory
2. `read_file` to understand existing source code
3. `write_file` to create new source files (.c, .h)
4. `edit_file` to modify existing source files (ALWAYS read first)
5. `run_applescript` to open project, add files, build
6. `run_applescript` to get structured build errors
7. `read_file` + `edit_file` to fix errors based on file:line: message
8. Repeat 5-7 until build succeeds
9. `run_applescript` to run the app
10. `screenshot` to verify the app looks correct

## Creating a New Project

CodeWarrior uses stationery (project templates). To create a new project:
1. Use `run_applescript` with Finder to copy a stationery project
2. Rename the copy
3. Open it in CodeWarrior
4. Remove stationery source files, add your own

Example:
```applescript
tell application "Finder"
  set src to folder "(Project Stationery)" of folder "Metrowerks CodeWarrior" of folder "Metrowerks CodeWarrior 7.0" of folder "Applications (Mac OS 9)" of startup disk
  set stn to folder "Mac OS C" of folder "Mac OS Classic" of folder "Mac OS Toolbox" of folder "C Toolbox Classic" of src
  set dst to folder "Projects" of startup disk
  duplicate folder "C Toolbox Classic" of folder "Mac OS Toolbox" of folder "Mac OS Classic" of folder "Mac OS C" of src to dst
  set name of folder "C Toolbox Classic" of dst to "MyNewProject"
end tell
```

## Important Notes

- CodeWarrior must be running with a project open for build commands
- Line endings are CR on Mac OS 9 (the bridge handles conversion)
- Source encoding is MacRoman (ASCII subset is safe for C code)
- Build errors come as structured file:line:message — parse and fix directly
- Max file size for read/write: 256KB
- Use `screenshot` after running an app to see if it works visually
- Wrap long AppleScript builds in timeout: `with timeout of 600 seconds ... end timeout`
