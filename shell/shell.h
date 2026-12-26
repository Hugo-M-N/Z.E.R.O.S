/* Activa extensiones POSIX con -std=c11 */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#ifndef SHELL_H
#define SHELL_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <stdint.h>
#include <sys/wait.h>
#include "../fs/vfs.h"

/* ── Constantes ─────────────────────────────────────────── */

#define SHELL_MAX_INPUT  1024
#define SHELL_MAX_ARGS    64

/* ── Globals compartidos entre módulos ───────────────────── */

extern vfs_t         *g_vfs;
extern char           g_fuse_mnt[256];
extern pid_t          g_fuse_pid;
extern char           g_bin_dir[512];
extern volatile pid_t g_running_pid;
extern char           g_disk_path[512];   /* disco en modo VFS directo ("" si host) */

/* Lista de built-ins conocidos (para autocompletado) */
extern const char *g_builtins[];

/* ── API del core ───────────────────────────────────────── */

/* shell_core.c */
int  shell_parse(char *line, char **args);
int  shell_run_builtin(char **args);
void shell_run_external(char **args);
void shell_execute_line(char *line);
void shell_run_rc(void);
int  shell_alias_set(const char *name, const char *cmd);
const char *shell_alias_lookup(const char *name);
int  shell_alias_main(char **args);
void shell_sigint_handler(int sig);

/* Pager (shell_core.c) — salida larga paginada */
int  shell_stdout_is_tty(void);
int  shell_terminal_rows(void);
void pager_begin(void);
int  pager_line(void);
void pager_end(void);

/* Callback para leer una línea — el adaptador (readline/TUI) lo provee */
typedef char *(*shell_readline_fn)(const char *prompt);

/* Bucle REPL genérico. read_line es el callback de lectura.
 * Funciona tanto con readline (Linux) como con input directo (bare-metal). */
void shell_repl(shell_readline_fn read_line);

/* ── FUSE ───────────────────────────────────────────────── */

/* shell_fuse.c */
int  fuse_try_mount(const char *img_path);
void fuse_umount(void);

/* ── TUI ────────────────────────────────────────────────── */

/* shell_tui.c — Text User Interface (ncurses) */
void shell_tui_run(shell_readline_fn fn);

#endif /* SHELL_H */
