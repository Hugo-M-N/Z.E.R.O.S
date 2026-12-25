/*
 * shell_tui_status.c — Barra de estado del TUI
 *
 * Renderiza la barra superior con información del sistema.
 * Niveles: minimal, detailed, industrial.
 */

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "shell_tui.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/statvfs.h>
#include <unistd.h>

/* ── Utilidades ──────────────────────────────────────────── */

static void get_disk_free(char *buf, size_t len, const char *path) {
    /* Con disco ZEROS: el superbloque (vfs_df) es la verdad;
     * statvfs(".") en el FUSE daría el disco del host. */
    uint64_t o[4];
    if (g_vfs && !g_vfs->is_host && vfs_df(g_vfs, o) == 0) {
        uint64_t free_bytes = o[2] * o[0];
        if (free_bytes >= 1024 * 1024 * 1024)
            snprintf(buf, len, "%.1fGB", (double)free_bytes / (1024*1024*1024));
        else if (free_bytes >= 1024 * 1024)
            snprintf(buf, len, "%.1fMB", (double)free_bytes / (1024*1024));
        else
            snprintf(buf, len, "%.1fKB", (double)free_bytes / 1024);
        return;
    }
    struct statvfs st;
    if (statvfs(path, &st) == 0) {
        uint64_t free_bytes = st.f_bavail * st.f_frsize;
        if (free_bytes >= 1024 * 1024 * 1024)
            snprintf(buf, len, "%.1fGB", (double)free_bytes / (1024*1024*1024));
        else if (free_bytes >= 1024 * 1024)
            snprintf(buf, len, "%.1fMB", (double)free_bytes / (1024*1024));
        else
            snprintf(buf, len, "%.1fKB", (double)free_bytes / 1024);
    } else {
        snprintf(buf, len, "?");
    }
}

static void get_time_str(char *buf, size_t len) {
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    strftime(buf, len, "%H:%M:%S", t);
}

static const char *get_cwd_short(void) {
    static char cwd[128];
    if (getcwd(cwd, sizeof(cwd))) {
        /* Abreviar home como ~ */
        const char *home = getenv("HOME");
        if (home && strncmp(cwd, home, strlen(home)) == 0) {
            static char short_cwd[128];
            snprintf(short_cwd, sizeof(short_cwd), "~%s", cwd + strlen(home));
            return short_cwd;
        }
        return cwd;
    }
    return "/";
}

/* ── Render por nivel ────────────────────────────────────── */

static void render_minimal(WINDOW *win, int cols) {
    char disk_free[32];
    get_disk_free(disk_free, sizeof(disk_free), ".");

    /* Formato: Z.E.R.O.S │ /cwd │ 7.2MB libre */
    wattron(win, A_BOLD | COLOR_PAIR(tui_color_pair(0, 3)));
    mvwprintw(win, 0, 0, " Z.E.R.O.S ");
    wattroff(win, A_BOLD | COLOR_PAIR(tui_color_pair(0, 3)));

    wprintw(win, " ");

    wattron(win, COLOR_PAIR(tui_color_pair(7, 0)));
    wprintw(win, "%s", get_cwd_short());
    wattroff(win, COLOR_PAIR(tui_color_pair(7, 0)));

    wprintw(win, " │ ");

    wattron(win, COLOR_PAIR(tui_color_pair(6, 0)));
    wprintw(win, "%s libre", disk_free);
    wattroff(win, COLOR_PAIR(tui_color_pair(6, 0)));

    /* Rellenar resto de la barra */
    int cur_x = getcurx(win) + 1;
    if (cur_x < cols) {
        wattron(win, COLOR_PAIR(tui_color_pair(8, 0)));
        for (int i = cur_x; i < cols; i++)
            waddch(win, ACS_HLINE);
        wattroff(win, COLOR_PAIR(tui_color_pair(8, 0)));
    }
}

static void render_detailed(WINDOW *win, int cols) {
    char disk_free[32], time_str[16];
    get_disk_free(disk_free, sizeof(disk_free), ".");
    get_time_str(time_str, sizeof(time_str));

    /* Z.E.R.O.S │ /cwd │ 7.2MB libre │ 14:32:05 │ PID 1 │ 0:02:15 */
    wattron(win, A_BOLD | COLOR_PAIR(tui_color_pair(0, 3)));
    mvwprintw(win, 0, 0, " Z.E.R.O.S ");
    wattroff(win, A_BOLD | COLOR_PAIR(tui_color_pair(0, 3)));

    wprintw(win, " ");
    wattron(win, COLOR_PAIR(tui_color_pair(7, 0)));
    wprintw(win, "%s", get_cwd_short());
    wattroff(win, COLOR_PAIR(tui_color_pair(7, 0)));

    wprintw(win, " │ ");
    wattron(win, COLOR_PAIR(tui_color_pair(6, 0)));
    wprintw(win, "%s libre", disk_free);
    wattroff(win, COLOR_PAIR(tui_color_pair(6, 0)));

    wprintw(win, " │ ");
    wattron(win, COLOR_PAIR(tui_color_pair(5, 0)));
    wprintw(win, "%s", time_str);
    wattroff(win, COLOR_PAIR(tui_color_pair(5, 0)));

    /* Rellenar */
    int cur_x = getcurx(win) + 1;
    if (cur_x < cols) {
        wattron(win, COLOR_PAIR(tui_color_pair(8, 0)));
        for (int i = cur_x; i < cols; i++)
            waddch(win, ACS_HLINE);
        wattroff(win, COLOR_PAIR(tui_color_pair(8, 0)));
    }
}

static void render_industrial(WINDOW *win, int cols) {
    /* Igual que detailed + indicadores de sistema */
    render_detailed(win, cols);
    /* TODO: indicadores AI dock, dispositivos, alertas */
}

/* ── API pública ─────────────────────────────────────────── */

void tui_status_render(tui_state_t *st) {
    if (!st->win_status) return;

    werase(st->win_status);

    switch (st->config.status_level) {
        case STATUS_MINIMAL:   render_minimal(st->win_status, st->cols); break;
        case STATUS_DETAILED:  render_detailed(st->win_status, st->cols); break;
        case STATUS_INDUSTRIAL: render_industrial(st->win_status, st->cols); break;
    }

    wrefresh(st->win_status);
}
