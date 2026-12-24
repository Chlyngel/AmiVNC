#ifndef AMIVNC_GUI_H
#define AMIVNC_GUI_H

#include "amivnc.h"

struct Screen;
struct Window;

/*
 * Open the GadTools Workbench Connection Launcher GUI.
 */
int gui_launcher_run(VncConfig *cfg);

/*
 * Open the AmigaOS ASL ScreenMode Requester listing ALL Workbench-compatible
 * screen modes (native OCS/ECS/AGA + 8/15/16/24/32-bit Picasso96/CyberGraphX RTG).
 * Populates cfg->screen_mode_id, screen_width, screen_height, screen_depth,
 * screen_overscan, and screen_autoscroll.
 * Returns 1 if user picked a screen mode, 0 if cancelled.
 */
int gui_pick_screen_mode(struct Window *parent_win, struct Screen *scr, VncConfig *cfg);

/*
 * Modal GadTools credentials prompt window.
 */
int gui_prompt_credentials(struct Screen *scr, const char *host,
                           int allow_user, int require_user,
                           char *user_buf, size_t user_sz,
                           char *pw_buf, size_t pw_sz);

#endif /* AMIVNC_GUI_H */
