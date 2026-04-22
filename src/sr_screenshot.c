/*
 * sr_screenshot.c - Screen capture for Classic Control.
 *
 * Captures the main screen via CopyBits into an 8-bit indexed offscreen
 * GWorld and emits an indexed payload (header + CLUT + pixels). The host
 * bridge maps indices through the CLUT to produce RGBA.
 *
 * Why 8-bit?
 *   - 1024x768x8 = 768 KB instead of 3 MB at 32-bit. NewPtr is far less
 *     likely to fail on a fragmented heap, and there's 4x less to push
 *     through the TCP pipe.
 *   - OS 9 platinum chrome uses ~50 distinct colors; the visible quality
 *     loss is negligible. CopyBits handles dithering on photographic
 *     content automatically.
 *
 * Wire layout (after the "SCRN" magic prepended by the caller):
 *
 *   offset  size        field
 *   0       u16 BE      width
 *   2       u16 BE      height
 *   4       u16 BE      depth (always 8 in this build)
 *   6       u16 BE      rowBytes
 *   8       u16 BE      numColors (1..256)
 *   10      n*3 bytes   RGB CLUT, one byte per channel
 *   10+n*3  pixels      rowBytes * height bytes of indices
 */

#include "sr_screenshot.h"
#include <Quickdraw.h>
#include <QDOffscreen.h>
#include <Devices.h>
#include <Memory.h>
#include <string.h>

long screenshot_capture(char *out, long out_cap)
{
    GDHandle mainDev;
    PixMapHandle screenPM;
    GWorldPtr offscreen;
    PixMapHandle offPM;
    PixMapPtr opm;
    Ptr rawPixels;
    Rect bounds;
    short width, height, rowBytes;
    long pixelBytes, clutBytes, totalBytes;
    OSErr err;
    CGrafPtr savedPort;
    GDHandle savedDev;
    CTabHandle ctab;
    CTabPtr ctp;
    short i, numColors;
    char *p;

    mainDev = GetMainDevice();
    if (!mainDev) return -1;

    screenPM = (*mainDev)->gdPMap;
    bounds = (*screenPM)->bounds;
    width = bounds.right - bounds.left;
    height = bounds.bottom - bounds.top;

    /* Always render into 8-bit indexed regardless of screen depth. */
    err = NewGWorld(&offscreen, 8, &bounds, NULL, NULL, 0);
    if (err != noErr) return -1;

    offPM = GetGWorldPixMap(offscreen);
    if (!LockPixels(offPM)) {
        DisposeGWorld(offscreen);
        return -1;
    }

    /* Copy the screen into the offscreen GWorld. CopyBits dithers if the
       source depth exceeds the destination's, which is what we want. */
    GetGWorld(&savedPort, &savedDev);
    SetGWorld(offscreen, NULL);
    CopyBits((BitMap *)*screenPM, (BitMap *)*offPM,
             &bounds, &bounds, srcCopy, NULL);
    SetGWorld(savedPort, savedDev);

    opm = *offPM;
    rowBytes = opm->rowBytes & 0x3FFF;
    pixelBytes = (long)rowBytes * height;

    ctab = opm->pmTable;
    if (ctab == NULL) {
        UnlockPixels(offPM);
        DisposeGWorld(offscreen);
        return -1;
    }
    HLock((Handle)ctab);
    ctp = *ctab;
    /* ctSize is "count minus one", clamp to 256. */
    numColors = ctp->ctSize + 1;
    if (numColors < 1) numColors = 1;
    if (numColors > 256) numColors = 256;
    clutBytes = (long)numColors * 3;

    totalBytes = 10 + clutBytes + pixelBytes;
    if (totalBytes > out_cap) {
        HUnlock((Handle)ctab);
        UnlockPixels(offPM);
        DisposeGWorld(offscreen);
        return -1;
    }

    /* Header */
    p = out;
    p[0] = (char)((width >> 8) & 0xFF);
    p[1] = (char)(width & 0xFF);
    p[2] = (char)((height >> 8) & 0xFF);
    p[3] = (char)(height & 0xFF);
    p[4] = 0;
    p[5] = 8;                                  /* depth */
    p[6] = (char)((rowBytes >> 8) & 0xFF);
    p[7] = (char)(rowBytes & 0xFF);
    p[8] = (char)((numColors >> 8) & 0xFF);
    p[9] = (char)(numColors & 0xFF);

    /* CLUT: 16-bit channels in ColorSpec, downsample to 8-bit by hi byte. */
    p = out + 10;
    for (i = 0; i < numColors; i++) {
        p[i*3 + 0] = (char)(ctp->ctTable[i].rgb.red   >> 8);
        p[i*3 + 1] = (char)(ctp->ctTable[i].rgb.green >> 8);
        p[i*3 + 2] = (char)(ctp->ctTable[i].rgb.blue  >> 8);
    }
    HUnlock((Handle)ctab);

    /* Pixel indices. */
    rawPixels = GetPixBaseAddr(offPM);
    memcpy(out + 10 + clutBytes, rawPixels, (size_t)pixelBytes);

    UnlockPixels(offPM);
    DisposeGWorld(offscreen);

    return totalBytes;
}
