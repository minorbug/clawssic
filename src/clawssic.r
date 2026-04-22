#include "Processes.r"
#include "SysTypes.r"
#include "Menus.r"

resource 'SIZE' (-1) {
    reserved,
    acceptSuspendResumeEvents,
    reserved,
    canBackground,
    doesActivateOnFGSwitch,
    backgroundAndForeground,
    dontGetFrontClicks,
    ignoreChildDiedEvents,
    is32BitCompatible,
    isHighLevelEventAware,
    onlyLocalHLEvents,
    notStationeryAware,
    dontUseTextEditServices,
    reserved,
    reserved,
    reserved,
    128 * 1024 * 1024,
    64 * 1024 * 1024
};

/* Scripting size resource — tells AppleScript how much stack/heap it gets */
data 'scsz' (0) {
    $"0000"                /* flags: all off */
    $"00004000"            /* minStackSize: 16K */
    $"00010000"            /* preferredStackSize: 64K */
    $"00040000"            /* maxStackSize: 256K */
    $"00010000"            /* minHeapSize: 64K */
    $"00040000"            /* preferredHeapSize: 256K */
    $"00400000"            /* maxHeapSize: 4MB */
};

resource 'MENU' (128, "Apple") {
    128,
    textMenuProc,
    0x7FFFFFFD,
    enabled,
    apple,
    {
        "About Clawssic\0xC9", noIcon, noKey, noMark, plain;
        "-",                   noIcon, noKey, noMark, plain;
    }
};

resource 'MENU' (129, "File") {
    129,
    textMenuProc,
    allEnabled,
    enabled,
    "File",
    {
        "New Conversation",  noIcon, "N", noMark, plain;
        "Open Conversation", noIcon, "O", noMark, plain;
        "-",                 noIcon, noKey, noMark, plain;
        "Quit",              noIcon, "Q", noMark, plain;
    }
};

resource 'MENU' (130, "Edit") {
    130,
    textMenuProc,
    0x0000007D,
    enabled,
    "Edit",
    {
        "Undo",  noIcon, "Z", noMark, plain;
        "-",     noIcon, noKey, noMark, plain;
        "Cut",   noIcon, "X", noMark, plain;
        "Copy",  noIcon, "C", noMark, plain;
        "Paste", noIcon, "V", noMark, plain;
        "Clear", noIcon, noKey, noMark, plain;
    }
};

/* Prompt popup — items filled at runtime by scanning prompts folder.
 * Initially contains only "None" + placeholder items that will be
 * deleted and replaced on startup. */
resource 'MENU' (131, "Prompt") {
    131,
    textMenuProc,
    0x7FFFFFFF,
    enabled,
    "Prompt",
    {
        "None", noIcon, noKey, noMark, plain;
    }
};

/* Model popup — fixed entries */
resource 'MENU' (132, "Model") {
    132,
    textMenuProc,
    0x7FFFFFFF,
    enabled,
    "Model",
    {
        "Haiku 4.5",  noIcon, noKey, noMark, plain;
        "Sonnet 4.6", noIcon, noKey, noMark, plain;
        "Opus 4.6",   noIcon, noKey, noMark, plain;
    }
};
