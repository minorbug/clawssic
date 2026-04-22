/*
 * tool_applescript.c — App control for Clawssic.
 *
 * Two modes:
 * 1. OSADoScript for arbitrary AppleScript (works on 9.2.2+)
 * 2. Structured Apple Event commands as fallback
 *
 * The tool first tries OSADoScript. If it returns -2706 (broken on
 * 9.0.4), it falls back to structured commands.
 */

#include "tool_applescript.h"
#include "chat.h"

#include <AppleEvents.h>
#include <AEObjects.h>
#include <AERegistry.h>
#include <OSA.h>
#include <AppleScript.h>
#include <Components.h>
#include <Processes.h>
#include <Files.h>
#include <TextUtils.h>
#include <string.h>
#include <stdio.h>

/* Global AppleScript component — opened once in main() */
extern ComponentInstance gAppleScriptComp;

/* Write debug info to desktop */
static void debug_log(const char *msg)
{
    FSSpec spec;
    short refNum;
    long count;
    Str255 path;
    const char *p = "Macintosh HD:Desktop Folder:clawssic_debug.txt";
    size_t plen = strlen(p);
    path[0] = (unsigned char)plen;
    memcpy(&path[1], p, plen);

    if (FSMakeFSSpec(0, 0, path, &spec) != noErr) {
        FSpCreate(&spec, 'CLWS', 'TEXT', smSystemScript);
        FSMakeFSSpec(0, 0, path, &spec);
    }
    if (FSpOpenDF(&spec, fsWrPerm, &refNum) != noErr) return;
    long eof;
    GetEOF(refNum, &eof);
    SetFPos(refNum, fsFromStart, eof);
    count = (long)strlen(msg);
    FSWrite(refNum, &count, msg);
    count = 1;
    FSWrite(refNum, &count, "\r");
    FSClose(refNum);
}

/* ── Try OSADoScript (works on 9.2.2, fails on 9.0.4) ── */

static int try_osa(const char *script_mac, int script_len,
                   char *out, int out_cap)
{
    if (gAppleScriptComp == NULL) return -2706; /* not available */

    AEDesc source_desc, result_desc;
    OSAError err;

    AECreateDesc(typeChar, script_mac, (Size)script_len, &source_desc);

    result_desc.descriptorType = typeNull;
    result_desc.dataHandle = NULL;

    err = OSADoScript(gAppleScriptComp, &source_desc, kOSANullScript,
                      typeChar, kOSAModeNull, &result_desc);
    AEDisposeDesc(&source_desc);

    {
        char logbuf[64];
        snprintf(logbuf, sizeof(logbuf), "OSADoScript result: %d", (int)err);
        debug_log(logbuf);
    }

    if (err == -2706) {
        /* Known failure on 9.0.4 — signal caller to try fallback */
        return -2706;
    }

    if (err != noErr) {
        /* Script error — get the message */
        AEDesc error_desc;
        error_desc.descriptorType = typeNull;
        error_desc.dataHandle = NULL;
        OSAError serr = OSAScriptError(gAppleScriptComp,
                                        kOSAErrorMessage, typeChar,
                                        &error_desc);
        if (serr == noErr && error_desc.dataHandle != NULL) {
            Size esize = GetHandleSize(error_desc.dataHandle);
            if (esize > 0) {
                int n = snprintf(out, (size_t)out_cap,
                                 "Error (%d): ", (int)err);
                Size copy = esize;
                if (copy > (Size)(out_cap - n - 1))
                    copy = (Size)(out_cap - n - 1);
                HLock(error_desc.dataHandle);
                memcpy(out + n, *error_desc.dataHandle, (size_t)copy);
                HUnlock(error_desc.dataHandle);
                out[n + (int)copy] = '\0';
                AEDisposeDesc(&error_desc);
                debug_log(out);
                return n + (int)copy;
            }
            AEDisposeDesc(&error_desc);
        }
        int n = snprintf(out, (size_t)out_cap,
                         "Error: script failed (%d)", (int)err);
        debug_log(out);
        return n;
    }

    /* Success — extract result */
    debug_log("OSADoScript succeeded!");
    if (result_desc.dataHandle != NULL) {
        Size rsize = GetHandleSize(result_desc.dataHandle);
        if (rsize > 0) {
            Size copy = rsize;
            if (copy > (Size)(out_cap - 1)) copy = (Size)(out_cap - 1);
            HLock(result_desc.dataHandle);
            memcpy(out, *result_desc.dataHandle, (size_t)copy);
            HUnlock(result_desc.dataHandle);
            out[(int)copy] = '\0';
            debug_log(out);
            AEDisposeDesc(&result_desc);
            return (int)copy;
        }
        AEDisposeDesc(&result_desc);
    }

    return snprintf(out, (size_t)out_cap, "(ok)");
}

/* ── Structured Apple Event fallback ── */

static OSErr ae_send_simple(OSType creator, AEEventClass evClass,
                            AEEventID evID)
{
    AEAddressDesc target;
    AppleEvent event, reply;
    OSErr err;

    AECreateDesc(typeApplSignature, &creator, sizeof(OSType), &target);
    err = AECreateAppleEvent(evClass, evID, &target,
                             kAutoGenerateReturnID, kAnyTransactionID,
                             &event);
    AEDisposeDesc(&target);
    if (err != noErr) return err;

    reply.descriptorType = typeNull;
    reply.dataHandle = NULL;
    err = AESend(&event, &reply, kAEWaitReply | kAECanSwitchLayer,
                 kAENormalPriority, 60 * 60, NULL, NULL);
    AEDisposeDesc(&event);

    if (err == noErr) {
        DescType actualType;
        Size actualSize;
        long errNum = 0;
        if (AEGetParamPtr(&reply, keyErrorNumber, typeLongInteger,
                          &actualType, &errNum, sizeof(errNum),
                          &actualSize) == noErr && errNum != 0) {
            err = (OSErr)errNum;
        }
    }
    if (reply.dataHandle) AEDisposeDesc(&reply);
    return err;
}

static OSErr ae_set_cell(OSType creator, const char *cell_name,
                          const char *value, int is_number)
{
    AEAddressDesc target;
    AppleEvent event, reply;
    AEDesc cellSpec;
    OSErr err;

    /* Build cell specifier: cell "A1" of document 1 */
    AEDesc nullContainer = {typeNull, NULL};
    AEDesc docSpec;

    long docIndex = 1;
    AEDesc docIndexDesc;
    AECreateDesc(typeLongInteger, &docIndex, sizeof(long), &docIndexDesc);
    err = CreateObjSpecifier('docu', &nullContainer, formAbsolutePosition,
                             &docIndexDesc, false, &docSpec);
    AEDisposeDesc(&docIndexDesc);
    if (err != noErr) return err;

    AEDesc cellNameDesc;
    AECreateDesc(typeChar, cell_name, (Size)strlen(cell_name),
                 &cellNameDesc);
    err = CreateObjSpecifier('ccel', &docSpec, formName,
                             &cellNameDesc, false, &cellSpec);
    AEDisposeDesc(&cellNameDesc);
    AEDisposeDesc(&docSpec);
    if (err != noErr) return err;

    AECreateDesc(typeApplSignature, &creator, sizeof(OSType), &target);
    err = AECreateAppleEvent('core', 'setd', &target,
                             kAutoGenerateReturnID, kAnyTransactionID,
                             &event);
    AEDisposeDesc(&target);
    if (err != noErr) { AEDisposeDesc(&cellSpec); return err; }

    AEPutParamDesc(&event, keyDirectObject, &cellSpec);
    AEDisposeDesc(&cellSpec);

    if (is_number) {
        double dval = atof(value);
        AEPutParamPtr(&event, 'data', typeFloat, &dval, sizeof(double));
    } else {
        AEPutParamPtr(&event, 'data', typeChar, value, (Size)strlen(value));
    }

    reply.descriptorType = typeNull;
    reply.dataHandle = NULL;
    err = AESend(&event, &reply, kAEWaitReply, kAENormalPriority,
                 60 * 60, NULL, NULL);
    AEDisposeDesc(&event);

    if (err == noErr) {
        DescType actualType;
        Size actualSize;
        long errNum = 0;
        if (AEGetParamPtr(&reply, keyErrorNumber, typeLongInteger,
                          &actualType, &errNum, sizeof(errNum),
                          &actualSize) == noErr && errNum != 0) {
            err = (OSErr)errNum;
        }
    }
    if (reply.dataHandle) AEDisposeDesc(&reply);
    return err;
}

/* ── Create typed AppleWorks document via raw Apple Event ── */

static OSErr ae_create_appleworks_doc(OSType docClass, char *out, int out_cap)
{
    AEAddressDesc target;
    AppleEvent event, reply;
    OSType creator = 'BOBO';
    OSErr err;

    AECreateDesc(typeApplSignature, &creator, sizeof(OSType), &target);
    err = AECreateAppleEvent('core', 'crel', &target,
                             kAutoGenerateReturnID, kAnyTransactionID,
                             &event);
    AEDisposeDesc(&target);
    if (err != noErr) return err;

    /* keyAEObjectClass = the document type we want */
    AEPutParamPtr(&event, 'kocl', typeType, &docClass, sizeof(OSType));

    reply.descriptorType = typeNull;
    reply.dataHandle = NULL;
    err = AESend(&event, &reply,
                 kAEWaitReply | kAECanSwitchLayer,
                 kAENormalPriority, 120 * 60, NULL, NULL);
    AEDisposeDesc(&event);

    if (err == noErr) {
        DescType actualType;
        Size actualSize;
        long errNum = 0;
        if (AEGetParamPtr(&reply, keyErrorNumber, typeLongInteger,
                          &actualType, &errNum, sizeof(errNum),
                          &actualSize) == noErr && errNum != 0) {
            err = (OSErr)errNum;
        }
    }
    if (reply.dataHandle) AEDisposeDesc(&reply);
    return err;
}

/* ── Main entry point ── */

int tool_run_applescript(const char *script_utf8, char *out, int out_cap)
{
    char script_mac[4096];
    int script_len;

    debug_log("=== tool_run_applescript called ===");

    /* Convert UTF-8 to MacRoman */
    script_len = utf8_to_macroman(script_utf8, (int)strlen(script_utf8),
                                   script_mac, (int)sizeof(script_mac));
    if (script_len < 0) {
        return snprintf(out, (size_t)out_cap, "Error: conversion failed");
    }

    /* Convert LF to CR */
    for (int i = 0; i < script_len; i++) {
        if (script_mac[i] == '\n') script_mac[i] = '\r';
    }

    debug_log(script_mac);

    /* Check for built-in commands FIRST (these bypass Classic Control) */
    {
        /* Parse just the first word to check for built-in commands */
        char first_word[32] = "";
        int wi = 0;
        const char *wp = script_mac;
        while (wp < script_mac + script_len && *wp != ' ' && *wp != '\r' && wi < 31)
            first_word[wi++] = *wp++;
        first_word[wi] = '\0';

        if (strcmp(first_word, "new_spreadsheet") == 0 ||
            strcmp(first_word, "new_drawing") == 0 ||
            strcmp(first_word, "new_database") == 0 ||
            strcmp(first_word, "new_presentation") == 0 ||
            strcmp(first_word, "new_wordproc") == 0) {
            OSErr berr;
            OSType docClass = 'CWWP';
            const char *label = "Word processing doc";
            if (strcmp(first_word, "new_spreadsheet") == 0) {
                docClass = 'CWSS'; label = "Spreadsheet";
            } else if (strcmp(first_word, "new_drawing") == 0) {
                docClass = 'CWGR'; label = "Drawing";
            } else if (strcmp(first_word, "new_database") == 0) {
                docClass = 'CWDB'; label = "Database";
            } else if (strcmp(first_word, "new_presentation") == 0) {
                docClass = 'CWPR'; label = "Presentation";
            }
            ae_send_simple('BOBO', 'misc', 'actv');
            debug_log("Built-in command: creating doc via AE");
            berr = ae_create_appleworks_doc(docClass, out, out_cap);
            {
                char logbuf[128];
                snprintf(logbuf, sizeof(logbuf),
                         "ae_create_appleworks_doc result: %d", (int)berr);
                debug_log(logbuf);
            }
            if (berr == noErr)
                return snprintf(out, (size_t)out_cap, "%s created", label);
            return snprintf(out, (size_t)out_cap, "Error (%d)", (int)berr);
        }
    }

    /* Try sending to Classic Control helper app ('CwSR') via dosc */
    {
        AEAddressDesc target;
        AppleEvent event, reply;
        OSType sig = 'CwSR';
        OSErr err;

        AECreateDesc(typeApplSignature, &sig, sizeof(OSType), &target);
        err = AECreateAppleEvent('misc', 'dosc', &target,
                                 kAutoGenerateReturnID, kAnyTransactionID,
                                 &event);
        AEDisposeDesc(&target);

        if (err == noErr) {
            AEPutParamPtr(&event, keyDirectObject, typeChar,
                          script_mac, (Size)script_len);

            reply.descriptorType = typeNull;
            reply.dataHandle = NULL;
            debug_log("Sending to Classic Control...");
            err = AESend(&event, &reply,
                         kAEWaitReply | kAECanSwitchLayer,
                         kAENormalPriority, 120 * 60, NULL, NULL);
            AEDisposeDesc(&event);

            {
                char logbuf[64];
                snprintf(logbuf, sizeof(logbuf), "AESend result: %d",
                         (int)err);
                debug_log(logbuf);
            }

            if (err == noErr) {
                /* Check for script error */
                DescType actualType;
                Size actualSize;
                long errNum = 0;
                if (AEGetParamPtr(&reply, keyErrorNumber, typeLongInteger,
                                  &actualType, &errNum, sizeof(errNum),
                                  &actualSize) == noErr && errNum != 0) {
                    /* Script error — get message */
                    char errMsg[512];
                    if (AEGetParamPtr(&reply, keyErrorString, typeChar,
                                      &actualType, errMsg,
                                      sizeof(errMsg) - 1,
                                      &actualSize) == noErr) {
                        errMsg[actualSize] = '\0';
                        int n = snprintf(out, (size_t)out_cap,
                                         "Error (%ld): %s", errNum, errMsg);
                        debug_log(out);
                        AEDisposeDesc(&reply);
                        return n;
                    }
                    int n = snprintf(out, (size_t)out_cap,
                                     "Error: script failed (%ld)", errNum);
                    AEDisposeDesc(&reply);
                    return n;
                }

                /* Success — get result */
                char result_text[8192];
                if (AEGetParamPtr(&reply, keyDirectObject, typeChar,
                                  &actualType, result_text,
                                  sizeof(result_text) - 1,
                                  &actualSize) == noErr && actualSize > 0) {
                    result_text[actualSize] = '\0';
                    debug_log("Classic Control success!");
                    debug_log(result_text);
                    if (actualSize < (Size)(out_cap - 1)) {
                        memcpy(out, result_text, (size_t)actualSize);
                        out[actualSize] = '\0';
                    }
                    AEDisposeDesc(&reply);
                    return (int)actualSize;
                }

                AEDisposeDesc(&reply);
                return snprintf(out, (size_t)out_cap, "(ok)");
            }

            if (reply.dataHandle) AEDisposeDesc(&reply);
        }

        /* Classic Control not available — fall back to structured commands */
        if (err == -600 || err == -609) {
            debug_log("Classic Control not running, using structured commands");
        } else {
            char logbuf[64];
            snprintf(logbuf, sizeof(logbuf),
                     "Classic Control error %d, trying structured", (int)err);
            debug_log(logbuf);
        }
    }

    /* Parse command format: "COMMAND ARG1 ARG2..." */
    char cmd[64] = "", arg1[256] = "", arg2[4096] = "";
    const char *p = script_mac;
    const char *end = script_mac + script_len;
    int ci = 0;

    while (p < end && *p != ' ' && *p != '\r' && ci < 63)
        cmd[ci++] = *p++;
    cmd[ci] = '\0';
    if (p < end && *p == ' ') p++;

    ci = 0;
    while (p < end && *p != ' ' && *p != '\r' && ci < 255)
        arg1[ci++] = *p++;
    arg1[ci] = '\0';
    if (p < end && *p == ' ') p++;

    ci = 0;
    while (p < end && *p != '\r' && ci < 4095)
        arg2[ci++] = *p++;
    arg2[ci] = '\0';

    OSErr err;

    if (strcmp(cmd, "activate") == 0) {
        OSType creator = 'BOBO';
        if (strcmp(arg1, "Finder") == 0) creator = 'MACS';
        else if (strcmp(arg1, "SimpleText") == 0) creator = 'ttxt';
        err = ae_send_simple(creator, 'misc', 'actv');
        if (err == noErr)
            return snprintf(out, (size_t)out_cap, "Activated %s", arg1);
        return snprintf(out, (size_t)out_cap, "Error (%d)", (int)err);
    }
    else if (strcmp(cmd, "set_cell") == 0) {
        err = ae_set_cell('BOBO', arg1, arg2, 0);
        if (err == noErr)
            return snprintf(out, (size_t)out_cap, "Set %s", arg1);
        return snprintf(out, (size_t)out_cap, "Error (%d)", (int)err);
    }
    else if (strcmp(cmd, "set_cell_number") == 0) {
        err = ae_set_cell('BOBO', arg1, arg2, 1);
        if (err == noErr)
            return snprintf(out, (size_t)out_cap, "Set %s", arg1);
        return snprintf(out, (size_t)out_cap, "Error (%d)", (int)err);
    }
    else if (strcmp(cmd, "save") == 0) {
        err = ae_send_simple('BOBO', 'core', 'save');
        if (err == noErr)
            return snprintf(out, (size_t)out_cap, "Saved");
        return snprintf(out, (size_t)out_cap, "Error (%d)", (int)err);
    }
    else if (strcmp(cmd, "new_spreadsheet") == 0) {
        ae_send_simple('BOBO', 'misc', 'actv');
        err = ae_create_appleworks_doc('CWSS', out, out_cap);
        if (err == noErr)
            return snprintf(out, (size_t)out_cap, "Spreadsheet created");
        return snprintf(out, (size_t)out_cap, "Error (%d)", (int)err);
    }
    else if (strcmp(cmd, "new_drawing") == 0) {
        ae_send_simple('BOBO', 'misc', 'actv');
        err = ae_create_appleworks_doc('CWGR', out, out_cap);
        if (err == noErr)
            return snprintf(out, (size_t)out_cap, "Drawing created");
        return snprintf(out, (size_t)out_cap, "Error (%d)", (int)err);
    }
    else if (strcmp(cmd, "new_database") == 0) {
        ae_send_simple('BOBO', 'misc', 'actv');
        err = ae_create_appleworks_doc('CWDB', out, out_cap);
        if (err == noErr)
            return snprintf(out, (size_t)out_cap, "Database created");
        return snprintf(out, (size_t)out_cap, "Error (%d)", (int)err);
    }
    else if (strcmp(cmd, "new_presentation") == 0) {
        ae_send_simple('BOBO', 'misc', 'actv');
        err = ae_create_appleworks_doc('CWPR', out, out_cap);
        if (err == noErr)
            return snprintf(out, (size_t)out_cap, "Presentation created");
        return snprintf(out, (size_t)out_cap, "Error (%d)", (int)err);
    }
    else if (strcmp(cmd, "new_wordproc") == 0) {
        ae_send_simple('BOBO', 'misc', 'actv');
        err = ae_create_appleworks_doc('CWWP', out, out_cap);
        if (err == noErr)
            return snprintf(out, (size_t)out_cap, "Word processing doc created");
        return snprintf(out, (size_t)out_cap, "Error (%d)", (int)err);
    }

    return snprintf(out, (size_t)out_cap, "Unknown command: %s", cmd);
}
