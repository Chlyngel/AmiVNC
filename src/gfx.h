#ifndef AMIVNC_GFX_H
#define AMIVNC_GFX_H

#include "amivnc.h"
#include "rfb.h"

#include <exec/types.h>
#include <graphics/gfx.h>
#include <graphics/rastport.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>

#define GFX_STRIP_H     16
#define GFX_MAX_STRIP_W 1024

typedef struct AmigaGfx {
    struct Screen  *screen;
    int             owns_screen;
    int             locked_pub;
    int             is_rtg;
    int             rtg_depth;
    int             scr_depth;
    int             is_v39;

    /* Color translation tables for 8-bit BGR233 */
    ULONG           rgb32_lut[256];       /* 0x00RRGGBB for CGX WriteLUTPixelArray */
    UBYTE           pen_lut[256];         /* Nearest pen on planar / LUT8 screens  */
    UBYTE           dither_lut[4][256];   /* 2x2 Bayer dithered pen lookup         */

    /* Pens allocated via ObtainBestPenA on V39+ public screens */
    LONG            obtained_pens[256];
    int             num_obtained_pens;

    /* Temp 16-row Chip RAM bitmap & Fast RAM chunky scratch buffer for WritePixelArray8 */
    struct BitMap   temp_bm;
    struct RastPort temp_rp;
    int             temp_bm_ready;
    UWORD           temp_w;
    UWORD           temp_h;
    UBYTE          *chunky_buf;
    ULONG           chunky_buf_sz;
    ULONG          *scale32_buf;
    ULONG           scale32_buf_sz;
} AmigaGfx;

/* Open / close Intuition, Graphics, GadTools, CyberGraphX (optional), Keymap */
int  gfx_open_libs(char *err_buf, size_t err_sz);
void gfx_close_libs(void);

/* Acquire public screen or open dedicated custom screen + build color LUTs */
int  gfx_setup_screen(AmigaGfx *gfx, const VncConfig *cfg, int fb_w, int fb_h,
                      char *err_buf, size_t err_sz);
void gfx_cleanup_screen(AmigaGfx *gfx);

/* Ensure temporary strip buffers can handle up to max_vis_w pixels wide */
int  gfx_ensure_strip_buffers(AmigaGfx *gfx, struct RastPort *rp, int max_vis_w);

/*
 * Render a framebuffer rectangle (fb_x, fb_y, fb_w, fb_h) into window RastPort rp,
 * clipped to the visible inner window area (win_left, win_top, vis_w, vis_h)
 * taking viewport offset (scroll_x, scroll_y) and scale (1, 2, 4) into account.
 */
void gfx_render_rect(AmigaGfx *gfx, struct RastPort *rp, const RfbClient *cl,
                     int fb_x, int fb_y, int fb_w, int fb_h,
                     int scroll_x, int scroll_y,
                     int win_left, int win_top, int vis_w, int vis_h,
                     int scale, int dither);

#endif /* AMIVNC_GFX_H */
