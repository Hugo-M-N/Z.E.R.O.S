/*
 * shell_tui.c — Core del TUI de Z.E.R.O.S
 *
 * Inicializa ncurses, gestiona el event loop, captura output,
 * y provee el adaptador readline para shell_repl().
 *
 * Flujo:
 *   shell_tui_run()
 *     → tui_init()          ncurses setup, colores, ventanas
 *     → tui_render_loop()   event loop: input → shell_repl → render
 *     → tui_cleanup()       restaurar terminal
 */

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#define _DEFAULT_SOURCE   /* sync() no es POSIX */
#include "shell_tui.h"
#include "editor.h"
#include <termios.h>
#include <sys/reboot.h>
#include <unistd.h>   /* sync */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <fcntl.h>

/* ── Estado global del TUI (singleton) ───────────────────── */

static tui_state_t g_tui;
static int g_devnull = -1;       /* fd de /dev/null para silenciar printf */
static int g_orig_stdout = -1;
static int g_orig_stderr = -1;

/* ── Color pairs ─────────────────────────────────────────── */

int tui_color_pair(int fg, int bg) {
    /* Mapear colores ANSI básicos a ncurses.
     * fg y bg: 0=black, 1=red, 2=green, 3=yellow,
     *          4=blue, 5=magenta, 6=cyan, 7=white, 8=default */
    int pair = fg * 9 + bg + 1;
    if (pair < 1 || pair > 64) pair = 1;
    return pair;
}

static void init_colors(void) {
    start_color();
    use_default_colors();

    /* Definir los 64 pares de colores básicos */
    for (int fg = 0; fg < 8; fg++) {
        for (int bg = 0; bg < 8; bg++) {
            int pair = fg * 9 + bg + 1;
            if (pair > 64) continue;
            init_pair(pair, fg, bg == 8 ? -1 : bg);
        }
    }
}

/* ── Init / Cleanup ──────────────────────────────────────── */

static volatile sig_atomic_t g_tui_sigint = 0;

static int tui_complete(tui_state_t *st);   /* adelante: se usa en el bucle */

static void tui_sigint_handler(int sig) {
    (void)sig;
    g_tui_sigint = 1;   /* async-safe: solo marca; el bucle limpia */
}

static void tui_init(tui_state_t *st) {
    memset(st, 0, sizeof(*st));
    tui_config_default(&st->config);

    /* Buscar config */
    tui_config_load(&st->config, "tui.conf");
    tui_config_load(&st->config, ".zeros/tui.conf");

    char home_conf[TUI_CONFIG_PATH_LEN];
    const char *home = getenv("HOME");
    if (home) {
        snprintf(home_conf, sizeof(home_conf), "%s/.zeros/tui.conf", home);
        tui_config_load(&st->config, home_conf);
    }
    tui_config_load(&st->config, "/etc/zeros/tui.conf");

    /* ncurses */
    initscr();
    cbreak();
    noecho();
    keypad(stdscr, TRUE);
    curs_set(1);
    signal(SIGINT, tui_sigint_handler);   /* respaldo si ISIG no se puede quitar */

    /* Ctrl+C como TECLA (síncrono): sin ISIG, getch devuelve 3 y el
     * input handler lo procesa. Con signal+flag, ncurses reintenta el
     * read tras EINTR y se come la primera tecla posterior. */
    {
        struct termios t;
        if (tcgetattr(STDIN_FILENO, &t) == 0) {
            t.c_lflag &= ~ISIG;
            tcsetattr(STDIN_FILENO, TCSANOW, &t);
        }
    }
    nodelay(stdscr, FALSE);
    timeout(100);  /* 100ms timeout para getch */

    init_colors();

    getmaxyx(stdscr, st->rows, st->cols);

    /* Layout: status bar arriba, keybar abajo, terminal en el medio */
    int status_h = 1;
    int keybar_h = st->config.keybar_on ? 1 : 0;
    int input_h  = st->config.input_height;
    int avail_h  = st->rows - status_h - keybar_h - input_h;

    st->terminal_y = status_h;
    st->terminal_h = avail_h;
    /* La sidebar solo es práctica en pantallas anchas: en la VGA de
     * 80 columnas se auto-oculta (F2 la abre/cierra en caliente). */
    st->sidebar_visible = st->config.sidebar_on && st->cols >= 100;
    st->sidebar_w = st->config.sidebar_width;

    /* Crear ventanas */
    st->win_status = newwin(status_h, st->cols, 0, 0);

    int term_w = st->sidebar_visible ? st->cols - st->sidebar_w : st->cols;
    st->win_terminal = newwin(avail_h, term_w, status_h, 0);

    st->win_input = newwin(input_h, st->cols, status_h + avail_h, 0);

    if (st->config.keybar_on)
        st->win_keybar = newwin(keybar_h, st->cols, st->rows - keybar_h, 0);

    /* Sidebar (panel PANEL_SIDEBAR) */
    if (st->sidebar_visible) {
        tui_panel_t *sb = &st->panels[PANEL_SIDEBAR];
        tui_panel_init(sb, PANEL_SIDEBAR, PANEL_POS_LEFT,
                       st->sidebar_w, "Archivos");
        sb->visible = 1;
        sb->win = newwin(avail_h, st->sidebar_w, status_h, term_w);
        tui_sidebar_populate_files(sb, ".");
        st->panel_count++;
    }

    /* Scrollback del terminal */
    st->scrollback_max = TUI_SCROLLBACK;
    st->scrollback = calloc(TUI_SCROLLBACK, sizeof(char *));
    st->scrollback_count = 0;
    st->scrollback_top = 0;
    st->needs_redraw = 1;   /* pintar nada más terminar el arranque */

    /* Input history */
    st->input_history_max = 100;
    st->input_history = calloc(100, sizeof(char *));
    st->input_history_count = 0;
    st->input_history_pos = -1;

    st->running = 1;
    st->needs_redraw = 1;

    /* Bienvenida */
    tui_notif_add(st, NOTIF_INFO, "Z.E.R.O.S Shell v0.5 (TUI mode)");
}

static void tui_cleanup(tui_state_t *st) {
    if (st->win_status)   delwin(st->win_status);
    if (st->win_terminal) delwin(st->win_terminal);
    if (st->win_input)    delwin(st->win_input);
    if (st->win_keybar)   delwin(st->win_keybar);

    for (int i = 0; i < TUI_MAX_PANELS; i++)
        tui_panel_free(&st->panels[i]);

    if (st->scrollback) {
        for (int i = 0; i < st->scrollback_count; i++)
            free(st->scrollback[i]);
        free(st->scrollback);
    }
    if (st->input_history) {
        for (int i = 0; i < st->input_history_count; i++)
            free(st->input_history[i]);
        free(st->input_history);
    }

    tui_capture_stop();
    endwin();
}

/* ── Output capture ──────────────────────────────────────── */
/* En TUI mode, ncurses control la pantalla.
 * Redirigimos stdout/stderr a /dev/null para que los printf
 * de builtins no mezclen con la renderización de ncurses. */

void tui_capture_start(tui_state_t *st) {
    (void)st;
    g_devnull = open("/dev/null", O_WRONLY);
    g_orig_stdout = dup(STDOUT_FILENO);
    g_orig_stderr = dup(STDERR_FILENO);
    dup2(g_devnull, STDOUT_FILENO);
    dup2(g_devnull, STDERR_FILENO);
}

void tui_capture_stop(void) {
    if (g_orig_stdout >= 0) {
        dup2(g_orig_stdout, STDOUT_FILENO);
        close(g_orig_stdout);
        g_orig_stdout = -1;
    }
    if (g_orig_stderr >= 0) {
        dup2(g_orig_stderr, STDERR_FILENO);
        close(g_orig_stderr);
        g_orig_stderr = -1;
    }
    if (g_devnull >= 0) {
        close(g_devnull);
        g_devnull = -1;
    }
}

int tui_capture_get_fd(void) {
    return -1;  /* no hay pipe en este modo */
}

/* ── Scrollback ──────────────────────────────────────────── */

static void scrollback_add(tui_state_t *st, const char *line) {
    if (!st->scrollback || !line) return;

    /* Saltar líneas vacías */
    if (line[0] == '\0') return;

    /* Limpiar solo caracteres de control ASCII (0x00-0x1F excepto \t),
     * preservando UTF-8 (bytes >= 0x80) */
    char clean[1024];
    int j = 0;
    for (int i = 0; line[i] && j < (int)sizeof(clean) - 1; i++) {
        unsigned char c = (unsigned char)line[i];
        if (c >= 0x80 || c == '\t' || c >= 32)
            clean[j++] = c;
    }
    clean[j] = '\0';

    /* Saltar si quedó vacío tras limpiar */
    if (clean[0] == '\0') return;

    if (st->scrollback_count >= st->scrollback_max) {
        free(st->scrollback[0]);
        memmove(st->scrollback, st->scrollback + 1,
                (st->scrollback_max - 1) * sizeof(char *));
        st->scrollback_count = st->scrollback_max - 1;
    }

    st->scrollback[st->scrollback_count] = strdup(clean);
    if (st->scrollback[st->scrollback_count])
        st->scrollback_count++;

    st->scrollback_top = 0;   /* nueva salida: volver al final */
}

/* ── Render ──────────────────────────────────────────────── */

void tui_render(tui_state_t *st) {
    if (!st->needs_redraw) return;

    /* Status bar */
    tui_status_render(st);

    /* Terminal scrollback — con offset de scroll (RePág/AvPág) */
    werase(st->win_terminal);
    int max_lines = getmaxy(st->win_terminal);
    int max_w = getmaxx(st->win_terminal);
    int end = st->scrollback_count - st->scrollback_top;   /* última visible +1 */
    if (end > st->scrollback_count) end = st->scrollback_count;
    int start = end - max_lines;
    if (start < 0) start = 0;
    int shown = end - start;
    if (shown > max_lines) shown = max_lines;

    for (int i = 0; i < shown; i++) {
        const char *line = st->scrollback[start + i];
        if (!line) continue;
        if ((int)strlen(line) > max_w)
            mvwprintw(st->win_terminal, i, 0, "%.*s", max_w, line);
        else
            mvwprintw(st->win_terminal, i, 0, "%s", line);
    }
    /* Indicador de scroll: cuántas líneas hay arriba (RePág/AvPág) */
    if (st->scrollback_top > 0 && shown > 0) {
        char ind[24];
        snprintf(ind, sizeof(ind), " ^%d ", st->scrollback_top);   /* ASCII: la fuente VGA no garantiza ↑ */
        wattron(st->win_terminal, A_REVERSE);
        mvwprintw(st->win_terminal, shown - 1, max_w - (int)strlen(ind) - 1, "%s", ind);
        wattroff(st->win_terminal, A_REVERSE);
    }
    wrefresh(st->win_terminal);

    /* Paneles */
    for (int i = 0; i < TUI_MAX_PANELS; i++) {
        if (st->panels[i].visible)
            tui_panel_render(&st->panels[i]);
    }

    /* Input */
    tui_input_render(st);

    /* Keybar */
    if (st->config.keybar_on)
        tui_draw_keybar(st);

    /* Notificaciones */
    tui_notif_render(st);

    refresh();
    st->needs_redraw = 0;
}

void tui_resize(tui_state_t *st) {
    getmaxyx(stdscr, st->rows, st->cols);

    int status_h = 1;
    int keybar_h = st->config.keybar_on ? 1 : 0;
    int input_h  = st->config.input_height;
    int avail_h  = st->rows - status_h - keybar_h - input_h;

    st->terminal_y = status_h;
    st->terminal_h = avail_h;

    int term_w = st->sidebar_visible ? st->cols - st->sidebar_w : st->cols;

    wresize(st->win_status, status_h, st->cols);
    mvwin(st->win_status, 0, 0);

    wresize(st->win_terminal, avail_h, term_w);
    mvwin(st->win_terminal, status_h, 0);

    wresize(st->win_input, input_h, st->cols);
    mvwin(st->win_input, status_h + avail_h, 0);

    if (st->win_keybar) {
        wresize(st->win_keybar, keybar_h, st->cols);
        mvwin(st->win_keybar, st->rows - keybar_h, 0);
    }

    /* Sidebar */
    if (st->sidebar_visible && st->panels[PANEL_SIDEBAR].win) {
        wresize(st->panels[PANEL_SIDEBAR].win, avail_h, st->sidebar_w);
        mvwin(st->panels[PANEL_SIDEBAR].win, status_h, term_w);
    }

    st->needs_redraw = 1;
}

void tui_draw_keybar(tui_state_t *st) {
    if (!st->win_keybar) return;

    werase(st->win_keybar);
    wattron(st->win_keybar, COLOR_PAIR(tui_color_pair(0, 7)));

    mvwprintw(st->win_keybar, 0, 1,
              " [F1]Ayuda [F2]Panel [F3]Modo [F4]Estado [Tab]Auto [Ctrl+C]Limpiar [PgUp]Scroll ");

    /* Rellenar */
    int cur_x = getcurx(st->win_keybar);
    if (cur_x < st->cols) {
        for (int i = cur_x; i < st->cols; i++)
            waddch(st->win_keybar, ' ');
    }

    wattroff(st->win_keybar, COLOR_PAIR(tui_color_pair(0, 7)));
    wrefresh(st->win_keybar);
}

/* ── Input handling ──────────────────────────────────────── */

void tui_input_render(tui_state_t *st) {
    if (!st->win_input) return;

    werase(st->win_input);
    wattron(st->win_input, A_BOLD | COLOR_PAIR(tui_color_pair(2, 0)));
    wprintw(st->win_input, "ZEROS:%s> ", getenv("PWD") ? getenv("PWD") : "/");
    wattroff(st->win_input, A_BOLD | COLOR_PAIR(tui_color_pair(2, 0)));

    wprintw(st->win_input, "%s", st->input_buf);

    /* Posicionar cursor */
    int prompt_len = 8 + (int)strlen(getenv("PWD") ? getenv("PWD") : "/");
    wmove(st->win_input, 0, prompt_len + st->input_cursor);

    wrefresh(st->win_input);
}

int tui_input_handle_key(tui_state_t *st, int ch) {
    switch (ch) {
        case KEY_F(1):
            /* Help: mostrar overlay */
            tui_notif_add(st, NOTIF_INFO, "F1=Ayuda, F2=Panel, F3=Modo, F4=Config");
            return 0;

        case KEY_F(2): {
            /* Toggle sidebar */
            st->sidebar_visible = !st->sidebar_visible;
            st->panels[PANEL_SIDEBAR].visible = st->sidebar_visible;
            /* Reencuadrar también el terminal: ancho completo al ocultar */
            int term_w = st->sidebar_visible ? st->cols - st->sidebar_w : st->cols;
            if (st->win_terminal)
                delwin(st->win_terminal);
            st->win_terminal = newwin(st->terminal_h, term_w,
                                      st->terminal_y, 0);
            if (st->sidebar_visible) {
                /* Recrear ventana del sidebar */
                if (st->panels[PANEL_SIDEBAR].win)
                    delwin(st->panels[PANEL_SIDEBAR].win);
                st->panels[PANEL_SIDEBAR].win =
                    newwin(st->terminal_h, st->sidebar_w,
                           st->terminal_y, term_w);
                tui_sidebar_populate_files(&st->panels[PANEL_SIDEBAR], ".");
            } else if (st->panels[PANEL_SIDEBAR].win) {
                delwin(st->panels[PANEL_SIDEBAR].win);
                st->panels[PANEL_SIDEBAR].win = NULL;
            }
            tui_resize(st);
            return 0;
        }

        case KEY_F(3): {
            /* Cycle modes */
            st->config.mode = (st->config.mode + 1) % TUI_MODE_COUNT;
            char msg[64];
            snprintf(msg, sizeof(msg), "Modo: %s", tui_mode_name(st->config.mode));
            tui_notif_add(st, NOTIF_SYSTEM, msg);

            /* Aplicar cambio de modo */
            switch (st->config.mode) {
                case TUI_MODE_RETRO:
                    /* Cambiar colores a estilo C64 */
                    init_pair(1, COLOR_WHITE, COLOR_BLUE);
                    bkgd(COLOR_PAIR(1));
                    break;
                case TUI_MODE_MONITOR:
                    st->config.status_level = STATUS_DETAILED;
                    break;
                default:
                    bkgd(COLOR_PAIR(0));
                    st->config.status_level = STATUS_MINIMAL;
                    break;
            }
            st->needs_redraw = 1;
            return 0;
        }

        case KEY_F(4):
            /* Toggle config: minimal ↔ detailed */
            if (st->config.status_level == STATUS_MINIMAL)
                st->config.status_level = STATUS_DETAILED;
            else if (st->config.status_level == STATUS_DETAILED)
                st->config.status_level = STATUS_INDUSTRIAL;
            else
                st->config.status_level = STATUS_MINIMAL;
            st->needs_redraw = 1;
            return 0;

        case 12:  /* Ctrl+L */
            werase(st->win_terminal);
            st->scrollback_count = 0;
            st->needs_redraw = 1;
            return 0;

        case 27:  /* Escape — cancelar input actual */
            st->input_buf[0] = '\0';
            st->input_len = 0;
            st->input_cursor = 0;
            st->needs_redraw = 1;
            return 0;

        case '\n': {
            /* Enter — enviar comando */
            if (st->input_len == 0) return 0;

            /* Guardar en historial */
            if (st->input_history_count < st->input_history_max) {
                st->input_history[st->input_history_count++] = strdup(st->input_buf);
            }
            st->input_history_pos = -1;

            /* Echo del comando en scrollback */
            char echo_buf[TUI_INPUT_MAX + 32];
            snprintf(echo_buf, sizeof(echo_buf), "ZEROS:/> %s", st->input_buf);
            scrollback_add(st, echo_buf);

            st->needs_redraw = 1;
            return 1;  /* signal: execute command */
        }

        case KEY_BACKSPACE:
        case 127:
            if (st->input_cursor > 0) {
                memmove(st->input_buf + st->input_cursor - 1,
                        st->input_buf + st->input_cursor,
                        st->input_len - st->input_cursor + 1);
                st->input_cursor--;
                st->input_len--;
                st->needs_redraw = 1;
            }
            return 0;

        case KEY_DC:
            if (st->input_cursor < st->input_len) {
                memmove(st->input_buf + st->input_cursor,
                        st->input_buf + st->input_cursor + 1,
                        st->input_len - st->input_cursor);
                st->input_len--;
                st->needs_redraw = 1;
            }
            return 0;

        case KEY_LEFT:
            if (st->input_cursor > 0)
                st->input_cursor--;
            st->needs_redraw = 1;
            return 0;

        case KEY_RIGHT:
            if (st->input_cursor < st->input_len)
                st->input_cursor++;
            st->needs_redraw = 1;
            return 0;

        case KEY_UP:
            if (st->input_history_count > 0 &&
                st->input_history_pos < st->input_history_count - 1) {
                st->input_history_pos++;
                int idx = st->input_history_count - 1 - st->input_history_pos;
                strncpy(st->input_buf, st->input_history[idx], TUI_INPUT_MAX - 1);
                st->input_len = strlen(st->input_buf);
                st->input_cursor = st->input_len;
            }
            st->needs_redraw = 1;
            return 0;

        case KEY_DOWN:
            if (st->input_history_pos > 0) {
                st->input_history_pos--;
                int idx = st->input_history_count - 1 - st->input_history_pos;
                strncpy(st->input_buf, st->input_history[idx], TUI_INPUT_MAX - 1);
                st->input_len = strlen(st->input_buf);
                st->input_cursor = st->input_len;
            } else if (st->input_history_pos == 0) {
                st->input_history_pos = -1;
                st->input_buf[0] = '\0';
                st->input_len = 0;
                st->input_cursor = 0;
            }
            st->needs_redraw = 1;
            return 0;

        case 3:  /* Ctrl+C — limpiar la línea (ISIG off: llega como tecla) */
            st->input_buf[0] = '\0';
            st->input_len = 0;
            st->input_cursor = 0;
            scrollback_add(st, "Ctrl+C — línea limpia");
            st->needs_redraw = 1;
            return 0;

        case '\t':
            tui_complete(st);
            return 0;

        default:
            /* Caracter imprimible */
            if (ch >= 32 && ch < 127 && st->input_len < TUI_INPUT_MAX - 1) {
                memmove(st->input_buf + st->input_cursor + 1,
                        st->input_buf + st->input_cursor,
                        st->input_len - st->input_cursor + 1);
                st->input_buf[st->input_cursor] = ch;
                st->input_cursor++;
                st->input_len++;
                st->needs_redraw = 1;
            }
            return 0;
    }
}

/* ══ Tab — autocompletado (prefijo común) sobre builtins y VFS ══ */

typedef struct {
    char *m[64];
    int   n;
    const char *pre;
    size_t plen;
} tui_glob_t;

static int tui_collect_cb(const char *name, void *u) {
    tui_glob_t *g = (tui_glob_t *)u;
    if (g->n < 64 && strncmp(name, g->pre, g->plen) == 0)
        g->m[g->n++] = strdup(name);
    return 0;
}

static int tui_complete(tui_state_t *st) {
    int tok_start = st->input_cursor;
    while (tok_start > 0 && st->input_buf[tok_start - 1] != ' ') tok_start--;
    int tok_len = st->input_cursor - tok_start;

    char token[TUI_INPUT_MAX];
    memcpy(token, st->input_buf + tok_start, tok_len);
    token[tok_len] = '\0';

    char *matches[64];
    int nm = 0, heap = 0;
    char rebuild[TUI_INPUT_MAX] = "";

    if (tok_start == 0) {
        for (int i = 0; g_builtins[i] && nm < 64; i++)
            if (strncmp(g_builtins[i], token, tok_len) == 0)
                matches[nm++] = (char *)g_builtins[i];
    } else {
        char *slash = strrchr(token, '/');
        const char *base;
        char dirpath[1024] = ".";
        if (slash) {
            int dl = (int)(slash - token);
            if (dl == 0) { dirpath[0] = '/'; dirpath[1] = '\0'; }
            else { strncpy(dirpath, token, dl); dirpath[dl] = '\0'; }
            base = slash + 1;
            snprintf(rebuild, sizeof(rebuild), "%.*s", dl + 1, token);
        } else {
            base = token;
        }
        tui_glob_t g; g.n = 0; g.pre = base; g.plen = strlen(base);
        vfs_readdir(g_vfs, dirpath, tui_collect_cb, &g);
        for (int i = 0; i < g.n; i++) matches[nm++] = g.m[i];
        heap = 1;
    }

    if (nm == 0) return 0;

    /* prefijo común (sobre el nombre, no sobre rebuild) */
    size_t base_len = tok_len - strlen(rebuild);
    size_t common = base_len;
    while (common < strlen(matches[0])) {
        char c = matches[0][common];
        int all = 1;
        for (int i = 1; i < nm; i++)
            if (strlen(matches[i]) <= common || matches[i][common] != c) { all = 0; break; }
        if (!all) break;
        common++;
    }

    int ok = 0;
    int tail_len = st->input_len - st->input_cursor;
    /* espacio máximo disponible para el token nuevo en input_buf */
    int cap = TUI_INPUT_MAX - 1 - tok_start - tail_len;

    if (nm == 1 && common == strlen(matches[0])) {
        /* match único completo: rellenar + espacio */
        int rl = (int)strlen(rebuild);
        int nl = (int)strlen(matches[0]);
        if (rl + nl + 1 <= cap) {                       /* token + ' ' */
            memmove(st->input_buf + tok_start + rl + nl + 1,
                    st->input_buf + st->input_cursor, tail_len + 1);
            memcpy(st->input_buf + tok_start, rebuild, rl);
            memcpy(st->input_buf + tok_start + rl, matches[0], nl);
            st->input_buf[tok_start + rl + nl] = ' ';
            st->input_cursor = tok_start + rl + nl + 1;
            st->input_len = st->input_cursor + tail_len;
            ok = 1;
        }
    } else if ((int)common > (int)base_len) {
        /* rellenar el prefijo común */
        int rl = (int)strlen(rebuild);
        if (rl + (int)common <= cap) {
            memmove(st->input_buf + tok_start + rl + common,
                    st->input_buf + st->input_cursor, tail_len + 1);
            memcpy(st->input_buf + tok_start, rebuild, rl);
            memcpy(st->input_buf + tok_start + rl, matches[0], common);
            st->input_cursor = tok_start + rl + common;
            st->input_len = st->input_cursor + tail_len;
            ok = 1;
        }
    }
    if (heap) for (int i = 0; i < nm; i++) free(matches[i]);
    if (ok) st->needs_redraw = 1;
    return ok;
}

/* ── Readline adapter para shell_repl() ──────────────────── */

char *tui_readline_adapter(const char *prompt) {
    /* Este adaptador se llama desde shell_repl().
     * En TUI mode, el REPL no se usa directamente —
     * en su lugar, el event loop del TUI maneja input/output.
     * Esta función existe por si se necesita modo fallback. */
    (void)prompt;

    tui_state_t *st = &g_tui;

    /* Limpiar input */
    st->input_buf[0] = '\0';
    st->input_len = 0;
    st->input_cursor = 0;
    st->needs_redraw = 1;

    /* Event loop hasta Enter */
    while (st->running) {
        tui_render(st);
        tui_notif_tick(st);

        int ch = getch();
        if (ch == ERR) continue;

        int should_exec = tui_input_handle_key(st, ch);
        if (should_exec) {
            /* Copiar input a buffer estático para shell_repl */
            static char result[TUI_INPUT_MAX];
            strncpy(result, st->input_buf, sizeof(result) - 1);
            result[sizeof(result) - 1] = '\0';
            st->input_buf[0] = '\0';
            st->input_len = 0;
            st->input_cursor = 0;
            st->needs_redraw = 1;
            return result;
        }
    }

    return NULL;
}

/* ── Utility ─────────────────────────────────────────────── */

const char *tui_mode_name(tui_mode_t m) {
    switch (m) {
        case TUI_MODE_SHELL:   return "shell";
        case TUI_MODE_SPLIT:   return "split";
        case TUI_MODE_RETRO:   return "retro";
        case TUI_MODE_MONITOR: return "monitor";
        default:               return "unknown";
    }
}

const char *tui_notif_type_name(tui_notif_type_t t) {
    switch (t) {
        case NOTIF_INFO:    return "info";
        case NOTIF_WARNING: return "warning";
        case NOTIF_ERROR:   return "error";
        case NOTIF_SUCCESS: return "success";
        case NOTIF_SYSTEM:  return "system";
        default:            return "unknown";
    }
}

/* ── Entry point ─────────────────────────────────────────── */

void shell_tui_run(shell_readline_fn fn) {
    tui_state_t *st = &g_tui;

    tui_init(st);
    st->readline_fn = fn;

    /* Event loop principal */
    while (st->running) {
        /* Renderizar */
        tui_render(st);

        /* Tick de notificaciones */
        tui_notif_tick(st);

        /* Esperar input */
        int ch = getch();

        /* Ctrl+C llegó mientras getch bloqueaba: limpiar input */
        if (g_tui_sigint) {
            g_tui_sigint = 0;
            st->input_buf[0] = '\0';
            st->input_len = 0;
            st->input_cursor = 0;
            scrollback_add(st, "Ctrl+C — línea limpia");
            st->needs_redraw = 1;
            continue;
        }

        if (ch == ERR) continue;

        /* Manejar resize */
        if (ch == KEY_RESIZE) {
            tui_resize(st);
            continue;
        }

        /* Scroll del scrollback: RePág sube, AvPág baja */
        if (ch == KEY_PPAGE || ch == KEY_NPAGE) {
            int max_lines = getmaxy(st->win_terminal);
            int step = max_lines / 2; if (step < 1) step = 1;
            st->scrollback_top += (ch == KEY_PPAGE) ? step : -step;
            /* no scrollear más allá del principio: la pantalla siempre llena */
            int max_top = st->scrollback_count - getmaxy(st->win_terminal);
            if (max_top < 0) max_top = 0;
            if (st->scrollback_top > max_top) st->scrollback_top = max_top;
            if (st->scrollback_top < 0) st->scrollback_top = 0;
            st->needs_redraw = 1;
            continue;
        }

        int should_exec = tui_input_handle_key(st, ch);
        if (should_exec && st->input_len > 0) {
            char cmd_buf[TUI_INPUT_MAX];
            strncpy(cmd_buf, st->input_buf, sizeof(cmd_buf) - 1);
            cmd_buf[sizeof(cmd_buf) - 1] = '\0';

            char echo_buf[TUI_INPUT_MAX + 32];
            snprintf(echo_buf, sizeof(echo_buf), "ZEROS:/> %s", cmd_buf);
            scrollback_add(st, echo_buf);

            /* ── Intercepción en el padre: comandos que no pueden ir
             *    a un hijo con stdout=pipe (imprimen ANSI o son
             *    interactivos con el tty) ── */
            char first_word[64] = "";
            sscanf(cmd_buf, "%63s", first_word);

            if (strcmp(first_word, "clear") == 0) {
                for (int i = 0; i < st->scrollback_count; i++) {
                    free(st->scrollback[i]);
                    st->scrollback[i] = NULL;
                }
                st->scrollback_count = 0;
                st->scrollback_top = 0;
                /* Repintado completo por ventana: clear() de stdscr con
                 * ventanas separadas dejaba la pantalla en blanco hasta
                 * la siguiente interacción. */
                clearok(st->win_status, TRUE);
                clearok(st->win_terminal, TRUE);
                clearok(st->win_input, TRUE);
                if (st->win_keybar) clearok(st->win_keybar, TRUE);
                if (st->sidebar_visible && st->panels[PANEL_SIDEBAR].win)
                    clearok(st->panels[PANEL_SIDEBAR].win, TRUE);
                st->needs_redraw = 1;
                continue;
            }
            if (strcmp(first_word, "exit") == 0) {
                st->running = 0;
                continue;
            }
            if (strcmp(first_word, "shutdown") == 0) {
                /* Apagar directamente: el builtin pregunta por stdin y
                 * en el padre del TUI eso roba teclas al getch */
                scrollback_add(st, "Apagando el sistema...");
                tui_capture_stop();
                endwin();
                sync();
                reboot(RB_POWER_OFF);
                st->running = 0;
                continue;
            }
            if (strcmp(first_word, "edit") == 0) {
                char epath[256] = "";
                sscanf(cmd_buf, "%*s %255s", epath);
                if (!epath[0]) {
                    scrollback_add(st, "edit: uso: edit <fichero>");
                    continue;
                }
                if (epath[0]) {
                    endwin();                      /* suspender ncurses */
                    editor_open(g_vfs, epath);     /* editor a pantalla completa */
                    clearok(stdscr, TRUE);         /* repintado total al volver */
                    refresh();
                    st->needs_redraw = 1;
                }
                continue;
            }

            st->input_buf[0] = '\0';
            st->input_len = 0;
            st->input_cursor = 0;

            /* Ejecutar en hijo con stdout/stderr en pipe */
            int pipefd[2];
            pipe(pipefd);
            pid_t child = fork();

            if (child == 0) {
                /* Hijo: redirigir stdout+stderr al pipe y ejecutar */
                close(pipefd[0]);
                dup2(pipefd[1], STDOUT_FILENO);
                dup2(pipefd[1], STDERR_FILENO);
                close(pipefd[1]);

                extern int shell_parse(char *input, char *argv[]);
                extern int shell_run_builtin(char **argv);
                extern void shell_run_external(char **argv);

                char *argv[SHELL_MAX_ARGS];
                int argc = shell_parse(cmd_buf, argv);
                if (argc > 0) {
                    if (!shell_run_builtin(argv))
                        shell_run_external(argv);
                }
                fflush(stdout);
                fflush(stderr);
                _exit(0);
            }

            /* Padre: leer output del pipe */
            close(pipefd[1]);
            char pbuf[4096];
            ssize_t n;
            while ((n = read(pipefd[0], pbuf, sizeof(pbuf) - 1)) > 0) {
                pbuf[n] = '\0';
                char *saveptr = NULL;
                char *line = strtok_r(pbuf, "\n", &saveptr);
                while (line) {
                    scrollback_add(st, line);
                    line = strtok_r(NULL, "\n", &saveptr);
                }
            }
            close(pipefd[0]);
            waitpid(child, NULL, 0);

            /* El sidebar lista el cwd: refrescar tras cada comando */
            if (st->sidebar_visible)
                tui_sidebar_populate_files(&st->panels[PANEL_SIDEBAR], ".");
            st->needs_redraw = 1;
        }
    }

    tui_cleanup(st);
}
