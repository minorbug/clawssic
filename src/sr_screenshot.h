#ifndef SCRIPTRUNNER_SCREENSHOT_H
#define SCRIPTRUNNER_SCREENSHOT_H

#ifdef __cplusplus
extern "C" {
#endif

/* Capture the main screen to a buffer.
 * Writes an 8-byte header: [width:u16][height:u16][depth:u16][rowBytes:u16]
 * followed by raw pixel data (rowBytes * height bytes).
 * Returns total bytes written (header + pixels), or -1 on error. */
long screenshot_capture(char *out, long out_cap);

#ifdef __cplusplus
}
#endif

#endif
