#include "ard.h"

#include <stdint.h>
#include <string.h>

/* =========================================================================
 * 1. RFC 1321 MD5 (used by Apple ARD Type 30 to hash DH shared secret)
 * ========================================================================= */

static const uint32_t MD5_K[64] = {
    0xd76aa478U, 0xe8c7b756U, 0x242070dbU, 0xc1bdceeeU,
    0xf57c0fafU, 0x4787c62aU, 0xa8304613U, 0xfd469501U,
    0x698098d8U, 0x8b44f7afU, 0xffff5bb1U, 0x895cd7beU,
    0x6b901122U, 0xfd987193U, 0xa679438eU, 0x49b40821U,
    0xf61e2562U, 0xc040b340U, 0x265e5a51U, 0xe9b6c7aaU,
    0xd62f105dU, 0x02441453U, 0xd8a1e681U, 0xe7d3fbc8U,
    0x21e1cde6U, 0xc33707d6U, 0xf4d50d87U, 0x455a14edU,
    0xa9e3e905U, 0xfcefa3f8U, 0x676f02d9U, 0x8d2a4c8aU,
    0xfffa3942U, 0x8771f681U, 0x6d9d6122U, 0xfde5380cU,
    0xa4beea44U, 0x4bdecfa9U, 0xf6bb4b60U, 0xbebfbc70U,
    0x289b7ec6U, 0xeaa127faU, 0xd4ef3085U, 0x04881d05U,
    0xd9d4d039U, 0xe6db99e5U, 0x1fa27cf8U, 0xc4ac5665U,
    0xf4292244U, 0x432aff97U, 0xab9423a7U, 0xfc93a039U,
    0x655b59c3U, 0x8f0ccc92U, 0xffeff47dU, 0x85845dd1U,
    0x6fa87e4fU, 0xfe2ce6e0U, 0xa3014314U, 0x4e0811a1U,
    0xf7537e82U, 0xbd3af235U, 0x2ad7d2bbU, 0xeb86d391U
};

static const unsigned char MD5_S[64] = {
    7, 12, 17, 22,  7, 12, 17, 22,  7, 12, 17, 22,  7, 12, 17, 22,
    5,  9, 14, 20,  5,  9, 14, 20,  5,  9, 14, 20,  5,  9, 14, 20,
    4, 11, 16, 23,  4, 11, 16, 23,  4, 11, 16, 23,  4, 11, 16, 23,
    6, 10, 15, 21,  6, 10, 15, 21,  6, 10, 15, 21,  6, 10, 15, 21
};

static inline uint32_t rotl32(uint32_t x, unsigned int n) {
    return (x << n) | (x >> (32U - n));
}

static void md5_block(uint32_t state[4], const unsigned char blk[64]) {
    uint32_t m[16];
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    int i;

    for (i = 0; i < 16; i++) {
        m[i] = ((uint32_t)blk[i * 4 + 0])       |
               ((uint32_t)blk[i * 4 + 1] <<  8) |
               ((uint32_t)blk[i * 4 + 2] << 16) |
               ((uint32_t)blk[i * 4 + 3] << 24);
    }

    for (i = 0; i < 64; i++) {
        uint32_t f, g;
        if (i < 16) {
            f = (b & c) | ((~b) & d);
            g = (uint32_t)i;
        } else if (i < 32) {
            f = (d & b) | ((~d) & c);
            g = (uint32_t)((5 * i + 1) & 15);
        } else if (i < 48) {
            f = b ^ c ^ d;
            g = (uint32_t)((3 * i + 5) & 15);
        } else {
            f = c ^ (b | (~d));
            g = (uint32_t)((7 * i) & 15);
        }
        f = f + a + MD5_K[i] + m[g];
        a = d;
        d = c;
        c = b;
        b = b + rotl32(f, MD5_S[i]);
    }

    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
}

void ard_md5(const unsigned char *data, size_t len, unsigned char digest[16]) {
    uint32_t state[4] = {
        0x67452301U, 0xefcdab89U, 0x98badcfeU, 0x10325476U
    };
    unsigned char tail[128];
    size_t off = 0;
    size_t rem, pad_len;
    uint32_t bit_lo, bit_hi;
    int i;

    while (len - off >= 64) {
        md5_block(state, data + off);
        off += 64;
    }

    rem = len - off;
    memset(tail, 0, sizeof(tail));
    if (rem > 0) {
        memcpy(tail, data + off, rem);
    }
    tail[rem] = 0x80U;
    pad_len = (rem < 56) ? 64 : 128;

    bit_lo = (uint32_t)((len & 0x1FFFFFFFUL) << 3);
    bit_hi = (uint32_t)(len >> 29);
    tail[pad_len - 8] = (unsigned char)( bit_lo        & 0xFFU);
    tail[pad_len - 7] = (unsigned char)((bit_lo >>  8) & 0xFFU);
    tail[pad_len - 6] = (unsigned char)((bit_lo >> 16) & 0xFFU);
    tail[pad_len - 5] = (unsigned char)((bit_lo >> 24) & 0xFFU);
    tail[pad_len - 4] = (unsigned char)( bit_hi        & 0xFFU);
    tail[pad_len - 3] = (unsigned char)((bit_hi >>  8) & 0xFFU);
    tail[pad_len - 2] = (unsigned char)((bit_hi >> 16) & 0xFFU);
    tail[pad_len - 1] = (unsigned char)((bit_hi >> 24) & 0xFFU);

    md5_block(state, tail);
    if (pad_len == 128) {
        md5_block(state, tail + 64);
    }

    for (i = 0; i < 4; i++) {
        digest[i * 4 + 0] = (unsigned char)( state[i]        & 0xFFU);
        digest[i * 4 + 1] = (unsigned char)((state[i] >>  8) & 0xFFU);
        digest[i * 4 + 2] = (unsigned char)((state[i] >> 16) & 0xFFU);
        digest[i * 4 + 3] = (unsigned char)((state[i] >> 24) & 0xFFU);
    }
}

/* =========================================================================
 * 2. FIPS-197 AES-128-ECB (encrypts 128-byte ARD username/password block)
 * ========================================================================= */

static const unsigned char AES_SBOX[256] = {
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
    0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
    0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
    0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
    0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
    0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16
};

static const unsigned char AES_RCON[10] = {
    0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1B, 0x36
};

static inline unsigned char gf_xtime(unsigned char x) {
    return (unsigned char)((x << 1) ^ ((x & 0x80U) ? 0x1BU : 0x00U));
}

static void aes128_expand_key(const unsigned char key[16], unsigned char rk[176]) {
    int i;
    memcpy(rk, key, 16);
    for (i = 4; i < 44; i++) {
        unsigned char t[4];
        memcpy(t, rk + (i - 1) * 4, 4);
        if ((i & 3) == 0) {
            unsigned char tmp = t[0];
            t[0] = AES_SBOX[t[1]] ^ AES_RCON[(i / 4) - 1];
            t[1] = AES_SBOX[t[2]];
            t[2] = AES_SBOX[t[3]];
            t[3] = AES_SBOX[tmp];
        }
        rk[i * 4 + 0] = rk[(i - 4) * 4 + 0] ^ t[0];
        rk[i * 4 + 1] = rk[(i - 4) * 4 + 1] ^ t[1];
        rk[i * 4 + 2] = rk[(i - 4) * 4 + 2] ^ t[2];
        rk[i * 4 + 3] = rk[(i - 4) * 4 + 3] ^ t[3];
    }
}

static void aes128_encrypt_one(const unsigned char rk[176],
                               const unsigned char in[16],
                               unsigned char out[16]) {
    unsigned char s[16];
    int i, round, c;

    for (i = 0; i < 16; i++) s[i] = in[i] ^ rk[i];

    for (round = 1; round <= 10; round++) {
        unsigned char tmp;

        /* SubBytes */
        for (i = 0; i < 16; i++) s[i] = AES_SBOX[s[i]];

        /* ShiftRows (column-major state s[col*4 + row]) */
        tmp   = s[1];  s[1]  = s[5];  s[5]  = s[9];  s[9]  = s[13]; s[13] = tmp;
        tmp   = s[2];  s[2]  = s[10]; s[10] = tmp;
        tmp   = s[6];  s[6]  = s[14]; s[14] = tmp;
        tmp   = s[15]; s[15] = s[11]; s[11] = s[7];  s[7]  = s[3];  s[3]  = tmp;

        /* MixColumns (rounds 1..9) */
        if (round < 10) {
            for (c = 0; c < 4; c++) {
                unsigned char *col = s + c * 4;
                unsigned char a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
                unsigned char all = a0 ^ a1 ^ a2 ^ a3;
                col[0] ^= all ^ gf_xtime(a0 ^ a1);
                col[1] ^= all ^ gf_xtime(a1 ^ a2);
                col[2] ^= all ^ gf_xtime(a2 ^ a3);
                col[3] ^= all ^ gf_xtime(a3 ^ a0);
            }
        }

        /* AddRoundKey */
        for (i = 0; i < 16; i++) s[i] ^= rk[round * 16 + i];
    }

    memcpy(out, s, 16);
}

void ard_aes128_ecb_encrypt(const unsigned char key[16],
                            const unsigned char *in,
                            unsigned char *out,
                            size_t num_blocks) {
    unsigned char rk[176];
    size_t b;
    aes128_expand_key(key, rk);
    for (b = 0; b < num_blocks; b++) {
        aes128_encrypt_one(rk, in + b * 16, out + b * 16);
    }
}

/* =========================================================================
 * 3. Big-Integer Modular Exponentiation in Base 2^16 (m68k MULU.W friendly)
 * ========================================================================= */

#define BN_MAX_LIMBS (ARD_MAX_KEYLEN / 2 + 2) /* 258 x 16-bit limbs (4096-bit) */

typedef struct BigNum {
    int      n; /* active limbs (>= 0), little-endian limbs[0] = LSW */
    uint16_t d[BN_MAX_LIMBS];
} BigNum;

static void bn_trim(BigNum *a) {
    while (a->n > 0 && a->d[a->n - 1] == 0) {
        a->n--;
    }
}

static void bn_from_be(BigNum *a, const unsigned char *be, size_t len) {
    size_t pos = len;
    int idx = 0;
    memset(a, 0, sizeof(*a));
    while (pos > 0 && idx < BN_MAX_LIMBS) {
        uint16_t lo = be[--pos];
        uint16_t hi = (pos > 0) ? be[--pos] : 0;
        a->d[idx++] = (uint16_t)((hi << 8) | lo);
    }
    a->n = idx;
    bn_trim(a);
}

static void bn_to_be(const BigNum *a, unsigned char *be, size_t out_len) {
    size_t i;
    memset(be, 0, out_len);
    for (i = 0; i < (size_t)a->n * 2 && i < out_len; i++) {
        uint16_t w = a->d[i >> 1];
        unsigned char byte_val = (i & 1) ? (unsigned char)(w >> 8) : (unsigned char)(w & 0xFFU);
        be[out_len - 1 - i] = byte_val;
    }
}

/* Knuth Algorithm D remainder: r = u[0..un_len-1] mod v (where v->n >= 1) */
static void bn_mod_limbs(const uint16_t *u_in, int u_len, const BigNum *v, BigNum *r) {
    uint16_t un[BN_MAX_LIMBS * 2 + 2];
    uint16_t vn[BN_MAX_LIMBS];
    int n = v->n;
    int m, shift = 0, i, j;
    uint16_t vtop;

    while (u_len > 0 && u_in[u_len - 1] == 0) u_len--;
    if (u_len < n) {
        memset(r, 0, sizeof(*r));
        if (u_len > 0) {
            memcpy(r->d, u_in, (size_t)u_len * sizeof(uint16_t));
            r->n = u_len;
        }
        return;
    }

    if (n == 1) {
        uint32_t rem = 0;
        uint32_t div = v->d[0];
        for (j = u_len - 1; j >= 0; j--) {
            rem = ((rem << 16) | u_in[j]) % div;
        }
        memset(r, 0, sizeof(*r));
        if (rem != 0) {
            r->d[0] = (uint16_t)rem;
            r->n = 1;
        }
        return;
    }

    /* Normalize divisor so vn[n-1] >= 0x8000 */
    vtop = v->d[n - 1];
    while ((vtop & 0x8000U) == 0) {
        vtop <<= 1;
        shift++;
    }

    if (shift == 0) {
        memcpy(vn, v->d, (size_t)n * sizeof(uint16_t));
        memcpy(un, u_in, (size_t)u_len * sizeof(uint16_t));
        un[u_len] = 0;
    } else {
        uint32_t carry = 0;
        for (i = 0; i < n; i++) {
            uint32_t cur = ((uint32_t)v->d[i] << shift) | carry;
            vn[i] = (uint16_t)(cur & 0xFFFFU);
            carry = cur >> 16;
        }
        carry = 0;
        for (i = 0; i < u_len; i++) {
            uint32_t cur = ((uint32_t)u_in[i] << shift) | carry;
            un[i] = (uint16_t)(cur & 0xFFFFU);
            carry = cur >> 16;
        }
        un[u_len] = (uint16_t)carry;
    }

    m = u_len - n;
    for (j = m; j >= 0; j--) {
        uint32_t num  = ((uint32_t)un[j + n] << 16) | un[j + n - 1];
        uint32_t qhat = num / vn[n - 1];
        uint32_t rhat = num % vn[n - 1];

        while (qhat >= 0x10000UL ||
               (qhat * (uint32_t)vn[n - 2] > ((rhat << 16) | un[j + n - 2]))) {
            qhat--;
            rhat += vn[n - 1];
            if (rhat >= 0x10000UL) break;
        }

        if (qhat > 0) {
            int32_t borrow = 0;
            for (i = 0; i < n; i++) {
                uint32_t p = qhat * (uint32_t)vn[i];
                int32_t sub = (int32_t)un[j + i] - (int32_t)(p & 0xFFFFU) + borrow;
                un[j + i] = (uint16_t)(sub & 0xFFFF);
                borrow = (sub < -65536 ? -2 : (sub < 0 ? -1 : 0)) - (int32_t)(p >> 16);
            }
            {
                int32_t sub = (int32_t)un[j + n] + borrow;
                un[j + n] = (uint16_t)(sub & 0xFFFF);
                if (sub < 0) {
                    /* qhat was 1 too large; add vn back */
                    uint32_t carry = 0;
                    for (i = 0; i < n; i++) {
                        uint32_t s = (uint32_t)un[j + i] + (uint32_t)vn[i] + carry;
                        un[j + i] = (uint16_t)(s & 0xFFFFU);
                        carry = s >> 16;
                    }
                    un[j + n] = (uint16_t)(un[j + n] + carry);
                }
            }
        }
    }

    memset(r, 0, sizeof(*r));
    if (shift == 0) {
        memcpy(r->d, un, (size_t)n * sizeof(uint16_t));
    } else {
        for (i = 0; i < n - 1; i++) {
            r->d[i] = (uint16_t)((un[i] >> shift) | (un[i + 1] << (16 - shift)));
        }
        r->d[n - 1] = (uint16_t)(un[n - 1] >> shift);
    }
    r->n = n;
    bn_trim(r);
}

static void bn_mulmod(const BigNum *a, const BigNum *b, const BigNum *mod, BigNum *out) {
    uint16_t prod[BN_MAX_LIMBS * 2];
    int plen, i, j;

    if (a->n == 0 || b->n == 0) {
        memset(out, 0, sizeof(*out));
        return;
    }

    plen = a->n + b->n;
    memset(prod, 0, (size_t)plen * sizeof(uint16_t));

    for (i = 0; i < a->n; i++) {
        uint32_t ai = a->d[i];
        uint32_t carry = 0;
        for (j = 0; j < b->n; j++) {
            uint32_t t = (uint32_t)prod[i + j] + ai * (uint32_t)b->d[j] + carry;
            prod[i + j] = (uint16_t)(t & 0xFFFFU);
            carry = t >> 16;
        }
        prod[i + b->n] = (uint16_t)carry;
    }

    bn_mod_limbs(prod, plen, mod, out);
}

int ard_dh_modexp(const unsigned char *base_be, size_t base_len,
                  const unsigned char *exp_be,  size_t exp_len,
                  const unsigned char *mod_be,  size_t mod_len,
                  unsigned char *out_be) {
    BigNum mod, base, acc;
    size_t byte_i;
    int started = 0;

    if (!base_be || !exp_be || !mod_be || !out_be ||
        mod_len == 0 || mod_len > ARD_MAX_KEYLEN ||
        base_len > ARD_MAX_KEYLEN) {
        return -1;
    }

    bn_from_be(&mod, mod_be, mod_len);
    if (mod.n == 0) return -1;

    bn_from_be(&base, base_be, base_len);
    if (base.n >= mod.n) {
        BigNum tmp;
        bn_mod_limbs(base.d, base.n, &mod, &tmp);
        base = tmp;
    }

    memset(&acc, 0, sizeof(acc));
    acc.d[0] = 1;
    acc.n    = 1;

    /* Left-to-right binary exponentiation */
    for (byte_i = 0; byte_i < exp_len; byte_i++) {
        unsigned char eb = exp_be[byte_i];
        int bit;
        if (!started && eb == 0) continue;
        for (bit = 7; bit >= 0; bit--) {
            int bval = (eb >> bit) & 1;
            if (!started) {
                if (!bval) continue;
                acc = base;
                started = 1;
            } else {
                bn_mulmod(&acc, &acc, &mod, &acc);
                if (bval) {
                    bn_mulmod(&acc, &base, &mod, &acc);
                }
            }
        }
    }

    bn_to_be(&acc, out_be, mod_len);
    return 0;
}

/* Mix caller-provided entropy into an arbitrary-length pseudo-random stream via MD5-CTR */
static void ard_prng_fill(const unsigned char *seed, size_t seed_len,
                          unsigned char *out, size_t out_len) {
    unsigned char mix[80];
    unsigned char block[16];
    uint32_t counter = 1;
    size_t pos = 0;
    size_t copy_seed = (seed_len > 64) ? 64 : seed_len;

    memset(mix, 0x5AU, sizeof(mix));
    if (seed && copy_seed > 0) {
        memcpy(mix, seed, copy_seed);
    }

    while (pos < out_len) {
        size_t take = (out_len - pos < 16) ? (out_len - pos) : 16;
        mix[64] = (unsigned char)( counter        & 0xFFU);
        mix[65] = (unsigned char)((counter >>  8) & 0xFFU);
        mix[66] = (unsigned char)((counter >> 16) & 0xFFU);
        mix[67] = (unsigned char)((counter >> 24) & 0xFFU);
        counter++;
        ard_md5(mix, 68, block);
        /* Feed previous digest back into mix state */
        memcpy(mix + 64, block, 16);
        memcpy(out + pos, block, take);
        pos += take;
    }
}

int ard_generate_auth_response(unsigned short generator,
                               unsigned short keylen,
                               const unsigned char *prime_be,
                               const unsigned char *server_pub_be,
                               const char *username,
                               const char *password,
                               const unsigned char *entropy,
                               size_t entropy_len,
                               unsigned char ciphertext_out[128],
                               unsigned char *client_pub_out) {
    unsigned char gen_be[2];
    unsigned char priv_exp[32]; /* 256-bit DH ephemeral exponent: fast on 68k, 128-bit security */
    unsigned char shared_secret[ARD_MAX_KEYLEN];
    unsigned char aes_key[16];
    unsigned char userpass[128];
    unsigned char rand_stream[160];
    size_t ulen, plen;

    if (keylen < 16 || keylen > ARD_MAX_KEYLEN || !prime_be || !server_pub_be ||
        !ciphertext_out || !client_pub_out) {
        return -1;
    }

    gen_be[0] = (unsigned char)((generator >> 8) & 0xFFU);
    gen_be[1] = (unsigned char)( generator       & 0xFFU);

    ard_prng_fill(entropy, entropy_len, rand_stream, sizeof(rand_stream));
    memcpy(priv_exp, rand_stream, sizeof(priv_exp));
    priv_exp[0]  |= 0x80U;
    priv_exp[31] |= 0x01U;

    /* 1. client_pub = (generator ^ priv_exp) mod prime */
    if (ard_dh_modexp(gen_be, 2, priv_exp, sizeof(priv_exp),
                      prime_be, keylen, client_pub_out) != 0) {
        return -1;
    }

    /* 2. shared_secret = (server_pub ^ priv_exp) mod prime */
    if (ard_dh_modexp(server_pub_be, keylen, priv_exp, sizeof(priv_exp),
                      prime_be, keylen, shared_secret) != 0) {
        return -1;
    }

    /* 3. aes_key = MD5(shared_secret[0..keylen-1]) */
    ard_md5(shared_secret, keylen, aes_key);

    /* 4. Build 128-byte randomized userpass block: [username\0...][password\0...] */
    memcpy(userpass, rand_stream + sizeof(priv_exp), 128);
    ulen = username ? strlen(username) : 0;
    if (ulen > 63) ulen = 63;
    if (ulen > 0) memcpy(userpass, username, ulen);
    userpass[ulen] = '\0';

    plen = password ? strlen(password) : 0;
    if (plen > 63) plen = 63;
    if (plen > 0) memcpy(userpass + 64, password, plen);
    userpass[64 + plen] = '\0';

    /* 5. Encrypt userpass[128] with AES-128-ECB */
    ard_aes128_ecb_encrypt(aes_key, userpass, ciphertext_out, 8);

    /* Wipe sensitive buffers from stack */
    memset(priv_exp, 0, sizeof(priv_exp));
    memset(shared_secret, 0, sizeof(shared_secret));
    memset(aes_key, 0, sizeof(aes_key));
    memset(userpass, 0, sizeof(userpass));
    return 0;
}
