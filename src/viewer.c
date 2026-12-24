#include "viewer.h"
#include "gfx.h"
#include "gui.h"
#include "keymap_amiga.h"
#include "rfb.h"

#include <stdio.h>
#include <string.h>

#include <exec/types.h>
#include <dos/dos.h>
#include <graphics/gfxmacros.h>
#include <intuition/intuition.h>
#include <intuition/gadgetclass.h>
#include <libraries/gadtools.h>

#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/gadtools.h>

extern struct IntuitionBase *IntuitionBase;

#define GID_VSCROLL 1001
#define GID_HSCROLL 1002

enum {
    MACT_NONE = 0,
    MACT_REFRESH,
    MACT_CAD,
    MACT_ESC,
    MACT_VIEWONLY,
    MACT_MIDPAN,
    MACT_INFO,
    MACT_DISCONNECT,
    MACT_QUIT,
    MACT_SCALE_1,
    MACT_SCALE_2,
    MACT_SCALE_4,
    MACT_SCALE_8,
    MACT_DITHER,
    MACT_COLOR_8,
    MACT_COLOR_16,
    MACT_COLOR_24,
    MACT_RESET_SCROLL
};

typedef struct ViewerSession {
    VncConfig      *cfg;
    RfbClient       cl;
    AmigaGfx        gfx;
    AmigaKeyState   keys;

    struct Window  *win;
    APTR            vi;
    struct Menu    *menu_strip;

    struct Gadget   vprop_gad;
    struct Gadget   hprop_gad;
    struct PropInfo vprop_info;
    struct PropInfo hprop_info;
    struct Image    vprop_img;
    struct Image    hprop_img;
    int             has_scrollbars;
    int             dragging_scroll;

    int             pan_dragging;
    int             pan_last_mx;
    int             pan_last_my;

    /* Scroll offset in SCALED framebuffer pixels (0 .. cl.fb_width - cw) */
    int             scroll_x;
    int             scroll_y;
    unsigned char   button_mask;
    int             pending_color_mode; /* -1 or VNC_COLOR_* */
    int             running;
    int             exit_Action;
    int             launched_from_gui;

    char            win_title[128];
    char            scr_title[160];
} ViewerSession;

void viewer_show_message(const char *title, const char *body, const char *gadgets) {
    if (IntuitionBase) {
        struct EasyStruct es;
        memset(&es, 0, sizeof(es));
        es.es_StructSize   = sizeof(struct EasyStruct);
        es.es_Title        = (STRPTR)(title   ? title   : AMIVNC_NAME);
        es.es_TextFormat   = (STRPTR)(body    ? body    : "");
        es.es_GadgetFormat = (STRPTR)(gadgets ? gadgets : "OK");
        EasyRequestArgs(NULL, &es, NULL, NULL);
    } else {
        printf("%s: %s\n", title ? title : AMIVNC_NAME, body ? body : "");
    }
}

static void get_canvas_box(const ViewerSession *vs,
                           int *out_left, int *out_top,
                           int *out_w, int *out_h) {
    if (!vs->win) {
        *out_left = 0; *out_top = 0; *out_w = 0; *out_h = 0;
        return;
    }
    if (vs->gfx.owns_screen) {
        *out_left = 0;
        *out_top  = 0;
        *out_w    = (int)vs->win->Width;
        *out_h    = (int)vs->win->Height;
    } else {
        *out_left = (int)vs->win->BorderLeft;
        *out_top  = (int)vs->win->BorderTop;
        *out_w    = (int)vs->win->Width  - (int)vs->win->BorderLeft - (int)vs->win->BorderRight;
        *out_h    = (int)vs->win->Height - (int)vs->win->BorderTop  - (int)vs->win->BorderBottom;
    }
    if (*out_w < 0) *out_w = 0;
    if (*out_h < 0) *out_h = 0;
}

static void clamp_scroll(ViewerSession *vs) {
    int cleft, ctop, cw, ch;
    int max_sx, max_sy;

    get_canvas_box(vs, &cleft, &ctop, &cw, &ch);
    max_sx = (int)vs->cl.fb_width  - cw;
    max_sy = (int)vs->cl.fb_height - ch;
    if (max_sx < 0) max_sx = 0;
    if (max_sy < 0) max_sy = 0;

    if (vs->scroll_x > max_sx) vs->scroll_x = max_sx;
    if (vs->scroll_y > max_sy) vs->scroll_y = max_sy;
    if (vs->scroll_x < 0) vs->scroll_x = 0;
    if (vs->scroll_y < 0) vs->scroll_y = 0;
}

static void sync_scrollbars(ViewerSession *vs) {
    int cleft, ctop, cw, ch;
    int total_vw, total_vh;
    UWORD hbody, vbody, hpot, vpot;

    if (!vs->win || !vs->has_scrollbars || vs->dragging_scroll) return;

    get_canvas_box(vs, &cleft, &ctop, &cw, &ch);
    total_vw = (int)vs->cl.fb_width;
    total_vh = (int)vs->cl.fb_height;

    if (total_vw <= cw || total_vw <= 0) {
        hbody = MAXBODY;
        hpot  = 0;
    } else {
        ULONG b = ((ULONG)cw * (ULONG)MAXBODY) / (ULONG)total_vw;
        ULONG max_s = (ULONG)(total_vw - cw);
        ULONG cur_s = (ULONG)vs->scroll_x;
        if (cur_s > max_s) cur_s = max_s;
        hbody = (b > MAXBODY) ? MAXBODY : (UWORD)(b < 256 ? 256 : b);
        hpot  = (UWORD)((cur_s * (ULONG)MAXPOT) / max_s);
    }

    if (total_vh <= ch || total_vh <= 0) {
        vbody = MAXBODY;
        vpot  = 0;
    } else {
        ULONG b = ((ULONG)ch * (ULONG)MAXBODY) / (ULONG)total_vh;
        ULONG max_s = (ULONG)(total_vh - ch);
        ULONG cur_s = (ULONG)vs->scroll_y;
        if (cur_s > max_s) cur_s = max_s;
        vbody = (b > MAXBODY) ? MAXBODY : (UWORD)(b < 256 ? 256 : b);
        vpot  = (UWORD)((cur_s * (ULONG)MAXPOT) / max_s);
    }

    NewModifyProp(&vs->hprop_gad, vs->win, NULL,
                  AUTOKNOB | FREEHORIZ | PROPNEWLOOK,
                  hpot, 0, hbody, MAXBODY, 1);
    NewModifyProp(&vs->vprop_gad, vs->win, NULL,
                  AUTOKNOB | FREEVERT | PROPNEWLOOK,
                  0, vpot, MAXBODY, vbody, 1);
}

static void redraw_full_canvas(ViewerSession *vs, int clear_margins) {
    int cleft, ctop, cw, ch;
    int avail_w, avail_h;

    if (!vs->win) return;
    get_canvas_box(vs, &cleft, &ctop, &cw, &ch);
    if (cw <= 0 || ch <= 0) return;

    avail_w = (int)vs->cl.fb_width  - vs->scroll_x;
    avail_h = (int)vs->cl.fb_height - vs->scroll_y;
    if (avail_w < 0) avail_w = 0;
    if (avail_h < 0) avail_h = 0;

    if (clear_margins) {
        SetAPen(vs->win->RPort, 0);
        if (avail_w < cw) {
            RectFill(vs->win->RPort,
                     (LONG)(cleft + avail_w), (LONG)ctop,
                     (LONG)(cleft + cw - 1),  (LONG)(ctop + ch - 1));
        }
        if (avail_h < ch) {
            int right_end = (avail_w < cw) ? avail_w : cw;
            if (right_end > 0) {
                RectFill(vs->win->RPort,
                         (LONG)cleft,                 (LONG)(ctop + avail_h),
                         (LONG)(cleft + right_end - 1), (LONG)(ctop + ch - 1));
            }
        }
    }

    gfx_render_rect(&vs->gfx, vs->win->RPort, &vs->cl,
                    0, 0, (int)vs->cl.fb_width, (int)vs->cl.fb_height,
                    vs->scroll_x, vs->scroll_y,
                    cleft, ctop, cw, ch,
                    1, vs->cfg->dither);
}

static void read_scroll_from_gadgets(ViewerSession *vs) {
    int cleft, ctop, cw, ch;
    int total_vw, total_vh;
    int new_sx = 0, new_sy = 0;

    if (!vs->win || !vs->has_scrollbars) return;
    get_canvas_box(vs, &cleft, &ctop, &cw, &ch);
    total_vw = (int)vs->cl.fb_width;
    total_vh = (int)vs->cl.fb_height;

    if (total_vw > cw) {
        ULONG max_s = (ULONG)(total_vw - cw);
        ULONG cur_s = ((ULONG)vs->hprop_info.HorizPot * max_s + (MAXPOT / 2)) / MAXPOT;
        new_sx = (int)cur_s;
    }
    if (total_vh > ch) {
        ULONG max_s = (ULONG)(total_vh - ch);
        ULONG cur_s = ((ULONG)vs->vprop_info.VertPot * max_s + (MAXPOT / 2)) / MAXPOT;
        new_sy = (int)cur_s;
    }

    if (new_sx != vs->scroll_x || new_sy != vs->scroll_y) {
        vs->scroll_x = new_sx;
        vs->scroll_y = new_sy;
        clamp_scroll(vs);
        redraw_full_canvas(vs, 0);
    }
}

static const char *color_mode_label(const RfbClient *cl) {
    if (cl->color_mode == VNC_COLOR_24BIT) return "24-bit";
    if (cl->color_mode == VNC_COLOR_16BIT) return "16-bit";
    return (cl->wire_bpp == 16) ? "8-bit (16b wire)" : "8-bit";
}

static void update_window_titles(ViewerSession *vs) {
    if (!vs->win) return;
    snprintf(vs->win_title, sizeof(vs->win_title),
             "AmiVNC: %.56s (%ux%u, 1:%d%s)",
             vs->cl.desktop_name,
             (unsigned int)vs->cl.remote_width,
             (unsigned int)vs->cl.remote_height,
             vs->cl.fb_scale,
             vs->cfg->view_only ? " ViewOnly" : "");
    snprintf(vs->scr_title, sizeof(vs->scr_title),
             "AmiVNC %s - %.52s (%ux%u %s 1:%d) | Top bar + RMB = Menu",
             AMIVNC_VERSION,
             vs->cl.desktop_name,
             (unsigned int)vs->cl.remote_width,
             (unsigned int)vs->cl.remote_height,
             color_mode_label(&vs->cl),
             vs->cl.fb_scale);
    SetWindowTitles(vs->win,
                    vs->gfx.owns_screen ? (STRPTR)~0 : (STRPTR)vs->win_title,
                    (STRPTR)vs->scr_title);
}

static void update_rmb_trap(ViewerSession *vs, int mx, int my) {
    int cleft, ctop, cw, ch;
    int inside_canvas;

    if (!vs->win || vs->button_mask != 0 || vs->pan_dragging) return;

    if (vs->gfx.owns_screen) {
        inside_canvas = (vs->gfx.screen->MouseY > vs->gfx.screen->BarHeight + 1);
    } else {
        get_canvas_box(vs, &cleft, &ctop, &cw, &ch);
        inside_canvas = (mx >= cleft && mx < cleft + cw &&
                         my >= ctop  && my < ctop  + ch);
    }

    if (inside_canvas) {
        vs->win->Flags |= WFLG_RMBTRAP;
    } else {
        vs->win->Flags &= ~WFLG_RMBTRAP;
    }
}

static void show_connection_info(ViewerSession *vs) {
    char info[640];
    const char *auth_name =
        (vs->cl.auth_type_used == RFB_SEC_ARD)     ? "Apple ARD Type 30 (DH+AES)" :
        (vs->cl.auth_type_used == RFB_SEC_VNCAUTH) ? "VNC Auth Type 2 (DES)" :
                                                     "None (Type 1)";
    snprintf(info, sizeof(info),
             "Desktop: %.64s\n"
             "Host: %.64s:%d%s\n"
             "Protocol: RFB %03d.%03d (Server 3.%d)\n"
             "Auth: %s\n"
             "Remote Size: %u x %u (Buffer %u x %u, Scale 1:%d)\n"
             "Format: %s (%d-bit wire)\n"
             "Display: %s (%d-bit)\n"
             "Frames / Rects: %lu / %lu\n"
             "Traffic RX / TX: %lu KB / %lu KB",
             vs->cl.desktop_name,
             vs->cfg->host, vs->cfg->port,
             vs->cl.is_apple_server ? " (macOS)" : "",
             vs->cl.proto_major, vs->cl.proto_minor, vs->cl.srv_minor_raw,
             auth_name,
             (unsigned int)vs->cl.remote_width, (unsigned int)vs->cl.remote_height,
             (unsigned int)vs->cl.fb_width, (unsigned int)vs->cl.fb_height,
             vs->cl.fb_scale,
             color_mode_label(&vs->cl), vs->cl.wire_bpp,
             vs->gfx.is_rtg ? "CyberGraphX/P96 RTG" : "Amiga Planar",
             vs->gfx.is_rtg ? vs->gfx.rtg_depth : vs->gfx.scr_depth,
             vs->cl.frames_rx, vs->cl.rects_rx,
             vs->cl.net.bytes_rx / 1024UL, vs->cl.net.bytes_tx / 1024UL);
    viewer_show_message("AmiVNC Connection Info", info, "OK");
}

static void change_live_scale(ViewerSession *vs, int want_scale) {
    int old_scale = vs->cl.fb_scale;
    if (want_scale == old_scale) return;

    if (rfb_alloc_framebuffer(&vs->cl, vs->cl.remote_width, vs->cl.remote_height,
                              want_scale, vs->cl.color_mode) != 0) {
        viewer_show_message("AmiVNC Memory Error", vs->cl.last_err, "OK");
        return;
    }

    vs->cfg->scale = vs->cl.fb_scale;
    vs->scroll_x   = (vs->scroll_x * old_scale) / vs->cl.fb_scale;
    vs->scroll_y   = (vs->scroll_y * old_scale) / vs->cl.fb_scale;
    clamp_scroll(vs);
    sync_scrollbars(vs);
    update_window_titles(vs);
    redraw_full_canvas(vs, 1);

    rfb_request_update(&vs->cl, 0, 0, 0, vs->cl.remote_width, vs->cl.remote_height);
}

static void request_color_mode_switch(ViewerSession *vs, int want_mode) {
    if (want_mode == vs->cl.color_mode && vs->pending_color_mode == -1) {
        return;
    }
    vs->cfg->color_mode    = want_mode;
    vs->pending_color_mode = want_mode;

    if (vs->cl.update_requested) {
        rfb_request_update(&vs->cl, 0, 0, 0, 1, 1);
    }
}

static int apply_pending_color_mode(ViewerSession *vs) {
    int mode = vs->pending_color_mode;
    if (mode == -1 || vs->cl.update_requested) return 0;

    vs->pending_color_mode = -1;
    if (mode == vs->cl.color_mode) return 0;

    if (rfb_alloc_framebuffer(&vs->cl, vs->cl.remote_width, vs->cl.remote_height,
                              vs->cl.fb_scale, mode) != 0) {
        return -1;
    }
    if (rfb_send_pixel_format(&vs->cl, mode) != 0) {
        return -1;
    }
    clamp_scroll(vs);
    sync_scrollbars(vs);
    update_window_titles(vs);
    return rfb_request_update(&vs->cl, 0, 0, 0,
                              vs->cl.remote_width, vs->cl.remote_height);
}

static void handle_menu_pick(ViewerSession *vs, UWORD menu_num) {
    while (menu_num != MENUNULL && vs->running) {
        struct MenuItem *item = ItemAddress(vs->menu_strip, menu_num);
        if (!item) break;

        switch ((long)GTMENUITEM_USERDATA(item)) {
        case MACT_REFRESH:
            rfb_request_update(&vs->cl, 0, 0, 0,
                               vs->cl.remote_width, vs->cl.remote_height);
            break;
        case MACT_CAD:
            if (!vs->cfg->view_only) rfb_send_ctrl_alt_del(&vs->cl);
            break;
        case MACT_ESC:
            if (!vs->cfg->view_only) {
                rfb_send_key_event(&vs->cl, 1, 0xFF1BUL);
                rfb_send_key_event(&vs->cl, 0, 0xFF1BUL);
            }
            break;
        case MACT_VIEWONLY:
            vs->cfg->view_only = (item->Flags & CHECKED) ? 1 : 0;
            update_window_titles(vs);
            break;
        case MACT_MIDPAN:
            vs->cfg->mid_pan = (item->Flags & CHECKED) ? 1 : 0;
            vs->pan_dragging = 0;
            break;
        case MACT_INFO:
            show_connection_info(vs);
            break;
        case MACT_DISCONNECT:
            vs->exit_Action = VNC_RUN_DISCONNECT;
            vs->running = 0;
            break;
        case MACT_QUIT:
            vs->exit_Action = VNC_RUN_QUIT;
            vs->running = 0;
            break;
        case MACT_SCALE_1:
            change_live_scale(vs, 1);
            break;
        case MACT_SCALE_2:
            change_live_scale(vs, 2);
            break;
        case MACT_SCALE_4:
            change_live_scale(vs, 4);
            break;
        case MACT_SCALE_8:
            change_live_scale(vs, 8);
            break;
        case MACT_DITHER:
            vs->cfg->dither = (item->Flags & CHECKED) ? 1 : 0;
            redraw_full_canvas(vs, 0);
            break;
        case MACT_COLOR_8:
            request_color_mode_switch(vs, VNC_COLOR_8BIT);
            break;
        case MACT_COLOR_16:
            request_color_mode_switch(vs, VNC_COLOR_16BIT);
            break;
        case MACT_COLOR_24:
            request_color_mode_switch(vs, VNC_COLOR_24BIT);
            break;
        case MACT_RESET_SCROLL:
            vs->scroll_x = 0;
            vs->scroll_y = 0;
            sync_scrollbars(vs);
            redraw_full_canvas(vs, 1);
            break;
        default:
            break;
        }

        menu_num = item->NextSelect;
    }
}

static void pump_intuition_events(ViewerSession *vs) {
    struct IntuiMessage *imsg;
    int have_ptr_move = 0;
    int latest_mx = 0, latest_my = 0;

    if (!vs->win) return;

    while ((imsg = GT_GetIMsg(vs->win->UserPort)) != NULL) {
        ULONG cl     = imsg->Class;
        UWORD code   = imsg->Code;
        UWORD qual   = imsg->Qualifier;
        WORD  mx     = imsg->MouseX;
        WORD  my     = imsg->MouseY;
        APTR  iaddr  = imsg->IAddress;

        GT_ReplyIMsg(imsg);

        switch (cl) {
        case IDCMP_CLOSEWINDOW:
            vs->exit_Action = vs->launched_from_gui ? VNC_RUN_DISCONNECT : VNC_RUN_QUIT;
            vs->running = 0;
            return;

        case IDCMP_NEWSIZE:
            clamp_scroll(vs);
            sync_scrollbars(vs);
            redraw_full_canvas(vs, 1);
            break;

        case IDCMP_REFRESHWINDOW:
            GT_BeginRefresh(vs->win);
            redraw_full_canvas(vs, 1);
            GT_EndRefresh(vs->win, TRUE);
            break;

        case IDCMP_GADGETDOWN:
            if (iaddr) {
                UWORD gid = ((struct Gadget *)iaddr)->GadgetID;
                if (gid == GID_VSCROLL || gid == GID_HSCROLL) {
                    vs->dragging_scroll = 1;
                    read_scroll_from_gadgets(vs);
                }
            }
            break;

        case IDCMP_GADGETUP:
            if (iaddr) {
                UWORD gid = ((struct Gadget *)iaddr)->GadgetID;
                if (gid == GID_VSCROLL || gid == GID_HSCROLL) {
                    read_scroll_from_gadgets(vs);
                    vs->dragging_scroll = 0;
                    sync_scrollbars(vs);
                }
            }
            break;

        case IDCMP_MOUSEMOVE:
            if (vs->dragging_scroll) {
                read_scroll_from_gadgets(vs);
            } else if (vs->pan_dragging) {
                int dx = vs->pan_last_mx - (int)mx;
                int dy = vs->pan_last_my - (int)my;
                int old_sx = vs->scroll_x;
                int old_sy = vs->scroll_y;
                vs->pan_last_mx = (int)mx;
                vs->pan_last_my = (int)my;
                vs->scroll_x += dx;
                vs->scroll_y += dy;
                clamp_scroll(vs);
                if (vs->scroll_x != old_sx || vs->scroll_y != old_sy) {
                    sync_scrollbars(vs);
                    redraw_full_canvas(vs, 0);
                }
            } else {
                update_rmb_trap(vs, (int)mx, (int)my);
                have_ptr_move = 1;
                latest_mx = (int)mx;
                latest_my = (int)my;
            }
            break;

        case IDCMP_MOUSEBUTTONS: {
            int cleft, ctop, cw, ch;
            int scale = vs->cl.fb_scale > 0 ? vs->cl.fb_scale : 1;
            int inside;

            get_canvas_box(vs, &cleft, &ctop, &cw, &ch);
            inside = ((int)mx >= cleft && (int)mx < cleft + cw &&
                      (int)my >= ctop  && (int)my < ctop  + ch);

            if (code == MIDDLEDOWN && vs->cfg->mid_pan && inside) {
                vs->pan_dragging = 1;
                vs->pan_last_mx  = (int)mx;
                vs->pan_last_my  = (int)my;
                break;
            }
            if (code == MIDDLEUP && vs->pan_dragging) {
                vs->pan_dragging = 0;
                update_rmb_trap(vs, (int)mx, (int)my);
                break;
            }

            if (code == SELECTDOWN) {
                if (!inside) break;
                vs->button_mask |= 0x01U;
            } else if (code == SELECTUP) {
                vs->button_mask &= (unsigned char)~0x01U;
            } else if (code == MIDDLEDOWN) {
                if (!inside) break;
                vs->button_mask |= 0x02U;
            } else if (code == MIDDLEUP) {
                vs->button_mask &= (unsigned char)~0x02U;
            } else if (code == MENUDOWN) {
                if (!inside) break;
                vs->button_mask |= 0x04U;
            } else if (code == MENUUP) {
                vs->button_mask &= (unsigned char)~0x04U;
            } else {
                break;
            }

            update_rmb_trap(vs, (int)mx, (int)my);

            if (!vs->cfg->view_only) {
                int rx = (vs->scroll_x + ((int)mx - cleft)) * scale;
                int ry = (vs->scroll_y + ((int)my - ctop))  * scale;
                have_ptr_move = 0;
                if (rfb_send_pointer_event(&vs->cl, vs->button_mask, rx, ry) != 0) {
                    vs->exit_Action = VNC_RUN_ERROR;
                    vs->running = 0;
                    return;
                }
            }
            break;
        }

        case IDCMP_RAWKEY: {
            UBYTE raw = (UBYTE)(code & 0x7FU);
            int down  = (code & IECODE_UP_PREFIX) ? 0 : 1;

            if (vs->cfg->view_only) break;

            if (down && (raw == AMIGA_RAWKEY_WHEEL_UP || raw == AMIGA_RAWKEY_WHEEL_DOWN)) {
                int cleft, ctop, cw, ch;
                int scale = vs->cl.fb_scale > 0 ? vs->cl.fb_scale : 1;
                unsigned char wbit = (raw == AMIGA_RAWKEY_WHEEL_UP) ? 0x08U : 0x10U;
                int rx, ry;
                get_canvas_box(vs, &cleft, &ctop, &cw, &ch);
                rx = (vs->scroll_x + ((int)vs->win->MouseX - cleft)) * scale;
                ry = (vs->scroll_y + ((int)vs->win->MouseY - ctop))  * scale;
                rfb_send_pointer_event(&vs->cl, (unsigned char)(vs->button_mask | wbit), rx, ry);
                rfb_send_pointer_event(&vs->cl, vs->button_mask, rx, ry);
                break;
            }

            {
                int is_down = 0;
                ULONG sym = amiga_rawkey_to_keysym(&vs->keys, code, qual, iaddr, &is_down);
                if (sym != 0UL) {
                    if (rfb_send_key_event(&vs->cl, is_down, sym) != 0) {
                        vs->exit_Action = VNC_RUN_ERROR;
                        vs->running = 0;
                        return;
                    }
                }
            }
            break;
        }

        case IDCMP_MENUPICK:
            handle_menu_pick(vs, code);
            break;

        default:
            break;
        }
    }

    if (have_ptr_move && vs->running && !vs->cfg->view_only) {
        int cleft, ctop, cw, ch;
        int scale = vs->cl.fb_scale > 0 ? vs->cl.fb_scale : 1;
        get_canvas_box(vs, &cleft, &ctop, &cw, &ch);
        if (vs->button_mask != 0 ||
            (latest_mx >= cleft && latest_mx < cleft + cw &&
             latest_my >= ctop  && latest_my < ctop  + ch)) {
            int rx = (vs->scroll_x + (latest_mx - cleft)) * scale;
            int ry = (vs->scroll_y + (latest_my - ctop))  * scale;
            if (rfb_send_pointer_event(&vs->cl, vs->button_mask, rx, ry) != 0) {
                vs->exit_Action = VNC_RUN_ERROR;
                vs->running = 0;
            }
        }
    }
}

/* --- RFB Callbacks --- */

static int cb_prompt_credentials(void *user, int allow_user, int require_user,
                                 char *user_buf, size_t user_sz,
                                 char *pw_buf, size_t pw_sz) {
    ViewerSession *vs = (ViewerSession *)user;
    struct Screen *pub = LockPubScreen(vs->cfg->pubscreen[0]
                                       ? (STRPTR)vs->cfg->pubscreen : NULL);
    int ok = 0;
    if (!pub) pub = LockPubScreen(NULL);
    if (pub) {
        ok = gui_prompt_credentials(pub, vs->cfg->host,
                                    allow_user, require_user,
                                    user_buf, user_sz, pw_buf, pw_sz);
        UnlockPubScreen(NULL, pub);
    }
    return ok;
}

static void cb_rect_updated(void *user, int bx, int by, int bw, int bh) {
    ViewerSession *vs = (ViewerSession *)user;
    int cleft, ctop, cw, ch;
    if (!vs->win) return;
    get_canvas_box(vs, &cleft, &ctop, &cw, &ch);
    gfx_render_rect(&vs->gfx, vs->win->RPort, &vs->cl,
                    bx, by, bw, bh,
                    vs->scroll_x, vs->scroll_y,
                    cleft, ctop, cw, ch,
                    1, vs->cfg->dither);
}

static int cb_desktop_resize(void *user, int new_w, int new_h) {
    ViewerSession *vs = (ViewerSession *)user;
    (void)new_w; (void)new_h;
    if (!vs->win) return 0;
    clamp_scroll(vs);
    sync_scrollbars(vs);
    update_window_titles(vs);
    redraw_full_canvas(vs, 1);
    return 0;
}

static int cb_yield_ui(void *user) {
    ViewerSession *vs = (ViewerSession *)user;
    if (SetSignal(0UL, SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C) {
        vs->exit_Action = VNC_RUN_QUIT;
        vs->running = 0;
        return -1;
    }
    pump_intuition_events(vs);
    return vs->running ? 0 : -1;
}

static void cb_bell(void *user) {
    ViewerSession *vs = (ViewerSession *)user;
    if (IntuitionBase) DisplayBeep(vs->gfx.screen);
}

static int open_viewer_window(ViewerSession *vs, char *err_buf, size_t err_sz) {
    struct Screen *scr = vs->gfx.screen;
    int want_cw = (int)vs->cl.fb_width;
    int want_ch = (int)vs->cl.fb_height;
    ULONG idcmp = IDCMP_CLOSEWINDOW | IDCMP_NEWSIZE | IDCMP_REFRESHWINDOW |
                  IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_RAWKEY |
                  IDCMP_MENUPICK | IDCMP_GADGETDOWN | IDCMP_GADGETUP;

    vs->vi = GetVisualInfoA(scr, NULL);
    if (!vs->vi) {
        snprintf(err_buf, err_sz, "GetVisualInfoA() failed.");
        return -1;
    }

    if (vs->gfx.owns_screen) {
        int top = (int)scr->BarHeight + 1;
        vs->win = OpenWindowTags(NULL,
            WA_CustomScreen, (ULONG)scr,
            WA_Left,         0UL,
            WA_Top,          (ULONG)top,
            WA_Width,        (ULONG)scr->Width,
            WA_Height,       (ULONG)((int)scr->Height - top),
            WA_Backdrop,     TRUE,
            WA_Borderless,   TRUE,
            WA_Activate,     TRUE,
            WA_ReportMouse,  TRUE,
            WA_SmartRefresh, TRUE,
            WA_NewLookMenus, TRUE,
            WA_IDCMP,        idcmp,
            TAG_DONE);
    } else {
        int max_w = (int)scr->Width;
        int max_h = (int)scr->Height - (int)(scr->BarHeight + 1);
        int win_w = want_cw + (int)scr->WBorLeft + 22;
        int win_h = want_ch + (int)(scr->WBorTop + scr->Font->ta_YSize + 1) + 14;
        int left, top;

        if (win_w > max_w) win_w = max_w;
        if (win_h > max_h) win_h = max_h;
        if (win_w < 200)   win_w = (max_w < 200) ? max_w : 200;
        if (win_h < 120)   win_h = (max_h < 120) ? max_h : 120;

        left = (max_w - win_w) / 2;
        top  = (int)(scr->BarHeight + 1) + (max_h - win_h) / 2;
        if (left < 0) left = 0;
        if (top < (int)(scr->BarHeight + 1)) top = (int)(scr->BarHeight + 1);

        vs->win = OpenWindowTags(NULL,
            WA_PubScreen,    (ULONG)scr,
            WA_Left,         (ULONG)left,
            WA_Top,          (ULONG)top,
            WA_Width,        (ULONG)win_w,
            WA_Height,       (ULONG)win_h,
            WA_MinWidth,     160UL,
            WA_MinHeight,    100UL,
            WA_MaxWidth,     (ULONG)~0,
            WA_MaxHeight,    (ULONG)~0,
            WA_CloseGadget,  TRUE,
            WA_DragBar,      TRUE,
            WA_DepthGadget,  TRUE,
            WA_SizeGadget,   TRUE,
            WA_SizeBRight,   TRUE,
            WA_SizeBBottom,  TRUE,
            WA_Activate,     TRUE,
            WA_ReportMouse,  TRUE,
            WA_SmartRefresh, TRUE,
            WA_NewLookMenus, TRUE,
            WA_IDCMP,        idcmp,
            TAG_DONE);

        if (vs->win) {
            int cleft, ctop, cw, ch;
            get_canvas_box(vs, &cleft, &ctop, &cw, &ch);
            if (cw != want_cw || ch != want_ch) {
                int exact_w = want_cw + (int)vs->win->BorderLeft + (int)vs->win->BorderRight;
                int exact_h = want_ch + (int)vs->win->BorderTop  + (int)vs->win->BorderBottom;
                if (exact_w <= max_w && exact_h <= max_h && exact_w >= 160 && exact_h >= 100) {
                    ChangeWindowBox(vs->win,
                                    (WORD)((max_w - exact_w) / 2),
                                    (WORD)((int)(scr->BarHeight + 1) + (max_h - exact_h) / 2),
                                    (WORD)exact_w, (WORD)exact_h);
                }
            }

            memset(&vs->vprop_info, 0, sizeof(vs->vprop_info));
            memset(&vs->hprop_info, 0, sizeof(vs->hprop_info));
            memset(&vs->vprop_img,  0, sizeof(vs->vprop_img));
            memset(&vs->hprop_img,  0, sizeof(vs->hprop_img));
            memset(&vs->vprop_gad,  0, sizeof(vs->vprop_gad));
            memset(&vs->hprop_gad,  0, sizeof(vs->hprop_gad));

            vs->vprop_info.Flags     = AUTOKNOB | FREEVERT | PROPNEWLOOK;
            vs->vprop_info.HorizBody = MAXBODY;
            vs->vprop_info.VertBody  = MAXBODY;

            vs->vprop_gad.NextGadget   = &vs->hprop_gad;
            vs->vprop_gad.LeftEdge     = (WORD)(-((int)vs->win->BorderRight - 4));
            vs->vprop_gad.TopEdge      = (WORD)((int)vs->win->BorderTop + 2);
            vs->vprop_gad.Width        = (WORD)((int)vs->win->BorderRight - 6);
            vs->vprop_gad.Height       = (WORD)(-((int)vs->win->BorderTop + (int)vs->win->BorderBottom + 4));
            vs->vprop_gad.Flags        = GFLG_RELRIGHT | GFLG_RELHEIGHT;
            vs->vprop_gad.Activation   = GACT_RIGHTBORDER | GACT_RELVERIFY | GACT_IMMEDIATE;
            vs->vprop_gad.GadgetType   = GTYP_PROPGADGET;
            vs->vprop_gad.GadgetRender = (APTR)&vs->vprop_img;
            vs->vprop_gad.SpecialInfo  = (APTR)&vs->vprop_info;
            vs->vprop_gad.GadgetID     = GID_VSCROLL;

            vs->hprop_info.Flags     = AUTOKNOB | FREEHORIZ | PROPNEWLOOK;
            vs->hprop_info.HorizBody = MAXBODY;
            vs->hprop_info.VertBody  = MAXBODY;

            vs->hprop_gad.NextGadget   = NULL;
            vs->hprop_gad.LeftEdge     = (WORD)((int)vs->win->BorderLeft + 2);
            vs->hprop_gad.TopEdge      = (WORD)(-((int)vs->win->BorderBottom - 2));
            vs->hprop_gad.Width        = (WORD)(-((int)vs->win->BorderLeft + (int)vs->win->BorderRight + 4));
            vs->hprop_gad.Height       = (WORD)((int)vs->win->BorderBottom - 4);
            vs->hprop_gad.Flags        = GFLG_RELBOTTOM | GFLG_RELWIDTH;
            vs->hprop_gad.Activation   = GACT_BOTTOMBORDER | GACT_RELVERIFY | GACT_IMMEDIATE;
            vs->hprop_gad.GadgetType   = GTYP_PROPGADGET;
            vs->hprop_gad.GadgetRender = (APTR)&vs->hprop_img;
            vs->hprop_gad.SpecialInfo  = (APTR)&vs->hprop_info;
            vs->hprop_gad.GadgetID     = GID_HSCROLL;

            AddGList(vs->win, &vs->vprop_gad, (UWORD)~0, 2, NULL);
            RefreshGList(&vs->vprop_gad, vs->win, NULL, 2);
            vs->has_scrollbars = 1;
        }
    }

    if (!vs->win) {
        snprintf(err_buf, err_sz, "Unable to open AmiVNC Intuition window.");
        return -1;
    }

    /*
     * View menu item indices for MutualExclude bitmasks:
     *   0: Scale 1:1 (0x01) -> exclude 1,2,3 = 0x0E
     *   1: Scale 1:2 (0x02) -> exclude 0,2,3 = 0x0D
     *   2: Scale 1:4 (0x04) -> exclude 0,1,3 = 0x0B
     *   3: Scale 1:8 (0x08) -> exclude 0,1,2 = 0x07
     *   4: BARLABEL  (0x10)
     *   5: 2x2 Dither(0x20)
     *   6: BARLABEL  (0x40)
     *   7: 8-bit     (0x80)  -> exclude 8,9 = 0x300
     *   8: 16-bit    (0x100) -> exclude 7,9 = 0x280
     *   9: 24-bit    (0x200) -> exclude 7,8 = 0x180
     */
    {
        struct NewMenu nm[] = {
            { NM_TITLE, (STRPTR)"Session",                NULL,        0, 0, NULL },
            { NM_ITEM,  (STRPTR)"Full Refresh",           (STRPTR)"R", 0, 0, (APTR)MACT_REFRESH },
            { NM_ITEM,  (STRPTR)"Send Ctrl+Alt+Del",      (STRPTR)"D", 0, 0, (APTR)MACT_CAD },
            { NM_ITEM,  (STRPTR)"Send Escape",            (STRPTR)"E", 0, 0, (APTR)MACT_ESC },
            { NM_ITEM,  NM_BARLABEL,                      NULL,        0, 0, NULL },
            { NM_ITEM,  (STRPTR)"View Only",              (STRPTR)"V",
              (UWORD)(CHECKIT | MENUTOGGLE | (vs->cfg->view_only ? CHECKED : 0)), 0, (APTR)MACT_VIEWONLY },
            { NM_ITEM,  (STRPTR)"Middle-Drag Pans",       (STRPTR)"P",
              (UWORD)(CHECKIT | MENUTOGGLE | (vs->cfg->mid_pan ? CHECKED : 0)), 0, (APTR)MACT_MIDPAN },
            { NM_ITEM,  NM_BARLABEL,                      NULL,        0, 0, NULL },
            { NM_ITEM,  (STRPTR)"Connection Info...",     (STRPTR)"I", 0, 0, (APTR)MACT_INFO },
            { NM_ITEM,  (STRPTR)"Disconnect...",          (STRPTR)"N",
              (UWORD)(vs->launched_from_gui ? 0 : NM_ITEMDISABLED), 0, (APTR)MACT_DISCONNECT },
            { NM_ITEM,  (STRPTR)"Quit",                   (STRPTR)"Q", 0, 0, (APTR)MACT_QUIT },

            { NM_TITLE, (STRPTR)"View",                   NULL,        0, 0, NULL },
            { NM_ITEM,  (STRPTR)"Scale 1:1 (Exact)",      (STRPTR)"1",
              (UWORD)(CHECKIT | (vs->cl.fb_scale == 1 ? CHECKED : 0)), 0x0E, (APTR)MACT_SCALE_1 },
            { NM_ITEM,  (STRPTR)"Scale 1:2 (Half)",       (STRPTR)"2",
              (UWORD)(CHECKIT | (vs->cl.fb_scale == 2 ? CHECKED : 0)), 0x0D, (APTR)MACT_SCALE_2 },
            { NM_ITEM,  (STRPTR)"Scale 1:4 (Quarter)",    (STRPTR)"4",
              (UWORD)(CHECKIT | (vs->cl.fb_scale == 4 ? CHECKED : 0)), 0x0B, (APTR)MACT_SCALE_4 },
            { NM_ITEM,  (STRPTR)"Scale 1:8 (Eighth)",     (STRPTR)"8",
              (UWORD)(CHECKIT | (vs->cl.fb_scale == 8 ? CHECKED : 0)), 0x07, (APTR)MACT_SCALE_8 },
            { NM_ITEM,  NM_BARLABEL,                      NULL,        0, 0, NULL },
            { NM_ITEM,  (STRPTR)"2x2 Dither (Planar)",    (STRPTR)"T",
              (UWORD)(CHECKIT | MENUTOGGLE | (vs->cfg->dither ? CHECKED : 0)), 0, (APTR)MACT_DITHER },
            { NM_ITEM,  NM_BARLABEL,                      NULL,        0, 0, NULL },
            { NM_ITEM,  (STRPTR)"8-bit Fast",             (STRPTR)"F",
              (UWORD)(CHECKIT | (vs->cl.color_mode == VNC_COLOR_8BIT ? CHECKED : 0)), 0x300, (APTR)MACT_COLOR_8 },
            { NM_ITEM,  (STRPTR)"16-bit HighColor (Mac)", (STRPTR)"H",
              (UWORD)(CHECKIT | (vs->cl.color_mode == VNC_COLOR_16BIT ? CHECKED : 0)), 0x280, (APTR)MACT_COLOR_16 },
            { NM_ITEM,  (STRPTR)"24-bit TrueColor (RTG)", (STRPTR)"0",
              (UWORD)(CHECKIT | (vs->cl.color_mode == VNC_COLOR_24BIT ? CHECKED : 0)), 0x180, (APTR)MACT_COLOR_24 },
            { NM_ITEM,  NM_BARLABEL,                      NULL,        0, 0, NULL },
            { NM_ITEM,  (STRPTR)"Reset Scroll",           (STRPTR)"O", 0, 0, (APTR)MACT_RESET_SCROLL },

            { NM_END,   NULL,                             NULL,        0, 0, NULL }
        };

        vs->menu_strip = CreateMenusA(nm, NULL);
        if (vs->menu_strip) {
            if (LayoutMenus(vs->menu_strip, vs->vi, GTMN_NewLookMenus, TRUE, TAG_DONE)) {
                SetMenuStrip(vs->win, vs->menu_strip);
            } else {
                FreeMenus(vs->menu_strip);
                vs->menu_strip = NULL;
            }
        }
    }

    update_window_titles(vs);
    sync_scrollbars(vs);
    redraw_full_canvas(vs, 1);
    return 0;
}

static void close_viewer_window(ViewerSession *vs) {
    if (vs->win) {
        if (vs->menu_strip) {
            ClearMenuStrip(vs->win);
            FreeMenus(vs->menu_strip);
            vs->menu_strip = NULL;
        }
        if (vs->has_scrollbars) {
            RemoveGList(vs->win, &vs->vprop_gad, 2);
            vs->has_scrollbars = 0;
        }
        CloseWindow(vs->win);
        vs->win = NULL;
    }
    if (vs->vi) {
        FreeVisualInfo(vs->vi);
        vs->vi = NULL;
    }
}

int viewer_run_session(VncConfig *cfg, int launched_from_gui) {
    ViewerSession vs;
    RfbCallbacks cb;
    char err_buf[192];
    ULONG win_sig;

    memset(&vs, 0, sizeof(vs));
    vs.cfg                = cfg;
    vs.pending_color_mode = -1;
    vs.launched_from_gui  = launched_from_gui;
    vs.exit_Action        = VNC_RUN_QUIT;
    amiga_key_init(&vs.keys);

    if (gfx_open_libs(err_buf, sizeof(err_buf)) != 0) {
        viewer_show_message("AmiVNC Error", err_buf, "OK");
        return VNC_RUN_ERROR;
    }

    /* If Custom Screen was requested (e.g. CLI SCREEN) without a chosen mode, prompt first */
    if (cfg->display_mode == VNC_DISP_SCREEN && cfg->screen_mode_id == 0xFFFFFFFFUL) {
        struct Screen *pub = LockPubScreen(cfg->pubscreen[0]
                                           ? (STRPTR)cfg->pubscreen : NULL);
        int picked = 0;
        if (!pub) pub = LockPubScreen(NULL);
        if (pub) {
            picked = gui_pick_screen_mode(NULL, pub, cfg);
            UnlockPubScreen(NULL, pub);
        }
        if (!picked) {
            return launched_from_gui ? VNC_RUN_DISCONNECT : VNC_RUN_QUIT;
        }
    }

    if (net_global_init(err_buf, sizeof(err_buf)) != 0) {
        viewer_show_message("AmiVNC Network Error", err_buf, "OK");
        return VNC_RUN_ERROR;
    }

    memset(&cb, 0, sizeof(cb));
    cb.prompt_credentials = cb_prompt_credentials;
    cb.on_rect_updated    = cb_rect_updated;
    cb.on_desktop_resize  = cb_desktop_resize;
    cb.on_yield_ui        = cb_yield_ui;
    cb.on_bell            = cb_bell;

    rfb_client_init(&vs.cl, &cb, &vs);

    if (rfb_connect_and_handshake(&vs.cl, cfg) != 0) {
        viewer_show_message("AmiVNC Connection Failed", vs.cl.last_err, "OK");
        rfb_client_free(&vs.cl);
        return VNC_RUN_ERROR;
    }

    if (gfx_setup_screen(&vs.gfx, cfg, vs.cl.fb_width, vs.cl.fb_height,
                         err_buf, sizeof(err_buf)) != 0) {
        viewer_show_message("AmiVNC Display Error", err_buf, "OK");
        rfb_client_free(&vs.cl);
        return VNC_RUN_ERROR;
    }

    if (open_viewer_window(&vs, err_buf, sizeof(err_buf)) != 0) {
        viewer_show_message("AmiVNC Window Error", err_buf, "OK");
        gfx_cleanup_screen(&vs.gfx);
        rfb_client_free(&vs.cl);
        return VNC_RUN_ERROR;
    }

    if (rfb_request_update(&vs.cl, 0, 0, 0,
                           vs.cl.remote_width, vs.cl.remote_height) != 0) {
        viewer_show_message("AmiVNC Error", vs.cl.last_err, "OK");
        close_viewer_window(&vs);
        gfx_cleanup_screen(&vs.gfx);
        rfb_client_free(&vs.cl);
        return VNC_RUN_ERROR;
    }

    vs.running = 1;
    win_sig = 1UL << vs.win->UserPort->mp_SigBit;

    while (vs.running) {
        ULONG sigs;
        int nready;

        pump_intuition_events(&vs);
        if (!vs.running) break;

        if (!vs.cl.update_requested) {
            if (vs.pending_color_mode != -1) {
                if (apply_pending_color_mode(&vs) != 0) {
                    viewer_show_message("AmiVNC Error", vs.cl.last_err, "OK");
                    vs.exit_Action = VNC_RUN_ERROR;
                    break;
                }
            } else {
                if (rfb_request_update(&vs.cl, 1, 0, 0,
                                       vs.cl.remote_width, vs.cl.remote_height) != 0) {
                    viewer_show_message("AmiVNC Disconnected", vs.cl.last_err, "OK");
                    vs.exit_Action = VNC_RUN_ERROR;
                    break;
                }
            }
        }

        sigs = win_sig | SIGBREAKF_CTRL_C;
        nready = net_wait(&vs.cl.net, 5000UL, &sigs);

        if (sigs & SIGBREAKF_CTRL_C) {
            vs.exit_Action = VNC_RUN_QUIT;
            break;
        }
        if (nready < 0) {
            viewer_show_message("AmiVNC Network Error", vs.cl.net.last_err, "OK");
            vs.exit_Action = VNC_RUN_ERROR;
            break;
        }
        if (nready > 0) {
            do {
                if (rfb_handle_server_message(&vs.cl) != 0) {
                    if (vs.running) {
                        viewer_show_message("AmiVNC Disconnected", vs.cl.last_err, "OK");
                        vs.exit_Action = VNC_RUN_ERROR;
                    }
                    vs.running = 0;
                    break;
                }
                pump_intuition_events(&vs);
            } while (vs.running && net_buffered_bytes(&vs.cl.net) > 0);
        }
    }

    close_viewer_window(&vs);
    gfx_cleanup_screen(&vs.gfx);
    rfb_client_free(&vs.cl);
    return vs.exit_Action;
}
