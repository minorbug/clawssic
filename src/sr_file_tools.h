#ifndef SCRIPTRUNNER_FILE_TOOLS_H
#define SCRIPTRUNNER_FILE_TOOLS_H

#ifdef __cplusplus
extern "C" {
#endif

/*
 * List files in a directory given an HFS colon-separated path.
 * Writes tab-separated lines to out: "name\ttype\tsize\n"
 * Returns bytes written, or -1 on error (writes error message to out).
 */
int tool_list_files(const char *hfs_path, char *out, int out_cap);

/*
 * Read a text file with line numbers.
 * offset = first line to return (0-based), limit = max lines (0 = all).
 * Output format: "  1\tcontent of line 1\n  2\tcontent of line 2\n..."
 * Appends "[... N more lines]" if truncated.
 * Returns bytes written.
 */
int tool_read_file(const char *hfs_path, int offset, int limit,
                   char *out, int out_cap);

/*
 * Write content to a text file at an HFS path. Creates the file if
 * it doesn't exist (creator 'CLWS', type 'TEXT'). Overwrites if it does.
 * Returns bytes written to out (a status message).
 */
int tool_write_file(const char *hfs_path, const char *content, int content_len,
                    char *out, int out_cap);

/*
 * Edit a file by search-and-replace. Finds old_str in the file (must
 * appear exactly once), replaces it with new_str, writes file back.
 * Returns a status message in out.
 */
int tool_edit_file(const char *hfs_path,
                   const char *old_str, int old_len,
                   const char *new_str, int new_len,
                   char *out, int out_cap);

#ifdef __cplusplus
}
#endif

#endif
