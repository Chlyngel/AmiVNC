#ifndef AMIVNC_H
#define AMIVNC_H

#include <stddef.h>

#define AMIVNC_NAME     "AmiVNC"
#define AMIVNC_VERSION  "1.2"
#define AMIVNC_DATE     "24.12.2026"

/* Color / network pixel modes */
#define VNC_COLOR_8BIT   0  /* Fast 8-bit local RAM (auto 16-bit wire on macOS) */
#define VNC_COLOR_24BIT  1  /* 24-bit TrueColor in 32bpp (best quality on RTG)  */
#define VNC_COLOR_16BIT  2  /* 16-bit HighColor RGB555 (fast Mac/RTG balance)   */

/* Display target modes */
#define VNC_DISP_WINDOW  0  /* Resizable window on Workbench / Public Screen    */
#define VNC_DISP_SCREEN  1  /* Dedicated Custom Screen (RTG, AGA, or ECS/OCS)   */

/* Scale modes: 0 = Auto (picks 1, 2, 4, or 8 based on remote resolution), or 1, 2, 4, 8 */
#define VNC_SCALE_AUTO   0

/* Viewer return codes */
#define VNC_RUN_QUIT        0  /* User chose Quit or closed CLI session         */
#define VNC_RUN_DISCONNECT  1  /* User chose Disconnect (return to GUI)         */
#define VNC_RUN_ERROR       2  /* Connection/protocol error                     */

typedef struct VncConfig {
    char host[128];
    int  port;              /* Default 5900 */
    char username[64];      /* macOS Screen Sharing / ARD username (Type 30) */
    char password[64];      /* VNC or macOS password */
    char pubscreen[64];     /* Optional public screen name */
    int  color_mode;        /* VNC_COLOR_8BIT, VNC_COLOR_16BIT, VNC_COLOR_24BIT */
    int  display_mode;      /* VNC_DISP_WINDOW or VNC_DISP_SCREEN */
    int  scale;             /* 0 (Auto), 1, 2, 4, or 8 */
    int  dither;            /* 1 = 2x2 Bayer dither on planar screens */
    int  view_only;         /* 1 = do not send mouse/keyboard input */
    int  shared;            /* 1 = allow shared VNC sessions */
    int  raw_only;          /* 1 = advertise Raw + CopyRect only */
    int  mid_pan;           /* 1 = middle mouse button drags local viewport */

    /* Custom Screen mode parameters chosen via ASL ScreenMode requester */
    unsigned long screen_mode_id; /* 0xFFFFFFFFUL (INVALID_ID) = not chosen yet */
    int  screen_width;
    int  screen_height;
    int  screen_depth;
    int  screen_overscan;
    int  screen_autoscroll;
} VncConfig;

/* Initialize config with lightweight Amiga & macOS-friendly defaults */
void config_init_defaults(VncConfig *cfg);

/* Choose effective integer scale (1, 2, 4, 8) for a remote resolution & target screen */
int  config_choose_scale(int requested_scale, int remote_w, int remote_h);
int  config_choose_scale_for_screen(int requested_scale, int remote_w, int remote_h,
                                    int scr_w, int scr_h);

/* Parse "host", "host:display" (0-99 -> 5900+N, >=100 -> port), or "host::port" */
int  config_parse_host_spec(const char *spec, char *out_host, size_t host_sz, int *inout_port);

/* Also accepts optional "user@host[:disp|::port]" and populates cfg->username/host/port */
int  config_parse_target(const char *spec, VncConfig *cfg);

/* Load / save simple key=value preferences file (PROGDIR:AmiVNC.cfg or ENV:AmiVNC.cfg) */
int  config_load_prefs(VncConfig *cfg, const char *path);
int  config_save_prefs(const VncConfig *cfg, const char *path);

#endif /* AMIVNC_H */
