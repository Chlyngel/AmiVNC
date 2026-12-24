#include "amivnc.h"
#include "gfx.h"
#include "gui.h"
#include "net.h"
#include "viewer.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <exec/types.h>
#include <exec/execbase.h>
#include <dos/dos.h>
#include <workbench/startup.h>
#include <workbench/workbench.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/icon.h>

#ifdef AMIVNC_CPU_040
#define AMIVNC_CPU_TAG " [68040]"
#else
#define AMIVNC_CPU_TAG " [68000]"
#endif

/* AmigaOS Version Tag (readable via AmigaShell 'Version AmiVNC') */
const char __attribute__((used)) version_tag[] =
    "\0$VER: " AMIVNC_NAME " " AMIVNC_VERSION " (" AMIVNC_DATE ") Amiga & Mac VNC Viewer" AMIVNC_CPU_TAG;

/* Ensure 32 KB stack under libnix / AmigaOS */
unsigned long __stack = 32768;

struct Library *IconBase = NULL;

static int str_ieq(const char *a, const char *b) {
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static void print_usage(void) {
    printf(AMIVNC_NAME " " AMIVNC_VERSION " (" AMIVNC_DATE ") - Lightweight AmigaOS & Mac VNC Viewer\n\n");
    printf("Usage:\n");
    printf("  AmiVNC                                        Open GadTools Connection GUI\n");
    printf("  AmiVNC [user@]host[:disp|::port] [options]    Connect to Mac or VNC server\n\n");
    printf("Options:\n");
    printf("  USER <name> | -u <name> macOS Screen Sharing username (Apple ARD Type 30)\n");
    printf("  PASSWORD <pw> | -w <pw> macOS or VNC password (prompts if omitted)\n");
    printf("  PORT <n> | -p <n>       TCP port (default 5900; :1 = 5901)\n");
    printf("  SCALE <AUTO|1|2|4|8>    Downscale factor (default AUTO for HD/Retina)\n");
    printf("  8BIT                    Fast 8-bit local RAM (auto 16-bit wire on Mac)\n");
    printf("  16BIT                   16-bit HighColor RGB555 (fast Mac/RTG mode)\n");
    printf("  24BIT | TRUECOLOR       24-bit TrueColor mode (best on RTG screens)\n");
    printf("  SCREEN | FULLSCREEN     Open Custom Screen (prompts with ScreenMode list)\n");
    printf("  MODEID <0xid>           Explicit DisplayID hex for Custom Screen\n");
    printf("  PUBSCREEN <name>        Open window on named public screen\n");
    printf("  DITHER | NODITHER       Enable/disable 2x2 Bayer dither on planar\n");
    printf("  VIEWONLY                Disable sending mouse and keyboard input\n");
    printf("  EXCLUSIVE               Request exclusive VNC session (shared=0)\n");
    printf("  RAWONLY                 Use Raw + CopyRect encodings only (skip ZRLE)\n");
    printf("  HELP | ?                Show this help text\n");
}

static void apply_icon_tooltypes(struct DiskObject *dobj, VncConfig *cfg, int *out_autoconnect) {
    CONST_STRPTR *tts;
    STRPTR v;

    if (!dobj || !dobj->do_ToolTypes) return;
    tts = (CONST_STRPTR *)dobj->do_ToolTypes;

    v = FindToolType(tts, (STRPTR)"HOST");
    if (v && *v) {
        config_parse_target((const char *)v, cfg);
    }
    v = FindToolType(tts, (STRPTR)"USER");
    if (v && *v) {
        snprintf(cfg->username, sizeof(cfg->username), "%s", (const char *)v);
    }
    v = FindToolType(tts, (STRPTR)"PORT");
    if (v && *v) {
        int p = atoi((const char *)v);
        if (p > 0 && p <= 65535) cfg->port = p;
    }
    v = FindToolType(tts, (STRPTR)"PASSWORD");
    if (v && *v) {
        snprintf(cfg->password, sizeof(cfg->password), "%s", (const char *)v);
    }
    v = FindToolType(tts, (STRPTR)"PUBSCREEN");
    if (v && *v) {
        snprintf(cfg->pubscreen, sizeof(cfg->pubscreen), "%s", (const char *)v);
    }
    v = FindToolType(tts, (STRPTR)"SCALE");
    if (v && *v) {
        if (str_ieq((const char *)v, "AUTO")) {
            cfg->scale = VNC_SCALE_AUTO;
        } else {
            int s = atoi((const char *)v);
            if (s == 0 || s == 1 || s == 2 || s == 4 || s == 8) cfg->scale = s;
        }
    }
    v = FindToolType(tts, (STRPTR)"COLOR");
    if (v && *v) {
        if (atoi((const char *)v) == 24 || str_ieq((const char *)v, "TRUECOLOR")) {
            cfg->color_mode = VNC_COLOR_24BIT;
        } else if (atoi((const char *)v) == 16) {
            cfg->color_mode = VNC_COLOR_16BIT;
        } else {
            cfg->color_mode = VNC_COLOR_8BIT;
        }
    }
    v = FindToolType(tts, (STRPTR)"SCREEN");
    if (v && (v[0] == '\0' || str_ieq((const char *)v, "YES") || str_ieq((const char *)v, "ON") || v[0] == '1')) {
        cfg->display_mode = VNC_DISP_SCREEN;
    }
    if (FindToolType(tts, (STRPTR)"FULLSCREEN")) {
        cfg->display_mode = VNC_DISP_SCREEN;
    }
    v = FindToolType(tts, (STRPTR)"MODEID");
    if (v && *v) {
        cfg->screen_mode_id = strtoul((const char *)v, NULL, 0);
    }
    v = FindToolType(tts, (STRPTR)"DITHER");
    if (v) {
        cfg->dither = (str_ieq((const char *)v, "NO") || str_ieq((const char *)v, "OFF") || v[0] == '0') ? 0 : 1;
    }
    if (FindToolType(tts, (STRPTR)"NODITHER")) {
        cfg->dither = 0;
    }
    v = FindToolType(tts, (STRPTR)"VIEWONLY");
    if (v && (v[0] == '\0' || str_ieq((const char *)v, "YES") || str_ieq((const char *)v, "ON") || v[0] == '1')) {
        cfg->view_only = 1;
    }
    v = FindToolType(tts, (STRPTR)"SHARED");
    if (v && (str_ieq((const char *)v, "NO") || str_ieq((const char *)v, "OFF") || v[0] == '0')) {
        cfg->shared = 0;
    }
    if (FindToolType(tts, (STRPTR)"AUTOCONNECT") && out_autoconnect) {
        *out_autoconnect = 1;
    }
}

static void load_wb_startup(struct WBStartup *wb, VncConfig *cfg, int *out_autoconnect) {
    int idx;
    if (!wb || wb->sm_NumArgs < 1) return;

    IconBase = OpenLibrary((STRPTR)"icon.library", 36);
    if (!IconBase) return;

    for (idx = 0; idx < (int)wb->sm_NumArgs && idx < 2; idx++) {
        if (wb->sm_ArgList[idx].wa_Name && wb->sm_ArgList[idx].wa_Lock) {
            BPTR old_dir = CurrentDir(wb->sm_ArgList[idx].wa_Lock);
            struct DiskObject *dobj = GetDiskObject((STRPTR)wb->sm_ArgList[idx].wa_Name);
            if (dobj) {
                apply_icon_tooltypes(dobj, cfg, out_autoconnect);
                FreeDiskObject(dobj);
            }
            CurrentDir(old_dir);
        }
    }

    CloseLibrary(IconBase);
    IconBase = NULL;
}

int main(int argc, char **argv) {
    VncConfig cfg;
    int i;
    int have_host = 0;
    int open_gui  = 0;

    (void)version_tag;

#ifdef AMIVNC_CPU_040
    /* Prevent Illegal Instruction Guru on 68000/68010 if user launches AmiVNC.040 */
    if (!(((struct ExecBase *)SysBase)->AttnFlags & AFF_68020)) {
        const char *msg = "AmiVNC.040 requires a 68020/030/040/060 CPU.\n"
                          "Please run AmiVNC (68000 version) instead.";
        char err_tmp[128];
        if (argc == 0 && gfx_open_libs(err_tmp, sizeof(err_tmp)) == 0) {
            viewer_show_message("AmiVNC.040 CPU Check", msg, "OK");
            gfx_close_libs();
        } else {
            printf("%s\n", msg);
        }
        return 20;
    }
#endif

    config_init_defaults(&cfg);

    if (config_load_prefs(&cfg, "ENV:AmiVNC.cfg") != 0) {
        config_load_prefs(&cfg, "PROGDIR:AmiVNC.cfg");
    }

    if (argc == 0) {
        int autoconnect = 0;
        load_wb_startup((struct WBStartup *)argv, &cfg, &autoconnect);
        if (autoconnect && cfg.host[0]) {
            int rc = viewer_run_session(&cfg, 1);
            if (rc == VNC_RUN_DISCONNECT) {
                return gui_launcher_run(&cfg);
            }
            net_global_cleanup();
            gfx_close_libs();
            return (rc == VNC_RUN_ERROR) ? 10 : 0;
        }
        return gui_launcher_run(&cfg);
    }

    if (argc == 1) {
        return gui_launcher_run(&cfg);
    }

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "?") == 0 || str_ieq(a, "HELP") ||
            strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0) {
            print_usage();
            return 0;
        } else if (str_ieq(a, "GUI")) {
            open_gui = 1;
        } else if ((str_ieq(a, "USER") || str_ieq(a, "USERNAME") || strcmp(a, "-u") == 0) && i + 1 < argc) {
            snprintf(cfg.username, sizeof(cfg.username), "%s", argv[++i]);
        } else if ((str_ieq(a, "PORT") || strcmp(a, "-p") == 0) && i + 1 < argc) {
            int p = atoi(argv[++i]);
            if (p <= 0 || p > 65535) {
                printf("Invalid port: %s\n", argv[i]);
                return 10;
            }
            cfg.port = p;
        } else if ((str_ieq(a, "PASSWORD") || str_ieq(a, "PASS") || strcmp(a, "-w") == 0) && i + 1 < argc) {
            snprintf(cfg.password, sizeof(cfg.password), "%s", argv[++i]);
        } else if ((str_ieq(a, "SCALE") || strcmp(a, "-s") == 0) && i + 1 < argc) {
            const char *sv = argv[++i];
            if (str_ieq(sv, "AUTO")) {
                cfg.scale = VNC_SCALE_AUTO;
            } else {
                int s = atoi(sv);
                if (s != 0 && s != 1 && s != 2 && s != 4 && s != 8) {
                    printf("Invalid scale '%s' (expected AUTO, 1, 2, 4, or 8)\n", sv);
                    return 10;
                }
                cfg.scale = s;
            }
        } else if (str_ieq(a, "PUBSCREEN") && i + 1 < argc) {
            snprintf(cfg.pubscreen, sizeof(cfg.pubscreen), "%s", argv[++i]);
        } else if (str_ieq(a, "8BIT")) {
            cfg.color_mode = VNC_COLOR_8BIT;
        } else if (str_ieq(a, "16BIT")) {
            cfg.color_mode = VNC_COLOR_16BIT;
        } else if (str_ieq(a, "24BIT") || str_ieq(a, "TRUECOLOR")) {
            cfg.color_mode = VNC_COLOR_24BIT;
        } else if (str_ieq(a, "SCREEN") || str_ieq(a, "FULLSCREEN")) {
            cfg.display_mode = VNC_DISP_SCREEN;
        } else if (str_ieq(a, "MODEID") && i + 1 < argc) {
            cfg.screen_mode_id = strtoul(argv[++i], NULL, 0);
            cfg.display_mode   = VNC_DISP_SCREEN;
        } else if (str_ieq(a, "WINDOW")) {
            cfg.display_mode = VNC_DISP_WINDOW;
        } else if (str_ieq(a, "DITHER")) {
            cfg.dither = 1;
        } else if (str_ieq(a, "NODITHER")) {
            cfg.dither = 0;
        } else if (str_ieq(a, "VIEWONLY")) {
            cfg.view_only = 1;
        } else if (str_ieq(a, "EXCLUSIVE")) {
            cfg.shared = 0;
        } else if (str_ieq(a, "SHARED")) {
            cfg.shared = 1;
        } else if (str_ieq(a, "RAWONLY")) {
            cfg.raw_only = 1;
        } else if (!have_host && a[0] != '-') {
            if (config_parse_target(a, &cfg) != 0) {
                printf("Invalid host specification: %s\n", a);
                return 10;
            }
            have_host = 1;
        } else {
            printf("Unknown argument: %s\n\n", a);
            print_usage();
            return 10;
        }
    }

    if (open_gui || !have_host) {
        return gui_launcher_run(&cfg);
    }

    {
        int rc = viewer_run_session(&cfg, 0);
        net_global_cleanup();
        gfx_close_libs();
        return (rc == VNC_RUN_ERROR) ? 10 : 0;
    }
}
