#include "gui.h"
#include "gfx.h"
#include "viewer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <exec/types.h>
#include <dos/dos.h>
#include <intuition/intuition.h>
#include <intuition/gadgetclass.h>
#include <libraries/gadtools.h>

#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/gadtools.h>

enum {
    LGID_HOST = 1,
    LGID_PORT,
    LGID_USER,
    LGID_PASS,
    LGID_COLOR,
    LGID_DISPLAY,
    LGID_SCALE,
    LGID_DITHER,
    LGID_VIEWONLY,
    LGID_SHARED,
    LGID_CONNECT,
    LGID_SAVE,
    LGID_QUIT
};

enum {
    PW_GID_INFO = 50,
    PW_GID_USER,
    PW_GID_PASS,
    PW_GID_OK,
    PW_GID_CANCEL
};

static struct TextAttr TOPAZ8 = {
    (STRPTR)"topaz.font", 8, FS_NORMAL, FPF_ROMFONT
};

int gui_prompt_credentials(struct Screen *scr, const char *host,
                           int allow_user, int require_user,
                           char *user_buf, size_t user_sz,
                           char *pw_buf, size_t pw_sz) {
    APTR vi;
    struct Gadget *glist = NULL;
    struct Gadget *g;
    struct Gadget *user_gad = NULL;
    struct Gadget *pw_gad   = NULL;
    struct NewGadget ng;
    struct Window *win;
    char title[96];
    int top_b, left_b;
    int win_w = 376;
    int inner_h = allow_user ? 104 : 68;
    int win_h;
    int accepted = 0, done = 0;

    if (!scr || !pw_buf || pw_sz == 0) return 0;
    vi = GetVisualInfoA(scr, NULL);
    if (!vi) return 0;

    g = CreateContext(&glist);
    if (!g) {
        FreeVisualInfo(vi);
        return 0;
    }

    left_b = (int)scr->WBorLeft;
    top_b  = (int)(scr->WBorTop + scr->Font->ta_YSize + 1);
    win_h  = top_b + inner_h + (int)scr->WBorBottom;

    memset(&ng, 0, sizeof(ng));
    ng.ng_TextAttr   = &TOPAZ8;
    ng.ng_VisualInfo = vi;

    if (allow_user) {
        const char *hint = require_user
                           ? "Enter macOS account username & password"
                           : "Mac user+pass (blank user = VNC-only pw)";
        ng.ng_LeftEdge   = (WORD)(left_b + 12);
        ng.ng_TopEdge    = (WORD)(top_b + 6);
        ng.ng_Width      = 352;
        ng.ng_Height     = 14;
        ng.ng_GadgetText = NULL;
        ng.ng_GadgetID   = PW_GID_INFO;
        ng.ng_Flags      = 0;
        g = CreateGadget(TEXT_KIND, g, &ng,
                         GTTX_Text,   (ULONG)hint,
                         GTTX_Border, FALSE,
                         TAG_DONE);

        ng.ng_LeftEdge   = (WORD)(left_b + 92);
        ng.ng_TopEdge    = (WORD)(top_b + 26);
        ng.ng_Width      = 264;
        ng.ng_Height     = 18;
        ng.ng_GadgetText = (STRPTR)"Mac User:";
        ng.ng_GadgetID   = PW_GID_USER;
        ng.ng_Flags      = PLACETEXT_LEFT;
        g = user_gad = CreateGadget(STRING_KIND, g, &ng,
                                    GTST_String,   (ULONG)(user_buf ? user_buf : ""),
                                    GTST_MaxChars, (ULONG)(user_sz > 0 ? user_sz - 1 : 63),
                                    TAG_DONE);

        ng.ng_TopEdge    = (WORD)(top_b + 48);
        ng.ng_GadgetText = (STRPTR)"Password:";
        ng.ng_GadgetID   = PW_GID_PASS;
        g = pw_gad = CreateGadget(STRING_KIND, g, &ng,
                                  GTST_String,   (ULONG)pw_buf,
                                  GTST_MaxChars, (ULONG)(pw_sz - 1),
                                  TAG_DONE);

        ng.ng_TopEdge    = (WORD)(top_b + 74);
    } else {
        ng.ng_LeftEdge   = (WORD)(left_b + 92);
        ng.ng_TopEdge    = (WORD)(top_b + 10);
        ng.ng_Width      = 264;
        ng.ng_Height     = 18;
        ng.ng_GadgetText = (STRPTR)"Password:";
        ng.ng_GadgetID   = PW_GID_PASS;
        ng.ng_Flags      = PLACETEXT_LEFT;
        g = pw_gad = CreateGadget(STRING_KIND, g, &ng,
                                  GTST_String,   (ULONG)pw_buf,
                                  GTST_MaxChars, (ULONG)(pw_sz - 1),
                                  TAG_DONE);

        ng.ng_TopEdge    = (WORD)(top_b + 38);
    }

    ng.ng_LeftEdge   = (WORD)(left_b + 48);
    ng.ng_Width      = 120;
    ng.ng_Height     = 20;
    ng.ng_GadgetText = (STRPTR)"OK";
    ng.ng_GadgetID   = PW_GID_OK;
    ng.ng_Flags      = PLACETEXT_IN;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);

    ng.ng_LeftEdge   = (WORD)(left_b + 208);
    ng.ng_GadgetText = (STRPTR)"Cancel";
    ng.ng_GadgetID   = PW_GID_CANCEL;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);

    if (!g) {
        FreeGadgets(glist);
        FreeVisualInfo(vi);
        return 0;
    }

    snprintf(title, sizeof(title), "%s: %.60s",
             allow_user ? "Mac / VNC Login" : "VNC Auth",
             host ? host : "Server");

    win = OpenWindowTags(NULL,
        WA_PubScreen,    (ULONG)scr,
        WA_Title,        (ULONG)title,
        WA_Left,         (ULONG)(((int)scr->Width  - win_w) / 2),
        WA_Top,          (ULONG)(((int)scr->Height - win_h) / 2),
        WA_Width,        (ULONG)win_w,
        WA_Height,       (ULONG)win_h,
        WA_Gadgets,      (ULONG)glist,
        WA_DragBar,      TRUE,
        WA_DepthGadget,  TRUE,
        WA_CloseGadget,  TRUE,
        WA_Activate,     TRUE,
        WA_SmartRefresh, TRUE,
        WA_IDCMP,        IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW |
                         BUTTONIDCMP | STRINGIDCMP | TEXTIDCMP,
        TAG_DONE);

    if (!win) {
        FreeGadgets(glist);
        FreeVisualInfo(vi);
        return 0;
    }

    GT_RefreshWindow(win, NULL);
    if (allow_user && user_gad && (!user_buf || user_buf[0] == '\0')) {
        ActivateGadget(user_gad, win, NULL);
    } else if (pw_gad) {
        ActivateGadget(pw_gad, win, NULL);
    }

    while (!done) {
        struct IntuiMessage *imsg;
        WaitPort(win->UserPort);
        while ((imsg = GT_GetIMsg(win->UserPort)) != NULL) {
            ULONG cl    = imsg->Class;
            APTR  iaddr = imsg->IAddress;
            GT_ReplyIMsg(imsg);

            if (cl == IDCMP_REFRESHWINDOW) {
                GT_BeginRefresh(win);
                GT_EndRefresh(win, TRUE);
            } else if (cl == IDCMP_CLOSEWINDOW) {
                done = 1;
            } else if (cl == IDCMP_GADGETUP && iaddr) {
                UWORD gid = ((struct Gadget *)iaddr)->GadgetID;
                if (gid == PW_GID_USER && pw_gad) {
                    ActivateGadget(pw_gad, win, NULL);
                } else if (gid == PW_GID_OK || gid == PW_GID_PASS) {
                    if (user_gad && user_buf && user_sz > 0) {
                        STRPTR u = ((struct StringInfo *)user_gad->SpecialInfo)->Buffer;
                        snprintf(user_buf, user_sz, "%s", u ? (const char *)u : "");
                    }
                    if (pw_gad) {
                        STRPTR p = ((struct StringInfo *)pw_gad->SpecialInfo)->Buffer;
                        snprintf(pw_buf, pw_sz, "%s", p ? (const char *)p : "");
                    }
                    if (require_user && (!user_buf || user_buf[0] == '\0')) {
                        ActivateGadget(user_gad, win, NULL);
                    } else {
                        accepted = 1;
                        done = 1;
                    }
                } else if (gid == PW_GID_CANCEL) {
                    done = 1;
                }
            }
        }
    }

    CloseWindow(win);
    FreeGadgets(glist);
    FreeVisualInfo(vi);
    return accepted;
}

static void sync_cfg_from_gadgets(VncConfig *cfg,
                                  struct Gadget *g_host,
                                  struct Gadget *g_port,
                                  struct Gadget *g_user,
                                  struct Gadget *g_pass) {
    if (g_port && g_port->SpecialInfo) {
        LONG p = ((struct StringInfo *)g_port->SpecialInfo)->LongInt;
        if (p > 0 && p <= 65535) cfg->port = (int)p;
    }
    if (g_user && g_user->SpecialInfo) {
        STRPTR u = ((struct StringInfo *)g_user->SpecialInfo)->Buffer;
        snprintf(cfg->username, sizeof(cfg->username), "%s", u ? (const char *)u : "");
    }
    if (g_host && g_host->SpecialInfo) {
        STRPTR s = ((struct StringInfo *)g_host->SpecialInfo)->Buffer;
        if (s && *s) {
            config_parse_target((const char *)s, cfg);
        }
    }
    if (g_pass && g_pass->SpecialInfo) {
        STRPTR p = ((struct StringInfo *)g_pass->SpecialInfo)->Buffer;
        snprintf(cfg->password, sizeof(cfg->password), "%s", p ? (const char *)p : "");
    }
}

static int scale_to_cycle_idx(int scale) {
    switch (scale) {
    case 1:  return 1;
    case 2:  return 2;
    case 4:  return 3;
    case 8:  return 4;
    default: return 0; /* Auto */
    }
}

static int cycle_idx_to_scale(UWORD idx) {
    switch (idx) {
    case 1:  return 1;
    case 2:  return 2;
    case 3:  return 4;
    case 4:  return 8;
    default: return VNC_SCALE_AUTO;
    }
}

static int color_to_cycle_idx(int cm) {
    if (cm == VNC_COLOR_16BIT) return 1;
    if (cm == VNC_COLOR_24BIT) return 2;
    return 0;
}

static int cycle_idx_to_color(UWORD idx) {
    if (idx == 1) return VNC_COLOR_16BIT;
    if (idx == 2) return VNC_COLOR_24BIT;
    return VNC_COLOR_8BIT;
}

static int run_launcher_dialog_once(VncConfig *cfg) {
    static const STRPTR COLOR_LABELS[] = {
        (STRPTR)"8-bit Fast (Planar/Mac)",
        (STRPTR)"16-bit HighColor (Mac/RTG)",
        (STRPTR)"24-bit TrueColor (RTG)",
        NULL
    };
    static const STRPTR DISP_LABELS[] = {
        (STRPTR)"Workbench Window",
        (STRPTR)"Custom Screen",
        NULL
    };
    static const STRPTR SCALE_LABELS[] = {
        (STRPTR)"Auto (Fit HD / Retina)",
        (STRPTR)"1:1 (Exact Pixels)",
        (STRPTR)"1:2 (Half Size)",
        (STRPTR)"1:4 (Quarter Size)",
        (STRPTR)"1:8 (Eighth Size)",
        NULL
    };

    struct Screen *scr;
    APTR vi;
    struct Gadget *glist = NULL;
    struct Gadget *g;
    struct Gadget *g_host, *g_port, *g_user, *g_pass;
    struct NewGadget ng;
    struct Window *win;
    int left_b, top_b;
    int win_w = 420, inner_h = 160, win_h;
    int do_connect = 0, quit_all = 0;

    scr = LockPubScreen(cfg->pubscreen[0] ? (STRPTR)cfg->pubscreen : NULL);
    if (!scr) scr = LockPubScreen(NULL);
    if (!scr) return 0;

    vi = GetVisualInfoA(scr, NULL);
    if (!vi) {
        UnlockPubScreen(NULL, scr);
        return 0;
    }

    g = CreateContext(&glist);
    if (!g) {
        FreeVisualInfo(vi);
        UnlockPubScreen(NULL, scr);
        return 0;
    }

    left_b = (int)scr->WBorLeft;
    top_b  = (int)(scr->WBorTop + scr->Font->ta_YSize + 1);
    win_h  = top_b + inner_h + (int)scr->WBorBottom;

    memset(&ng, 0, sizeof(ng));
    ng.ng_TextAttr   = &TOPAZ8;
    ng.ng_VisualInfo = vi;

    /* Row 1: Host + Port */
    ng.ng_LeftEdge   = (WORD)(left_b + 84);
    ng.ng_TopEdge    = (WORD)(top_b + 5);
    ng.ng_Width      = 204;
    ng.ng_Height     = 17;
    ng.ng_GadgetText = (STRPTR)"Host/IP:";
    ng.ng_GadgetID   = LGID_HOST;
    ng.ng_Flags      = PLACETEXT_LEFT;
    g = g_host = CreateGadget(STRING_KIND, g, &ng,
                              GTST_String,   (ULONG)cfg->host,
                              GTST_MaxChars, (ULONG)(sizeof(cfg->host) - 1),
                              TAG_DONE);

    ng.ng_LeftEdge   = (WORD)(left_b + 340);
    ng.ng_Width      = 64;
    ng.ng_GadgetText = (STRPTR)"Port:";
    ng.ng_GadgetID   = LGID_PORT;
    g = g_port = CreateGadget(INTEGER_KIND, g, &ng,
                              GTIN_Number,   (ULONG)cfg->port,
                              GTIN_MaxChars, 5UL,
                              TAG_DONE);

    /* Row 2: Mac User + Password (side-by-side so dialog fits 640x200 NTSC) */
    ng.ng_LeftEdge   = (WORD)(left_b + 84);
    ng.ng_TopEdge    = (WORD)(top_b + 26);
    ng.ng_Width      = 118;
    ng.ng_Height     = 17;
    ng.ng_GadgetText = (STRPTR)"Mac User:";
    ng.ng_GadgetID   = LGID_USER;
    ng.ng_Flags      = PLACETEXT_LEFT;
    g = g_user = CreateGadget(STRING_KIND, g, &ng,
                              GTST_String,   (ULONG)cfg->username,
                              GTST_MaxChars, (ULONG)(sizeof(cfg->username) - 1),
                              TAG_DONE);

    ng.ng_LeftEdge   = (WORD)(left_b + 262);
    ng.ng_Width      = 142;
    ng.ng_GadgetText = (STRPTR)"Pass:";
    ng.ng_GadgetID   = LGID_PASS;
    g = g_pass = CreateGadget(STRING_KIND, g, &ng,
                              GTST_String,   (ULONG)cfg->password,
                              GTST_MaxChars, (ULONG)(sizeof(cfg->password) - 1),
                              TAG_DONE);

    /* Row 3: Color Mode */
    ng.ng_LeftEdge   = (WORD)(left_b + 84);
    ng.ng_TopEdge    = (WORD)(top_b + 47);
    ng.ng_Width      = 320;
    ng.ng_Height     = 17;
    ng.ng_GadgetText = (STRPTR)"Colors:";
    ng.ng_GadgetID   = LGID_COLOR;
    g = CreateGadget(CYCLE_KIND, g, &ng,
                     GTCY_Labels, (ULONG)COLOR_LABELS,
                     GTCY_Active, (ULONG)color_to_cycle_idx(cfg->color_mode),
                     TAG_DONE);

    /* Row 4: Display Mode */
    ng.ng_TopEdge    = (WORD)(top_b + 68);
    ng.ng_GadgetText = (STRPTR)"Display:";
    ng.ng_GadgetID   = LGID_DISPLAY;
    g = CreateGadget(CYCLE_KIND, g, &ng,
                     GTCY_Labels, (ULONG)DISP_LABELS,
                     GTCY_Active, (ULONG)(cfg->display_mode == VNC_DISP_SCREEN ? 1 : 0),
                     TAG_DONE);

    /* Row 5: Scale */
    ng.ng_TopEdge    = (WORD)(top_b + 89);
    ng.ng_GadgetText = (STRPTR)"Scale:";
    ng.ng_GadgetID   = LGID_SCALE;
    g = CreateGadget(CYCLE_KIND, g, &ng,
                     GTCY_Labels, (ULONG)SCALE_LABELS,
                     GTCY_Active, (ULONG)scale_to_cycle_idx(cfg->scale),
                     TAG_DONE);

    /* Row 6: Checkboxes (Dither, View Only, Shared) */
    ng.ng_LeftEdge   = (WORD)(left_b + 84);
    ng.ng_TopEdge    = (WORD)(top_b + 112);
    ng.ng_Width      = 26;
    ng.ng_Height     = 12;
    ng.ng_GadgetText = (STRPTR)"Dither";
    ng.ng_GadgetID   = LGID_DITHER;
    ng.ng_Flags      = PLACETEXT_RIGHT;
    g = CreateGadget(CHECKBOX_KIND, g, &ng,
                     GTCB_Checked, (ULONG)(cfg->dither ? TRUE : FALSE),
                     TAG_DONE);

    ng.ng_LeftEdge   = (WORD)(left_b + 190);
    ng.ng_GadgetText = (STRPTR)"View Only";
    ng.ng_GadgetID   = LGID_VIEWONLY;
    g = CreateGadget(CHECKBOX_KIND, g, &ng,
                     GTCB_Checked, (ULONG)(cfg->view_only ? TRUE : FALSE),
                     TAG_DONE);

    ng.ng_LeftEdge   = (WORD)(left_b + 314);
    ng.ng_GadgetText = (STRPTR)"Shared";
    ng.ng_GadgetID   = LGID_SHARED;
    g = CreateGadget(CHECKBOX_KIND, g, &ng,
                     GTCB_Checked, (ULONG)(cfg->shared ? TRUE : FALSE),
                     TAG_DONE);

    /* Row 7: Action Buttons */
    ng.ng_LeftEdge   = (WORD)(left_b + 14);
    ng.ng_TopEdge    = (WORD)(top_b + 133);
    ng.ng_Width      = 122;
    ng.ng_Height     = 20;
    ng.ng_GadgetText = (STRPTR)"Connect";
    ng.ng_GadgetID   = LGID_CONNECT;
    ng.ng_Flags      = PLACETEXT_IN;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);

    ng.ng_LeftEdge   = (WORD)(left_b + 149);
    ng.ng_Width      = 122;
    ng.ng_GadgetText = (STRPTR)"Save Prefs";
    ng.ng_GadgetID   = LGID_SAVE;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);

    ng.ng_LeftEdge   = (WORD)(left_b + 284);
    ng.ng_Width      = 120;
    ng.ng_GadgetText = (STRPTR)"Quit";
    ng.ng_GadgetID   = LGID_QUIT;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);

    if (!g) {
        FreeGadgets(glist);
        FreeVisualInfo(vi);
        UnlockPubScreen(NULL, scr);
        return 0;
    }

    win = OpenWindowTags(NULL,
        WA_PubScreen,    (ULONG)scr,
        WA_Title,        (ULONG)"AmiVNC " AMIVNC_VERSION " - Amiga & Mac VNC Viewer",
        WA_Left,         (ULONG)(((int)scr->Width  - win_w) / 2),
        WA_Top,          (ULONG)(((int)scr->Height - win_h) / 2),
        WA_Width,        (ULONG)win_w,
        WA_Height,       (ULONG)win_h,
        WA_Gadgets,      (ULONG)glist,
        WA_DragBar,      TRUE,
        WA_DepthGadget,  TRUE,
        WA_CloseGadget,  TRUE,
        WA_Activate,     TRUE,
        WA_SmartRefresh, TRUE,
        WA_IDCMP,        IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_RAWKEY |
                         BUTTONIDCMP | STRINGIDCMP | INTEGERIDCMP | CYCLEIDCMP | CHECKBOXIDCMP,
        TAG_DONE);

    UnlockPubScreen(NULL, scr);
    if (!win) {
        FreeGadgets(glist);
        FreeVisualInfo(vi);
        return 0;
    }

    GT_RefreshWindow(win, NULL);

    while (!do_connect && !quit_all) {
        struct IntuiMessage *imsg;
        ULONG sigs = Wait((1UL << win->UserPort->mp_SigBit) | SIGBREAKF_CTRL_C);
        if (sigs & SIGBREAKF_CTRL_C) {
            quit_all = 1;
            break;
        }

        while ((imsg = GT_GetIMsg(win->UserPort)) != NULL) {
            ULONG cl    = imsg->Class;
            UWORD code  = imsg->Code;
            APTR  iaddr = imsg->IAddress;
            GT_ReplyIMsg(imsg);

            if (cl == IDCMP_REFRESHWINDOW) {
                GT_BeginRefresh(win);
                GT_EndRefresh(win, TRUE);
            } else if (cl == IDCMP_CLOSEWINDOW) {
                quit_all = 1;
            } else if (cl == IDCMP_RAWKEY) {
                if ((code & 0x7FU) == 0x45 && !(code & IECODE_UP_PREFIX)) {
                    quit_all = 1;
                }
            } else if (cl == IDCMP_GADGETUP && iaddr) {
                struct Gadget *gad = (struct Gadget *)iaddr;
                switch (gad->GadgetID) {
                case LGID_HOST:
                    sync_cfg_from_gadgets(cfg, g_host, g_port, g_user, g_pass);
                    GT_SetGadgetAttrs(g_host, win, NULL, GTST_String, (ULONG)cfg->host, TAG_DONE);
                    GT_SetGadgetAttrs(g_port, win, NULL, GTIN_Number, (ULONG)cfg->port, TAG_DONE);
                    GT_SetGadgetAttrs(g_user, win, NULL, GTST_String, (ULONG)cfg->username, TAG_DONE);
                    break;
                case LGID_PORT:
                case LGID_USER:
                case LGID_PASS:
                    sync_cfg_from_gadgets(cfg, g_host, g_port, g_user, g_pass);
                    break;
                case LGID_COLOR:
                    cfg->color_mode = cycle_idx_to_color(code);
                    break;
                case LGID_DISPLAY:
                    cfg->display_mode = (code == 1) ? VNC_DISP_SCREEN : VNC_DISP_WINDOW;
                    break;
                case LGID_SCALE:
                    cfg->scale = cycle_idx_to_scale(code);
                    break;
                case LGID_DITHER:
                    cfg->dither = (gad->Flags & GFLG_SELECTED) ? 1 : 0;
                    break;
                case LGID_VIEWONLY:
                    cfg->view_only = (gad->Flags & GFLG_SELECTED) ? 1 : 0;
                    break;
                case LGID_SHARED:
                    cfg->shared = (gad->Flags & GFLG_SELECTED) ? 1 : 0;
                    break;
                case LGID_SAVE:
                    sync_cfg_from_gadgets(cfg, g_host, g_port, g_user, g_pass);
                    if (config_save_prefs(cfg, "PROGDIR:AmiVNC.cfg") == 0) {
                        config_save_prefs(cfg, "ENV:AmiVNC.cfg");
                        viewer_show_message("AmiVNC", "Saved preferences to PROGDIR:AmiVNC.cfg", "OK");
                    } else {
                        viewer_show_message("AmiVNC", "Could not write PROGDIR:AmiVNC.cfg", "OK");
                    }
                    break;
                case LGID_CONNECT:
                    sync_cfg_from_gadgets(cfg, g_host, g_port, g_user, g_pass);
                    if (cfg->host[0] == '\0') {
                        viewer_show_message("AmiVNC", "Please enter a VNC server host or IP.", "OK");
                    } else {
                        do_connect = 1;
                    }
                    break;
                case LGID_QUIT:
                    quit_all = 1;
                    break;
                default:
                    break;
                }
            }
        }
    }

    CloseWindow(win);
    FreeGadgets(glist);
    FreeVisualInfo(vi);
    return do_connect ? 1 : 0;
}

int gui_launcher_run(VncConfig *cfg) {
    char err_buf[192];
    if (gfx_open_libs(err_buf, sizeof(err_buf)) != 0) {
        viewer_show_message("AmiVNC Error", err_buf, "OK");
        return 20;
    }

    while (run_launcher_dialog_once(cfg)) {
        int rc = viewer_run_session(cfg, 1);
        if (rc == VNC_RUN_QUIT) {
            break;
        }
    }

    net_global_cleanup();
    gfx_close_libs();
    return 0;
}
