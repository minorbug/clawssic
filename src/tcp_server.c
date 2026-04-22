/*
 * tcp_server.c — Open Transport TCP server for Classic Control.
 *
 * Listens on a port, accepts one client at a time, provides
 * line-buffered read/write. Uses async OT with notifier + pump
 * pattern (same as certainly's ot_transport.c but server-side).
 */

#include "tcp_server.h"
#include <OpenTransport.h>
#include <OpenTptInternet.h>
#include <Memory.h>
#include <string.h>

/* States */
typedef enum {
    kTCP_Idle,
    kTCP_Listening,
    kTCP_Connected,
    kTCP_Error
} TCPState;

/* Read buffer — accumulates incoming data until \n */
#define kRecvBufSize  (64 * 1024)
#define kSendBufSize  (64 * 1024)

static EndpointRef  gListenEP    = NULL;
static EndpointRef  gAcceptEP    = NULL;
static TCPState     gState       = kTCP_Idle;
static unsigned short gPort      = 0;

/* Notifier flags */
static volatile Boolean gListenReady    = false;
static volatile Boolean gDataAvailable  = false;
static volatile Boolean gDisconnected   = false;
static volatile Boolean gOrdRelReceived = false;

/* Buffers */
static char *gRecvBuf     = NULL;
static int   gRecvLen     = 0;

/* Notifier callback — runs at interrupt time */
static pascal void tcp_notifier(void *context, OTEventCode event,
                                OTResult result, void *cookie)
{
    (void)context; (void)result; (void)cookie;
    switch (event) {
    case T_LISTEN:
        gListenReady = true;
        break;
    case T_DATA:
    case T_EXDATA:
        gDataAvailable = true;
        break;
    case T_ORDREL:
        gOrdRelReceived = true;
        break;
    case T_DISCONNECT:
        gDisconnected = true;
        break;
    default:
        break;
    }
}

static void close_client(void)
{
    if (gAcceptEP) {
        OTSndDisconnect(gAcceptEP, NULL);
        OTCloseProvider(gAcceptEP);
        gAcceptEP = NULL;
    }
    gRecvLen = 0;
    gDataAvailable = false;
    gDisconnected = false;
    gOrdRelReceived = false;
    gState = kTCP_Listening;
}

int tcp_server_init(unsigned short port)
{
    OSStatus err;
    OTConfigurationRef config;
    TBind bindReq;
    InetAddress addr;

    gPort = port;

    /* Allocate receive buffer */
    gRecvBuf = (char *)NewPtrClear(kRecvBufSize);
    if (!gRecvBuf) return -1;

    /* Create listening endpoint with qlen > 0 */
    config = OTCreateConfiguration("tilisten,tcp");
    if (!config) return -1;

    gListenEP = OTOpenEndpoint(config, 0, NULL, &err);
    if (err != noErr) return -1;

    OTInstallNotifier(gListenEP, tcp_notifier, NULL);
    OTSetAsynchronous(gListenEP);
    OTSetNonBlocking(gListenEP);

    /* Bind to port with listen queue of 1 */
    OTInitInetAddress(&addr, port, 0);
    bindReq.addr.maxlen = sizeof(addr);
    bindReq.addr.len    = sizeof(addr);
    bindReq.addr.buf    = (unsigned char *)&addr;
    bindReq.qlen        = 1;

    err = OTBind(gListenEP, &bindReq, NULL);
    if (err != noErr && err != kOTNoDataErr) return -1;

    gState = kTCP_Listening;
    return 0;
}

void tcp_server_pump(void)
{
    OSStatus err;

    if (gState == kTCP_Listening && gListenReady) {
        /* Accept incoming connection */
        TCall call;
        InetAddress clientAddr;
        OTConfigurationRef accConfig;

        call.addr.maxlen = sizeof(clientAddr);
        call.addr.len    = 0;
        call.addr.buf    = (unsigned char *)&clientAddr;
        call.opt.maxlen  = 0;
        call.opt.len     = 0;
        call.opt.buf     = NULL;
        call.udata.maxlen = 0;
        call.udata.len   = 0;
        call.udata.buf   = NULL;

        err = OTListen(gListenEP, &call);
        if (err != noErr) {
            gListenReady = false;
            return;
        }

        /* Create endpoint for accepted connection */
        accConfig = OTCreateConfiguration("tcp");
        if (!accConfig) {
            OTSndDisconnect(gListenEP, &call);
            gListenReady = false;
            return;
        }
        gAcceptEP = OTOpenEndpoint(accConfig, 0, NULL, &err);
        if (err != noErr) {
            OTSndDisconnect(gListenEP, &call);
            gListenReady = false;
            return;
        }

        OTInstallNotifier(gAcceptEP, tcp_notifier, NULL);
        OTSetAsynchronous(gAcceptEP);
        OTSetNonBlocking(gAcceptEP);

        /* Bind accept endpoint */
        {
            TBind abind;
            InetAddress aaddr;
            OTInitInetAddress(&aaddr, 0, 0);
            abind.addr.maxlen = sizeof(aaddr);
            abind.addr.len    = sizeof(aaddr);
            abind.addr.buf    = (unsigned char *)&aaddr;
            abind.qlen        = 0;
            OTBind(gAcceptEP, &abind, NULL);
        }

        err = OTAccept(gListenEP, gAcceptEP, &call);
        if (err != noErr && err != kOTNoDataErr) {
            OTCloseProvider(gAcceptEP);
            gAcceptEP = NULL;
            gListenReady = false;
            return;
        }

        gListenReady = false;
        gState = kTCP_Connected;
        gRecvLen = 0;
    }

    if (gState == kTCP_Connected) {
        /* Check for disconnect */
        if (gDisconnected || gOrdRelReceived) {
            close_client();
            return;
        }

        /* Read available data */
        if (gDataAvailable) {
            gDataAvailable = false;
            while (gRecvLen < kRecvBufSize - 1) {
                OTFlags flags = 0;
                OTResult n = OTRcv(gAcceptEP,
                                   gRecvBuf + gRecvLen,
                                   (size_t)(kRecvBufSize - 1 - gRecvLen),
                                   &flags);
                if (n > 0) {
                    gRecvLen += (int)n;
                } else {
                    break;
                }
            }
        }
    }
}

int tcp_server_has_line(void)
{
    int i;
    if (gState != kTCP_Connected || gRecvLen == 0) return 0;
    for (i = 0; i < gRecvLen; i++) {
        if (gRecvBuf[i] == '\n') return 1;
    }
    return 0;
}

int tcp_server_read_line(char *buf, int cap)
{
    int i;
    int lineLen;

    if (gState != kTCP_Connected || gRecvLen == 0) return -1;

    /* Find newline */
    lineLen = -1;
    for (i = 0; i < gRecvLen; i++) {
        if (gRecvBuf[i] == '\n') {
            lineLen = i;
            break;
        }
    }
    if (lineLen < 0) return -1;

    /* Copy line (without \n) */
    if (lineLen >= cap) lineLen = cap - 1;
    memcpy(buf, gRecvBuf, (size_t)lineLen);
    buf[lineLen] = '\0';

    /* Shift remaining data */
    {
        int remaining = gRecvLen - (i + 1);
        if (remaining > 0) {
            memmove(gRecvBuf, gRecvBuf + i + 1, (size_t)remaining);
        }
        gRecvLen = remaining;
    }

    return lineLen;
}

int tcp_server_write_line(const char *buf, int len)
{
    OTResult n;
    int sent;

    if (gState != kTCP_Connected || !gAcceptEP) return -1;

    /* Send data */
    sent = 0;
    while (sent < len) {
        n = OTSnd(gAcceptEP, (void *)(buf + sent),
                  (size_t)(len - sent), 0);
        if (n > 0) {
            sent += (int)n;
        } else if (n == kOTFlowErr) {
            /* Flow control — yield and retry */
            continue;
        } else {
            return -1;
        }
    }

    /* Send newline */
    {
        char nl = '\n';
        n = OTSnd(gAcceptEP, &nl, 1, 0);
        if (n < 0 && n != kOTFlowErr) return -1;
    }

    return 0;
}

int tcp_server_write_raw(const char *buf, long len)
{
    long sent = 0;
    OTResult n;

    if (gState != kTCP_Connected || !gAcceptEP) return -1;

    while (sent < len) {
        long chunk = len - sent;
        if (chunk > 32768) chunk = 32768;
        n = OTSnd(gAcceptEP, (void *)(buf + sent), (size_t)chunk, 0);
        if (n > 0) {
            sent += n;
        } else if (n == kOTFlowErr) {
            /* Flow control — yield and retry */
            continue;
        } else {
            return -1;
        }
    }
    return 0;
}

int tcp_server_is_connected(void)
{
    return gState == kTCP_Connected;
}

void tcp_server_shutdown(void)
{
    if (gAcceptEP) {
        OTCloseProvider(gAcceptEP);
        gAcceptEP = NULL;
    }
    if (gListenEP) {
        OTCloseProvider(gListenEP);
        gListenEP = NULL;
    }
    if (gRecvBuf) {
        DisposePtr(gRecvBuf);
        gRecvBuf = NULL;
    }
    gState = kTCP_Idle;
}
