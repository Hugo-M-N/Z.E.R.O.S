/* Activa extensiones POSIX con -std=c11 */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

/*
 * shell_readline.c — Adaptador readline para la shell Z.E.R.O.S
 *
 * Implementa la interfaz de línea de comandos usando GNU readline:
 *   - Edición de línea (flechas, Home, End, Backspace...)
 *   - Historial persistente (↑ ↓)
 *   - Autocompletado en 3 fases: builtins → PATH → VFS
 *
 * Este archivo es el "puente" entre readline y shell_core.c.
 * En bare-metal, este archivo no se compila — se usa un adaptador directo.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <readline/readline.h>
#include <readline/history.h>
#include "shell.h"

/* ══════════════════════════════════════════════════════════
 * Autocompletado — 3 fases
 *
 * Fase 0: built-ins de la shell
 * Fase 1: ejecutables del PATH de Linux
 * Fase 2: archivos del VFS (ZEROS tiene completado propio;
 *         host deja que readline haga su completado nativo)
 * ══════════════════════════════════════════════════════════ */

static char *complete_command_and_vfs(const char *text, int state) {
    static int    phase;
    static int    builtin_idx;
    static char **path_dirs;
    static int    dir_idx;
    static DIR   *cur_dir;
    static int    vfs_state;

    if (state == 0) {
        phase       = 0;
        builtin_idx = 0;
        vfs_state   = 0;
        if (cur_dir) { closedir(cur_dir); cur_dir = NULL; }
        if (path_dirs) {
            for (int i = 0; path_dirs[i]; i++) free(path_dirs[i]);
            free(path_dirs);
            path_dirs = NULL;
        }
        dir_idx = 0;
        char *path_env = getenv("PATH");
        if (path_env) {
            char *path_copy = strdup(path_env);
            int count = 0;
            for (char *p = path_copy; *p; p++) if (*p == ':') count++;
            path_dirs = malloc((count + 2) * sizeof(char *));
            int i = 0;
            char *tok = strtok(path_copy, ":");
            while (tok) { path_dirs[i++] = strdup(tok); tok = strtok(NULL, ":"); }
            path_dirs[i] = NULL;
            free(path_copy);
        }
    }

    size_t len = strlen(text);

    /* Fase 0: built-ins */
    while (phase == 0 && g_builtins[builtin_idx]) {
        const char *b = g_builtins[builtin_idx++];
        if (strncmp(b, text, len) == 0)
            return strdup(b);
    }
    if (phase == 0) phase = 1;

    /* Fase 1: ejecutables del PATH */
    if (phase == 1 && path_dirs) {
        while (path_dirs[dir_idx]) {
            if (!cur_dir) {
                cur_dir = opendir(path_dirs[dir_idx]);
                if (!cur_dir) { dir_idx++; continue; }
            }
            struct dirent *entry;
            while ((entry = readdir(cur_dir)) != NULL) {
                if (strncmp(entry->d_name, text, len) != 0) continue;
                char full[1024];
                snprintf(full, sizeof(full), "%s/%s", path_dirs[dir_idx], entry->d_name);
                if (access(full, X_OK) == 0)
                    return strdup(entry->d_name);
            }
            closedir(cur_dir);
            cur_dir = NULL;
            dir_idx++;
        }
        phase = 2;
    }

    /* Fase 2: archivos del VFS */
    if (phase == 2) {
        char *match = vfs_path_complete(g_vfs, text, vfs_state++);
        if (match) return match;
    }

    return NULL;
}

static char *vfs_path_complete_wrapper(const char *text, int state) {
    return vfs_path_complete(g_vfs, text, state);
}

static char **zeros_completion(const char *text, int start, int end) {
    (void)end;
    rl_attempted_completion_over = 1;

    if (start == 0)
        return rl_completion_matches(text, complete_command_and_vfs);

    /* Posición de argumento */
    if (!g_vfs->is_host)
        return rl_completion_matches(text, vfs_path_complete_wrapper);

    rl_attempted_completion_over = 0;
    return NULL;
}

/* ══════════════════════════════════════════════════════════
 * Señal Ctrl+C — readline necesita redibujar la línea
 * ══════════════════════════════════════════════════════════ */

static void readline_sigint_handler(int sig) {
    (void)sig;
    if (g_running_pid > 0) {
        kill(g_running_pid, SIGINT);
        return;
    }
    /* Ctrl+C limpia la línea (igual que en la TUI), no la conserva */
    printf("\n");
    rl_replace_line("", 0);
    rl_on_new_line();
    rl_redisplay();
}

/* ══════════════════════════════════════════════════════════
 * Wrapper de readline para shell_repl()
 * ══════════════════════════════════════════════════════════ */

static char *readline_wrapper(const char *prompt) {
    char *line = readline(prompt);
    if (line && line[0]) add_history(line);   /* ↑↓ necesita esto explícito */
    return line;
}

/* ══════════════════════════════════════════════════════════
 * Historial persistente (~/.zeros_history)
 * ══════════════════════════════════════════════════════════ */

static char g_hist_file[512] = "";

static void save_history_atexit(void) {
    if (g_hist_file[0]) write_history(g_hist_file);
}

/* ══════════════════════════════════════════════════════════
 * shell_readline_run — Punto de entrada del adaptador
 *
 * Configura readline, señales, historial y lanza el REPL genérico.
 * ══════════════════════════════════════════════════════════ */

void shell_readline_run(void) {
    signal(SIGINT, readline_sigint_handler);
    rl_catch_signals = 0;
    rl_attempted_completion_function = zeros_completion;

    /* Historial persistente: se carga al empezar y se guarda al salir
     * (exit builtin y EOF pasan por atexit). */
    const char *home = getenv("HOME");
    if (home && home[0]) {
        snprintf(g_hist_file, sizeof(g_hist_file), "%s/.zeros_history", home);
        read_history(g_hist_file);   /* silencioso si aún no existe */
        using_history();
        atexit(save_history_atexit);
    }

    shell_repl(readline_wrapper);
}
