#include "net.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

int net_global_init(char *err_buf, size_t err_sz) {
    (void)err_buf; (void)err_sz;
    return 0;
}

void net_global_cleanup(void) {}

void net_init(VncNet *net) {
    memset(net, 0, sizeof(*net));
    net->sock = -1;
}

void net_close(VncNet *net) {
    if (!net) return;
    if (net->sock >= 0) close((int)net->sock);
    net->sock = -1;
    net->connected = 0;
    net->rx_pos = 0;
    net->rx_len = 0;
}

int net_connect(VncNet *net, const char *host, int port) {
    struct sockaddr_in sin;
    int sock;
    int one = 1;

    net_close(net);
    if (strncmp(host, "fd:", 3) == 0) {
        net->sock = atoi(host + 3);
        net->connected = (net->sock >= 0) ? 1 : 0;
        return (net->sock >= 0) ? 0 : -1;
    }
    memset(&sin, 0, sizeof(sin));
    sin.sin_family = AF_INET;
    sin.sin_port   = htons((unsigned short)port);
    if (inet_pton(AF_INET, host, &sin.sin_addr) != 1) {
        struct hostent *he = gethostbyname(host);
        if (!he || !he->h_addr_list || !he->h_addr_list[0]) {
            snprintf(net->last_err, sizeof(net->last_err), "Cannot resolve %s", host);
            return -1;
        }
        memcpy(&sin.sin_addr, he->h_addr_list[0], 4);
    }

    sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) return -1;
    setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    if (connect(sock, (struct sockaddr *)&sin, sizeof(sin)) < 0) {
        close(sock);
        snprintf(net->last_err, sizeof(net->last_err), "connect failed");
        return -1;
    }
    net->sock = sock;
    net->connected = 1;
    return 0;
}

int net_wait(VncNet *net, unsigned long timeout_ms, unsigned long *inout_signals) {
    fd_set rfds;
    struct timeval tv;
    int rc;
    if (inout_signals) *inout_signals = 0;
    if (net_buffered_bytes(net) > 0) return 1;
    FD_ZERO(&rfds);
    FD_SET((int)net->sock, &rfds);
    tv.tv_sec  = (long)(timeout_ms / 1000UL);
    tv.tv_usec = (int)((timeout_ms % 1000UL) * 1000UL);
    rc = select((int)net->sock + 1, &rfds, NULL, NULL, &tv);
    return (rc > 0 && FD_ISSET((int)net->sock, &rfds)) ? 1 : rc;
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
        ssize_t n = recv((int)net->sock, net->rx_buf, sizeof(net->rx_buf), 0);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            return -1;
        }
        net->rx_pos = 0;
        net->rx_len = (unsigned int)n;
        net->bytes_rx += (unsigned long)n;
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
    while (rem > 0) {
        ssize_t n = send((int)net->sock, p, rem, 0);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            return -1;
        }
        net->bytes_tx += (unsigned long)n;
        p += (size_t)n;
        rem -= (size_t)n;
    }
    return 0;
}

int net_read_u8(VncNet *net, unsigned char *out) {
    return net_read_exact(net, out, 1);
}

int net_read_u16(VncNet *net, unsigned short *out) {
    unsigned char b[2];
    if (net_read_exact(net, b, 2) != 0) return -1;
    *out = (unsigned short)(((unsigned short)b[0] << 8) | b[1]);
    return 0;
}

int net_read_u32(VncNet *net, unsigned long *out) {
    unsigned char b[4];
    if (net_read_exact(net, b, 4) != 0) return -1;
    *out = ((unsigned long)b[0] << 24) |
           ((unsigned long)b[1] << 16) |
           ((unsigned long)b[2] <<  8) |
           ((unsigned long)b[3]);
    return 0;
}
