#ifndef CLAWSSIC_TCP_SERVER_H
#define CLAWSSIC_TCP_SERVER_H

#include <OpenTransport.h>
#include <OpenTptInternet.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize the TCP server. Call after InitOpenTransport.
 * Returns 0 on success, -1 on error. */
int tcp_server_init(unsigned short port);

/* Pump the TCP server. Call from main event loop on every iteration.
 * Accepts connections, reads data, etc. Non-blocking. */
void tcp_server_pump(void);

/* Check if a complete line (ending in \n) is available.
 * Returns 1 if a line is ready, 0 if not. */
int tcp_server_has_line(void);

/* Read one line into buf (up to cap bytes). Strips trailing \n.
 * Returns bytes read, or -1 if no line available. */
int tcp_server_read_line(char *buf, int cap);

/* Write a line to the connected client. Appends \n automatically.
 * Returns 0 on success, -1 on error. */
int tcp_server_write_line(const char *buf, int len);

/* Write raw bytes to the connected client (no \n appended).
 * Sends in chunks of up to 32KB. Returns 0 on success, -1 on error. */
int tcp_server_write_raw(const char *buf, long len);

/* Check if a client is connected. */
int tcp_server_is_connected(void);

/* Shut down the TCP server. */
void tcp_server_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif
