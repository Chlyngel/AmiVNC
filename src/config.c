#include "amivnc.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void config_init_defaults(VncConfig *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    snprintf(cfg->host, sizeof(cfg->host), "192.168.1.216");
    cfg->port         = 5900;
    cfg->color_mode   = VNC_COLOR_8BIT;
    cfg->display_mode = VNC_DISP_WINDOW;
    cfg->scale        = VNC_SCALE_AUTO;
    cfg->dither       = 1;
    cfg->view_only    = 0;
    cfg->shared       = 1;
    cfg->raw_only     = 0;
    cfg->mid_pan      = 0;

    cfg->screen_mode_id    = 0xFFFFFFFFUL;
    cfg->screen_width      = 0;
    cfg->screen_height     = 0;
    cfg->screen_depth      = 0;
    cfg->screen_overscan   = 1; /* OSCAN_TEXT */
    cfg->screen_autoscroll = 1;
}

int config_choose_scale_for_screen(int requested_scale, int remote_w, int remote_h,
                                   int scr_w, int scr_h) {
    int max_w = (scr_w > 1024) ? scr_w : 1024;
    int max_h = (scr_h > 768)  ? scr_h : 768;

    if (requested_scale == 1 || requested_scale == 2 ||
        requested_scale == 4 || requested_scale == 8) {
        return requested_scale;
    }
    if (scr_w > 0 && scr_h > 0) {
        max_w = scr_w;
        max_h = scr_h;
    }
    if (remote_w <= max_w && remote_h <= max_h) return 1;
    if (remote_w <= max_w * 2 && remote_h <= max_h * 2) return 2;
    if (remote_w <= max_w * 4 && remote_h <= max_h * 4) return 4;
    return 8;
}

int config_choose_scale(int requested_scale, int remote_w, int remote_h) {
    return config_choose_scale_for_screen(requested_scale, remote_w, remote_h, 1024, 768);
}

int config_parse_host_spec(const char *spec, char *out_host, size_t host_sz, int *inout_port) {
    const char *colon;
    size_t hlen;

    if (!spec || !*spec || !out_host || host_sz == 0) return -1;

    while (*spec && isspace((unsigned char)*spec)) spec++;
    if (!*spec) return -1;

    /* Also support user@host[:port] convenience syntax! */
    colon = strchr(spec, ':');
    if (!colon) {
        snprintf(out_host, host_sz, "%s", spec);
    } else {
        hlen = (size_t)(colon - spec);
        if (hlen == 0) return -1;
        if (hlen >= host_sz) hlen = host_sz - 1;
        memcpy(out_host, spec, hlen);
        out_host[hlen] = '\0';

        if (colon[1] == ':') {
            int p = atoi(colon + 2);
            if (p <= 0 || p > 65535) return -1;
            if (inout_port) *inout_port = p;
        } else if (colon[1] != '\0') {
            char *endp = NULL;
            long val = strtol(colon + 1, &endp, 10);
            if (endp == colon + 1 || val < 0 || val > 65535) return -1;
            if (inout_port) {
                *inout_port = (val < 100) ? (int)(5900 + val) : (int)val;
            }
        }
    }

    hlen = strlen(out_host);
    while (hlen > 0 && isspace((unsigned char)out_host[hlen - 1])) {
        out_host[--hlen] = '\0';
    }
    return hlen > 0 ? 0 : -1;
}

int config_parse_target(const char *spec, VncConfig *cfg) {
    const char *at;
    if (!spec || !cfg) return -1;
    while (*spec && isspace((unsigned char)*spec)) spec++;
    at = strrchr(spec, '@');
    if (at && at > spec && at[1] != '\0') {
        size_t ulen = (size_t)(at - spec);
        if (ulen >= sizeof(cfg->username)) ulen = sizeof(cfg->username) - 1;
        memcpy(cfg->username, spec, ulen);
        cfg->username[ulen] = '\0';
        return config_parse_host_spec(at + 1, cfg->host, sizeof(cfg->host), &cfg->port);
    }
    return config_parse_host_spec(spec, cfg->host, sizeof(cfg->host), &cfg->port);
}

static void trim_inplace(char *s) {
    char *p = s;
    size_t len;
    while (*p && isspace((unsigned char)*p)) p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    len = strlen(s);
    while (len > 0 && (s[len - 1] == '\r' || s[len - 1] == '\n' ||
                       isspace((unsigned char)s[len - 1]))) {
        s[--len] = '\0';
    }
}

static int parse_bool(const char *v) {
    if (!v) return 0;
    if (v[0] == '1' || v[0] == 'y' || v[0] == 'Y' ||
        v[0] == 't' || v[0] == 'T') return 1;
    if ((v[0] == 'o' || v[0] == 'O') && (v[1] == 'n' || v[1] == 'N')) return 1;
    return 0;
}

int config_load_prefs(VncConfig *cfg, const char *path) {
    FILE *fp;
    char line[256];

    if (!cfg || !path) return -1;
    fp = fopen(path, "r");
    if (!fp) return -1;

    while (fgets(line, sizeof(line), fp)) {
        char *eq;
        char *key;
        char *val;
        trim_inplace(line);
        if (line[0] == '\0' || line[0] == '#' || line[0] == ';') continue;
        eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        key = line;
        val = eq + 1;
        trim_inplace(key);
        trim_inplace(val);

        if (strcmp(key, "host") == 0) {
            snprintf(cfg->host, sizeof(cfg->host), "%s", val);
        } else if (strcmp(key, "port") == 0) {
            int p = atoi(val);
            if (p > 0 && p <= 65535) cfg->port = p;
        } else if (strcmp(key, "username") == 0) {
            snprintf(cfg->username, sizeof(cfg->username), "%s", val);
        } else if (strcmp(key, "pubscreen") == 0) {
            snprintf(cfg->pubscreen, sizeof(cfg->pubscreen), "%s", val);
        } else if (strcmp(key, "color_mode") == 0) {
            int cm = atoi(val);
            if (cm == 24 || cm == VNC_COLOR_24BIT) cfg->color_mode = VNC_COLOR_24BIT;
            else if (cm == 16 || cm == VNC_COLOR_16BIT) cfg->color_mode = VNC_COLOR_16BIT;
            else cfg->color_mode = VNC_COLOR_8BIT;
        } else if (strcmp(key, "display_mode") == 0) {
            cfg->display_mode = (atoi(val) == 1 || strcmp(val, "screen") == 0)
                                ? VNC_DISP_SCREEN : VNC_DISP_WINDOW;
        } else if (strcmp(key, "scale") == 0) {
            int s = atoi(val);
            if (s == 0 || s == 1 || s == 2 || s == 4 || s == 8) cfg->scale = s;
        } else if (strcmp(key, "dither") == 0) {
            cfg->dither = parse_bool(val);
        } else if (strcmp(key, "view_only") == 0) {
            cfg->view_only = parse_bool(val);
        } else if (strcmp(key, "shared") == 0) {
            cfg->shared = parse_bool(val);
        } else if (strcmp(key, "mid_pan") == 0) {
            cfg->mid_pan = parse_bool(val);
        } else if (strcmp(key, "screen_mode_id") == 0) {
            cfg->screen_mode_id = strtoul(val, NULL, 0);
        } else if (strcmp(key, "screen_width") == 0) {
            cfg->screen_width = atoi(val);
        } else if (strcmp(key, "screen_height") == 0) {
            cfg->screen_height = atoi(val);
        } else if (strcmp(key, "screen_depth") == 0) {
            cfg->screen_depth = atoi(val);
        } else if (strcmp(key, "screen_overscan") == 0) {
            cfg->screen_overscan = atoi(val);
        } else if (strcmp(key, "screen_autoscroll") == 0) {
            cfg->screen_autoscroll = parse_bool(val);
        }
    }

    fclose(fp);
    return 0;
}

int config_save_prefs(const VncConfig *cfg, const char *path) {
    FILE *fp;
    if (!cfg || !path) return -1;
    fp = fopen(path, "w");
    if (!fp) return -1;

    fprintf(fp, "# AmiVNC Preferences\n");
    fprintf(fp, "host=%s\n", cfg->host);
    fprintf(fp, "port=%d\n", cfg->port);
    if (cfg->username[0]) {
        fprintf(fp, "username=%s\n", cfg->username);
    }
    if (cfg->pubscreen[0]) {
        fprintf(fp, "pubscreen=%s\n", cfg->pubscreen);
    }
    fprintf(fp, "color_mode=%d\n", cfg->color_mode);
    fprintf(fp, "display_mode=%d\n", cfg->display_mode);
    fprintf(fp, "scale=%d\n", cfg->scale);
    fprintf(fp, "dither=%d\n", cfg->dither ? 1 : 0);
    fprintf(fp, "view_only=%d\n", cfg->view_only ? 1 : 0);
    fprintf(fp, "shared=%d\n", cfg->shared ? 1 : 0);
    fprintf(fp, "mid_pan=%d\n", cfg->mid_pan ? 1 : 0);
    if (cfg->screen_mode_id != 0xFFFFFFFFUL) {
        fprintf(fp, "screen_mode_id=0x%08lx\n", cfg->screen_mode_id);
        fprintf(fp, "screen_width=%d\n", cfg->screen_width);
        fprintf(fp, "screen_height=%d\n", cfg->screen_height);
        fprintf(fp, "screen_depth=%d\n", cfg->screen_depth);
        fprintf(fp, "screen_overscan=%d\n", cfg->screen_overscan);
        fprintf(fp, "screen_autoscroll=%d\n", cfg->screen_autoscroll ? 1 : 0);
    }

    fclose(fp);
    return 0;
}
