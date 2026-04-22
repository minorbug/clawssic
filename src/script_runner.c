/*
 * Classic Control — Tiny helper app that executes AppleScript via OSA.
 *
 * Receives 'misc'/'dosc' Apple Events from Clawssic, runs the script
 * text through OSADoScript, and returns the result in the AE reply.
 *
 * Classic Control 2.0: also listens on TCP port 9900 for JSON-line requests
 * from the classic-control bridge, dispatching file tools and AppleScript.
 *
 * Build with CodeWarrior Pro for Mac OS 9 (PPC target).
 * Creator: 'CwSR' (retained — was "Clawssic Script Runner"; kept to avoid
 * a Desktop DB rebuild and to stay compatible with the Clawssic chat client).
 */

#include <AppleEvents.h>
#include <OSA.h>
#include <AppleScript.h>
#include <AEDataModel.h>
#include <Components.h>
#include <Quickdraw.h>
#include <Fonts.h>
#include <Windows.h>
#include <Menus.h>
#include <TextEdit.h>
#include <Dialogs.h>
#include <Events.h>
#include <Processes.h>
#include <OpenTransport.h>
#include <OpenTptInternet.h>
#include <string.h>
#include <stdio.h>
#include "tcp_server.h"
#include "json_lite.h"
#include "sr_file_tools.h"
#include "sr_screenshot.h"

static int gQuit = 0;
static ComponentInstance gOSAComp = NULL;

/* Screenshot scratch buffer, allocated once at startup so we never have
 * to find a contiguous block from a fragmented heap mid-session.
 *
 * Worst-case sizing for 8-bit indexed: SCRN(4) + header(8) + numColors(2)
 * + CLUT(768) + pixels(rowBytes*height). For a 1280x1024 screen at 8-bit
 * that's 1280*1024 = 1.25 MiB pixels + ~782 B overhead. 2 MiB gives plenty
 * of headroom and is small enough to allocate even on a tight heap. */
#define SCRN_BUF_SIZE (2L * 1024L * 1024L)
static char *gScrnBuf = NULL;

/* Handle 'misc'/'dosc' — execute AppleScript */
static pascal OSErr handle_dosc(const AppleEvent *event,
                                AppleEvent *reply, long refcon)
{
    OSErr err;
    DescType actualType;
    Size actualSize;
    char script[8192];
    AEDesc sourceDesc;
    AEDesc resultDesc;
    AEDesc errDesc;
    OSAError osaErr;
    OSAError seErr;
    Size esize;
    Size rsize;
    long errNum;

    (void)refcon;

    /* Get the script text from the direct parameter */
    err = AEGetParamPtr(event, keyDirectObject, typeChar,
                        &actualType, script, sizeof(script) - 1,
                        &actualSize);
    if (err != noErr) {
        errNum = err;
        AEPutParamPtr(reply, keyErrorNumber, typeLongInteger,
                      &errNum, sizeof(long));
        return err;
    }
    script[actualSize] = '\0';

    if (gOSAComp == NULL) {
        errNum = -2706;
        AEPutParamPtr(reply, keyErrorNumber, typeLongInteger,
                      &errNum, sizeof(long));
        return -2706;
    }

    AECreateDesc(typeChar, script, (Size)actualSize, &sourceDesc);

    resultDesc.descriptorType = typeNull;
    resultDesc.dataHandle = NULL;

    osaErr = OSADoScript(gOSAComp, &sourceDesc, kOSANullScript,
                         typeChar, kOSAModeNull, &resultDesc);
    AEDisposeDesc(&sourceDesc);

    if (osaErr != noErr) {
        errDesc.descriptorType = typeNull;
        errDesc.dataHandle = NULL;

        seErr = OSAScriptError(gOSAComp, kOSAErrorMessage,
                                typeChar, &errDesc);
        if (seErr == noErr && errDesc.dataHandle != NULL) {
            esize = GetHandleSize(errDesc.dataHandle);
            if (esize > 0) {
                HLock(errDesc.dataHandle);
                AEPutParamPtr(reply, keyErrorString, typeChar,
                              *errDesc.dataHandle, esize);
                HUnlock(errDesc.dataHandle);
            }
            AEDisposeDesc(&errDesc);
        }

        errNum = osaErr;
        AEPutParamPtr(reply, keyErrorNumber, typeLongInteger,
                      &errNum, sizeof(long));
        return osaErr;
    }

    if (resultDesc.dataHandle != NULL) {
        rsize = GetHandleSize(resultDesc.dataHandle);
        if (rsize > 0) {
            HLock(resultDesc.dataHandle);
            AEPutParamPtr(reply, keyDirectObject, typeChar,
                          *resultDesc.dataHandle, rsize);
            HUnlock(resultDesc.dataHandle);
        }
        AEDisposeDesc(&resultDesc);
    }

    return noErr;
}

static pascal OSErr handle_oapp(const AppleEvent *event,
                                AppleEvent *reply, long refcon)
{
    (void)event; (void)reply; (void)refcon;
    return noErr;
}

static pascal OSErr handle_quit(const AppleEvent *event,
                                AppleEvent *reply, long refcon)
{
    (void)event; (void)reply; (void)refcon;
    gQuit = 1;
    return noErr;
}

/* dispatch_request — parse a JSON-line TCP request and send response */
static void dispatch_request(const char *line, int line_len)
{
    static TCPRequest req;
    static char result[64 * 1024];
    static char response[64 * 1024];
    int rlen = 0;
    int resp_len;

    if (json_parse_request(line, line_len, &req) != 0) {
        resp_len = json_build_error("", "invalid JSON request",
                                     response, sizeof(response));
        if (resp_len > 0) tcp_server_write_line(response, resp_len);
        return;
    }

    if (strcmp(req.tool, "list_files") == 0) {
        rlen = tool_list_files(req.path, result, sizeof(result));
    }
    else if (strcmp(req.tool, "read_file") == 0) {
        rlen = tool_read_file(req.path, req.offset, req.limit,
                               result, sizeof(result));
    }
    else if (strcmp(req.tool, "write_file") == 0) {
        rlen = tool_write_file(req.path, req.content, req.content_len,
                                result, sizeof(result));
    }
    else if (strcmp(req.tool, "edit_file") == 0) {
        rlen = tool_edit_file(req.path,
                               req.old_string, req.old_string_len,
                               req.new_string, req.new_string_len,
                               result, sizeof(result));
    }
    else if (strcmp(req.tool, "run_applescript") == 0) {
        /* Use existing OSADoScript path */
        if (gOSAComp) {
            AEDesc sourceDesc;
            AEDesc resultDesc;
            OSAError osaErr;
            int slen;

            /* script_len may be -1 if JSON parse had issues — fallback to strlen */
            slen = req.script_len;
            if (slen <= 0) slen = (int)strlen(req.script);

            /* Debug: dump script to file so we can see what OSA receives */
            {
                char dbg[256];
                snprintf(dbg, sizeof(dbg), "slen=%d script=[%.*s]",
                         slen, slen > 80 ? 80 : slen, req.script);
                tool_write_file("Macintosh HD:Desktop Folder:osa_debug.txt",
                                dbg, (int)strlen(dbg), result, sizeof(result));
            }

            /* Convert LF to CR for OS 9 AppleScript */
            {
                int si;
                for (si = 0; si < slen; si++) {
                    if (req.script[si] == '\n') req.script[si] = '\r';
                }
            }

            AECreateDesc(typeChar, req.script, (Size)slen, &sourceDesc);
            resultDesc.descriptorType = typeNull;
            resultDesc.dataHandle = NULL;

            osaErr = OSADoScript(gOSAComp, &sourceDesc, kOSANullScript,
                                 typeChar, kOSAModeNull, &resultDesc);
            AEDisposeDesc(&sourceDesc);

            if (osaErr != noErr) {
                AEDesc errDesc;
                errDesc.descriptorType = typeNull;
                errDesc.dataHandle = NULL;
                OSAScriptError(gOSAComp, kOSAErrorMessage, typeChar,
                               &errDesc);
                if (errDesc.dataHandle) {
                    Size esize = GetHandleSize(errDesc.dataHandle);
                    if (esize > 0 && esize < (Size)sizeof(result) - 32) {
                        int n = snprintf(result, sizeof(result),
                                         "Error (%d): ", (int)osaErr);
                        HLock(errDesc.dataHandle);
                        memcpy(result + n, *errDesc.dataHandle, (size_t)esize);
                        HUnlock(errDesc.dataHandle);
                        rlen = n + (int)esize;
                        result[rlen] = '\0';
                    }
                    AEDisposeDesc(&errDesc);
                } else {
                    rlen = snprintf(result, sizeof(result),
                                    "Error (%d)", (int)osaErr);
                }
                resp_len = json_build_error(req.id, result,
                                             response, sizeof(response));
                if (resp_len > 0) tcp_server_write_line(response, resp_len);
                return;
            }

            if (resultDesc.dataHandle) {
                Size rsize = GetHandleSize(resultDesc.dataHandle);
                if (rsize > 0 && rsize < (Size)sizeof(result)) {
                    HLock(resultDesc.dataHandle);
                    memcpy(result, *resultDesc.dataHandle, (size_t)rsize);
                    HUnlock(resultDesc.dataHandle);
                    rlen = (int)rsize;
                }
                AEDisposeDesc(&resultDesc);
            }
            if (rlen == 0) {
                rlen = snprintf(result, sizeof(result), "(ok)");
            }
        } else {
            rlen = snprintf(result, sizeof(result),
                            "Error: OSA component not available");
            resp_len = json_build_error(req.id, result,
                                         response, sizeof(response));
            if (resp_len > 0) tcp_server_write_line(response, resp_len);
            return;
        }
    }
    else if (strcmp(req.tool, "screenshot") == 0) {
        /* Screenshot uses binary protocol: "SCRN" magic + indexed payload.
         * Buffer is allocated once at startup (gScrnBuf); if that failed we
         * report it once per call rather than retrying NewPtr forever. */
        long scrn_len;

        if (!gScrnBuf) {
            resp_len = json_build_error(req.id,
                "screenshot buffer not allocated at startup (heap too small?)",
                response, sizeof(response));
            if (resp_len > 0) tcp_server_write_line(response, resp_len);
            return;
        }

        memcpy(gScrnBuf, "SCRN", 4);
        scrn_len = screenshot_capture(gScrnBuf + 4, SCRN_BUF_SIZE - 4);
        if (scrn_len < 0) {
            resp_len = json_build_error(req.id, "screenshot capture failed",
                                         response, sizeof(response));
            if (resp_len > 0) tcp_server_write_line(response, resp_len);
            return;
        }

        /* Send raw binary (not JSON, not newline-delimited) */
        tcp_server_write_raw(gScrnBuf, scrn_len + 4);
        return;
    }
    else if (strcmp(req.tool, "quit") == 0) {
        resp_len = json_build_ok(req.id, "quitting", 8,
                                  response, sizeof(response));
        if (resp_len > 0) tcp_server_write_line(response, resp_len);
        gQuit = 1;
        return;
    }
    else if (strcmp(req.tool, "get_system_info") == 0) {
        /* Minimal system info */
        rlen = snprintf(result, sizeof(result),
            "{\"os\":\"Mac OS 9\",\"app\":\"Classic Control 2.0\"}");
    }
    else {
        rlen = snprintf(result, sizeof(result),
                        "Unknown tool: %s", req.tool);
        resp_len = json_build_error(req.id, result,
                                     response, sizeof(response));
        if (resp_len > 0) tcp_server_write_line(response, resp_len);
        return;
    }

    /* Success response */
    if (rlen < 0) rlen = 0;
    result[rlen] = '\0';
    resp_len = json_build_ok(req.id, result, rlen,
                              response, sizeof(response));
    if (resp_len > 0) tcp_server_write_line(response, resp_len);
}

int main(void)
{
    EventRecord event;

    MenuHandle fileMenu;

    InitGraf(&qd.thePort);
    InitFonts();
    InitWindows();
    InitMenus();
    TEInit();
    InitDialogs(NULL);
    InitCursor();

    /* Minimal menu bar so user can Quit */
    {
        MenuHandle appleMenu;
        appleMenu = NewMenu(128, "\p\024");
        AppendMenu(appleMenu, "\pAbout Classic Control\xC9");
        InsertMenu(appleMenu, 0);

        fileMenu = NewMenu(129, "\pFile");
        AppendMenu(fileMenu, "\pQuit/Q");
        InsertMenu(fileMenu, 0);

        DrawMenuBar();
    }

    /* Apple Event handlers (Clawssic compatibility) */
    AEInstallEventHandler(kCoreEventClass, kAEOpenApplication,
        NewAEEventHandlerUPP(handle_oapp), 0, false);
    AEInstallEventHandler(kCoreEventClass, kAEQuitApplication,
        NewAEEventHandlerUPP(handle_quit), 0, false);
    AEInstallEventHandler('misc', 'dosc',
        NewAEEventHandlerUPP(handle_dosc), 0, false);

    /* OSA component */
    gOSAComp = OpenDefaultComponent(kOSAComponentType,
                                     kAppleScriptSubtype);

    /* Allocate the screenshot scratch buffer up front. Doing this lazily
     * on first request was unreliable: by then the heap could be too
     * fragmented for a contiguous 2 MB block. If this fails we leave
     * gScrnBuf NULL and the screenshot tool reports it cleanly per call. */
    gScrnBuf = (char *)NewPtr(SCRN_BUF_SIZE);

    /* Initialize Open Transport and TCP server */
    InitOpenTransport();
    if (tcp_server_init(9900) != 0) {
        /* TCP init failed — still work as AE-only helper */
    }

    while (!gQuit) {
        WaitNextEvent(everyEvent, &event, 1, NULL);

        if (event.what == kHighLevelEvent) {
            AEProcessAppleEvent(&event);
        }

        /* Handle menu selections and Cmd+Q */
        if (event.what == keyDown || event.what == autoKey) {
            if (event.modifiers & cmdKey) {
                long mResult = MenuKey((char)(event.message & charCodeMask));
                if (HiWord(mResult) == 129 && LoWord(mResult) == 1) {
                    gQuit = 1; /* File > Quit */
                }
                HiliteMenu(0);
            }
        }
        if (event.what == mouseDown) {
            WindowPtr w;
            short part = FindWindow(event.where, &w);
            if (part == inMenuBar) {
                long mResult = MenuSelect(event.where);
                if (HiWord(mResult) == 129 && LoWord(mResult) == 1) {
                    gQuit = 1; /* File > Quit */
                }
                HiliteMenu(0);
            }
        }

        /* Pump TCP server */
        tcp_server_pump();

        /* Process any pending TCP request */
        if (tcp_server_has_line()) {
            static char line[64 * 1024];
            int len = tcp_server_read_line(line, sizeof(line));
            if (len > 0) {
                dispatch_request(line, len);
            }
        }
    }

    tcp_server_shutdown();
    CloseOpenTransport();
    if (gOSAComp) CloseComponent(gOSAComp);
    if (gScrnBuf) { DisposePtr(gScrnBuf); gScrnBuf = NULL; }

    return 0;
}
