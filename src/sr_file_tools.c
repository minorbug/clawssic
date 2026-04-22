/*
 * tool_files.c — File tools for Clawssic.
 *
 * Provides list_files, read_file, write_file, edit_file.
 * All paths are HFS colon-separated (Mac OS 9 convention).
 */

#include "sr_file_tools.h"

#include <Files.h>
#include <TextUtils.h>
#include <Memory.h>
#include <string.h>
#include <stdio.h>

/* ── Helpers ── */

static OSErr path_to_fsspec(const char *hfs_path, FSSpec *spec)
{
    Str255 ppath;
    size_t plen = strlen(hfs_path);
    if (plen > 255) return -1;
    ppath[0] = (unsigned char)plen;
    memcpy(&ppath[1], hfs_path, plen);
    return FSMakeFSSpec(0, 0, ppath, spec);
}

/* Count line endings (CR or LF) in a buffer. */
static int count_lines(const char *buf, long len)
{
    int lines = 0;
    long i;
    for (i = 0; i < len; i++) {
        if (buf[i] == '\r' || buf[i] == '\n') lines++;
    }
    /* Count last line if file doesn't end with newline */
    if (len > 0 && buf[len - 1] != '\r' && buf[len - 1] != '\n') lines++;
    return lines;
}

/* ── list_files ── */

int tool_list_files(const char *hfs_path, char *out, int out_cap)
{
    FSSpec spec;
    CInfoPBRec pb;
    Str255 name;
    int written = 0;
    OSErr err;

    err = path_to_fsspec(hfs_path, &spec);
    if (err != noErr && err != fnfErr)
        return snprintf(out, (size_t)out_cap, "Error: cannot resolve path (%d)", (int)err);

    memset(&pb, 0, sizeof(pb));
    pb.dirInfo.ioNamePtr = spec.name;
    pb.dirInfo.ioVRefNum = spec.vRefNum;
    pb.dirInfo.ioDrDirID = spec.parID;
    pb.dirInfo.ioFDirIndex = 0;

    err = PBGetCatInfoSync(&pb);
    if (err != noErr)
        return snprintf(out, (size_t)out_cap, "Error: cannot get info (%d)", (int)err);
    if (!(pb.dirInfo.ioFlAttrib & 0x10))
        return snprintf(out, (size_t)out_cap, "Error: not a directory");

    {
        long dirID = pb.dirInfo.ioDrDirID;
        short vRefNum = spec.vRefNum;
        short index = 1;

        for (;;) {
            char cname[256];
            const char *type_str;
            long size;
            char type_buf[8];
            int nlen, n;

            memset(&pb, 0, sizeof(pb));
            pb.hFileInfo.ioNamePtr = name;
            pb.hFileInfo.ioVRefNum = vRefNum;
            pb.hFileInfo.ioDirID = dirID;
            pb.hFileInfo.ioFDirIndex = index;

            err = PBGetCatInfoSync(&pb);
            if (err != noErr) break;

            nlen = name[0];
            memcpy(cname, &name[1], (size_t)nlen);
            cname[nlen] = '\0';

            if (pb.hFileInfo.ioFlAttrib & 0x10) {
                type_str = "folder";
                size = 0;
            } else {
                OSType ftype = pb.hFileInfo.ioFlFndrInfo.fdType;
                type_buf[0] = (char)((ftype >> 24) & 0xFF);
                type_buf[1] = (char)((ftype >> 16) & 0xFF);
                type_buf[2] = (char)((ftype >> 8) & 0xFF);
                type_buf[3] = (char)(ftype & 0xFF);
                type_buf[4] = '\0';
                type_str = type_buf;
                size = pb.hFileInfo.ioFlLgLen;
            }

            n = snprintf(out + written, (size_t)(out_cap - written),
                         "%s\t%s\t%ld\n", cname, type_str, size);
            if (n < 0 || written + n >= out_cap) break;
            written += n;
            index++;
        }
    }

    if (written > 0) {
        out[written] = '\0';
    } else {
        written = snprintf(out, (size_t)out_cap, "(empty directory)");
    }
    return written;
}

/* ── read_file (with line numbers + pagination) ── */

int tool_read_file(const char *hfs_path, int offset, int limit,
                   char *out, int out_cap)
{
    FSSpec spec;
    short refNum;
    long fileSize;
    char *buf;
    int lineNum, written;
    long i;
    OSErr err;

    err = path_to_fsspec(hfs_path, &spec);
    if (err != noErr)
        return snprintf(out, (size_t)out_cap, "Error: file not found (%d)", (int)err);

    err = FSpOpenDF(&spec, fsRdPerm, &refNum);
    if (err != noErr)
        return snprintf(out, (size_t)out_cap, "Error: cannot open (%d)", (int)err);

    GetEOF(refNum, &fileSize);
    if (fileSize > 256L * 1024) {
        FSClose(refNum);
        return snprintf(out, (size_t)out_cap,
                        "Error: file too large (%ld bytes, max 256KB)", fileSize);
    }

    buf = (char *)NewPtr(fileSize + 1);
    if (!buf) {
        FSClose(refNum);
        return snprintf(out, (size_t)out_cap, "Error: out of memory");
    }

    {
        long count = fileSize;
        err = FSRead(refNum, &count, buf);
        FSClose(refNum);
        if (err != noErr && err != eofErr) {
            DisposePtr(buf);
            return snprintf(out, (size_t)out_cap, "Error: read failed (%d)", (int)err);
        }
        fileSize = count;
    }
    buf[fileSize] = '\0';

    if (limit <= 0) limit = 2000;

    /* Walk lines, output with line numbers */
    written = 0;
    lineNum = 0;
    i = 0;
    {
        int linesOutput = 0;
        int totalLines = count_lines(buf, fileSize);

        while (i <= fileSize && linesOutput < limit) {
            /* Find end of current line */
            long lineStart = i;
            long lineEnd = i;
            while (lineEnd < fileSize && buf[lineEnd] != '\r' && buf[lineEnd] != '\n')
                lineEnd++;

            lineNum++;

            if (lineNum > offset) {
                /* Output this line with line number */
                int lineLen = (int)(lineEnd - lineStart);
                int n = snprintf(out + written, (size_t)(out_cap - written),
                                 "%4d\t", lineNum);
                if (n < 0 || written + n >= out_cap) break;
                written += n;

                /* Copy line content */
                if (lineLen > 0 && written + lineLen < out_cap - 2) {
                    memcpy(out + written, buf + lineStart, (size_t)lineLen);
                    written += lineLen;
                }
                out[written++] = '\n';
                linesOutput++;
            }

            /* Skip past line ending */
            i = lineEnd;
            if (i < fileSize) {
                if (buf[i] == '\r') i++;
                if (i < fileSize && buf[i] == '\n') i++;
            }
            if (i == lineEnd) i++; /* safety: always advance */
        }

        /* Truncation indicator */
        if (lineNum < totalLines) {
            int remaining = totalLines - lineNum;
            int n = snprintf(out + written, (size_t)(out_cap - written),
                             "[... %d more lines. Use offset=%d to continue reading]\n",
                             remaining, lineNum);
            if (n > 0 && written + n < out_cap) written += n;
        }
    }

    DisposePtr(buf);
    out[written] = '\0';
    return written;
}

/* ── write_file ── */

int tool_write_file(const char *hfs_path, const char *content, int content_len,
                    char *out, int out_cap)
{
    FSSpec spec;
    short refNum;
    OSErr err;

    err = path_to_fsspec(hfs_path, &spec);
    if (err == fnfErr) {
        err = FSpCreate(&spec, 'CLWS', 'TEXT', smSystemScript);
        if (err != noErr)
            return snprintf(out, (size_t)out_cap, "Error: create failed (%d)", (int)err);
        path_to_fsspec(hfs_path, &spec);
    } else if (err != noErr) {
        return snprintf(out, (size_t)out_cap, "Error: path resolve failed (%d)", (int)err);
    }

    err = FSpOpenDF(&spec, fsWrPerm, &refNum);
    if (err != noErr)
        return snprintf(out, (size_t)out_cap, "Error: cannot open for write (%d)", (int)err);

    {
        long count = (long)content_len;
        err = FSWrite(refNum, &count, content);
        SetEOF(refNum, count);
        FSClose(refNum);
    }

    if (err != noErr)
        return snprintf(out, (size_t)out_cap, "Error: write failed (%d)", (int)err);

    return snprintf(out, (size_t)out_cap, "Wrote %d bytes to %s", content_len, hfs_path);
}

/* ── edit_file (search-and-replace) ── */

int tool_edit_file(const char *hfs_path,
                   const char *old_str, int old_len,
                   const char *new_str, int new_len,
                   char *out, int out_cap)
{
    FSSpec spec;
    short refNum;
    long fileSize;
    char *buf;
    char *match;
    char *second;
    long newSize;
    long matchOff;
    OSErr err;

    if (old_len <= 0)
        return snprintf(out, (size_t)out_cap, "Error: old_string is empty");
    if (old_len == new_len && memcmp(old_str, new_str, (size_t)old_len) == 0)
        return snprintf(out, (size_t)out_cap, "Error: old_string and new_string are identical");

    err = path_to_fsspec(hfs_path, &spec);
    if (err != noErr)
        return snprintf(out, (size_t)out_cap, "Error: file not found (%d). "
                        "Use read_file to verify the path.", (int)err);

    err = FSpOpenDF(&spec, fsRdWrPerm, &refNum);
    if (err != noErr)
        return snprintf(out, (size_t)out_cap, "Error: cannot open (%d)", (int)err);

    GetEOF(refNum, &fileSize);
    if (fileSize > 256L * 1024) {
        FSClose(refNum);
        return snprintf(out, (size_t)out_cap, "Error: file too large (%ld bytes)", fileSize);
    }

    /* Read entire file */
    newSize = fileSize - old_len + new_len;
    {
        long allocSize = fileSize > newSize ? fileSize : newSize;
        buf = (char *)NewPtr(allocSize + 1);
    }
    if (!buf) {
        FSClose(refNum);
        return snprintf(out, (size_t)out_cap, "Error: out of memory");
    }

    {
        long count = fileSize;
        err = FSRead(refNum, &count, buf);
        if (err != noErr && err != eofErr) {
            FSClose(refNum);
            DisposePtr(buf);
            return snprintf(out, (size_t)out_cap, "Error: read failed (%d)", (int)err);
        }
        fileSize = count;
    }
    buf[fileSize] = '\0';

    /* Find old_str — must be NUL-terminated for strstr, but old_str
     * may contain NULs. Use memmem-style search. */
    match = NULL;
    {
        long i;
        for (i = 0; i <= fileSize - old_len; i++) {
            if (memcmp(buf + i, old_str, (size_t)old_len) == 0) {
                match = buf + i;
                break;
            }
        }
    }

    if (!match) {
        FSClose(refNum);
        DisposePtr(buf);
        return snprintf(out, (size_t)out_cap,
                        "Error: old_string not found in file. "
                        "Use read_file to check current contents before retrying.");
    }

    /* Check uniqueness — search for a second occurrence */
    matchOff = (long)(match - buf);
    second = NULL;
    {
        long i;
        for (i = matchOff + old_len; i <= fileSize - old_len; i++) {
            if (memcmp(buf + i, old_str, (size_t)old_len) == 0) {
                second = buf + i;
                break;
            }
        }
    }

    if (second) {
        FSClose(refNum);
        DisposePtr(buf);
        return snprintf(out, (size_t)out_cap,
                        "Error: old_string appears multiple times in file. "
                        "Include more surrounding context to make it unique.");
    }

    /* Splice: shift tail, insert new_str */
    {
        long tailStart = matchOff + old_len;
        long tailLen = fileSize - tailStart;
        memmove(buf + matchOff + new_len, buf + tailStart, (size_t)tailLen);
        memcpy(buf + matchOff, new_str, (size_t)new_len);
    }

    /* Write back */
    SetFPos(refNum, fsFromStart, 0);
    {
        long count = newSize;
        err = FSWrite(refNum, &count, buf);
        SetEOF(refNum, newSize);
    }
    FSClose(refNum);
    DisposePtr(buf);

    if (err != noErr)
        return snprintf(out, (size_t)out_cap, "Error: write failed (%d)", (int)err);

    return snprintf(out, (size_t)out_cap, "Edited %s (replaced %d bytes with %d bytes)",
                    hfs_path, old_len, new_len);
}
