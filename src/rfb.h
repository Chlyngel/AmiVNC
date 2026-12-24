#ifndef AMIVNC_RFB_H
#define AMIVNC_RFB_H

#include "amivnc.h"
#include "net.h"

#include <zlib.h>

/* RFB Security Types (RFC 6143 + Apple Remote Desktop) */
#define RFB_SEC_INVALID   0
#define RFB_SEC_NONE      1
#define RFB_SEC_VNCAUTH   2
#define RFB_SEC_ARD       30  /* macOS Screen Sharing / ARD DH + MD5 + AES-128 */

/* Standard RFB Client-to-Server Message Types */
#define RFB_C2S_SET_PIXEL_FORMAT           0
#define RFB_C2S_SET_ENCODINGS              2
#define RFB_C2S_FRAMEBUFFER_UPDATE_REQUEST 3
#define RFB_C2S_KEY_EVENT                  4
#define RFB_C2S_POINTER_EVENT              5
#define RFB_C2S_CLIENT_CUT_TEXT            6

/* Standard RFB Server-to-Client Message Types */
#define RFB_S2C_FRAMEBUFFER_UPDATE         0
#define RFB_S2C_SET_COLOUR_MAP_ENTRIES     1
#define RFB_S2C_BELL                       2
#define RFB_S2C_SERVER_CUT_TEXT            3

/* Standard RFB Encodings */
#define RFB_ENC_RAW           0L
#define RFB_ENC_COPYRECT      1L
#define RFB_ENC_RRE           2L
#define RFB_ENC_CORRE         4L
#define RFB_ENC_HEXTILE       5L
#define RFB_ENC_ZRLE          16L
#define RFB_ENC_LASTRECT      (-224L)
#define RFB_ENC_DESKTOPSIZE   (-223L)

/* Hextile subencoding mask bits */
#define RFB_HEXTILE_RAW                  0x01
#define RFB_HEXTILE_BG_SPECIFIED         0x02
#define RFB_HEXTILE_FG_SPECIFIED         0x04
#define RFB_HEXTILE_ANY_SUBRECTS         0x08
#define RFB_HEXTILE_SUBRECTS_COLOURED    0x10

/* RFB PixelFormat (16 bytes on wire) */
typedef struct RfbPixelFormat {
    unsigned char  bpp;          /* 8, 16, or 32 on wire */
    unsigned char  depth;        /* 8, 15, or 24 */
    unsigned char  big_endian;   /* 0 (little-endian wire format for Mac/PC compatibility) */
    unsigned char  true_colour;  /* 1 */
    unsigned short red_max;
    unsigned short green_max;
    unsigned short blue_max;
    unsigned char  red_shift;
    unsigned char  green_shift;
    unsigned char  blue_shift;
} RfbPixelFormat;

struct RfbClient;

/* Callbacks from RFB decoder into UI/Renderer */
typedef struct RfbCallbacks {
    /*
     * Prompt user for credentials:
     *   - allow_user == 1 : server supports macOS ARD Type 30 (Username + Password).
     *                       If require_user == 0, server ALSO supports VNC Type 2
     *                       (user may leave Username blank for VNC-only password).
     *   - allow_user == 0 : classic VNC Type 2 password-only prompt.
     * Return 1 if accepted, 0 if cancelled.
     */
    int  (*prompt_credentials)(void *user, int allow_user, int require_user,
                               char *user_buf, size_t user_sz,
                               char *pw_buf, size_t pw_sz);

    /* Called with SCALED framebuffer coordinates (bx, by, bw, bh) whenever updated */
    void (*on_rect_updated)(void *user, int bx, int by, int bw, int bh);

    /* Called when remote DesktopSize or local scale changes framebuffer dimensions */
    int  (*on_desktop_resize)(void *user, int new_buf_w, int new_buf_h);

    /* Called periodically between rectangles during multi-rect updates to pump UI events */
    int  (*on_yield_ui)(void *user);

    /* Called on RFB Bell message */
    void (*on_bell)(void *user);
} RfbCallbacks;

#define ZRLE_IN_CHUNK  4096
#define ZRLE_OUT_CHUNK 16384

typedef struct RfbClient {
    VncNet          net;
    int             proto_major;
    int             proto_minor;
    int             srv_minor_raw;     /* e.g. 889 on macOS Screen Sharing */
    int             is_apple_server;   /* 1 when macOS screensharingd detected */
    int             auth_type_used;    /* RFB_SEC_* */

    /* Remote true desktop dimensions vs local pre-scaled framebuffer dimensions */
    unsigned short  remote_width;
    unsigned short  remote_height;
    int             fb_scale;          /* 1, 2, 4, or 8 */
    unsigned short  fb_width;          /* (remote_width  + fb_scale - 1) / fb_scale */
    unsigned short  fb_height;         /* (remote_height + fb_scale - 1) / fb_scale */

    RfbPixelFormat  fmt;
    int             wire_bpp;          /* 8, 16, or 32 on wire */
    int             color_mode;        /* VNC_COLOR_8BIT, VNC_COLOR_16BIT, VNC_COLOR_24BIT */
    int             use_fb32;          /* 1 if pixels stored in fb32, 0 if stored in fb8 */
    unsigned char  *fb8;               /* 1 byte/pixel BGR233 */
    unsigned long  *fb32;              /* 4 bytes/pixel 0x00RRGGBB */

    /* Persistent zlib stream for ZRLE (RFC 6143 Section 7.7.6) */
    z_stream        zs;
    int             zs_init;
    unsigned long   zrle_rem_in;
    unsigned int    zrle_out_pos;
    unsigned int    zrle_out_len;
    unsigned char  *zrle_in_buf;
    unsigned char  *zrle_out_buf;

    char            desktop_name[128];
    unsigned long   rects_rx;
    unsigned long   frames_rx;
    int             update_requested;
    char            last_err[192];
    RfbCallbacks    cb;
    void           *cb_user;
} RfbClient;

/* Convert 8-bit BGR233 pixel byte (BBGGGRRR) to 0x00RRGGBB */
unsigned long rfb_bgr233_to_rgb32(unsigned char pix);

/* Initialize / free client state and framebuffer memory */
void rfb_client_init(RfbClient *cl, const RfbCallbacks *cb, void *cb_user);
void rfb_client_free(RfbClient *cl);
int  rfb_alloc_framebuffer(RfbClient *cl, int remote_w, int remote_h,
                           int requested_scale, int color_mode);

/* Perform full RFB handshake, auth (None / VNC / Apple ARD), init, pixel format & encodings */
int  rfb_connect_and_handshake(RfbClient *cl, VncConfig *cfg);

/* Configure pixel format & encodings on an active connection */
int  rfb_send_pixel_format(RfbClient *cl, int color_mode);
int  rfb_send_encodings(RfbClient *cl, int raw_only);

/* Client-to-server input & update requests (coordinates in REMOTE desktop space) */
int  rfb_request_update(RfbClient *cl, int incremental, int rx, int ry, int rw, int rh);
int  rfb_send_key_event(RfbClient *cl, int down, unsigned long keysym);
int  rfb_send_pointer_event(RfbClient *cl, unsigned char button_mask, int rx, int ry);
int  rfb_send_ctrl_alt_del(RfbClient *cl);

/* Read and process one server-to-client message */
int  rfb_handle_server_message(RfbClient *cl);

#endif /* AMIVNC_RFB_H */
