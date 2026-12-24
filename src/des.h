#ifndef AMIVNC_DES_H
#define AMIVNC_DES_H

/*
 * Standard VNC Authentication (RFC 6143 Section 7.2.2) DES challenge-response.
 * Encrypts a 16-byte server challenge in-place (or into response[16]) using
 * up to 8 characters of password with VNC's bit-reversed DES key schedule.
 */
void vnc_des_encrypt_block(const unsigned char key8[8],
                           const unsigned char in8[8],
                           unsigned char out8[8]);

void vnc_des_encrypt_challenge(const char *password,
                               const unsigned char challenge[16],
                               unsigned char response[16]);

#endif /* AMIVNC_DES_H */
