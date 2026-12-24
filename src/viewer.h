#ifndef AMIVNC_VIEWER_H
#define AMIVNC_VIEWER_H

#include "amivnc.h"

/*
 * Connect to the configured VNC server, open the Intuition viewer window
 * (on Workbench/public screen or custom screen), and run the WaitSelect
 * event loop until disconnect, quit, or error.
 *
 * Returns VNC_RUN_QUIT, VNC_RUN_DISCONNECT, or VNC_RUN_ERROR.
 */
int viewer_run_session(VncConfig *cfg, int launched_from_gui);

/* Show a standard Intuition EasyRequest dialog (safe even when no custom window is open) */
void viewer_show_message(const char *title, const char *body, const char *gadgets);

#endif /* AMIVNC_VIEWER_H */
