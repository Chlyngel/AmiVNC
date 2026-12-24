#include "gfx.h"

#include <stdio.h>
#include <string.h>

#include <exec/memory.h>
#include <graphics/gfxbase.h>
#include <graphics/modeid.h>
#include <graphics/view.h>
#include <intuition/screens.h>
#include <utility/tagitem.h>
#include <cybergraphx/cybergraphics.h>

#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/gadtools.h>
#include <proto/asl.h>
#include <proto/cybergraphics.h>
#include <proto/keymap.h>

struct IntuitionBase *IntuitionBase = NULL;
struct GfxBase       *GfxBase       = NULL;
struct Library       *GadToolsBase  = NULL;
struct Library       *AslBase       = NULL;
struct Library       *CyberGfxBase  = NULL;
struct Library       *KeymapBase    = NULL;

/* Curated 16-color palette for OCS/ECS custom screens:
 * Pens 0..3 preserve standard AmigaOS 2.0/3.x UI legibility (menus/borders). */
static const UBYTE ECS_PALETTE_16[16][3] = {
    { 0xAA, 0xAA, 0xAA }, /*  0: Workbench Grey   */
    { 0x00, 0x00, 0x00 }, /*  1: Black            */
    { 0xFF, 0xFF, 0xFF }, /*  2: White            */
    { 0x66, 0x88, 0xBB }, /*  3: Workbench Blue   */
    { 0x55, 0x55, 0x55 }, /*  4: Dark Grey        */
    { 0xDD, 0x22, 0x22 }, /*  5: Red              */
    { 0x22, 0xBB, 0x22 }, /*  6: Green            */
    { 0xEE, 0xEE, 0x33 }, /*  7: Yellow           */
    { 0x22, 0x44, 0xDD }, /*  8: Medium Blue      */
    { 0xCC, 0x22, 0xCC }, /*  9: Magenta          */
    { 0x22, 0xCC, 0xCC }, /* 10: Cyan             */
    { 0xEE, 0x88, 0x22 }, /* 11: Orange           */
    { 0x88, 0x33, 0x11 }, /* 12: Brown / Maroon   */
    { 0x11, 0x66, 0x22 }, /* 13: Dark Green       */
    { 0x11, 0x22, 0x77 }, /* 14: Navy             */
    { 0xEE, 0xBB, 0xAA }  /* 15: Warm Light / Tan */
};

int gfx_open_libs(char *err_buf, size_t err_sz) {
    if (!IntuitionBase) {
        IntuitionBase = (struct IntuitionBase *)OpenLibrary((STRPTR)"intuition.library", 37);
    }
    if (!GfxBase) {
        GfxBase = (struct GfxBase *)OpenLibrary((STRPTR)"graphics.library", 37);
    }
    if (!GadToolsBase) {
        GadToolsBase = OpenLibrary((STRPTR)"gadtools.library", 37);
    }
    if (!KeymapBase) {
        KeymapBase = OpenLibrary((STRPTR)"keymap.library", 36);
    }
    /* ASL v38+ (for ScreenModeRequester) and CyberGraphX / Picasso96 RTG are optional */
    if (!AslBase) {
        AslBase = OpenLibrary((STRPTR)"asl.library", 38);
    }
    if (!CyberGfxBase) {
        CyberGfxBase = OpenLibrary((STRPTR)"cybergraphics.library", 40);
    }

    if (!IntuitionBase || !GfxBase || !GadToolsBase || !KeymapBase) {
        if (err_buf && err_sz > 0) {
            snprintf(err_buf, err_sz, "AmiVNC requires Kickstart / AmigaOS 2.04+ (V37).");
        }
        gfx_close_libs();
        return -1;
    }
    return 0;
}

void gfx_close_libs(void) {
    if (CyberGfxBase) { CloseLibrary(CyberGfxBase);            CyberGfxBase  = NULL; }
    if (AslBase)      { CloseLibrary(AslBase);                 AslBase       = NULL; }
    if (KeymapBase)   { CloseLibrary(KeymapBase);              KeymapBase    = NULL; }
    if (GadToolsBase) { CloseLibrary(GadToolsBase);            GadToolsBase  = NULL; }
    if (GfxBase)      { CloseLibrary((struct Library *)GfxBase); GfxBase     = NULL; }
    if (IntuitionBase){ CloseLibrary((struct Library *)IntuitionBase); IntuitionBase = NULL; }
}

static int clamp_byte(int v) {
    if (v < 0) return 0;
    if (v > 255) return 255;
    return v;
}

static UBYTE find_nearest_pen(const UBYTE pal_r[256], const UBYTE pal_g[256],
                              const UBYTE pal_b[256], int num_cols,
                              int r, int g, int b) {
    int best = 0;
    long best_dist = 0x7FFFFFFFL;
    int i;

    for (i = 0; i < num_cols; i++) {
        long dr = (long)r - (long)pal_r[i];
        long dg = (long)g - (long)pal_g[i];
        long db = (long)b - (long)pal_b[i];
        /* Perceptual luma-weighted RGB distance (2*dR^2 + 4*dG^2 + 1*dB^2) */
        long dist = 2L * dr * dr + 4L * dg * dg + db * db;
        if (dist < best_dist) {
            best_dist = dist;
            best = i;
            if (dist == 0) break;
        }
    }
    return (UBYTE)best;
}

static void set_screen_pen_rgb8(AmigaGfx *gfx, int pen, UBYTE r, UBYTE g, UBYTE b) {
    if (gfx->is_v39) {
        ULONG r32 = (ULONG)r * 0x01010101UL;
        ULONG g32 = (ULONG)g * 0x01010101UL;
        ULONG b32 = (ULONG)b * 0x01010101UL;
        SetRGB32(&gfx->screen->ViewPort, (ULONG)pen, r32, g32, b32);
    } else {
        SetRGB4(&gfx->screen->ViewPort, (LONG)pen,
                (ULONG)(r >> 4), (ULONG)(g >> 4), (ULONG)(b >> 4));
    }
}

static void build_color_luts(AmigaGfx *gfx) {
    /* 2x2 Bayer ordered dither offsets */
    static const int BAYER_OFF[4] = { -18, 6, 18, -6 };
    UBYTE pal_r[256], pal_g[256], pal_b[256];
    int num_cols;
    int i, q;
    struct ColorMap *cm;

    for (i = 0; i < 256; i++) {
        gfx->rgb32_lut[i] = rfb_bgr233_to_rgb32((unsigned char)i);
    }

    /* HighColor / TrueColor RTG needs no palette pens at all */
    if (gfx->is_rtg && gfx->rtg_depth > 8) {
        return;
    }

    cm = gfx->screen->ViewPort.ColorMap;
    num_cols = (gfx->scr_depth >= 8) ? 256 : (1 << gfx->scr_depth);
    if (num_cols > 256) num_cols = 256;

    if (gfx->owns_screen) {
        /* Program our dedicated custom screen palette */
        if (num_cols >= 256) {
            int ri, gi, bi, idx = 4;
            for (i = 0; i < 4; i++) {
                pal_r[i] = ECS_PALETTE_16[i][0];
                pal_g[i] = ECS_PALETTE_16[i][1];
                pal_b[i] = ECS_PALETTE_16[i][2];
                set_screen_pen_rgb8(gfx, i, pal_r[i], pal_g[i], pal_b[i]);
            }
            /* 6 x 7 x 6 = 252 uniform RGB cube in pens 4..255 */
            for (ri = 0; ri < 6; ri++) {
                for (gi = 0; gi < 7; gi++) {
                    for (bi = 0; bi < 6; bi++) {
                        pal_r[idx] = (UBYTE)((ri * 255 + 2) / 5);
                        pal_g[idx] = (UBYTE)((gi * 255 + 3) / 6);
                        pal_b[idx] = (UBYTE)((bi * 255 + 2) / 5);
                        set_screen_pen_rgb8(gfx, idx, pal_r[idx], pal_g[idx], pal_b[idx]);
                        idx++;
                    }
                }
            }
        } else {
            int preset = (num_cols < 16) ? num_cols : 16;
            for (i = 0; i < preset; i++) {
                pal_r[i] = ECS_PALETTE_16[i][0];
                pal_g[i] = ECS_PALETTE_16[i][1];
                pal_b[i] = ECS_PALETTE_16[i][2];
                set_screen_pen_rgb8(gfx, i, pal_r[i], pal_g[i], pal_b[i]);
            }
            for (i = preset; i < num_cols; i++) {
                UBYTE gval = (UBYTE)(((i - preset + 1) * 255) / (num_cols - preset + 1));
                pal_r[i] = gval;
                pal_g[i] = gval;
                pal_b[i] = gval;
                set_screen_pen_rgb8(gfx, i, gval, gval, gval);
            }
        }
    } else {
        /* Shared Workbench / Public screen */
        if (gfx->is_v39 && cm) {
            struct TagItem obp_tags[2];
            ULONG rgb32_tab[256 * 3];

            obp_tags[0].ti_Tag  = OBP_Precision;
            obp_tags[0].ti_Data = PRECISION_IMAGE;
            obp_tags[1].ti_Tag  = TAG_DONE;
            obp_tags[1].ti_Data = 0;

            /* Request shared pens across a 64-color 4x4x4 RGB grid so free Workbench
             * pens on 16/32/64/256-color screens get populated cleanly */
            {
                int r4, g4, b4;
                for (r4 = 0; r4 < 4; r4++) {
                    for (g4 = 0; g4 < 4; g4++) {
                        for (b4 = 0; b4 < 4; b4++) {
                            ULONG r32 = ((ULONG)(r4 * 85)) * 0x01010101UL;
                            ULONG g32 = ((ULONG)(g4 * 85)) * 0x01010101UL;
                            ULONG b32 = ((ULONG)(b4 * 85)) * 0x01010101UL;
                            LONG pen = ObtainBestPenA(cm, r32, g32, b32, obp_tags);
                            if (pen >= 0 && gfx->num_obtained_pens < 256) {
                                gfx->obtained_pens[gfx->num_obtained_pens++] = pen;
                            }
                        }
                    }
                }
            }

            GetRGB32(cm, 0UL, (ULONG)num_cols, rgb32_tab);
            for (i = 0; i < num_cols; i++) {
                pal_r[i] = (UBYTE)(rgb32_tab[i * 3 + 0] >> 24);
                pal_g[i] = (UBYTE)(rgb32_tab[i * 3 + 1] >> 24);
                pal_b[i] = (UBYTE)(rgb32_tab[i * 3 + 2] >> 24);
            }
        } else {
            /* Kickstart 2.04 (V37) fallback using GetRGB4 */
            for (i = 0; i < num_cols; i++) {
                ULONG rgb4 = cm ? GetRGB4(cm, (LONG)i) : 0UL;
                UBYTE r4 = (UBYTE)((rgb4 >> 8) & 0x0FU);
                UBYTE g4 = (UBYTE)((rgb4 >> 4) & 0x0FU);
                UBYTE b4 = (UBYTE)( rgb4       & 0x0FU);
                pal_r[i] = (UBYTE)((r4 << 4) | r4);
                pal_g[i] = (UBYTE)((g4 << 4) | g4);
                pal_b[i] = (UBYTE)((b4 << 4) | b4);
            }
        }
    }

    for (i = 0; i < 256; i++) {
        ULONG rgb = gfx->rgb32_lut[i];
        int r = (int)((rgb >> 16) & 0xFFUL);
        int g = (int)((rgb >>  8) & 0xFFUL);
        int b = (int)( rgb        & 0xFFUL);

        gfx->pen_lut[i] = find_nearest_pen(pal_r, pal_g, pal_b, num_cols, r, g, b);
        for (q = 0; q < 4; q++) {
            int dr = clamp_byte(r + BAYER_OFF[q]);
            int dg = clamp_byte(g + BAYER_OFF[q]);
            int db = clamp_byte(b + BAYER_OFF[q]);
            gfx->dither_lut[q][i] = find_nearest_pen(pal_r, pal_g, pal_b, num_cols,
                                                     dr, dg, db);
        }
    }
}

static void free_strip_buffers(AmigaGfx *gfx) {
    if (gfx->temp_bm_ready) {
        int p;
        for (p = 0; p < (int)gfx->temp_bm.Depth; p++) {
            if (gfx->temp_bm.Planes[p]) {
                FreeRaster(gfx->temp_bm.Planes[p], gfx->temp_w, gfx->temp_h);
                gfx->temp_bm.Planes[p] = NULL;
            }
        }
        gfx->temp_bm_ready = 0;
    }
    if (gfx->chunky_buf) {
        FreeVec(gfx->chunky_buf);
        gfx->chunky_buf = NULL;
        gfx->chunky_buf_sz = 0;
    }
    if (gfx->scale32_buf) {
        FreeVec(gfx->scale32_buf);
        gfx->scale32_buf = NULL;
        gfx->scale32_buf_sz = 0;
    }
    gfx->temp_w = 0;
    gfx->temp_h = 0;
}

int gfx_ensure_strip_buffers(AmigaGfx *gfx, struct RastPort *rp, int max_vis_w) {
    UWORD need_w;
    ULONG need_chunky;
    int depth, p;

    if (max_vis_w < 64) max_vis_w = 64;
    if (max_vis_w > GFX_MAX_STRIP_W) max_vis_w = GFX_MAX_STRIP_W;
    need_w = (UWORD)((max_vis_w + 15) & ~15);

    if (need_w <= gfx->temp_w && gfx->chunky_buf &&
        (gfx->is_rtg || gfx->temp_bm_ready)) {
        return 0;
    }

    free_strip_buffers(gfx);
    gfx->temp_w = need_w;
    gfx->temp_h = GFX_STRIP_H;

    need_chunky = (ULONG)gfx->temp_w * (ULONG)gfx->temp_h;
    gfx->chunky_buf = (UBYTE *)AllocVec(need_chunky, MEMF_ANY | MEMF_CLEAR);
    if (!gfx->chunky_buf) {
        return -1;
    }
    gfx->chunky_buf_sz = need_chunky;

    if (gfx->is_rtg && gfx->rtg_depth > 8) {
        ULONG need32 = need_chunky * sizeof(ULONG);
        gfx->scale32_buf = (ULONG *)AllocVec(need32, MEMF_ANY | MEMF_CLEAR);
        if (gfx->scale32_buf) {
            gfx->scale32_buf_sz = need32;
        }
        return 0;
    }

    if (!gfx->is_rtg && rp && rp->BitMap) {
        depth = (int)rp->BitMap->Depth;
        if (depth > 8) depth = 8;

        InitBitMap(&gfx->temp_bm, (BYTE)depth, gfx->temp_w, gfx->temp_h);
        for (p = 0; p < depth; p++) {
            gfx->temp_bm.Planes[p] = AllocRaster(gfx->temp_w, gfx->temp_h);
            if (!gfx->temp_bm.Planes[p]) {
                int k;
                for (k = 0; k < p; k++) {
                    FreeRaster(gfx->temp_bm.Planes[k], gfx->temp_w, gfx->temp_h);
                    gfx->temp_bm.Planes[k] = NULL;
                }
                return -1;
            }
        }
        gfx->temp_rp = *rp;
        gfx->temp_rp.Layer  = NULL;
        gfx->temp_rp.BitMap = &gfx->temp_bm;
        gfx->temp_bm_ready  = 1;
    }

    return 0;
}

int gfx_setup_screen(AmigaGfx *gfx, const VncConfig *cfg, int fb_w, int fb_h,
                     char *err_buf, size_t err_sz) {
    static UWORD dri_pens[] = { (UWORD)~0 };
    int target_w, target_h;

    memset(gfx, 0, sizeof(*gfx));
    gfx->is_v39 = (GfxBase->LibNode.lib_Version >= 39) ? 1 : 0;

    target_w = fb_w;
    target_h = fb_h;
    if (target_w < 320) target_w = 320;
    if (target_h < 200) target_h = 200;

    if (cfg->display_mode == VNC_DISP_SCREEN) {
        ULONG mode_id = (ULONG)INVALID_ID;
        int open_w = target_w;
        int open_h = target_h;
        int depth  = 4;
        ULONG oscan = (ULONG)(cfg->screen_overscan > 0 ? cfg->screen_overscan : OSCAN_TEXT);
        BOOL autoscroll = cfg->screen_autoscroll ? TRUE : FALSE;

        if (cfg->screen_mode_id != (ULONG)INVALID_ID) {
            /* User selected an explicit Workbench / RTG screen mode via ASL requester */
            mode_id = cfg->screen_mode_id;
            if (CyberGfxBase && IsCyberModeID(mode_id)) {
                int cgx_d = (int)GetCyberIDAttr(CYBRIDATTR_DEPTH,  mode_id);
                int cgx_w = (int)GetCyberIDAttr(CYBRIDATTR_WIDTH,  mode_id);
                int cgx_h = (int)GetCyberIDAttr(CYBRIDATTR_HEIGHT, mode_id);
                depth  = (cgx_d >= 8) ? cgx_d : (cfg->screen_depth >= 8 ? cfg->screen_depth : 8);
                open_w = (cfg->screen_width  >= 320) ? cfg->screen_width  : (cgx_w >= 320 ? cgx_w : target_w);
                open_h = (cfg->screen_height >= 200) ? cfg->screen_height : (cgx_h >= 200 ? cgx_h : target_h);
            } else {
                open_w = (cfg->screen_width  >= 320) ? cfg->screen_width  : target_w;
                open_h = (cfg->screen_height >= 200) ? cfg->screen_height : target_h;
                depth  = (cfg->screen_depth  >= 2 && cfg->screen_depth <= 8) ? cfg->screen_depth : 4;
            }
        } else {
            if (CyberGfxBase) {
                ULONG want_d = (cfg->color_mode != VNC_COLOR_8BIT) ? 24UL : 8UL;
                mode_id = BestCModeIDTags(
                    CYBRBIDTG_NominalWidth,  (ULONG)target_w,
                    CYBRBIDTG_NominalHeight, (ULONG)target_h,
                    CYBRBIDTG_Depth,         want_d,
                    TAG_DONE);
                if (mode_id != (ULONG)INVALID_ID) {
                    depth = (int)GetCyberIDAttr(CYBRIDATTR_DEPTH, mode_id);
                    if (depth < 8) depth = 8;
                }
            }

            if (mode_id == (ULONG)INVALID_ID) {
                int is_aga = (gfx->is_v39 && (GfxBase->ChipRevBits0 & GFXF_AA_ALICE)) ? 1 : 0;
                depth = is_aga ? 8 : 4;
                mode_id = HIRES_KEY;
                if (open_w < 640) open_w = 640;
                if (open_h > 280) {
                    mode_id |= LACE;
                    if (open_h < 512) open_h = 512;
                } else {
                    if (open_h < 256) open_h = 256;
                }
            }
        }

        gfx->screen = OpenScreenTags(NULL,
            SA_Width,      (ULONG)open_w,
            SA_Height,     (ULONG)open_h,
            SA_Depth,      (ULONG)depth,
            SA_DisplayID,  mode_id,
            SA_Overscan,   oscan,
            SA_Title,      (ULONG)"AmiVNC Screen",
            SA_ShowTitle,  TRUE,
            SA_AutoScroll, autoscroll,
            SA_Pens,       (ULONG)dri_pens,
            TAG_DONE);
        if (!gfx->screen) {
            /* Safe fallback to standard 640x256x4 Hires custom screen */
            gfx->screen = OpenScreenTags(NULL,
                SA_Width,     640UL,
                SA_Height,    256UL,
                SA_Depth,     4UL,
                SA_DisplayID, HIRES_KEY,
                SA_Title,     (ULONG)"AmiVNC Screen",
                SA_ShowTitle, TRUE,
                SA_Pens,      (ULONG)dri_pens,
                TAG_DONE);
        }
        if (!gfx->screen) {
            if (err_buf && err_sz > 0) {
                snprintf(err_buf, err_sz, "Unable to open custom Intuition screen.");
            }
            return -1;
        }
        gfx->owns_screen = 1;
    } else {
        STRPTR pub_name = cfg->pubscreen[0] ? (STRPTR)cfg->pubscreen : NULL;
        gfx->screen = LockPubScreen(pub_name);
        if (!gfx->screen && pub_name) {
            gfx->screen = LockPubScreen(NULL);
        }
        if (!gfx->screen) {
            if (err_buf && err_sz > 0) {
                snprintf(err_buf, err_sz, "Unable to lock Workbench / public screen.");
            }
            return -1;
        }
        gfx->locked_pub = 1;
    }

    gfx->scr_depth = (int)gfx->screen->RastPort.BitMap->Depth;
    if (CyberGfxBase &&
        GetCyberMapAttr(gfx->screen->RastPort.BitMap, CYBRMATTR_ISCYBERGFX)) {
        gfx->is_rtg    = 1;
        gfx->rtg_depth = (int)GetCyberMapAttr(gfx->screen->RastPort.BitMap, CYBRMATTR_DEPTH);
    }

    build_color_luts(gfx);
    return 0;
}

void gfx_cleanup_screen(AmigaGfx *gfx) {
    if (!gfx) return;

    free_strip_buffers(gfx);

    if (gfx->num_obtained_pens > 0 && gfx->is_v39 &&
        gfx->screen && gfx->screen->ViewPort.ColorMap) {
        int i;
        for (i = 0; i < gfx->num_obtained_pens; i++) {
            ReleasePen(gfx->screen->ViewPort.ColorMap, (ULONG)gfx->obtained_pens[i]);
        }
        gfx->num_obtained_pens = 0;
    }

    if (gfx->owns_screen && gfx->screen) {
        CloseScreen(gfx->screen);
        gfx->screen = NULL;
        gfx->owns_screen = 0;
    } else if (gfx->locked_pub && gfx->screen) {
        UnlockPubScreen(NULL, gfx->screen);
        gfx->screen = NULL;
        gfx->locked_pub = 0;
    }
}

static inline unsigned char rgb32_to_bgr233(unsigned long rgb) {
    unsigned int r = (unsigned int)((rgb >> 16) & 0xFFUL);
    unsigned int g = (unsigned int)((rgb >>  8) & 0xFFUL);
    unsigned int b = (unsigned int)( rgb        & 0xFFUL);
    return (unsigned char)(((b >> 6) << 6) | ((g >> 5) << 3) | (r >> 5));
}

void gfx_render_rect(AmigaGfx *gfx, struct RastPort *rp, const RfbClient *cl,
                     int fb_x, int fb_y, int fb_w, int fb_h,
                     int scroll_x, int scroll_y,
                     int win_left, int win_top, int vis_w, int vis_h,
                     int scale, int dither) {
    int vx0, vy0, vx1, vy1;
    int max_vx, max_vy;
    int draw_w, draw_h;

    if (!gfx || !rp || !cl || vis_w <= 0 || vis_h <= 0 || fb_w <= 0 || fb_h <= 0) {
        return;
    }
    if (scale < 1) scale = 1;

    /* Map framebuffer rectangle into scaled viewport space */
    vx0 = (fb_x <= scroll_x) ? 0 : ((fb_x - scroll_x) / scale);
    vy0 = (fb_y <= scroll_y) ? 0 : ((fb_y - scroll_y) / scale);
    vx1 = (fb_x + fb_w - scroll_x + scale - 1) / scale;
    vy1 = (fb_y + fb_h - scroll_y + scale - 1) / scale;

    max_vx = ((int)cl->fb_width  - scroll_x) / scale;
    max_vy = ((int)cl->fb_height - scroll_y) / scale;

    if (vx0 < 0) vx0 = 0;
    if (vy0 < 0) vy0 = 0;
    if (vx1 > vis_w)  vx1 = vis_w;
    if (vy1 > vis_h)  vy1 = vis_h;
    if (vx1 > max_vx) vx1 = max_vx;
    if (vy1 > max_vy) vy1 = max_vy;

    draw_w = vx1 - vx0;
    draw_h = vy1 - vy0;
    if (draw_w <= 0 || draw_h <= 0) return;

    /* Fast Path 1: RTG HighColor / TrueColor (15/16/24/32-bit CyberGraphX / Picasso96) */
    if (CyberGfxBase && gfx->is_rtg && gfx->rtg_depth > 8) {
        int dst_x = win_left + vx0;
        int dst_y = win_top  + vy0;

        if (scale == 1) {
            int src_x = scroll_x + vx0;
            int src_y = scroll_y + vy0;
            if (cl->use_fb32 && cl->fb32) {
                WritePixelArray((APTR)cl->fb32, (UWORD)src_x, (UWORD)src_y,
                                (UWORD)(cl->fb_width * 4), rp,
                                (UWORD)dst_x, (UWORD)dst_y,
                                (UWORD)draw_w, (UWORD)draw_h, RECTFMT_ARGB);
            } else if (cl->fb8) {
                WriteLUTPixelArray((APTR)cl->fb8, (UWORD)src_x, (UWORD)src_y,
                                   (UWORD)cl->fb_width, rp, (APTR)gfx->rgb32_lut,
                                   (UWORD)dst_x, (UWORD)dst_y,
                                   (UWORD)draw_w, (UWORD)draw_h, CTABFMT_XRGB8);
            }
            return;
        }

        /* Scaled 1:2 or 1:4 RTG blit in strips */
        if (gfx_ensure_strip_buffers(gfx, rp, draw_w) != 0) return;
        {
            int y_off, x_off;
            int max_sw = (int)gfx->temp_w;
            for (y_off = 0; y_off < draw_h; y_off += GFX_STRIP_H) {
                int sh = (draw_h - y_off < GFX_STRIP_H) ? (draw_h - y_off) : GFX_STRIP_H;
                for (x_off = 0; x_off < draw_w; x_off += max_sw) {
                    int sw = (draw_w - x_off < max_sw) ? (draw_w - x_off) : max_sw;
                    int r, c;

                    if (cl->color_mode == VNC_COLOR_24BIT && cl->fb32 && gfx->scale32_buf) {
                        for (r = 0; r < sh; r++) {
                            int fy = scroll_y + (vy0 + y_off + r) * scale;
                            const unsigned long *src = cl->fb32 + (size_t)fy * cl->fb_width +
                                                       scroll_x + (vx0 + x_off) * scale;
                            ULONG *dst = gfx->scale32_buf + (size_t)r * sw;
                            for (c = 0; c < sw; c++) {
                                dst[c] = src[c * scale];
                            }
                        }
                        WritePixelArray((APTR)gfx->scale32_buf, 0, 0,
                                        (UWORD)(sw * 4), rp,
                                        (UWORD)(dst_x + x_off), (UWORD)(dst_y + y_off),
                                        (UWORD)sw, (UWORD)sh, RECTFMT_ARGB);
                    } else if (cl->fb8) {
                        for (r = 0; r < sh; r++) {
                            int fy = scroll_y + (vy0 + y_off + r) * scale;
                            const unsigned char *src = cl->fb8 + (size_t)fy * cl->fb_width +
                                                       scroll_x + (vx0 + x_off) * scale;
                            UBYTE *dst = gfx->chunky_buf + (size_t)r * sw;
                            for (c = 0; c < sw; c++) {
                                dst[c] = src[c * scale];
                            }
                        }
                        WriteLUTPixelArray((APTR)gfx->chunky_buf, 0, 0,
                                           (UWORD)sw, rp, (APTR)gfx->rgb32_lut,
                                           (UWORD)(dst_x + x_off), (UWORD)(dst_y + y_off),
                                           (UWORD)sw, (UWORD)sh, CTABFMT_XRGB8);
                    }
                }
            }
        }
        return;
    }

    /* Path 2 & 3: Classic Amiga Planar (OCS/ECS/AGA WritePixelArray8) or 8-bit LUT8 RTG */
    if (gfx_ensure_strip_buffers(gfx, rp, draw_w) != 0) return;

    {
        int y_off, x_off;
        int max_sw = (int)gfx->temp_w;

        for (y_off = 0; y_off < draw_h; y_off += GFX_STRIP_H) {
            int sh = (draw_h - y_off < GFX_STRIP_H) ? (draw_h - y_off) : GFX_STRIP_H;
            for (x_off = 0; x_off < draw_w; x_off += max_sw) {
                int sw = (draw_w - x_off < max_sw) ? (draw_w - x_off) : max_sw;
                int padded_w = (sw + 15) & ~15;
                int sx_dst = win_left + vx0 + x_off;
                int sy_dst = win_top  + vy0 + y_off;
                int r, c;

                for (r = 0; r < sh; r++) {
                    int vy = vy0 + y_off + r;
                    int fy = scroll_y + vy * scale;
                    UBYTE *dst = gfx->chunky_buf + (size_t)r * padded_w;

                    if (!cl->use_fb32 && cl->fb8) {
                        const unsigned char *src = cl->fb8 + (size_t)fy * cl->fb_width +
                                                   scroll_x + (vx0 + x_off) * scale;
                        if (dither) {
                            int row_phase = (vy & 1) << 1;
                            int x_start = vx0 + x_off;
                            if (scale == 1) {
                                for (c = 0; c < sw; c++) {
                                    dst[c] = gfx->dither_lut[row_phase | ((x_start + c) & 1)][src[c]];
                                }
                            } else {
                                for (c = 0; c < sw; c++) {
                                    dst[c] = gfx->dither_lut[row_phase | ((x_start + c) & 1)][src[c * scale]];
                                }
                            }
                        } else {
                            if (scale == 1) {
                                for (c = 0; c < sw; c++) {
                                    dst[c] = gfx->pen_lut[src[c]];
                                }
                            } else {
                                for (c = 0; c < sw; c++) {
                                    dst[c] = gfx->pen_lut[src[c * scale]];
                                }
                            }
                        }
                    } else if (cl->fb32) {
                        const unsigned long *src32 = cl->fb32 + (size_t)fy * cl->fb_width +
                                                     scroll_x + (vx0 + x_off) * scale;
                        int row_phase = (vy & 1) << 1;
                        int x_start = vx0 + x_off;
                        for (c = 0; c < sw; c++) {
                            unsigned char p8 = rgb32_to_bgr233(src32[c * scale]);
                            dst[c] = dither
                                     ? gfx->dither_lut[row_phase | ((x_start + c) & 1)][p8]
                                     : gfx->pen_lut[p8];
                        }
                    }
                }

                if (CyberGfxBase && gfx->is_rtg) {
                    WritePixelArray((APTR)gfx->chunky_buf, 0, 0, (UWORD)padded_w, rp,
                                    (UWORD)sx_dst, (UWORD)sy_dst,
                                    (UWORD)sw, (UWORD)sh, RECTFMT_LUT8);
                } else if (gfx->temp_bm_ready) {
                    WritePixelArray8(rp,
                                     (ULONG)sx_dst, (ULONG)sy_dst,
                                     (ULONG)(sx_dst + sw - 1), (ULONG)(sy_dst + sh - 1),
                                     gfx->chunky_buf, &gfx->temp_rp);
                }
            }
        }
    }
}
