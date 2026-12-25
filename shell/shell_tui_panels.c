/*
 * shell_tui_panels.c — Sistema de paneles del TUI
 *
 * Paneles: sidebar (archivos + comandos), notificaciones.
 * Cada panel tiene su propio buffer scrollable.
 */

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "shell_tui.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* ── Panel API ───────────────────────────────────────────── */

void tui_panel_init(tui_panel_t *p, tui_panel_id_t id, tui_panel_pos_t pos,
                    int size, const char *title) {
    memset(p, 0, sizeof(*p));
    p->id = id;
    p->pos = pos;
    p->title = title;
    p->visible = 0;
    p->focused = 0;

    switch (pos) {
        case PANEL_POS_LEFT:
        case PANEL_POS_RIGHT:
            p->width = size;
            p->height = 0;  /* se calcula en render */
            break;
        case PANEL_POS_TOP:
        case PANEL_POS_BOTTOM:
            p->height = size;
            p->width = 0;
            break;
    }

    p->lines = calloc(TUI_SCROLLBACK, sizeof(char *));
    p->line_count = 0;
    p->scroll_top = 0;
    p->scroll_max = TUI_SCROLLBACK;
}

void tui_panel_free(tui_panel_t *p) {
    if (p->lines) {
        for (int i = 0; i < p->line_count; i++)
            free(p->lines[i]);
        free(p->lines);
    }
    if (p->win) delwin(p->win);
    memset(p, 0, sizeof(*p));
}

void tui_panel_add_line(tui_panel_t *p, const char *line) {
    if (!p->lines || !line) return;

    /* Buffer circular */
    if (p->line_count >= p->scroll_max) {
        free(p->lines[0]);
        memmove(p->lines, p->lines + 1, (p->scroll_max - 1) * sizeof(char *));
        p->line_count = p->scroll_max - 1;
    }

    p->lines[p->line_count] = strdup(line);
    if (p->lines[p->line_count])
        p->line_count++;
}

void tui_panel_clear(tui_panel_t *p) {
    if (!p->lines) return;
    for (int i = 0; i < p->line_count; i++)
        free(p->lines[i]);
    p->line_count = 0;
    p->scroll_top = 0;
}

void tui_panel_render(tui_panel_t *p) {
    if (!p->visible || !p->win) return;

    int w = getmaxx(p->win);
    int h = getmaxy(p->win);

    /* Borde y título */
    wattron(p->win, COLOR_PAIR(tui_color_pair(8, 0)));
    box(p->win, 0, 0);
    wattroff(p->win, COLOR_PAIR(tui_color_pair(8, 0)));

    if (p->title) {
        wattron(p->win, A_BOLD | COLOR_PAIR(tui_color_pair(3, 0)));
        mvwprintw(p->win, 0, 2, " %s ", p->title);
        wattroff(p->win, A_BOLD | COLOR_PAIR(tui_color_pair(3, 0)));
    }

    /* Líneas de contenido */
    int max_lines = h - 2;  /* -2 por bordes */
    int start = p->line_count - max_lines;
    if (start < 0) start = 0;

    for (int i = 0; i < max_lines && (start + i) < p->line_count; i++) {
        const char *line = p->lines[start + i];
        if (!line) continue;

        /* Truncar si es más largo que el panel */
        int max_w = w - 2;
        if ((int)strlen(line) > max_w) {
            mvwprintw(p->win, i + 1, 1, "%.*s", max_w, line);
        } else {
            mvwprintw(p->win, i + 1, 1, "%s", line);
        }
    }

    wrefresh(p->win);
}

/* ── Sidebar population ──────────────────────────────────── */

static int sb_add_cb(const char *name, void *u) {
    tui_panel_add_line((tui_panel_t *)u, name);
    return 0;
}

void tui_sidebar_populate_files(tui_panel_t *p, const char *path) {
    tui_panel_clear(p);
    /* Vía VFS: funciona en modo host Y dentro de la VM (en el initramfs
     * no hay binario ls — la versión con popen dejaba el panel vacío). */
    if (g_vfs)
        vfs_readdir(g_vfs, (path && path[0]) ? path : ".", sb_add_cb, p);
}

void tui_sidebar_populate_commands(tui_panel_t *p) {
    tui_panel_clear(p);

    /* Comandos frecuentes de la shell */
    static const char *cmds[] = {
        "ls", "cd", "cat", "mkdir", "touch",
        "write", "rm", "stat", "edit", "cc",
        "help", "clear", "exit", "learn", "ai",
        NULL
    };

    for (int i = 0; cmds[i]; i++) {
        char buf[64];
        snprintf(buf, sizeof(buf), "> %s", cmds[i]);
        tui_panel_add_line(p, buf);
    }
}

/* ── Notifications ───────────────────────────────────────── */

void tui_notif_add(tui_state_t *st, tui_notif_type_t type, const char *text) {
    if (st->notif_count >= TUI_MAX_NOTIF) {
        /* Desplazar: borrar la más vieja */
        memmove(st->notifs, st->notifs + 1,
                (TUI_MAX_NOTIF - 1) * sizeof(tui_notif_t));
        st->notif_count = TUI_MAX_NOTIF - 1;
    }

    tui_notif_t *n = &st->notifs[st->notif_count++];
    n->type = type;
    strncpy(n->text, text, TUI_NOTIF_LEN - 1);
    n->text[TUI_NOTIF_LEN - 1] = '\0';
    n->age = 0;
    n->visible = 1;
}

void tui_notif_tick(tui_state_t *st) {
    for (int i = 0; i < st->notif_count; i++) {
        st->notifs[i].age++;
        /* Auto-ocultar después de 10 segundos (asumiendo ~4fps) */
        if (st->notifs[i].age > 40)
            st->notifs[i].visible = 0;
    }

    /* Limpiar notificaciones invisibles del final */
    while (st->notif_count > 0 && !st->notifs[st->notif_count - 1].visible)
        st->notif_count--;
}

void tui_notif_render(tui_state_t *st) {
    /* Renderizar notificaciones como línea temporal en la parte inferior
     * del terminal, encima de la línea de input */
    if (st->notif_count == 0) return;

    /* Mostrar solo la notificación más reciente */
    tui_notif_t *n = &st->notifs[st->notif_count - 1];
    if (!n->visible) return;

    int color;
    const char *prefix;
    switch (n->type) {
        case NOTIF_INFO:     color = tui_color_pair(7, 0); prefix = "[info]"; break;
        case NOTIF_WARNING:  color = tui_color_pair(3, 0); prefix = "[!]"; break;
        case NOTIF_ERROR:    color = tui_color_pair(1, 0); prefix = "[err]"; break;
        case NOTIF_SUCCESS:  color = tui_color_pair(2, 0); prefix = "[ok]"; break;
        case NOTIF_SYSTEM:   color = tui_color_pair(5, 0); prefix = "[sys]"; break;
        default:             color = tui_color_pair(7, 0); prefix = "[-]"; break;
    }

    /* Dibujar en la zona entre terminal y input */
    int y = st->terminal_y + st->terminal_h;
    attron(COLOR_PAIR(color));
    mvprintw(y, 0, "%-*s", st->cols, "");  /* limpiar línea */
    mvprintw(y, 2, "%s %s", prefix, n->text);
    attroff(COLOR_PAIR(color));
    refresh();
}
