#include "net.h"

#include <stdio.h>
#include <string.h>

#include <exec/types.h>
#include <dos/dos.h>
#include <proto/exec.h>

#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/errno.h>
#include <proto/bsdsocket.h>

struct Library *SocketBase = NULL;

int net_global_init(char *err_buf, size_t err_sz) {
    if (SocketBase) return 0;
    SocketBase = OpenLibrary((STRPTR)"bsdsocket.library", 3);
    if (!SocketBase) {
        if (err_buf && err_sz > 0) {
            snprintf(err_buf, err_sz,
                     "Cannot open bsdsocket.library v3+.\n"
                     "Start your Amiga TCP/IP stack (Roadshow/Miami/AmiTCP)\n"
                     "or enable bsdsocket.library in Amiberry/UAE.");
        }
        return -1;
    }
    /* Prevent automatic Ctrl-C abort inside bsdsocket; we handle signals cleanly */
    SetSocketSignals(0UL, 0UL, 0UL);
    return 0;
}

void net_global_cleanup(void) {
    if (SocketBase) {
        CloseLibrary(SocketBase);
        SocketBase = NULL;
    }
}

void net_init(VncNet *net) {
    memset(net, 0, sizeof(*net));
    net->sock = -1;
}

void net_close(VncNet *net) {
    if (!net) return;
    if (net->sock >= 0 && SocketBase) {
        CloseSocket(net->sock);
    }
    net->sock = -1;
    net->connected = 0;
    net->rx_pos = 0;
    net->rx_len = 0;
}

int net_connect(VncNet *net, const char *host, int port) {
    struct sockaddr_in sin;
    in_addr_t ip_addr;
    LONG sock;
    LONG one = 1;

    net_close(net);
    net->bytes_rx = 0;
    net->bytes_tx = 0;

    if (!SocketBase) {
        if (net_global_init(net->last_err, sizeof(net->last_err)) != 0) {
            return -1;
        }
    }

    memset(&sin, 0, sizeof(sin));
    sin.sin_family = AF_INET;
    sin.sin_port   = htons((unsigned short)port);

    ip_addr = inet_addr((STRPTR)host);
    if (ip_addr == INADDR_NONE && strcmp(host, "255.255.255.255") != 0) {
        struct hostent *he = gethostbyname((STRPTR)host);
        if (!he || !he->h_addr_list || !he->h_addr_list[0]) {
            snprintf(net->last_err, sizeof(net->last_err),
                     "Cannot resolve host '%s'", host);
            return -1;
        }
        memcpy(&sin.sin_addr, he->h_addr_list[0], 4);
    } else {
        sin.sin_addr.s_addr = ip_addr;
    }

    sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        snprintf(net->last_err, sizeof(net->last_err),
                 "socket() failed (errno %ld)", (long)Errno());
        return -1;
    }

    setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, (APTR)&one, sizeof(one));
    setsockopt(sock, SOL_SOCKET, SO_KEEPALIVE, (APTR)&one, sizeof(one));

    if (connect(sock, (struct sockaddr *)&sin, sizeof(sin)) < 0) {
        LONG err = Errno();
        CloseSocket(sock);
        snprintf(net->last_err, sizeof(net->last_err),
                 "Connect to %s:%d failed (errno %ld)", host, port, (long)err);
        return -1;
    }

    net->sock = sock;
    net->connected = 1;
    return 0;
}

int net_wait(VncNet *net, unsigned long timeout_ms, unsigned long *inout_signals) {
    fd_set rfds;
    struct timeval tv;
    struct timeval *tvp = NULL;
    LONG rc;

    if (!net || net->sock < 0) return -1;

    if (net_buffered_bytes(net) > 0) {
        if (inout_signals) *inout_signals = 0;
        return 1;
    }

    FD_ZERO(&rfds);
    FD_SET(net->sock, &rfds);

    if (timeout_ms != 0xFFFFFFFFUL) {
        tv.tv_secs  = timeout_ms / 1000UL;
        tv.tv_micro = (timeout_ms % 1000UL) * 1000UL;
        tvp = &tv;
    }

    rc = WaitSelect(net->sock + 1, (APTR)&rfds, NULL, NULL, tvp, inout_signals);
    if (rc < 0) {
        LONG err = Errno();
        if (err == EINTR) {
            return 0;
        }
        snprintf(net->last_err, sizeof(net->last_err),
                 "WaitSelect error (errno %ld)", (long)err);
        return -1;
    }
    if (rc > 0 && FD_ISSET(net->sock, &rfds)) {
        return 1;
    }
    return 0;
}

static int net_fill_buffer(VncNet *net) {
    for (;;) {
        LONG n = recv(net->sock, (APTR)net->rx_buf, (LONG)sizeof(net->rx_buf), 0);
        if (n > 0) {
            net->rx_pos = 0;
            net->rx_len = (unsigned int)n;
            net->bytes_rx += (unsigned long)n;
            return 0;
        }
        if (n == 0) {
            snprintf(net->last_err, sizeof(net->last_err), "Connection closed by peer");
            return -1;
        }
        if (Errno() == EINTR) {
            continue;
        }
        snprintf(net->last_err, sizeof(net->last_err),
                 "Socket recv failed (errno %ld)", (long)Errno());
        return -1;
    }
}

int net_read_exact(VncNet *net, void *dst, size_t len) {
    unsigned char *out = (unsigned char *)dst;
    size_t rem = len;

    while (rem > 0) {
        unsigned int avail = net->rx_len - net->rx_pos;
        if (avail > 0) {
            size_t take = (rem < (size_t)avail) ? rem : (size_t)avail;
            memcpy(out, net->rx_buf + net->rx_pos, take);
            net->rx_pos += (unsigned int)take;
            out += take;
            rem -= take;
            continue;
        }

        /* Large block fast-path: recv directly into destination buffer */
        if (rem >= sizeof(net->rx_buf)) {
            LONG n = recv(net->sock, (APTR)out, (LONG)rem, 0);
            if (n > 0) {
                net->bytes_rx += (unsigned long)n;
                out += (size_t)n;
                rem -= (size_t)n;
                continue;
            }
            if (n == 0) {
                snprintf(net->last_err, sizeof(net->last_err), "Connection closed");
                return -1;
            }
            if (Errno() == EINTR) continue;
            snprintf(net->last_err, sizeof(net->last_err),
                     "Socket recv failed (errno %ld)", (long)Errno());
            return -1;
        }

        if (net_fill_buffer(net) != 0) {
            return -1;
        }
    }
    return 0;
}

int net_skip_exact(VncNet *net, size_t len) {
    unsigned char sink[256];
    while (len > 0) {
        size_t chunk = (len > sizeof(sink)) ? sizeof(sink) : len;
        if (net_read_exact(net, sink, chunk) != 0) return -1;
        len -= chunk;
    }
    return 0;
}

int net_write_all(VncNet *net, const void *src, size_t len) {
    const unsigned char *p = (const unsigned char *)src;
    size_t rem = len;

    if (!net || net->sock < 0) return -1;
    while (rem > 0) {
        LONG n = send(net->sock, (APTR)p, (LONG)rem, 0);
        if (n > 0) {
            net->bytes_tx += (unsigned long)n;
            p   += (size_t)n;
            rem -= (size_t)n;
            continue;
        }
        if (n < 0 && Errno() == EINTR) {
            continue;
        }
        snprintf(net->last_err, sizeof(net->last_err),
                 "Socket send failed (errno %ld)", (long)Errno());
        return -1;
    }
    return 0;
}

int net_read_u8(VncNet *net, unsigned char *out) {
    if (net->rx_pos < net->rx_len) {
        *out = net->rx_buf[net->rx_pos++];
        return 0;
    }
    return net_read_exact(net, out, 1);
}

int net_read_u16(VncNet *net, unsigned short *out) {
    unsigned char b[2];
    if (net->rx_len - net->rx_pos >= 2) {
        b[0] = net->rx_buf[net->rx_pos];
        b[1] = net->rx_buf[net->rx_pos + 1];
        net->rx_pos += 2;
    } else if (net_read_exact(net, b, 2) != 0) {
        return -1;
    }
    *out = (unsigned short)(((unsigned short)b[0] << 8) | b[1]);
    return 0;
}

int net_read_u32(VncNet *net, unsigned long *out) {
    unsigned char b[4];
    if (net->rx_len - net->rx_pos >= 4) {
        memcpy(b, net->rx_buf + net->rx_pos, 4);
        net->rx_pos += 4;
    } else if (net_read_exact(net, b, 4) != 0) {
        return -1;
    }
    *out = ((unsigned long)b[0] << 24) |
           ((unsigned long)b[1] << 16) |
           ((unsigned long)b[2] <<  8) |
           ((unsigned long)b[3]);
    return 0;
}
