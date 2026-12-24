#ifndef AMIVNC_GUI_H
#define AMIVNC_GUI_H

#include "amivnc.h"

struct Screen;

/*
 * Open the GadTools Workbench Connection Launcher GUI.
 * Loops connecting to servers whenever user clicks Connect and later chooses
 * "Disconnect..." from the session menu, until user clicks Quit.
 */
int gui_launcher_run(VncConfig *cfg);

/*
 * Modal GadTools credentials prompt window:
 *   - When allow_user == 1 (macOS Screen Sharing / ARD Type 30), prompts for
 *     both Mac Username and Password.
 *   - When allow_user == 0 (standard VNC Type 2), prompts for Password only.
 * Returns 1 if user clicked OK, 0 if Cancelled.
 */
int gui_prompt_credentials(struct Screen *scr, const char *host,
                           int allow_user, int require_user,
                           char *user_buf, size_t user_sz,
                           char *pw_buf, size_t pw_sz);

#endif /* AMIVNC_GUI_H */
