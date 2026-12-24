#include "rfb.h"
#include "ard.h"
#include "des.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef AMIGA
#include <dos/dos.h>
#include <exec/memory.h>
#include <proto/dos.h>
#include <proto/exec.h>
static void *rfb_malloc(size_t sz) {
    return (void *)AllocVec((ULONG)sz, MEMF_ANY | MEMF_CLEAR);
}
static void rfb_free_mem(void *p) {
    if (p) FreeVec((APTR)p);
}
static void rfb_gather_entropy(RfbClient *cl, unsigned char out[48]) {
    struct DateStamp ds;
    ULONG words[12];
    memset(&ds, 0, sizeof(ds));
    DateStamp(&ds);
    words[0]  = (ULONG)ds.ds_Days;
    words[1]  = (ULONG)ds.ds_Minute;
    words[2]  = (ULONG)ds.ds_Tick;
    words[3]  = AvailMem(MEMF_ANY);
    words[4]  = AvailMem(MEMF_CHIP);
    words[5]  = AvailMem(MEMF_LARGEST);
    words[6]  = (ULONG)(uintptr_t)cl;
    words[7]  = (ULONG)(uintptr_t)&ds;
    words[8]  = (ULONG)cl->net.bytes_rx;
    words[9]  = (ULONG)cl->net.bytes_tx;
    words[10] = (ULONG)(uintptr_t)FindTask(NULL);
    words[11] = words[2] ^ 0xA55A3C69UL;
    memcpy(out, words, 48);
}
#else
#include <sys/time.h>
static void *rfb_malloc(size_t sz) {
    return calloc(1, sz);
}
static void rfb_free_mem(void *p) {
    free(p);
}
static void rfb_gather_entropy(RfbClient *cl, unsigned char out[48]) {
    struct timeval tv;
    FILE *urand = fopen("/dev/urandom", "rb");
    memset(out, 0, 48);
    if (urand) {
        (void)fread(out, 1, 48, urand);
        fclose(urand);
        return;
    }
    gettimeofday(&tv, NULL);
    memcpy(out, &tv, sizeof(tv) < 48 ? sizeof(tv) : 48);
    out[40] = (unsigned char)((uintptr_t)cl & 0xFFU);
}
#endif

static void put_u16_be(unsigned char *p, unsigned short v) {
    p[0] = (unsigned char)((v >> 8) & 0xFFU);
    p[1] = (unsigned char)(v & 0xFFU);
}

static void put_u32_be(unsigned char *p, unsigned long v) {
    p[0] = (unsigned char)((v >> 24) & 0xFFUL);
    p[1] = (unsigned char)((v >> 16) & 0xFFUL);
    p[2] = (unsigned char)((v >>  8) & 0xFFUL);
    p[3] = (unsigned char)(v & 0xFFUL);
}

static unsigned long get_u32_be(const unsigned char *p) {
    return ((unsigned long)p[0] << 24) |
           ((unsigned long)p[1] << 16) |
           ((unsigned long)p[2] <<  8) |
           ((unsigned long)p[3]);
}

unsigned long rfb_bgr233_to_rgb32(unsigned char pix) {
    unsigned long r = ((unsigned long)(pix & 0x07U) * 255UL + 3UL) / 7UL;
    unsigned long g = ((unsigned long)((pix >> 3) & 0x07U) * 255UL + 3UL) / 7UL;
    unsigned long b = ((unsigned long)((pix >> 6) & 0x03U) * 255UL + 1UL) / 3UL;
    return (r << 16) | (g << 8) | b;
}

static inline unsigned char rgb888_to_bgr233(unsigned int r, unsigned int g, unsigned int b) {
    return (unsigned char)(((b >> 6) << 6) | ((g >> 5) << 3) | (r >> 5));
}

static inline unsigned long decode_rgb555_pixel(const unsigned char b[2], int want_fb32) {
    unsigned int u16 = (unsigned int)b[0] | ((unsigned int)b[1] << 8);
    unsigned int r5  = (u16 >> 10) & 31U;
    unsigned int g5  = (u16 >>  5) & 31U;
    unsigned int b5  =  u16        & 31U;
    if (want_fb32) {
        unsigned long r8 = (r5 << 3) | (r5 >> 2);
        unsigned long g8 = (g5 << 3) | (g5 >> 2);
        unsigned long b8 = (b5 << 3) | (b5 >> 2);
        return (r8 << 16) | (g8 << 8) | b8;
    }
    return (unsigned long)(((b5 >> 3) << 6) | ((g5 >> 2) << 3) | (r5 >> 2));
}

void rfb_client_init(RfbClient *cl, const RfbCallbacks *cb, void *cb_user) {
    memset(cl, 0, sizeof(*cl));
    net_init(&cl->net);
    cl->fb_scale = 1;
    if (cb) cl->cb = *cb;
    cl->cb_user = cb_user;
}

void rfb_client_free(RfbClient *cl) {
    if (!cl) return;
    net_close(&cl->net);
    if (cl->zs_init) {
        inflateEnd(&cl->zs);
        cl->zs_init = 0;
    }
    if (cl->zrle_in_buf) {
        rfb_free_mem(cl->zrle_in_buf);
        cl->zrle_in_buf = NULL;
    }
    if (cl->zrle_out_buf) {
        rfb_free_mem(cl->zrle_out_buf);
        cl->zrle_out_buf = NULL;
    }
    if (cl->fb8) {
        rfb_free_mem(cl->fb8);
        cl->fb8 = NULL;
    }
    if (cl->fb32) {
        rfb_free_mem(cl->fb32);
        cl->fb32 = NULL;
    }
    cl->fb_width = 0;
    cl->fb_height = 0;
}

int rfb_alloc_framebuffer(RfbClient *cl, int remote_w, int remote_h,
                          int requested_scale, int color_mode) {
    static const int SCALES[4] = { 1, 2, 4, 8 };
    int start_scale;
    int si;
    int want_fb32;

    if (remote_w <= 0 || remote_h <= 0 || remote_w > 8192 || remote_h > 8192) {
        snprintf(cl->last_err, sizeof(cl->last_err),
                 "Unsupported VNC desktop size %dx%d", remote_w, remote_h);
        return -1;
    }

    if (cl->fb8) {
        rfb_free_mem(cl->fb8);
        cl->fb8 = NULL;
    }
    if (cl->fb32) {
        rfb_free_mem(cl->fb32);
        cl->fb32 = NULL;
    }

    start_scale = config_choose_scale(requested_scale, remote_w, remote_h);
    want_fb32   = (color_mode == VNC_COLOR_24BIT || color_mode == VNC_COLOR_16BIT) ? 1 : 0;

    /* Try requested/auto scale first; if Amiga RAM is tight, step scale up automatically */
    for (si = 0; si < 4; si++) {
        int s = SCALES[si];
        int bw, bh;
        size_t pixels;

        if (s < start_scale) continue;
        bw = (remote_w + s - 1) / s;
        bh = (remote_h + s - 1) / s;
        if (bw < 1) bw = 1;
        if (bh < 1) bh = 1;
        pixels = (size_t)bw * (size_t)bh;

        if (want_fb32) {
            cl->fb32 = (unsigned long *)rfb_malloc(pixels * sizeof(unsigned long));
            if (cl->fb32) {
                cl->remote_width  = (unsigned short)remote_w;
                cl->remote_height = (unsigned short)remote_h;
                cl->fb_scale      = s;
                cl->fb_width      = (unsigned short)bw;
                cl->fb_height     = (unsigned short)bh;
                cl->color_mode    = color_mode;
                cl->use_fb32      = 1;
                return 0;
            }
        } else {
            cl->fb8 = (unsigned char *)rfb_malloc(pixels);
            if (cl->fb8) {
                cl->remote_width  = (unsigned short)remote_w;
                cl->remote_height = (unsigned short)remote_h;
                cl->fb_scale      = s;
                cl->fb_width      = (unsigned short)bw;
                cl->fb_height     = (unsigned short)bh;
                cl->color_mode    = color_mode;
                cl->use_fb32      = 0;
                return 0;
            }
        }
    }

    /* Final fallback: if 32-bit fb32 ran out of RAM, try 1-byte fb8 at 1:4 / 1:8 */
    if (want_fb32) {
        for (si = 0; si < 4; si++) {
            int s = SCALES[si];
            int bw, bh;
            if (s < start_scale) continue;
            bw = (remote_w + s - 1) / s;
            bh = (remote_h + s - 1) / s;
            cl->fb8 = (unsigned char *)rfb_malloc((size_t)bw * (size_t)bh);
            if (cl->fb8) {
                cl->remote_width  = (unsigned short)remote_w;
                cl->remote_height = (unsigned short)remote_h;
                cl->fb_scale      = s;
                cl->fb_width      = (unsigned short)bw;
                cl->fb_height     = (unsigned short)bh;
                cl->color_mode    = color_mode;
                cl->use_fb32      = 0;
                return 0;
            }
        }
    }

    snprintf(cl->last_err, sizeof(cl->last_err),
             "Out of Amiga RAM for %dx%d VNC framebuffer", remote_w, remote_h);
    return -1;
}

static int rfb_read_reason_string(RfbClient *cl) {
    unsigned long len = 0;
    char reason[120];
    size_t copy_len;

    if (net_read_u32(&cl->net, &len) != 0) {
        snprintf(cl->last_err, sizeof(cl->last_err), "Server closed connection");
        return -1;
    }
    copy_len = (len < sizeof(reason) - 1) ? (size_t)len : (sizeof(reason) - 1);
    if (copy_len > 0 && net_read_exact(&cl->net, reason, copy_len) != 0) {
        snprintf(cl->last_err, sizeof(cl->last_err), "Failed reading server error");
        return -1;
    }
    reason[copy_len] = '\0';
    if (len > copy_len) {
        net_skip_exact(&cl->net, (size_t)len - copy_len);
    }
    snprintf(cl->last_err, sizeof(cl->last_err), "Server: %s", reason);
    return -1;
}

int rfb_send_pixel_format(RfbClient *cl, int color_mode) {
    unsigned char msg[20];
    RfbPixelFormat pf;
    int wire_bpp;

    /*
     * macOS Screen Sharing (RFB 003.889 / screensharingd) rejects 8-bit BGR233
     * with "Only 16 or 32 bit pixels supported" and drops the TCP connection!
     * Automatically negotiate 16-bit RGB555 on the wire for Apple servers when
     * in 8-bit Fast mode while still storing compact 1-byte pixels in Amiga RAM.
     */
    if (color_mode == VNC_COLOR_24BIT) {
        wire_bpp = 32;
    } else if (color_mode == VNC_COLOR_16BIT || cl->is_apple_server) {
        wire_bpp = 16;
    } else {
        wire_bpp = 8;
    }

    memset(&pf, 0, sizeof(pf));
    if (wire_bpp == 32) {
        pf.bpp          = 32;
        pf.depth        = 24;
        pf.big_endian   = 0; /* Little-endian BGRA matches native Mac/PC servers & 3-byte ZRLE */
        pf.true_colour  = 1;
        pf.red_max      = 255;
        pf.green_max    = 255;
        pf.blue_max     = 255;
        pf.red_shift    = 16;
        pf.green_shift  = 8;
        pf.blue_shift   = 0;
    } else if (wire_bpp == 16) {
        /* 16-bit RGB555 little-endian: natively supported by macOS screensharingd & all VNC servers */
        pf.bpp          = 16;
        pf.depth        = 15;
        pf.big_endian   = 0;
        pf.true_colour  = 1;
        pf.red_max      = 31;
        pf.green_max    = 31;
        pf.blue_max     = 31;
        pf.red_shift    = 10;
        pf.green_shift  = 5;
        pf.blue_shift   = 0;
    } else {
        /* 8-bit BGR233 (1 byte/pixel: BBGGGRRR) */
        pf.bpp          = 8;
        pf.depth        = 8;
        pf.big_endian   = 0;
        pf.true_colour  = 1;
        pf.red_max      = 7;
        pf.green_max    = 7;
        pf.blue_max     = 3;
        pf.red_shift    = 0;
        pf.green_shift  = 3;
        pf.blue_shift   = 6;
    }

    memset(msg, 0, sizeof(msg));
    msg[0] = RFB_C2S_SET_PIXEL_FORMAT;
    msg[4] = pf.bpp;
    msg[5] = pf.depth;
    msg[6] = pf.big_endian;
    msg[7] = pf.true_colour;
    put_u16_be(msg + 8,  pf.red_max);
    put_u16_be(msg + 10, pf.green_max);
    put_u16_be(msg + 12, pf.blue_max);
    msg[14] = pf.red_shift;
    msg[15] = pf.green_shift;
    msg[16] = pf.blue_shift;

    if (net_write_all(&cl->net, msg, sizeof(msg)) != 0) {
        snprintf(cl->last_err, sizeof(cl->last_err), "Failed sending SetPixelFormat");
        return -1;
    }
    cl->fmt        = pf;
    cl->wire_bpp   = wire_bpp;
    cl->color_mode = color_mode;
    return 0;
}

int rfb_send_encodings(RfbClient *cl, int raw_only) {
    long encs[10];
    int count = 0;
    int i;
    unsigned char buf[4 + 10 * 4];

    if (raw_only) {
        encs[count++] = RFB_ENC_COPYRECT;
        encs[count++] = RFB_ENC_RAW;
        encs[count++] = RFB_ENC_DESKTOPSIZE;
    } else {
        encs[count++] = RFB_ENC_COPYRECT;
        encs[count++] = RFB_ENC_ZRLE;
        encs[count++] = RFB_ENC_HEXTILE;
        encs[count++] = RFB_ENC_CORRE;
        encs[count++] = RFB_ENC_RRE;
        encs[count++] = RFB_ENC_RAW;
        encs[count++] = RFB_ENC_DESKTOPSIZE;
        encs[count++] = RFB_ENC_LASTRECT;
    }

    buf[0] = RFB_C2S_SET_ENCODINGS;
    buf[1] = 0;
    put_u16_be(buf + 2, (unsigned short)count);
    for (i = 0; i < count; i++) {
        put_u32_be(buf + 4 + i * 4, (unsigned long)encs[i]);
    }

    if (net_write_all(&cl->net, buf, (size_t)(4 + count * 4)) != 0) {
        snprintf(cl->last_err, sizeof(cl->last_err), "Failed sending SetEncodings");
        return -1;
    }
    return 0;
}

static int perform_ard_auth(RfbClient *cl, VncConfig *cfg) {
    unsigned short gen = 0, keylen = 0;
    unsigned char *prime = NULL;
    unsigned char *srv_pub = NULL;
    unsigned char *cli_pub = NULL;
    unsigned char ciphertext[128];
    unsigned char entropy[48];
    int rc = -1;

    if (net_read_u16(&cl->net, &gen) != 0 ||
        net_read_u16(&cl->net, &keylen) != 0) {
        snprintf(cl->last_err, sizeof(cl->last_err), "Failed reading Mac ARD DH header");
        return -1;
    }
    if (keylen < 16 || keylen > ARD_MAX_KEYLEN) {
        snprintf(cl->last_err, sizeof(cl->last_err),
                 "Unsupported Mac ARD DH key size (%u bytes)", (unsigned int)keylen);
        return -1;
    }

    prime   = (unsigned char *)rfb_malloc(keylen);
    srv_pub = (unsigned char *)rfb_malloc(keylen);
    cli_pub = (unsigned char *)rfb_malloc(keylen);
    if (!prime || !srv_pub || !cli_pub) {
        snprintf(cl->last_err, sizeof(cl->last_err), "Out of memory for Mac ARD auth");
        goto cleanup;
    }

    if (net_read_exact(&cl->net, prime, keylen) != 0 ||
        net_read_exact(&cl->net, srv_pub, keylen) != 0) {
        snprintf(cl->last_err, sizeof(cl->last_err), "Failed reading Mac ARD DH keys");
        goto cleanup;
    }

    if ((cfg->username[0] == '\0' || cfg->password[0] == '\0') && cl->cb.prompt_credentials) {
        if (!cl->cb.prompt_credentials(cl->cb_user, 1, 1,
                                       cfg->username, sizeof(cfg->username),
                                       cfg->password, sizeof(cfg->password))) {
            snprintf(cl->last_err, sizeof(cl->last_err), "Mac login cancelled");
            goto cleanup;
        }
    }

    rfb_gather_entropy(cl, entropy);
    if (ard_generate_auth_response(gen, keylen, prime, srv_pub,
                                   cfg->username, cfg->password,
                                   entropy, sizeof(entropy),
                                   ciphertext, cli_pub) != 0) {
        snprintf(cl->last_err, sizeof(cl->last_err), "Mac ARD Diffie-Hellman calculation failed");
        goto cleanup;
    }

    if (net_write_all(&cl->net, ciphertext, 128) != 0 ||
        net_write_all(&cl->net, cli_pub, keylen) != 0) {
        snprintf(cl->last_err, sizeof(cl->last_err), "Failed sending Mac ARD credentials");
        goto cleanup;
    }

    rc = 0;

cleanup:
    rfb_free_mem(prime);
    rfb_free_mem(srv_pub);
    rfb_free_mem(cli_pub);
    return rc;
}

int rfb_connect_and_handshake(RfbClient *cl, VncConfig *cfg) {
    char ver_str[13];
    char reply_ver[13];
    int srv_major = 0, srv_minor = 0;
    unsigned long sec_type = RFB_SEC_INVALID;
    unsigned char shared_byte;
    unsigned char srv_init[24];
    unsigned short rem_w, rem_h;
    unsigned long name_len;
    size_t copy_name;

    if (net_connect(&cl->net, cfg->host, cfg->port) != 0) {
        snprintf(cl->last_err, sizeof(cl->last_err), "%s", cl->net.last_err);
        return -1;
    }

    /* 1. ProtocolVersion (12 bytes: "RFB xxx.yyy\n") */
    if (net_read_exact(&cl->net, ver_str, 12) != 0) {
        snprintf(cl->last_err, sizeof(cl->last_err), "Failed reading RFB banner");
        return -1;
    }
    ver_str[12] = '\0';
    if (sscanf(ver_str, "RFB %d.%d", &srv_major, &srv_minor) != 2 || srv_major < 3) {
        snprintf(cl->last_err, sizeof(cl->last_err), "Not a valid VNC/RFB server");
        return -1;
    }

    cl->srv_minor_raw   = srv_minor;
    cl->is_apple_server = (srv_major == 3 && srv_minor == 889) ? 1 : 0;

    cl->proto_major = 3;
    if (srv_major == 3 && srv_minor < 7) {
        cl->proto_minor = 3;
    } else if (srv_major == 3 && srv_minor == 7) {
        cl->proto_minor = 7;
    } else {
        /* Reply RFB 003.008 even to Apple's 003.889 so framing stays standard RFB 3.8 */
        cl->proto_minor = 8;
    }
    snprintf(reply_ver, sizeof(reply_ver), "RFB %03d.%03d\n",
             cl->proto_major, cl->proto_minor);
    if (net_write_all(&cl->net, reply_ver, 12) != 0) {
        snprintf(cl->last_err, sizeof(cl->last_err), "Failed sending RFB version");
        return -1;
    }

    /* 2. Security Negotiation */
    if (cl->proto_minor == 3) {
        if (net_read_u32(&cl->net, &sec_type) != 0) {
            snprintf(cl->last_err, sizeof(cl->last_err), "Failed reading security type");
            return -1;
        }
        if (sec_type == RFB_SEC_INVALID) {
            return rfb_read_reason_string(cl);
        }
    } else {
        unsigned char num_types = 0;
        unsigned char types[64];
        unsigned char chosen = 0;
        int i, has_none = 0, has_vnc = 0, has_ard = 0;

        if (net_read_u8(&cl->net, &num_types) != 0) {
            snprintf(cl->last_err, sizeof(cl->last_err), "Failed reading security list");
            return -1;
        }
        if (num_types == 0) {
            return rfb_read_reason_string(cl);
        }
        if (num_types > sizeof(types)) {
            if (net_read_exact(&cl->net, types, sizeof(types)) != 0 ||
                net_skip_exact(&cl->net, (size_t)num_types - sizeof(types)) != 0) {
                snprintf(cl->last_err, sizeof(cl->last_err), "Failed reading security types");
                return -1;
            }
            num_types = (unsigned char)sizeof(types);
        } else {
            if (net_read_exact(&cl->net, types, num_types) != 0) {
                snprintf(cl->last_err, sizeof(cl->last_err), "Failed reading security types");
                return -1;
            }
        }

        for (i = 0; i < (int)num_types; i++) {
            if (types[i] == RFB_SEC_NONE)    has_none = 1;
            if (types[i] == RFB_SEC_VNCAUTH) has_vnc  = 1;
            if (types[i] == RFB_SEC_ARD)     has_ard  = 1;
        }
        if (has_ard) {
            cl->is_apple_server = 1;
        }

        if (has_none) {
            chosen = RFB_SEC_NONE;
        } else if (has_ard && has_vnc) {
            /*
             * macOS Screen Sharing advertises BOTH Type 30 (ARD Mac Username+Password)
             * and Type 2 (legacy VNC-only Password). Let user enter Mac Username+Password
             * for Type 30, or leave Username blank to use VNC Type 2!
             */
            if (cfg->username[0] == '\0' && cfg->password[0] == '\0' &&
                cl->cb.prompt_credentials) {
                if (!cl->cb.prompt_credentials(cl->cb_user, 1, 0,
                                               cfg->username, sizeof(cfg->username),
                                               cfg->password, sizeof(cfg->password))) {
                    snprintf(cl->last_err, sizeof(cl->last_err), "Authentication cancelled");
                    return -1;
                }
            }
            chosen = (cfg->username[0] != '\0') ? RFB_SEC_ARD : RFB_SEC_VNCAUTH;
        } else if (has_ard) {
            chosen = RFB_SEC_ARD;
        } else if (has_vnc) {
            chosen = RFB_SEC_VNCAUTH;
        } else {
            snprintf(cl->last_err, sizeof(cl->last_err),
                     "Server requires unsupported security type");
            return -1;
        }

        if (net_write_all(&cl->net, &chosen, 1) != 0) {
            snprintf(cl->last_err, sizeof(cl->last_err), "Failed sending chosen auth");
            return -1;
        }
        sec_type = chosen;
    }

    cl->auth_type_used = (int)sec_type;

    /* 3. Perform Authentication */
    if (sec_type == RFB_SEC_ARD) {
        if (perform_ard_auth(cl, cfg) != 0) {
            return -1;
        }
    } else if (sec_type == RFB_SEC_VNCAUTH) {
        unsigned char challenge[16];
        unsigned char response[16];

        if (net_read_exact(&cl->net, challenge, 16) != 0) {
            snprintf(cl->last_err, sizeof(cl->last_err), "Failed reading VNC challenge");
            return -1;
        }

        if (cfg->password[0] == '\0' && cl->cb.prompt_credentials) {
            if (!cl->cb.prompt_credentials(cl->cb_user, 0, 0,
                                           cfg->username, sizeof(cfg->username),
                                           cfg->password, sizeof(cfg->password))) {
                snprintf(cl->last_err, sizeof(cl->last_err), "Authentication cancelled");
                return -1;
            }
        }

        vnc_des_encrypt_challenge(cfg->password, challenge, response);
        if (net_write_all(&cl->net, response, 16) != 0) {
            snprintf(cl->last_err, sizeof(cl->last_err), "Failed sending VNC auth response");
            return -1;
        }
    } else if (sec_type != RFB_SEC_NONE) {
        snprintf(cl->last_err, sizeof(cl->last_err),
                 "Unsupported RFB security type %lu", sec_type);
        return -1;
    }

    /* 4. SecurityResult */
    if (sec_type == RFB_SEC_VNCAUTH || sec_type == RFB_SEC_ARD ||
        (cl->proto_minor >= 8 && sec_type == RFB_SEC_NONE)) {
        unsigned long sec_res = 1;
        if (net_read_u32(&cl->net, &sec_res) != 0) {
            snprintf(cl->last_err, sizeof(cl->last_err), "Failed reading SecurityResult");
            return -1;
        }
        if (sec_res != 0) {
            if (cl->proto_minor >= 8) {
                if (rfb_read_reason_string(cl) == -1 && cl->is_apple_server &&
                    sec_type == RFB_SEC_VNCAUTH && cfg->username[0] == '\0') {
                    /* Add helpful hint when user tried VNC Type 2 against a Mac without VNC pw */
                    size_t el = strlen(cl->last_err);
                    snprintf(cl->last_err + el, sizeof(cl->last_err) - el,
                             "\n(Tip: Enter your Mac Username + Password for Mac Screen Sharing)");
                }
                return -1;
            }
            snprintf(cl->last_err, sizeof(cl->last_err),
                     (cl->is_apple_server && sec_type == RFB_SEC_VNCAUTH)
                     ? "Mac rejected VNC password.\nEnter your Mac Username + Password instead!"
                     : "VNC authentication failed");
            return -1;
        }
    }

    /* 5. ClientInit (1 byte: shared flag) */
    shared_byte = cfg->shared ? 1 : 0;
    if (net_write_all(&cl->net, &shared_byte, 1) != 0) {
        snprintf(cl->last_err, sizeof(cl->last_err), "Failed sending ClientInit");
        return -1;
    }

    /* 6. ServerInit (24 bytes + desktop name) */
    if (net_read_exact(&cl->net, srv_init, 24) != 0) {
        snprintf(cl->last_err, sizeof(cl->last_err), "Failed reading ServerInit");
        return -1;
    }
    rem_w    = (unsigned short)(((unsigned short)srv_init[0] << 8) | srv_init[1]);
    rem_h    = (unsigned short)(((unsigned short)srv_init[2] << 8) | srv_init[3]);
    name_len = get_u32_be(srv_init + 20);

    copy_name = (name_len < sizeof(cl->desktop_name) - 1)
                ? (size_t)name_len : (sizeof(cl->desktop_name) - 1);
    if (copy_name > 0 && net_read_exact(&cl->net, cl->desktop_name, copy_name) != 0) {
        snprintf(cl->last_err, sizeof(cl->last_err), "Failed reading desktop name");
        return -1;
    }
    cl->desktop_name[copy_name] = '\0';
    if (name_len > copy_name) {
        if (net_skip_exact(&cl->net, (size_t)name_len - copy_name) != 0) {
            snprintf(cl->last_err, sizeof(cl->last_err), "Failed skipping desktop name");
            return -1;
        }
    }
    if (cl->desktop_name[0] == '\0') {
        snprintf(cl->desktop_name, sizeof(cl->desktop_name), "%.110s:%d", cfg->host, cfg->port);
    }

    /* 7. Allocate pre-scaled framebuffer & send SetPixelFormat + SetEncodings */
    {
        int eff_req_scale = cfg->scale;
        if (eff_req_scale == VNC_SCALE_AUTO &&
            cfg->display_mode == VNC_DISP_SCREEN &&
            cfg->screen_width >= 320 && cfg->screen_height >= 200) {
            eff_req_scale = config_choose_scale_for_screen(VNC_SCALE_AUTO,
                                                           rem_w, rem_h,
                                                           cfg->screen_width,
                                                           cfg->screen_height);
        }
        if (rfb_alloc_framebuffer(cl, rem_w, rem_h, eff_req_scale, cfg->color_mode) != 0) {
            return -1;
        }
    }
    if (rfb_send_pixel_format(cl, cfg->color_mode) != 0) {
        return -1;
    }
    if (rfb_send_encodings(cl, cfg->raw_only) != 0) {
        return -1;
    }

    return 0;
}

int rfb_request_update(RfbClient *cl, int incremental, int rx, int ry, int rw, int rh) {
    unsigned char msg[10];
    msg[0] = RFB_C2S_FRAMEBUFFER_UPDATE_REQUEST;
    msg[1] = incremental ? 1 : 0;
    put_u16_be(msg + 2, (unsigned short)rx);
    put_u16_be(msg + 4, (unsigned short)ry);
    put_u16_be(msg + 6, (unsigned short)rw);
    put_u16_be(msg + 8, (unsigned short)rh);
    if (net_write_all(&cl->net, msg, sizeof(msg)) != 0) {
        snprintf(cl->last_err, sizeof(cl->last_err), "Failed sending update request");
        return -1;
    }
    cl->update_requested = 1;
    return 0;
}

int rfb_send_key_event(RfbClient *cl, int down, unsigned long keysym) {
    unsigned char msg[8];
    if (keysym == 0) return 0;
    msg[0] = RFB_C2S_KEY_EVENT;
    msg[1] = down ? 1 : 0;
    msg[2] = 0;
    msg[3] = 0;
    put_u32_be(msg + 4, keysym);
    return net_write_all(&cl->net, msg, sizeof(msg));
}

int rfb_send_pointer_event(RfbClient *cl, unsigned char button_mask, int rx, int ry) {
    unsigned char msg[6];
    if (rx < 0) rx = 0;
    if (ry < 0) ry = 0;
    if (rx >= (int)cl->remote_width)  rx = (int)cl->remote_width  - 1;
    if (ry >= (int)cl->remote_height) ry = (int)cl->remote_height - 1;
    if (rx < 0 || ry < 0) return 0;

    msg[0] = RFB_C2S_POINTER_EVENT;
    msg[1] = button_mask;
    put_u16_be(msg + 2, (unsigned short)rx);
    put_u16_be(msg + 4, (unsigned short)ry);
    return net_write_all(&cl->net, msg, sizeof(msg));
}

int rfb_send_ctrl_alt_del(RfbClient *cl) {
    if (rfb_send_key_event(cl, 1, 0xFFE3UL) != 0) return -1;
    if (rfb_send_key_event(cl, 1, 0xFFE9UL) != 0) return -1;
    if (rfb_send_key_event(cl, 1, 0xFFFFUL) != 0) return -1;
    if (rfb_send_key_event(cl, 0, 0xFFFFUL) != 0) return -1;
    if (rfb_send_key_event(cl, 0, 0xFFE9UL) != 0) return -1;
    if (rfb_send_key_event(cl, 0, 0xFFE3UL) != 0) return -1;
    return 0;
}

/* =========================================================================
 * Pre-Scaled Framebuffer Write & Wire Pixel Helpers
 * ========================================================================= */

static inline unsigned long convert_wire_pixel(const RfbClient *cl, const unsigned char *b) {
    if (cl->wire_bpp == 32) {
        /* Little-endian [B, G, R, X] */
        if (cl->use_fb32) {
            return ((unsigned long)b[2] << 16) |
                   ((unsigned long)b[1] <<  8) |
                   ((unsigned long)b[0]);
        }
        return (unsigned long)rgb888_to_bgr233(b[2], b[1], b[0]);
    }
    if (cl->wire_bpp == 16) {
        return decode_rgb555_pixel(b, cl->use_fb32);
    }
    /* wire_bpp == 8 (BGR233) */
    if (cl->use_fb32) {
        return rfb_bgr233_to_rgb32(b[0]);
    }
    return (unsigned long)b[0];
}

static int rfb_read_pixel_net(RfbClient *cl, unsigned long *out_pix) {
    unsigned char b[4];
    size_t n = (size_t)(cl->wire_bpp / 8);
    if (net_read_exact(&cl->net, b, n) != 0) return -1;
    *out_pix = convert_wire_pixel(cl, b);
    return 0;
}

static inline void fb_put_scaled_pixel(RfbClient *cl, int bx, int by, unsigned long pix) {
    if ((unsigned int)bx >= (unsigned int)cl->fb_width ||
        (unsigned int)by >= (unsigned int)cl->fb_height) {
        return;
    }
    if (cl->use_fb32) {
        cl->fb32[(size_t)by * cl->fb_width + bx] = pix;
    } else {
        cl->fb8[(size_t)by * cl->fb_width + bx] = (unsigned char)pix;
    }
}

/* Fill remote rectangle (rx, ry, rw, rh) mapped into pre-scaled framebuffer */
static void fb_fill_remote_rect(RfbClient *cl, int rx, int ry, int rw, int rh,
                                unsigned long pix) {
    int s = cl->fb_scale;
    int bx0, by0, bx1, by1, row;

    if (rw <= 0 || rh <= 0) return;
    if (rx < 0) { rw += rx; rx = 0; }
    if (ry < 0) { rh += ry; ry = 0; }
    if (rx + rw > (int)cl->remote_width)  rw = (int)cl->remote_width  - rx;
    if (ry + rh > (int)cl->remote_height) rh = (int)cl->remote_height - ry;
    if (rw <= 0 || rh <= 0) return;

    bx0 = rx / s;
    by0 = ry / s;
    bx1 = (rx + rw - 1) / s + 1;
    by1 = (ry + rh - 1) / s + 1;
    if (bx1 > (int)cl->fb_width)  bx1 = (int)cl->fb_width;
    if (by1 > (int)cl->fb_height) by1 = (int)cl->fb_height;
    if (bx0 >= bx1 || by0 >= by1) return;

    if (cl->use_fb32) {
        int w = bx1 - bx0;
        for (row = by0; row < by1; row++) {
            unsigned long *dst = cl->fb32 + (size_t)row * cl->fb_width + bx0;
            int c;
            for (c = 0; c < w; c++) dst[c] = pix;
        }
    } else {
        unsigned char p8 = (unsigned char)pix;
        size_t w = (size_t)(bx1 - bx0);
        for (row = by0; row < by1; row++) {
            memset(cl->fb8 + (size_t)row * cl->fb_width + bx0, p8, w);
        }
    }
}

static void notify_remote_rect_updated(RfbClient *cl, int rx, int ry, int rw, int rh) {
    int s, bx0, by0, bx1, by1;
    if (!cl->cb.on_rect_updated || rw <= 0 || rh <= 0) return;
    s   = cl->fb_scale;
    bx0 = (rx < 0) ? 0 : (rx / s);
    by0 = (ry < 0) ? 0 : (ry / s);
    bx1 = (rx + rw + s - 1) / s;
    by1 = (ry + rh + s - 1) / s;
    if (bx1 > (int)cl->fb_width)  bx1 = (int)cl->fb_width;
    if (by1 > (int)cl->fb_height) by1 = (int)cl->fb_height;
    if (bx1 > bx0 && by1 > by0) {
        cl->cb.on_rect_updated(cl->cb_user, bx0, by0, bx1 - bx0, by1 - by0);
    }
}

static int decode_raw_rect(RfbClient *cl, int rx, int ry, int rw, int rh) {
    int s = cl->fb_scale;
    int bpp_bytes = cl->wire_bpp / 8;
    unsigned char line_buf[512 * 4];
    int row;

    /* Fast path: unscaled 8-bit BGR233 direct read into fb8 */
    if (s == 1 && cl->wire_bpp == 8 && !cl->use_fb32 &&
        rx >= 0 && (rx + rw) <= (int)cl->fb_width) {
        for (row = 0; row < rh; row++) {
            int y = ry + row;
            if (y >= 0 && y < (int)cl->fb_height) {
                if (net_read_exact(&cl->net, cl->fb8 + (size_t)y * cl->fb_width + rx,
                                   (size_t)rw) != 0) {
                    return -1;
                }
            } else {
                if (net_skip_exact(&cl->net, (size_t)rw) != 0) return -1;
            }
        }
        return 0;
    }

    for (row = 0; row < rh; row++) {
        int y = ry + row;
        int keep_row = (y >= 0 && y < (int)cl->remote_height) &&
                       ((y % s) == 0 || row == 0);
        int by = y / s;

        if (!keep_row) {
            if (net_skip_exact(&cl->net, (size_t)rw * (size_t)bpp_bytes) != 0) return -1;
            continue;
        }

        {
            int rem = rw;
            int col_off = 0;
            while (rem > 0) {
                int chunk = (rem > 512) ? 512 : rem;
                int c;
                if (net_read_exact(&cl->net, line_buf,
                                   (size_t)chunk * (size_t)bpp_bytes) != 0) {
                    return -1;
                }
                for (c = 0; c < chunk; c++) {
                    int x = rx + col_off + c;
                    if (((x % s) == 0 || (col_off + c) == 0) &&
                        x >= 0 && x < (int)cl->remote_width) {
                        unsigned long pix = convert_wire_pixel(cl, line_buf + c * bpp_bytes);
                        fb_put_scaled_pixel(cl, x / s, by, pix);
                    }
                }
                col_off += chunk;
                rem -= chunk;
            }
        }
    }
    return 0;
}

static int decode_copyrect(RfbClient *cl, int dx, int dy, int w, int h) {
    unsigned short sx_u16, sy_u16;
    int s = cl->fb_scale;
    int bsx, bsy, bdx, bdy, bw, bh;
    int fbw = (int)cl->fb_width;
    int fbh = (int)cl->fb_height;
    int row;

    if (net_read_u16(&cl->net, &sx_u16) != 0 ||
        net_read_u16(&cl->net, &sy_u16) != 0) {
        return -1;
    }

    bsx = (int)sx_u16 / s;
    bsy = (int)sy_u16 / s;
    bdx = dx / s;
    bdy = dy / s;
    bw  = (w + s - 1) / s;
    bh  = (h + s - 1) / s;

    if (bsx < 0) { bdx -= bsx; bw += bsx; bsx = 0; }
    if (bsy < 0) { bdy -= bsy; bh += bsy; bsy = 0; }
    if (bdx < 0) { bsx -= bdx; bw += bdx; bdx = 0; }
    if (bdy < 0) { bsy -= bdy; bh += bdy; bdy = 0; }
    if (bsx + bw > fbw) bw = fbw - bsx;
    if (bdx + bw > fbw) bw = fbw - bdx;
    if (bsy + bh > fbh) bh = fbh - bsy;
    if (bdy + bh > fbh) bh = fbh - bdy;
    if (bw <= 0 || bh <= 0) return 0;

    if (cl->use_fb32) {
        size_t row_bytes = (size_t)bw * sizeof(unsigned long);
        if (bdy > bsy) {
            for (row = bh - 1; row >= 0; row--) {
                memmove(cl->fb32 + (size_t)(bdy + row) * fbw + bdx,
                        cl->fb32 + (size_t)(bsy + row) * fbw + bsx, row_bytes);
            }
        } else {
            for (row = 0; row < bh; row++) {
                memmove(cl->fb32 + (size_t)(bdy + row) * fbw + bdx,
                        cl->fb32 + (size_t)(bsy + row) * fbw + bsx, row_bytes);
            }
        }
    } else {
        if (bdy > bsy) {
            for (row = bh - 1; row >= 0; row--) {
                memmove(cl->fb8 + (size_t)(bdy + row) * fbw + bdx,
                        cl->fb8 + (size_t)(bsy + row) * fbw + bsx, (size_t)bw);
            }
        } else {
            for (row = 0; row < bh; row++) {
                memmove(cl->fb8 + (size_t)(bdy + row) * fbw + bdx,
                        cl->fb8 + (size_t)(bsy + row) * fbw + bsx, (size_t)bw);
            }
        }
    }

    if (cl->cb.on_rect_updated) {
        cl->cb.on_rect_updated(cl->cb_user, bdx, bdy, bw, bh);
    }
    return 0;
}

static int decode_rre_rect(RfbClient *cl, int rx, int ry, int rw, int rh, int compact) {
    unsigned long num_sub = 0;
    unsigned long bg_pix = 0;
    unsigned long i;

    if (net_read_u32(&cl->net, &num_sub) != 0) return -1;
    if (rfb_read_pixel_net(cl, &bg_pix) != 0) return -1;
    fb_fill_remote_rect(cl, rx, ry, rw, rh, bg_pix);

    for (i = 0; i < num_sub; i++) {
        unsigned long fg_pix = 0;
        int sx, sy, sw, sh;
        if (rfb_read_pixel_net(cl, &fg_pix) != 0) return -1;
        if (compact) {
            unsigned char coords[4];
            if (net_read_exact(&cl->net, coords, 4) != 0) return -1;
            sx = coords[0]; sy = coords[1]; sw = coords[2]; sh = coords[3];
        } else {
            unsigned short cx, cy, cw, ch;
            if (net_read_u16(&cl->net, &cx) != 0 ||
                net_read_u16(&cl->net, &cy) != 0 ||
                net_read_u16(&cl->net, &cw) != 0 ||
                net_read_u16(&cl->net, &ch) != 0) return -1;
            sx = cx; sy = cy; sw = cw; sh = ch;
        }
        fb_fill_remote_rect(cl, rx + sx, ry + sy, sw, sh, fg_pix);
    }
    return 0;
}

static int decode_hextile_rect(RfbClient *cl, int rx, int ry, int rw, int rh) {
    unsigned long bg_pix = 0;
    unsigned long fg_pix = 0;
    int ty, tx;

    for (ty = ry; ty < ry + rh; ty += 16) {
        int th = (ry + rh - ty < 16) ? (ry + rh - ty) : 16;
        for (tx = rx; tx < rx + rw; tx += 16) {
            int tw = (rx + rw - tx < 16) ? (rx + rw - tx) : 16;
            unsigned char subenc = 0;

            if (net_read_u8(&cl->net, &subenc) != 0) return -1;

            if (subenc & RFB_HEXTILE_RAW) {
                if (decode_raw_rect(cl, tx, ty, tw, th) != 0) return -1;
                continue;
            }

            if (subenc & RFB_HEXTILE_BG_SPECIFIED) {
                if (rfb_read_pixel_net(cl, &bg_pix) != 0) return -1;
            }
            fb_fill_remote_rect(cl, tx, ty, tw, th, bg_pix);

            if (subenc & RFB_HEXTILE_FG_SPECIFIED) {
                if (rfb_read_pixel_net(cl, &fg_pix) != 0) return -1;
            }

            if (subenc & RFB_HEXTILE_ANY_SUBRECTS) {
                unsigned char nsub = 0;
                int s;
                if (net_read_u8(&cl->net, &nsub) != 0) return -1;
                for (s = 0; s < (int)nsub; s++) {
                    unsigned long spix = fg_pix;
                    unsigned char xy_wh[2];
                    int sx, sy, sw, sh;

                    if (subenc & RFB_HEXTILE_SUBRECTS_COLOURED) {
                        if (rfb_read_pixel_net(cl, &spix) != 0) return -1;
                    }
                    if (net_read_exact(&cl->net, xy_wh, 2) != 0) return -1;
                    sx = (xy_wh[0] >> 4) & 0x0F;
                    sy =  xy_wh[0]       & 0x0F;
                    sw = ((xy_wh[1] >> 4) & 0x0F) + 1;
                    sh = ( xy_wh[1]       & 0x0F) + 1;
                    fb_fill_remote_rect(cl, tx + sx, ty + sy, sw, sh, spix);
                }
            }
        }
    }
    return 0;
}

/* =========================================================================
 * Streaming ZRLE Decoder (Encoding 16, RFC 6143 Section 7.7.6)
 * ========================================================================= */

static int zrle_ensure_init(RfbClient *cl) {
    if (!cl->zrle_in_buf) {
        cl->zrle_in_buf = (unsigned char *)rfb_malloc(ZRLE_IN_CHUNK);
        if (!cl->zrle_in_buf) return -1;
    }
    if (!cl->zrle_out_buf) {
        cl->zrle_out_buf = (unsigned char *)rfb_malloc(ZRLE_OUT_CHUNK);
        if (!cl->zrle_out_buf) return -1;
    }
    if (!cl->zs_init) {
        memset(&cl->zs, 0, sizeof(cl->zs));
        if (inflateInit(&cl->zs) != Z_OK) return -1;
        cl->zs_init = 1;
    }
    return 0;
}

static int zrle_fill_out(RfbClient *cl) {
    while (cl->zrle_out_pos >= cl->zrle_out_len) {
        int zrc;
        if (cl->zs.avail_in == 0) {
            size_t chunk;
            if (cl->zrle_rem_in == 0) return -1;
            chunk = (cl->zrle_rem_in > ZRLE_IN_CHUNK)
                    ? ZRLE_IN_CHUNK : (size_t)cl->zrle_rem_in;
            if (net_read_exact(&cl->net, cl->zrle_in_buf, chunk) != 0) return -1;
            cl->zrle_rem_in -= (unsigned long)chunk;
            cl->zs.next_in   = cl->zrle_in_buf;
            cl->zs.avail_in  = (uInt)chunk;
        }

        cl->zs.next_out  = cl->zrle_out_buf;
        cl->zs.avail_out = ZRLE_OUT_CHUNK;
        zrc = inflate(&cl->zs, Z_SYNC_FLUSH);
        if (zrc != Z_OK && zrc != Z_BUF_ERROR && zrc != Z_STREAM_END) {
            return -1;
        }
        cl->zrle_out_pos = 0;
        cl->zrle_out_len = ZRLE_OUT_CHUNK - (unsigned int)cl->zs.avail_out;
        if (cl->zrle_out_len == 0 && cl->zs.avail_in == 0 && cl->zrle_rem_in == 0) {
            return -1;
        }
    }
    return 0;
}

static int zrle_read_bytes(RfbClient *cl, unsigned char *dst, size_t len) {
    while (len > 0) {
        unsigned int avail;
        size_t take;
        if (cl->zrle_out_pos >= cl->zrle_out_len) {
            if (zrle_fill_out(cl) != 0) return -1;
        }
        avail = cl->zrle_out_len - cl->zrle_out_pos;
        take  = (len < (size_t)avail) ? len : (size_t)avail;
        memcpy(dst, cl->zrle_out_buf + cl->zrle_out_pos, take);
        cl->zrle_out_pos += (unsigned int)take;
        dst += take;
        len -= take;
    }
    return 0;
}

static inline int zrle_read_u8(RfbClient *cl, unsigned char *out) {
    if (cl->zrle_out_pos < cl->zrle_out_len) {
        *out = cl->zrle_out_buf[cl->zrle_out_pos++];
        return 0;
    }
    return zrle_read_bytes(cl, out, 1);
}

static int zrle_read_cpixel(RfbClient *cl, unsigned long *out_pix) {
    unsigned char b[4];
    /* For 32bpp depth=24 little-endian BGRA, CPIXEL is 3 bytes [B, G, R].
     * For 16bpp RGB555, CPIXEL is 2 bytes. For 8bpp BGR233, CPIXEL is 1 byte. */
    size_t cpix_len = (cl->wire_bpp == 32) ? 3 : (size_t)(cl->wire_bpp / 8);
    b[3] = 0;
    if (zrle_read_bytes(cl, b, cpix_len) != 0) return -1;
    *out_pix = convert_wire_pixel(cl, b);
    return 0;
}

static int zrle_finish_rect(RfbClient *cl) {
    /* Drain any trailing zlib sync-flush marker bytes so z_stream & socket stay synced */
    while (cl->zs.avail_in > 0 || cl->zrle_rem_in > 0) {
        int zrc;
        if (cl->zs.avail_in == 0 && cl->zrle_rem_in > 0) {
            size_t chunk = (cl->zrle_rem_in > ZRLE_IN_CHUNK)
                           ? ZRLE_IN_CHUNK : (size_t)cl->zrle_rem_in;
            if (net_read_exact(&cl->net, cl->zrle_in_buf, chunk) != 0) return -1;
            cl->zrle_rem_in -= (unsigned long)chunk;
            cl->zs.next_in   = cl->zrle_in_buf;
            cl->zs.avail_in  = (uInt)chunk;
        }
        cl->zs.next_out  = cl->zrle_out_buf;
        cl->zs.avail_out = ZRLE_OUT_CHUNK;
        zrc = inflate(&cl->zs, Z_SYNC_FLUSH);
        if (zrc != Z_OK && zrc != Z_BUF_ERROR && zrc != Z_STREAM_END) {
            return -1;
        }
        if (zrc == Z_BUF_ERROR && cl->zs.avail_in == 0 && cl->zrle_rem_in == 0) {
            break;
        }
    }
    return 0;
}

static inline void put_tile_pixel(RfbClient *cl, int tx, int ty, int cx, int cy,
                                  unsigned long pix) {
    int s = cl->fb_scale;
    int x = tx + cx;
    int y = ty + cy;
    if (s == 1) {
        fb_put_scaled_pixel(cl, x, y, pix);
    } else if (((y % s) == 0 || cy == 0) && ((x % s) == 0 || cx == 0)) {
        fb_put_scaled_pixel(cl, x / s, y / s, pix);
    }
}

static int decode_zrle_rect(RfbClient *cl, int rx, int ry, int rw, int rh) {
    unsigned long zlib_len = 0;
    unsigned long pal[128];
    int ty, tx;

    if (zrle_ensure_init(cl) != 0) {
        snprintf(cl->last_err, sizeof(cl->last_err), "Out of memory for ZRLE decoder");
        return -1;
    }
    if (net_read_u32(&cl->net, &zlib_len) != 0) return -1;

    cl->zrle_rem_in  = zlib_len;
    cl->zrle_out_pos = 0;
    cl->zrle_out_len = 0;
    cl->zs.avail_in  = 0;

    for (ty = ry; ty < ry + rh; ty += 64) {
        int th = (ry + rh - ty < 64) ? (ry + rh - ty) : 64;
        for (tx = rx; tx < rx + rw; tx += 64) {
            int tw = (rx + rw - tx < 64) ? (rx + rw - tx) : 64;
            unsigned char subenc = 0;

            if (zrle_read_u8(cl, &subenc) != 0) return -1;

            if (subenc == 0) {
                /* Raw 64x64 tile */
                int cy, cx;
                for (cy = 0; cy < th; cy++) {
                    for (cx = 0; cx < tw; cx++) {
                        unsigned long pix;
                        if (zrle_read_cpixel(cl, &pix) != 0) return -1;
                        put_tile_pixel(cl, tx, ty, cx, cy, pix);
                    }
                }
            } else if (subenc == 1) {
                /* Solid tile */
                unsigned long pix;
                if (zrle_read_cpixel(cl, &pix) != 0) return -1;
                fb_fill_remote_rect(cl, tx, ty, tw, th, pix);
            } else if (subenc >= 2 && subenc <= 16) {
                /* Packed palette tile (1, 2, or 4 bits per pixel, row byte-aligned) */
                int pal_sz = (int)subenc;
                int bppp = (pal_sz == 2) ? 1 : ((pal_sz <= 4) ? 2 : 4);
                int mask = (1 << bppp) - 1;
                int row_bytes = (tw * bppp + 7) / 8;
                unsigned char packed[32];
                int i, cy, cx;

                for (i = 0; i < pal_sz; i++) {
                    if (zrle_read_cpixel(cl, &pal[i]) != 0) return -1;
                }
                for (cy = 0; cy < th; cy++) {
                    if (zrle_read_bytes(cl, packed, (size_t)row_bytes) != 0) return -1;
                    for (cx = 0; cx < tw; cx++) {
                        int bit_pos = cx * bppp;
                        int byte_i  = bit_pos >> 3;
                        int shift   = 8 - bppp - (bit_pos & 7);
                        int idx     = (packed[byte_i] >> shift) & mask;
                        if (idx < pal_sz) {
                            put_tile_pixel(cl, tx, ty, cx, cy, pal[idx]);
                        }
                    }
                }
            } else if (subenc == 128) {
                /* Plain RLE */
                int total = tw * th;
                int pos = 0;
                while (pos < total) {
                    unsigned long pix;
                    unsigned char b;
                    int run = 1;
                    if (zrle_read_cpixel(cl, &pix) != 0) return -1;
                    do {
                        if (zrle_read_u8(cl, &b) != 0) return -1;
                        run += (int)b;
                    } while (b == 255);
                    while (run > 0 && pos < total) {
                        put_tile_pixel(cl, tx, ty, pos % tw, pos / tw, pix);
                        pos++;
                        run--;
                    }
                }
            } else if (subenc >= 130) {
                /* Palette RLE */
                int pal_sz = (int)subenc - 128;
                int total  = tw * th;
                int pos    = 0;
                int i;

                for (i = 0; i < pal_sz; i++) {
                    if (zrle_read_cpixel(cl, &pal[i]) != 0) return -1;
                }
                while (pos < total) {
                    unsigned char idx_byte;
                    int idx, run = 1;
                    unsigned long pix;

                    if (zrle_read_u8(cl, &idx_byte) != 0) return -1;
                    idx = idx_byte & 0x7F;
                    pix = (idx < pal_sz) ? pal[idx] : 0UL;
                    if (idx_byte & 0x80U) {
                        unsigned char b;
                        do {
                            if (zrle_read_u8(cl, &b) != 0) return -1;
                            run += (int)b;
                        } while (b == 255);
                    }
                    while (run > 0 && pos < total) {
                        put_tile_pixel(cl, tx, ty, pos % tw, pos / tw, pix);
                        pos++;
                        run--;
                    }
                }
            } else {
                snprintf(cl->last_err, sizeof(cl->last_err),
                         "Invalid ZRLE tile subencoding %u", (unsigned int)subenc);
                return -1;
            }
        }
    }

    return zrle_finish_rect(cl);
}

/* =========================================================================
 * Main Server-to-Client Message Dispatcher
 * ========================================================================= */

int rfb_handle_server_message(RfbClient *cl) {
    unsigned char msg_type = 0;

    if (net_read_u8(&cl->net, &msg_type) != 0) {
        snprintf(cl->last_err, sizeof(cl->last_err), "Connection closed by VNC server");
        return -1;
    }

    switch (msg_type) {
    case RFB_S2C_FRAMEBUFFER_UPDATE: {
        unsigned char pad;
        unsigned short nrects = 0;
        unsigned short r;

        if (net_read_u8(&cl->net, &pad) != 0 ||
            net_read_u16(&cl->net, &nrects) != 0) {
            snprintf(cl->last_err, sizeof(cl->last_err), "Truncated FramebufferUpdate");
            return -1;
        }

        cl->update_requested = 0;
        cl->frames_rx++;

        for (r = 0; r < nrects; r++) {
            unsigned short rx, ry, rw, rh;
            unsigned long enc_u32;
            long enc;

            if (net_read_u16(&cl->net, &rx) != 0 ||
                net_read_u16(&cl->net, &ry) != 0 ||
                net_read_u16(&cl->net, &rw) != 0 ||
                net_read_u16(&cl->net, &rh) != 0 ||
                net_read_u32(&cl->net, &enc_u32) != 0) {
                snprintf(cl->last_err, sizeof(cl->last_err), "Truncated rectangle header");
                return -1;
            }
            enc = (enc_u32 & 0x80000000UL)
                  ? -(long)((~enc_u32 + 1UL) & 0xFFFFFFFFUL)
                  : (long)enc_u32;

            if (enc == RFB_ENC_LASTRECT) {
                break;
            }
            if (enc == RFB_ENC_DESKTOPSIZE) {
                if (rw > 0 && rh > 0 &&
                    (rw != cl->remote_width || rh != cl->remote_height)) {
                    if (rfb_alloc_framebuffer(cl, rw, rh, cl->fb_scale, cl->color_mode) != 0) {
                        return -1;
                    }
                    if (cl->cb.on_desktop_resize) {
                        if (cl->cb.on_desktop_resize(cl->cb_user,
                                                     cl->fb_width, cl->fb_height) != 0) {
                            return -1;
                        }
                    }
                }
                continue;
            }

            if (rw == 0 || rh == 0) continue;
            cl->rects_rx++;

            if (enc == RFB_ENC_COPYRECT) {
                if (decode_copyrect(cl, rx, ry, rw, rh) != 0) {
                    snprintf(cl->last_err, sizeof(cl->last_err), "CopyRect decode error");
                    return -1;
                }
            } else {
                int rc = 0;
                switch (enc) {
                case RFB_ENC_RAW:
                    rc = decode_raw_rect(cl, rx, ry, rw, rh);
                    break;
                case RFB_ENC_RRE:
                    rc = decode_rre_rect(cl, rx, ry, rw, rh, 0);
                    break;
                case RFB_ENC_CORRE:
                    rc = decode_rre_rect(cl, rx, ry, rw, rh, 1);
                    break;
                case RFB_ENC_HEXTILE:
                    rc = decode_hextile_rect(cl, rx, ry, rw, rh);
                    break;
                case RFB_ENC_ZRLE:
                    rc = decode_zrle_rect(cl, rx, ry, rw, rh);
                    break;
                default:
                    snprintf(cl->last_err, sizeof(cl->last_err),
                             "Unsupported RFB encoding %ld", enc);
                    return -1;
                }
                if (rc != 0) {
                    if (cl->last_err[0] == '\0') {
                        snprintf(cl->last_err, sizeof(cl->last_err),
                                 "Connection lost while decoding frame");
                    }
                    return -1;
                }
                notify_remote_rect_updated(cl, rx, ry, rw, rh);
            }

            if ((r & 7) == 7 && cl->cb.on_yield_ui) {
                if (cl->cb.on_yield_ui(cl->cb_user) != 0) {
                    snprintf(cl->last_err, sizeof(cl->last_err), "Session closed");
                    return -1;
                }
            }
        }
        return 0;
    }

    case RFB_S2C_SET_COLOUR_MAP_ENTRIES: {
        unsigned char pad;
        unsigned short first_col = 0, num_cols = 0;
        if (net_read_u8(&cl->net, &pad) != 0 ||
            net_read_u16(&cl->net, &first_col) != 0 ||
            net_read_u16(&cl->net, &num_cols) != 0 ||
            net_skip_exact(&cl->net, (size_t)num_cols * 6) != 0) {
            snprintf(cl->last_err, sizeof(cl->last_err), "Error in SetColourMapEntries");
            return -1;
        }
        return 0;
    }

    case RFB_S2C_BELL:
        if (cl->cb.on_bell) {
            cl->cb.on_bell(cl->cb_user);
        }
        return 0;

    case RFB_S2C_SERVER_CUT_TEXT: {
        unsigned char pad[3];
        unsigned long text_len = 0;
        if (net_read_exact(&cl->net, pad, 3) != 0 ||
            net_read_u32(&cl->net, &text_len) != 0 ||
            net_skip_exact(&cl->net, (size_t)text_len) != 0) {
            snprintf(cl->last_err, sizeof(cl->last_err), "Error reading ServerCutText");
            return -1;
        }
        return 0;
    }

    default:
        snprintf(cl->last_err, sizeof(cl->last_err),
                 "Unknown RFB server message type %u", (unsigned int)msg_type);
        return -1;
    }
}
