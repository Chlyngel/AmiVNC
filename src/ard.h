#ifndef AMIVNC_ARD_H
#define AMIVNC_ARD_H

#include <stddef.h>

/*
 * Apple Remote Desktop (ARD) / macOS Screen Sharing Security Type 30
 * cryptographic primitives:
 *   1. Big-integer modular exponentiation (up to 4096-bit DH modulus)
 *   2. RFC 1321 MD5 message digest (128-bit key derivation)
 *   3. FIPS-197 AES-128-ECB block encryption (128-byte credentials payload)
 */

#define ARD_MAX_KEYLEN 512

void ard_md5(const unsigned char *data, size_t len, unsigned char digest[16]);

void ard_aes128_ecb_encrypt(const unsigned char key[16],
                            const unsigned char *in,
                            unsigned char *out,
                            size_t num_blocks);

/* Compute out = (base ^ exp) mod mod_p, where base, mod_p, and out are
 * big-endian unsigned integers of mod_len bytes, and exp is exp_len bytes.
 * Returns 0 on success, -1 on invalid modulus. */
int ard_dh_modexp(const unsigned char *base_be, size_t base_len,
                  const unsigned char *exp_be,  size_t exp_len,
                  const unsigned char *mod_be,  size_t mod_len,
                  unsigned char *out_be);

/* Build complete Apple Security Type 30 client response:
 *   - client_pub_out[keylen]: g^priv mod p
 *   - ciphertext_out[128]:    AES-128-ECB(MD5(server_pub^priv mod p), userpass[128])
 * Returns 0 on success, -1 on invalid DH parameters. */
int ard_generate_auth_response(unsigned short generator,
                               unsigned short keylen,
                               const unsigned char *prime_be,
                               const unsigned char *server_pub_be,
                               const char *username,
                               const char *password,
                               const unsigned char *entropy,
                               size_t entropy_len,
                               unsigned char ciphertext_out[128],
                               unsigned char *client_pub_out);

#endif /* AMIVNC_ARD_H */
