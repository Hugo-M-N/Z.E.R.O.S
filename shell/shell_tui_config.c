/*
 * shell_tui_config.c — Parser de configuración del TUI
 *
 * Formato simple: key = value
 * Rutas de búsqueda:
 *   1. ./tui.conf (directorio actual)
 *   2. ~/.zeros/tui.conf (home del usuario)
 *   3. /etc/zeros/tui.conf (config del sistema)
 */

#include "shell_tui.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

/* ── Defaults ────────────────────────────────────────────── */

void tui_config_default(tui_config_t *cfg) {
    cfg->mode            = TUI_MODE_SHELL;
    cfg->status_level    = STATUS_MINIMAL;
    cfg->sidebar_width   = 25;
    cfg->sidebar_on      = 0;
    cfg->color_bg        = 0;   /* negro */
    cfg->color_fg        = 7;   /* blanco */
    cfg->color_accent    = 3;   /* amarillo */
    cfg->color_error     = 1;   /* rojo */
    cfg->color_success   = 2;   /* verde */
    cfg->color_warning   = 3;   /* amarillo */
    cfg->input_height    = 1;
    cfg->keybar_on       = 1;
}

/* ── Helpers ─────────────────────────────────────────────── */

static char *strip(char *s) {
    while (isspace((unsigned char)*s)) s++;
    char *end = s + strlen(s);
    while (end > s && isspace((unsigned char)*(end - 1))) end--;
    *end = '\0';
    return s;
}

static int parse_mode(const char *val) {
    if (strcmp(val, "shell") == 0)   return TUI_MODE_SHELL;
    if (strcmp(val, "split") == 0)   return TUI_MODE_SPLIT;
    if (strcmp(val, "retro") == 0)   return TUI_MODE_RETRO;
    if (strcmp(val, "monitor") == 0) return TUI_MODE_MONITOR;
    return -1;
}

static int parse_status(const char *val) {
    if (strcmp(val, "minimal") == 0)    return STATUS_MINIMAL;
    if (strcmp(val, "detailed") == 0)   return STATUS_DETAILED;
    if (strcmp(val, "industrial") == 0) return STATUS_INDUSTRIAL;
    return -1;
}

static int parse_bool(const char *val) {
    return (strcmp(val, "on") == 0 || strcmp(val, "1") == 0 ||
            strcmp(val, "true") == 0 || strcmp(val, "yes") == 0);
}

/* ── Parser ──────────────────────────────────────────────── */

static void parse_line(tui_config_t *cfg, const char *line) {
    char buf[256];
    strncpy(buf, line, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';

    char *eq = strchr(buf, '=');
    if (!eq) return;

    *eq = '\0';
    char *key = strip(buf);
    char *val = strip(eq + 1);

    /* Ignorar comentarios */
    if (key[0] == '#' || key[0] == '\0') return;

    if (strcmp(key, "mode") == 0) {
        int m = parse_mode(val);
        if (m >= 0) cfg->mode = (tui_mode_t)m;
    } else if (strcmp(key, "status_detail") == 0) {
        int s = parse_status(val);
        if (s >= 0) cfg->status_level = (tui_status_level_t)s;
    } else if (strcmp(key, "sidebar_width") == 0) {
        cfg->sidebar_width = atoi(val);
    } else if (strcmp(key, "sidebar") == 0) {
        cfg->sidebar_on = parse_bool(val);
    } else if (strcmp(key, "keybar") == 0) {
        cfg->keybar_on = parse_bool(val);
    } else if (strcmp(key, "color_bg") == 0) {
        cfg->color_bg = atoi(val);
    } else if (strcmp(key, "color_fg") == 0) {
        cfg->color_fg = atoi(val);
    } else if (strcmp(key, "color_accent") == 0) {
        cfg->color_accent = atoi(val);
    }
}

/* ── API pública ─────────────────────────────────────────── */

int tui_config_load(tui_config_t *cfg, const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;

    char line[256];
    while (fgets(line, sizeof(line), f))
        parse_line(cfg, line);

    fclose(f);
    return 0;
}

int tui_config_save(const tui_config_t *cfg, const char *path) {
    FILE *f = fopen(path, "w");
    if (!f) return -1;

    fprintf(f, "# Z.E.R.O.S TUI Configuration\n");
    fprintf(f, "# Edit this file or use F4 to toggle settings in the TUI\n\n");
    fprintf(f, "mode = %s\n", tui_mode_name(cfg->mode));
    fprintf(f, "status_detail = %s\n",
            cfg->status_level == STATUS_MINIMAL ? "minimal" :
            cfg->status_level == STATUS_DETAILED ? "detailed" : "industrial");
    fprintf(f, "sidebar = %s\n", cfg->sidebar_on ? "on" : "off");
    fprintf(f, "sidebar_width = %d\n", cfg->sidebar_width);
    fprintf(f, "keybar = %s\n", cfg->keybar_on ? "on" : "off");
    fprintf(f, "color_bg = %d\n", cfg->color_bg);
    fprintf(f, "color_fg = %d\n", cfg->color_fg);
    fprintf(f, "color_accent = %d\n", cfg->color_accent);

    fclose(f);
    return 0;
}
