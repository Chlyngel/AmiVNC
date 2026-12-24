#include "amivnc.h"
#include "ard.h"
#include "des.h"
#include "rfb.h"

#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <zlib.h>

static int send_all(int fd, const void *buf, size_t len) {
    const unsigned char *p = (const unsigned char *)buf;
    while (len > 0) {
        ssize_t n = send(fd, p, len, 0);
        if (n <= 0) return -1;
        p += (size_t)n;
        len -= (size_t)n;
    }
    return 0;
}

static int recv_all(int fd, void *buf, size_t len) {
    unsigned char *p = (unsigned char *)buf;
    while (len > 0) {
        ssize_t n = recv(fd, p, len, 0);
        if (n <= 0) return -1;
        p += (size_t)n;
        len -= (size_t)n;
    }
    return 0;
}

static void put16(unsigned char *p, unsigned short v) {
    p[0] = (unsigned char)(v >> 8);
    p[1] = (unsigned char)(v & 0xFF);
}

static void put32(unsigned char *p, unsigned long v) {
    p[0] = (unsigned char)((v >> 24) & 0xFF);
    p[1] = (unsigned char)((v >> 16) & 0xFF);
    p[2] = (unsigned char)((v >>  8) & 0xFF);
    p[3] = (unsigned char)(v & 0xFF);
}

static void test_crypto_primitives(void) {
    /* 1. DES NIST vector */
    static const unsigned char DK[8] = { 0x13, 0x34, 0x57, 0x79, 0x9B, 0xBC, 0xDF, 0xF1 };
    static const unsigned char DP[8] = { 0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF };
    static const unsigned char DE[8] = { 0x85, 0xE8, 0x13, 0x54, 0x0F, 0x0A, 0xB4, 0x05 };
    unsigned char dout[8];

    /* 2. MD5("abc") = 900150983cd24fb0d6963f7d28e17f72 */
    static const unsigned char MD5_ABC[16] = {
        0x90, 0x01, 0x50, 0x98, 0x3c, 0xd2, 0x4f, 0xb0,
        0xd6, 0x96, 0x3f, 0x7d, 0x28, 0xe1, 0x7f, 0x72
    };
    unsigned char md[16];

    /* 3. FIPS-197 AES-128 Appendix B vector */
    static const unsigned char AK[16] = {
        0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6,
        0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c
    };
    static const unsigned char AP[16] = {
        0x32, 0x43, 0xf6, 0xa8, 0x88, 0x5a, 0x30, 0x8d,
        0x31, 0x31, 0x98, 0xa2, 0xe0, 0x37, 0x07, 0x34
    };
    static const unsigned char AE[16] = {
        0x39, 0x25, 0x84, 0x1d, 0x02, 0xdc, 0x09, 0xfb,
        0xdc, 0x11, 0x85, 0x97, 0x19, 0x6a, 0x0b, 0x32
    };
    unsigned char aout[16];

    /* 4. Diffie-Hellman symmetry: (g^a)^b mod p == (g^b)^a mod p */
    unsigned char prime[32];
    unsigned char gen[2] = { 0x00, 0x02 };
    unsigned char exp_a[16], exp_b[16];
    unsigned char pub_a[32], pub_b[32], sec_ab[32], sec_ba[32];
    int i;

    vnc_des_encrypt_block(DK, DP, dout);
    assert(memcmp(dout, DE, 8) == 0);

    ard_md5((const unsigned char *)"abc", 3, md);
    assert(memcmp(md, MD5_ABC, 16) == 0);

    ard_aes128_ecb_encrypt(AK, AP, aout, 1);
    assert(memcmp(aout, AE, 16) == 0);

    /* 256-bit prime 2^256 - 189 */
    memset(prime, 0xFF, sizeof(prime));
    prime[31] = (unsigned char)(0xFF - 188);
    for (i = 0; i < 16; i++) {
        exp_a[i] = (unsigned char)(0x31 + i * 7);
        exp_b[i] = (unsigned char)(0xA5 - i * 5);
    }
    assert(ard_dh_modexp(gen, 2, exp_a, 16, prime, 32, pub_a) == 0);
    assert(ard_dh_modexp(gen, 2, exp_b, 16, prime, 32, pub_b) == 0);
    assert(ard_dh_modexp(pub_b, 32, exp_a, 16, prime, 32, sec_ab) == 0);
    assert(ard_dh_modexp(pub_a, 32, exp_b, 16, prime, 32, sec_ba) == 0);
    assert(memcmp(sec_ab, sec_ba, 32) == 0);

    printf("[PASS] DES, MD5, AES-128, and Diffie-Hellman modular exponentiation\n");
}

static void test_target_parser(void) {
    VncConfig cfg;
    config_init_defaults(&cfg);

    assert(config_parse_target("macuser@192.168.1.216:1", &cfg) == 0);
    assert(strcmp(cfg.username, "macuser") == 0);
    assert(strcmp(cfg.host, "192.168.1.216") == 0);
    assert(cfg.port == 5901);

    assert(config_choose_scale(VNC_SCALE_AUTO, 800, 600) == 1);
    assert(config_choose_scale(VNC_SCALE_AUTO, 1920, 1080) == 2);
    assert(config_choose_scale(VNC_SCALE_AUTO, 2560, 1440) == 4);
    assert(config_choose_scale(VNC_SCALE_AUTO, 5120, 2880) == 8);

    printf("[PASS] Mac user@host parser & Retina auto-scale rules\n");
}

typedef struct MockMacServer {
    int conn_fd;
    int got_ard;
    int got_16bit_wire;
    int got_zrle_enc;
} MockMacServer;

static void *mock_mac_server_thread(void *arg) {
    MockMacServer *srv = (MockMacServer *)arg;
    int cfd = srv->conn_fd;
    unsigned char buf[512];
    unsigned char prime[32];
    unsigned char gen_be[2] = { 0x00, 0x02 };
    unsigned char srv_priv[16];
    unsigned char srv_pub[32];
    int i;

    memset(prime, 0xFF, sizeof(prime));
    prime[31] = (unsigned char)(0xFF - 188);
    for (i = 0; i < 16; i++) srv_priv[i] = (unsigned char)(0x42 + i);
    ard_dh_modexp(gen_be, 2, srv_priv, 16, prime, 32, srv_pub);

    /* 1. Apple macOS Screen Sharing banner RFB 003.889 */
    send_all(cfd, "RFB 003.889\n", 12);
    recv_all(cfd, buf, 12);
    assert(memcmp(buf, "RFB 003.008\n", 12) == 0);

    /* 2. Advertise Apple security types [30, 33, 2] */
    buf[0] = 3; buf[1] = 30; buf[2] = 33; buf[3] = 2;
    send_all(cfd, buf, 4);
    recv_all(cfd, buf, 1);
    assert(buf[0] == RFB_SEC_ARD);
    srv->got_ard = 1;

    /* 3. Send DH params (gen=2, keylen=32, prime, srv_pub) & read ciphertext + cli_pub */
    put16(buf, 2);
    put16(buf + 2, 32);
    send_all(cfd, buf, 4);
    send_all(cfd, prime, 32);
    send_all(cfd, srv_pub, 32);

    recv_all(cfd, buf, 128 + 32);

    /* SecurityResult = 0 (OK) */
    put32(buf, 0);
    send_all(cfd, buf, 4);

    /* 4. ClientInit + ServerInit (64 x 64 Mac desktop) */
    recv_all(cfd, buf, 1);
    memset(buf, 0, 24);
    put16(buf + 0, 64);
    put16(buf + 2, 64);
    buf[4] = 32; buf[5] = 24; buf[6] = 0; buf[7] = 1;
    put32(buf + 20, 7);
    send_all(cfd, buf, 24);
    send_all(cfd, "MacMini", 7);

    /* 5. Verify client automatically chose 16-bit RGB555 wire format (not 8-bit!) */
    recv_all(cfd, buf, 20);
    assert(buf[0] == RFB_C2S_SET_PIXEL_FORMAT);
    assert(buf[4] == 16 && buf[5] == 15);
    srv->got_16bit_wire = 1;

    /* 6. Verify ZRLE (16) is advertised in SetEncodings */
    recv_all(cfd, buf, 4);
    assert(buf[0] == RFB_C2S_SET_ENCODINGS);
    {
        int nenc = (buf[2] << 8) | buf[3];
        recv_all(cfd, buf, (size_t)nenc * 4);
        for (i = 0; i < nenc; i++) {
            unsigned long e = ((unsigned long)buf[i*4] << 24) |
                              ((unsigned long)buf[i*4+1] << 16) |
                              ((unsigned long)buf[i*4+2] << 8) |
                              buf[i*4+3];
            if (e == (unsigned long)RFB_ENC_ZRLE) srv->got_zrle_enc = 1;
        }
    }
    assert(srv->got_zrle_enc == 1);

    /* 7. Receive update request and send a ZRLE solid 64x64 tile (pure red RGB555 = 31<<10 = 0x7C00) */
    recv_all(cfd, buf, 10);
    {
        z_stream zs;
        unsigned char raw_tile[3];
        unsigned char zbuf[64];
        unsigned char pkt[128];
        size_t zlen;

        raw_tile[0] = 1;      /* subencoding 1 = Solid tile */
        raw_tile[1] = 0x00;   /* RGB555 little-endian low byte  */
        raw_tile[2] = 0x7C;   /* RGB555 little-endian high byte (R=31, G=0, B=0) */

        memset(&zs, 0, sizeof(zs));
        assert(deflateInit(&zs, Z_DEFAULT_COMPRESSION) == Z_OK);
        zs.next_in   = raw_tile;
        zs.avail_in  = sizeof(raw_tile);
        zs.next_out  = zbuf;
        zs.avail_out = sizeof(zbuf);
        assert(deflate(&zs, Z_SYNC_FLUSH) == Z_OK);
        zlen = sizeof(zbuf) - zs.avail_out;
        deflateEnd(&zs);

        pkt[0] = RFB_S2C_FRAMEBUFFER_UPDATE;
        pkt[1] = 0;
        put16(pkt + 2, 1);
        put16(pkt + 4, 0);
        put16(pkt + 6, 0);
        put16(pkt + 8, 64);
        put16(pkt + 10, 64);
        put32(pkt + 12, (unsigned long)RFB_ENC_ZRLE);
        put32(pkt + 16, (unsigned long)zlen);
        memcpy(pkt + 20, zbuf, zlen);
        send_all(cfd, pkt, 20 + zlen);
    }

    close(cfd);
    return NULL;
}

static int g_rects = 0;
static void on_rect(void *u, int x, int y, int w, int h) {
    (void)u; (void)x; (void)y; (void)w; (void)h;
    g_rects++;
}

static void test_macos_ard_and_zrle_session(void) {
    MockMacServer srv;
    int sv[2];
    pthread_t tid;
    VncConfig cfg;
    RfbClient cl;
    RfbCallbacks cb;

    memset(&srv, 0, sizeof(srv));
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    srv.conn_fd = sv[0];
    assert(pthread_create(&tid, NULL, mock_mac_server_thread, &srv) == 0);

    config_init_defaults(&cfg);
    snprintf(cfg.host, sizeof(cfg.host), "fd:%d", sv[1]);
    snprintf(cfg.username, sizeof(cfg.username), "macuser");
    snprintf(cfg.password, sizeof(cfg.password), "macpass");
    cfg.color_mode = VNC_COLOR_8BIT; /* Should auto-upgrade wire_bpp to 16 on Mac! */

    memset(&cb, 0, sizeof(cb));
    cb.on_rect_updated = on_rect;
    rfb_client_init(&cl, &cb, NULL);

    assert(rfb_connect_and_handshake(&cl, &cfg) == 0);
    assert(cl.is_apple_server == 1);
    assert(cl.wire_bpp == 16);
    assert(cl.fb_width == 64 && cl.fb_height == 64);

    assert(rfb_request_update(&cl, 0, 0, 0, cl.remote_width, cl.remote_height) == 0);
    assert(rfb_handle_server_message(&cl) == 0);
    assert(g_rects == 1);
    /* Pure red in BGR233 is 0x07 */
    assert(cl.fb8[0] == 0x07 && cl.fb8[63 * 64 + 63] == 0x07);

    pthread_join(tid, NULL);
    rfb_client_free(&cl);
    assert(srv.got_ard == 1 && srv.got_16bit_wire == 1 && srv.got_zrle_enc == 1);
    printf("[PASS] macOS RFB 003.889 + ARD Type 30 + 16-bit RGB555 + ZRLE session\n");
}

int main(void) {
    test_crypto_primitives();
    test_target_parser();
    test_macos_ard_and_zrle_session();
    printf("All AmiVNC v1.1 Mac & RFB tests PASSED!\n");
    return 0;
}
