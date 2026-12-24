#include "des.h"

#include <string.h>

/*
 * Compact FIPS PUB 46-3 single-block DES + RFC 6143 VNC Authentication helper.
 * Zero external library dependencies; runs fast and cleanly on m68k.
 */

static const unsigned char PC1[56] = {
    57, 49, 41, 33, 25, 17,  9,
     1, 58, 50, 42, 34, 26, 18,
    10,  2, 59, 51, 43, 35, 27,
    19, 11,  3, 60, 52, 44, 36,
    63, 55, 47, 39, 31, 23, 15,
     7, 62, 54, 46, 38, 30, 22,
    14,  6, 61, 53, 45, 37, 29,
    21, 13,  5, 28, 20, 12,  4
};

static const unsigned char SHIFTS[16] = {
    1, 1, 2, 2, 2, 2, 2, 2, 1, 2, 2, 2, 2, 2, 2, 1
};

static const unsigned char PC2[48] = {
    14, 17, 11, 24,  1,  5,
     3, 28, 15,  6, 21, 10,
    23, 19, 12,  4, 26,  8,
    16,  7, 27, 20, 13,  2,
    41, 52, 31, 37, 47, 55,
    30, 40, 51, 45, 33, 48,
    44, 49, 39, 56, 34, 53,
    46, 42, 50, 36, 29, 32
};

static const unsigned char IP[64] = {
    58, 50, 42, 34, 26, 18, 10,  2,
    60, 52, 44, 36, 28, 20, 12,  4,
    62, 54, 46, 38, 30, 22, 14,  6,
    64, 56, 48, 40, 32, 24, 16,  8,
    57, 49, 41, 33, 25, 17,  9,  1,
    59, 51, 43, 35, 27, 19, 11,  3,
    61, 53, 45, 37, 29, 21, 13,  5,
    63, 55, 47, 39, 31, 23, 15,  7
};

static const unsigned char EXP[48] = {
    32,  1,  2,  3,  4,  5,
     4,  5,  6,  7,  8,  9,
     8,  9, 10, 11, 12, 13,
    12, 13, 14, 15, 16, 17,
    16, 17, 18, 19, 20, 21,
    20, 21, 22, 23, 24, 25,
    24, 25, 26, 27, 28, 29,
    28, 29, 30, 31, 32,  1
};

static const unsigned char SBOX[8][64] = {
    /* S1 */
    {
        14,  4, 13,  1,  2, 15, 11,  8,  3, 10,  6, 12,  5,  9,  0,  7,
         0, 15,  7,  4, 14,  2, 13,  1, 10,  6, 12, 11,  9,  5,  3,  8,
         4,  1, 14,  8, 13,  6,  2, 11, 15, 12,  9,  7,  3, 10,  5,  0,
        15, 12,  8,  2,  4,  9,  1,  7,  5, 11,  3, 14, 10,  0,  6, 13
    },
    /* S2 */
    {
        15,  1,  8, 14,  6, 11,  3,  4,  9,  7,  2, 13, 12,  0,  5, 10,
         3, 13,  4,  7, 15,  2,  8, 14, 12,  0,  1, 10,  6,  9, 11,  5,
         0, 14,  7, 11, 10,  4, 13,  1,  5,  8, 12,  6,  9,  3,  2, 15,
        13,  8, 10,  1,  3, 15,  4,  2, 11,  6,  7, 12,  0,  5, 14,  9
    },
    /* S3 */
    {
        10,  0,  9, 14,  6,  3, 15,  5,  1, 13, 12,  7, 11,  4,  2,  8,
        13,  7,  0,  9,  3,  4,  6, 10,  2,  8,  5, 14, 12, 11, 15,  1,
        13,  6,  4,  9,  8, 15,  3,  0, 11,  1,  2, 12,  5, 10, 14,  7,
         1, 10, 13,  0,  6,  9,  8,  7,  4, 15, 14,  3, 11,  5,  2, 12
    },
    /* S4 */
    {
         7, 13, 14,  3,  0,  6,  9, 10,  1,  2,  8,  5, 11, 12,  4, 15,
        13,  8, 11,  5,  6, 15,  0,  3,  4,  7,  2, 12,  1, 10, 14,  9,
        10,  6,  9,  0, 12, 11,  7, 13, 15,  1,  3, 14,  5,  2,  8,  4,
         3, 15,  0,  6, 10,  1, 13,  8,  9,  4,  5, 11, 12,  7,  2, 14
    },
    /* S5 */
    {
         2, 12,  4,  1,  7, 10, 11,  6,  8,  5,  3, 15, 13,  0, 14,  9,
        14, 11,  2, 12,  4,  7, 13,  1,  5,  0, 15, 10,  3,  9,  8,  6,
         4,  2,  1, 11, 10, 13,  7,  8, 15,  9, 12,  5,  6,  3,  0, 14,
        11,  8, 12,  7,  1, 14,  2, 13,  6, 15,  0,  9, 10,  4,  5,  3
    },
    /* S6 */
    {
        12,  1, 10, 15,  9,  2,  6,  8,  0, 13,  3,  4, 14,  7,  5, 11,
        10, 15,  4,  2,  7, 12,  9,  5,  6,  1, 13, 14,  0, 11,  3,  8,
         9, 14, 15,  5,  2,  8, 12,  3,  7,  0,  4, 10,  1, 13, 11,  6,
         4,  3,  2, 12,  9,  5, 15, 10, 11, 14,  1,  7,  6,  0,  8, 13
    },
    /* S7 */
    {
         4, 11,  2, 14, 15,  0,  8, 13,  3, 12,  9,  7,  5, 10,  6,  1,
        13,  0, 11,  7,  4,  9,  1, 10, 14,  3,  5, 12,  2, 15,  8,  6,
         1,  4, 11, 13, 12,  3,  7, 14, 10, 15,  6,  8,  0,  5,  9,  2,
         6, 11, 13,  8,  1,  4, 10,  7,  9,  5,  0, 15, 14,  2,  3, 12
    },
    /* S8 */
    {
        13,  2,  8,  4,  6, 15, 11,  1, 10,  9,  3, 14,  5,  0, 12,  7,
         1, 15, 13,  8, 10,  3,  7,  4, 12,  5,  6, 11,  0, 14,  9,  2,
         7, 11,  4,  1,  9, 12, 14,  2,  0,  6, 10, 13, 15,  3,  5,  8,
         2,  1, 14,  7,  4, 10,  8, 13, 15, 12,  9,  0,  3,  5,  6, 11
    }
};

static const unsigned char PERM_P[32] = {
    16,  7, 20, 21, 29, 12, 28, 17,
     1, 15, 23, 26,  5, 18, 31, 10,
     2,  8, 24, 14, 32, 27,  3,  9,
    19, 13, 30,  6, 22, 11,  4, 25
};

static const unsigned char FP[64] = {
    40,  8, 48, 16, 56, 24, 64, 32,
    39,  7, 47, 15, 55, 23, 63, 31,
    38,  6, 46, 14, 54, 22, 62, 30,
    37,  5, 45, 13, 53, 21, 61, 29,
    36,  4, 44, 12, 52, 20, 60, 28,
    35,  3, 43, 11, 51, 19, 59, 27,
    34,  2, 42, 10, 50, 18, 58, 26,
    33,  1, 41,  9, 49, 17, 57, 25
};

/* Extract 1-indexed FIPS bit (1..64) from an 8-byte big-endian block */
static inline int get_bit64(const unsigned char b[8], int pos1) {
    int idx = pos1 - 1;
    return (b[idx >> 3] >> (7 - (idx & 7))) & 1;
}

static unsigned char reverse_bits8(unsigned char b) {
    b = (unsigned char)(((b & 0xF0U) >> 4) | ((b & 0x0FU) << 4));
    b = (unsigned char)(((b & 0xCCU) >> 2) | ((b & 0x33U) << 2));
    b = (unsigned char)(((b & 0xAAU) >> 1) | ((b & 0x55U) << 1));
    return b;
}

/* Generate 16 round subkeys, each stored as 8 x 6-bit chunks */
static void des_make_subkeys(const unsigned char key8[8], unsigned char subkeys[16][8]) {
    unsigned long c = 0;
    unsigned long d = 0;
    int i, r;

    for (i = 0; i < 28; i++) {
        c = (c << 1) | (unsigned long)get_bit64(key8, PC1[i]);
        d = (d << 1) | (unsigned long)get_bit64(key8, PC1[28 + i]);
    }

    for (r = 0; r < 16; r++) {
        int sh = SHIFTS[r];
        c = ((c << sh) | (c >> (28 - sh))) & 0x0FFFFFFFUL;
        d = ((d << sh) | (d >> (28 - sh))) & 0x0FFFFFFFUL;

        memset(subkeys[r], 0, 8);
        for (i = 0; i < 48; i++) {
            int p = PC2[i];
            int bit;
            if (p <= 28) {
                bit = (int)((c >> (28 - p)) & 1UL);
            } else {
                bit = (int)((d >> (56 - p)) & 1UL);
            }
            subkeys[r][i / 6] = (unsigned char)((subkeys[r][i / 6] << 1) | bit);
        }
    }
}

static unsigned long des_feistel(unsigned long r32, const unsigned char sk[8]) {
    unsigned long s_out = 0;
    unsigned long p_out = 0;
    int box, i;

    for (box = 0; box < 8; box++) {
        unsigned char six = 0;
        int row, col;
        for (i = 0; i < 6; i++) {
            int pos = EXP[box * 6 + i]; /* 1..32, where 1 is MSB of r32 */
            int bit = (int)((r32 >> (32 - pos)) & 1UL);
            six = (unsigned char)((six << 1) | bit);
        }
        six ^= sk[box];
        row = ((six & 0x20) >> 4) | (six & 0x01);
        col = (six >> 1) & 0x0F;
        s_out = (s_out << 4) | (unsigned long)SBOX[box][row * 16 + col];
    }

    for (i = 0; i < 32; i++) {
        int pos = PERM_P[i]; /* 1..32, where 1 is MSB of s_out */
        p_out = (p_out << 1) | ((s_out >> (32 - pos)) & 1UL);
    }
    return p_out;
}

static void des_encrypt_with_subkeys(const unsigned char subkeys[16][8],
                                     const unsigned char in8[8],
                                     unsigned char out8[8]) {
    unsigned long l = 0;
    unsigned long r = 0;
    unsigned char pre_fp[8];
    int i, round;

    for (i = 0; i < 32; i++) {
        l = (l << 1) | (unsigned long)get_bit64(in8, IP[i]);
        r = (r << 1) | (unsigned long)get_bit64(in8, IP[32 + i]);
    }

    for (round = 0; round < 16; round++) {
        unsigned long next_l = r;
        unsigned long next_r = l ^ des_feistel(r, subkeys[round]);
        l = next_l;
        r = next_r;
    }

    /* Preoutput block is R16 || L16 */
    pre_fp[0] = (unsigned char)((r >> 24) & 0xFFUL);
    pre_fp[1] = (unsigned char)((r >> 16) & 0xFFUL);
    pre_fp[2] = (unsigned char)((r >>  8) & 0xFFUL);
    pre_fp[3] = (unsigned char)( r        & 0xFFUL);
    pre_fp[4] = (unsigned char)((l >> 24) & 0xFFUL);
    pre_fp[5] = (unsigned char)((l >> 16) & 0xFFUL);
    pre_fp[6] = (unsigned char)((l >>  8) & 0xFFUL);
    pre_fp[7] = (unsigned char)( l        & 0xFFUL);

    memset(out8, 0, 8);
    for (i = 0; i < 64; i++) {
        if (get_bit64(pre_fp, FP[i])) {
            out8[i >> 3] |= (unsigned char)(0x80U >> (i & 7));
        }
    }
}

void vnc_des_encrypt_block(const unsigned char key8[8],
                           const unsigned char in8[8],
                           unsigned char out8[8]) {
    unsigned char subkeys[16][8];
    des_make_subkeys(key8, subkeys);
    des_encrypt_with_subkeys(subkeys, in8, out8);
}

void vnc_des_encrypt_challenge(const char *password,
                               const unsigned char challenge[16],
                               unsigned char response[16]) {
    unsigned char vnc_key[8];
    unsigned char subkeys[16][8];
    int i;

    memset(vnc_key, 0, sizeof(vnc_key));
    if (password) {
        for (i = 0; i < 8 && password[i] != '\0'; i++) {
            /* VNC reverses bit order within each password byte */
            vnc_key[i] = reverse_bits8((unsigned char)password[i]);
        }
    }

    des_make_subkeys(vnc_key, subkeys);
    des_encrypt_with_subkeys(subkeys, challenge,     response);
    des_encrypt_with_subkeys(subkeys, challenge + 8, response + 8);
}
