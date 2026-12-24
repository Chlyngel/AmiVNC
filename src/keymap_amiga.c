#include "keymap_amiga.h"

#include <string.h>

#include <devices/inputevent.h>
#include <devices/keymap.h>
#include <intuition/intuition.h>
#include <proto/keymap.h>

void amiga_key_init(AmigaKeyState *ks) {
    memset(ks, 0, sizeof(*ks));
}

static ULONG lookup_special_rawkey(UBYTE raw) {
    switch (raw) {
    case 0x41: return 0xFF08UL; /* BackSpace   -> XK_BackSpace */
    case 0x42: return 0xFF09UL; /* Tab         -> XK_Tab       */
    case 0x43: return 0xFF8DUL; /* KP Enter    -> XK_KP_Enter  */
    case 0x44: return 0xFF0DUL; /* Return      -> XK_Return    */
    case 0x45: return 0xFF1BUL; /* Escape      -> XK_Escape    */
    case 0x46: return 0xFFFFUL; /* Del         -> XK_Delete    */

    case 0x4C: return 0xFF52UL; /* Cursor Up   -> XK_Up        */
    case 0x4D: return 0xFF54UL; /* Cursor Down -> XK_Down      */
    case 0x4E: return 0xFF53UL; /* Cursor Rgt  -> XK_Right     */
    case 0x4F: return 0xFF51UL; /* Cursor Left -> XK_Left      */

    case 0x50: return 0xFFBEUL; /* F1          -> XK_F1        */
    case 0x51: return 0xFFBFUL; /* F2          -> XK_F2        */
    case 0x52: return 0xFFC0UL; /* F3          -> XK_F3        */
    case 0x53: return 0xFFC1UL; /* F4          -> XK_F4        */
    case 0x54: return 0xFFC2UL; /* F5          -> XK_F5        */
    case 0x55: return 0xFFC3UL; /* F6          -> XK_F6        */
    case 0x56: return 0xFFC4UL; /* F7          -> XK_F7        */
    case 0x57: return 0xFFC5UL; /* F8          -> XK_F8        */
    case 0x58: return 0xFFC6UL; /* F9          -> XK_F9        */
    case 0x59: return 0xFFC7UL; /* F10         -> XK_F10       */

    case 0x5F: return 0xFF63UL; /* Help        -> XK_Insert    */

    case 0x60: return 0xFFE1UL; /* Left Shift  -> XK_Shift_L   */
    case 0x61: return 0xFFE2UL; /* Right Shift -> XK_Shift_R   */
    case 0x62: return 0xFFE5UL; /* Caps Lock   -> XK_Caps_Lock */
    case 0x63: return 0xFFE3UL; /* Control     -> XK_Control_L */
    case 0x64: return 0xFFE9UL; /* Left Alt    -> XK_Alt_L     */
    case 0x65: return 0xFFEAUL; /* Right Alt   -> XK_Alt_R     */
    case 0x66: return 0xFFEBUL; /* Left Amiga  -> XK_Super_L   */
    case 0x67: return 0xFFECUL; /* Right Amiga -> XK_Super_R   */
    default:   return 0UL;
    }
}

ULONG amiga_rawkey_to_keysym(AmigaKeyState *ks, UWORD code, UWORD qualifier,
                             APTR iaddress, int *out_down) {
    UBYTE raw = (UBYTE)(code & 0x7FU);
    int down  = (code & IECODE_UP_PREFIX) ? 0 : 1;
    ULONG sym = 0;

    if (out_down) *out_down = down;

    /* Ignore NewMouse wheel pseudo-keys here (handled as pointer buttons 4/5) */
    if (raw >= AMIGA_RAWKEY_WHEEL_UP) {
        return 0UL;
    }

    /* Ignore auto-repeat if desired? No, X11/VNC servers expect key repeats or handle down */
    if ((qualifier & IEQUALIFIER_REPEAT) && !down) {
        return 0UL;
    }

    /* On key release, emit the exact keysym that was sent on key press */
    if (!down && ks && ks->active_keysym[raw] != 0UL) {
        sym = ks->active_keysym[raw];
        ks->active_keysym[raw] = 0UL;
        return sym;
    }

    sym = lookup_special_rawkey(raw);

    if (sym == 0UL) {
        struct InputEvent ie;
        char buf[8];
        WORD mapped;

        memset(&ie, 0, sizeof(ie));
        ie.ie_Class = IECLASS_RAWKEY;
        ie.ie_Code  = (UWORD)raw;
        /* Strip CONTROL & AMIGA qualifiers so Ctrl+C sends XK_Control_L + 'c'
         * instead of ASCII 0x03 ETX (which VNC servers ignore!) */
        ie.ie_Qualifier = qualifier & ~(IEQUALIFIER_CONTROL |
                                        IEQUALIFIER_LCOMMAND |
                                        IEQUALIFIER_RCOMMAND);
        ie.ie_EventAddress = iaddress ? *((APTR *)iaddress) : NULL;

        mapped = MapRawKey(&ie, (STRPTR)buf, (LONG)sizeof(buf), NULL);
        if (mapped >= 1) {
            unsigned char ch = (unsigned char)buf[0];
            if ((ch >= 0x20 && ch <= 0x7E) || ch >= 0xA0) {
                sym = (ULONG)ch;
            }
        }
    }

    if (down && ks && sym != 0UL) {
        ks->active_keysym[raw] = sym;
    }
    return sym;
}
