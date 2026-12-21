/*
 * shell_tui.h — TUI (Text User Interface) para Z.E.R.O.S Shell
 *
 * Sistema modular de paneles con ncurses.
 * El REPL core (shell_repl) no cambia — el TUI solo provee
 * una interfaz gráfica encima.
 *
 * Layout base:
 *   ┌────────────────────────────────────────┐
 *   │ Status bar (configurable)              │
 *   ├──────────────────┬─────────────────────┤
 *   │ Sidebar (opt.)   │ Terminal scrollback │
 *   │ archivos/comandos│ + input line        │
 *   └──────────────────┴─────────────────────┘
 *   Keybar
 */

#ifndef SHELL_TUI_H
#define SHELL_TUI_H

#include <stdint.h>
#include <ncurses.h>
#include "shell.h"

/* ── Constantes ──────────────────────────────────────────── */

#define TUI_MAX_PANELS      8
#define TUI_MAX_NOTIF       16
#define TUI_NOTIF_LEN       128
#define TUI_INPUT_MAX       1024
#define TUI_CONFIG_PATH_LEN 256
#define TUI_SCROLLBACK      500   /* líneas de historial en el panel */

/* ── Modos TUI ───────────────────────────────────────────── */

typedef enum {
    TUI_MODE_SHELL,     /* Shell limpia + status bar */
    TUI_MODE_SPLIT,     /* Shell + sidebar archivos */
    TUI_MODE_RETRO,     /* Estilo C64: fondo azul, texto blanco */
    TUI_MODE_MONITOR,   /* Status bar detallada */
    TUI_MODE_COUNT
} tui_mode_t;

/* ── Paneles ─────────────────────────────────────────────── */

typedef enum {
    PANEL_SIDEBAR,      /* Archivos + comandos frecuentes */
    PANEL_NOTIFICATIONS,/* Notificaciones en tiempo real */
    PANEL_COUNT
} tui_panel_id_t;

typedef enum {
    PANEL_POS_LEFT,
    PANEL_POS_RIGHT,
    PANEL_POS_TOP,
    PANEL_POS_BOTTOM
} tui_panel_pos_t;

typedef struct {
    tui_panel_id_t id;
    tui_panel_pos_t pos;
    int width;              /* ancho en columnas (para LEFT/RIGHT) */
    int height;             /* alto en líneas (para TOP/BOTTOM) */
    int visible;
    int focused;            /* panel activo para input */
    const char *title;
    WINDOW *win;
    char **lines;           /* buffer de líneas scrollables */
    int line_count;
    int scroll_top;
    int scroll_max;
} tui_panel_t;

/* ── Notificaciones ──────────────────────────────────────── */

typedef enum {
    NOTIF_INFO,
    NOTIF_WARNING,
    NOTIF_ERROR,
    NOTIF_SUCCESS,
    NOTIF_SYSTEM
} tui_notif_type_t;

typedef struct {
    tui_notif_type_t type;
    char text[TUI_NOTIF_LEN];
    int age;                /* ticks desde creación */
    int visible;
} tui_notif_t;

/* ── Status bar ──────────────────────────────────────────── */

typedef enum {
    STATUS_MINIMAL,     /* Z.E.R.O.S | cwd | disk free */
    STATUS_DETAILED,    /* + time, PID, uptime */
    STATUS_INDUSTRIAL   /* + AI dock, devices, alerts */
} tui_status_level_t;

/* ── Config ──────────────────────────────────────────────── */

typedef struct {
    tui_mode_t mode;
    tui_status_level_t status_level;
    int sidebar_width;
    int sidebar_on;
    int color_bg;           /* color de fondo */
    int color_fg;           /* color de texto */
    int color_accent;       /* color de acento (status bar, bordes) */
    int color_error;        /* color de error */
    int color_success;      /* color de éxito */
    int color_warning;      /* color de advertencia */
    int input_height;       /* alto de la zona de input (default: 1) */
    int keybar_on;          /* mostrar keybar inferior */
} tui_config_t;

/* ── Estado global del TUI ───────────────────────────────── */

typedef struct {
    /* Config */
    tui_config_t config;

    /* Ventanas ncurses */
    WINDOW *win_status;     /* barra superior */
    WINDOW *win_terminal;   /* área principal de output */
    WINDOW *win_input;      /* línea de input */
    WINDOW *win_keybar;     /* barra inferior de teclas */

    /* Paneles */
    tui_panel_t panels[TUI_MAX_PANELS];
    int panel_count;

    /* Notificaciones */
    tui_notif_t notifs[TUI_MAX_NOTIF];
    int notif_count;

    /* Terminal scrollback */
    char **scrollback;
    int scrollback_count;
    int scrollback_top;
    int scrollback_max;

    /* Input */
    char input_buf[TUI_INPUT_MAX];
    int input_len;
    int input_cursor;
    int input_history_pos;
    char **input_history;
    int input_history_count;
    int input_history_max;

    /* Estado */
    int running;
    int needs_redraw;
    int rows;
    int cols;
    int terminal_y;         /* inicio del panel terminal */
    int terminal_h;         /* alto del panel terminal */
    int sidebar_w;          /* ancho del sidebar */
    int sidebar_visible;

    /* Readline callback (del shell core) */
    shell_readline_fn readline_fn;
} tui_state_t;

/* ── API pública ─────────────────────────────────────────── */

/* Iniciar el TUI. Lanza el REPL con interfaz gráfica.
 * Internamente llama a shell_repl() con un adaptador que
 * captura stdout/stderr y renderiza en ncurses. */
void shell_tui_run(shell_readline_fn fn);

/* Config */
void tui_config_default(tui_config_t *cfg);
int  tui_config_load(tui_config_t *cfg, const char *path);
int  tui_config_save(const tui_config_t *cfg, const char *path);

/* Panel management */
void tui_panel_init(tui_panel_t *p, tui_panel_id_t id, tui_panel_pos_t pos,
                    int size, const char *title);
void tui_panel_free(tui_panel_t *p);
void tui_panel_add_line(tui_panel_t *p, const char *line);
void tui_panel_clear(tui_panel_t *p);
void tui_panel_render(tui_panel_t *p);
void tui_sidebar_populate_files(tui_panel_t *p, const char *path);
void tui_sidebar_populate_commands(tui_panel_t *p);

/* Status bar */
void tui_status_render(tui_state_t *st);

/* Notificaciones */
void tui_notif_add(tui_state_t *st, tui_notif_type_t type, const char *text);
void tui_notif_render(tui_state_t *st);
void tui_notif_tick(tui_state_t *st);

/* Output capture — redirige stdout/stderr al scrollback del TUI */
void tui_capture_start(tui_state_t *st);
void tui_capture_stop(void);
int  tui_capture_get_fd(void);  /* fd de lectura del pipe */

/* Render */
void tui_render(tui_state_t *st);
void tui_resize(tui_state_t *st);
void tui_draw_keybar(tui_state_t *st);

/* Input handling */
int  tui_input_handle_key(tui_state_t *st, int ch);
void tui_input_render(tui_state_t *st);
char *tui_readline_adapter(const char *prompt);

/* Utility */
const char *tui_mode_name(tui_mode_t m);
const char *tui_notif_type_name(tui_notif_type_t t);
int  tui_color_pair(int fg, int bg);

#endif /* SHELL_TUI_H */
