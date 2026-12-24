#ifndef AMIVNC_KEYMAP_AMIGA_H
#define AMIVNC_KEYMAP_AMIGA_H

#include <exec/types.h>

/* NewMouse / UAE standard mouse wheel rawkey codes */
#define AMIGA_RAWKEY_WHEEL_UP    0x7A
#define AMIGA_RAWKEY_WHEEL_DOWN  0x7B
#define AMIGA_RAWKEY_WHEEL_LEFT  0x7C
#define AMIGA_RAWKEY_WHEEL_RIGHT 0x7D

typedef struct AmigaKeyState {
    ULONG active_keysym[128];
} AmigaKeyState;

void  amiga_key_init(AmigaKeyState *ks);

/*
 * Translate an Amiga IDCMP_RAWKEY event (code, qualifier, IAddress) into
 * an X11 keysym suitable for RFB KeyEvent.
 * Sets *out_down = 1 for key press, 0 for key release.
 * Returns X11 keysym, or 0 if key should be ignored (e.g. wheel or unmapped).
 */
ULONG amiga_rawkey_to_keysym(AmigaKeyState *ks, UWORD code, UWORD qualifier,
                             APTR iaddress, int *out_down);

#endif /* AMIVNC_KEYMAP_AMIGA_H */
