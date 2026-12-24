#ifndef AMIVNC_NET_H
#define AMIVNC_NET_H

#include <stddef.h>

#define NET_RX_BUF_SIZE 16384

typedef struct VncNet {
    long          sock;
    int           connected;
    unsigned int  rx_pos;
    unsigned int  rx_len;
    unsigned long bytes_rx;
    unsigned long bytes_tx;
    char          last_err[192];
    unsigned char rx_buf[NET_RX_BUF_SIZE];
} VncNet;

/* Open/close networking library (bsdsocket.library on AmigaOS) */
int  net_global_init(char *err_buf, size_t err_sz);
void net_global_cleanup(void);

/* Initialize / connect / close a TCP connection */
void net_init(VncNet *net);
int  net_connect(VncNet *net, const char *host, int port);
void net_close(VncNet *net);

/* How many unread bytes are already buffered in user-space rx_buf */
static inline unsigned int net_buffered_bytes(const VncNet *net) {
    return net->rx_len - net->rx_pos;
}

/*
 * Wait until socket has data to read, timeout_ms elapses, or any Exec signal
 * in *inout_signals fires.
 * Returns:
 *   > 0 : socket is readable (or buffered data is already ready)
 *     0 : timeout or Amiga Exec signal woke us up (check *inout_signals)
 *   < 0 : error
 */
int net_wait(VncNet *net, unsigned long timeout_ms, unsigned long *inout_signals);

/* Exact blocking reads/writes (returns 0 on success, -1 on EOF/error) */
int net_read_exact(VncNet *net, void *dst, size_t len);
int net_skip_exact(VncNet *net, size_t len);
int net_write_all(VncNet *net, const void *src, size_t len);

/* Big-endian network integer helpers */
int net_read_u8(VncNet *net, unsigned char *out);
int net_read_u16(VncNet *net, unsigned short *out);
int net_read_u32(VncNet *net, unsigned long *out);

#endif /* AMIVNC_NET_H */
