/* Activa extensiones POSIX con -std=c11 */
#define _POSIX_C_SOURCE 200809L

/*
 * shell_core.c — Núcleo de la shell Z.E.R.O.S
 *
 * Contiene la lógica pura de la shell sin dependencias de readline ni TUI.
 * Esto permite reutilizar el core en bare-metal (donde no hay readline)
 * o en futuros adaptadores (TUI con paneles).
 *
 * Módulos:
 *   shell_core.c      — Este archivo: REPL genérico, parser, dispatch
 *   shell_readline.c  — Adaptador readline (Linux mode)
 *   shell_builtins.c  — Implementación de built-in commands
 *   shell_fuse.c      — Montaje/desmontaje FUSE
 *   shell.c           — main() que ensambla todo
 */

#include "shell.h"
#include "editor.h"
#include <errno.h>
#include <sys/stat.h>

/* ══════════════════════════════════════════════════════════
 * Globals
 * ══════════════════════════════════════════════════════════ */

vfs_t         *g_vfs      = NULL;
char           g_fuse_mnt[256] = "";
pid_t          g_fuse_pid = -1;
char           g_bin_dir[512]  = "";
volatile pid_t g_running_pid   = -1;

const char *g_builtins[] = {
    "cd", "exit", "help", "shutdown", "clear",
    "ls", "mkdir", "touch", "cat", "write", "rm", "stat", "edit", "cc",
    NULL
};

/* ══════════════════════════════════════════════════════════
 * Parser
 * ══════════════════════════════════════════════════════════ */

int shell_parse(char *line, char **args) {
    int count = 0;
    char *token = strtok(line, " \t\n");
    while (token != NULL && count < SHELL_MAX_ARGS - 1) {
        args[count++] = token;
        token = strtok(NULL, " \t\n");
    }
    args[count] = NULL;
    return count;
}

/* ══════════════════════════════════════════════════════════
 * Señales
 * ══════════════════════════════════════════════════════════ */

void shell_sigint_handler(int sig) {
    (void)sig;
    if (g_running_pid > 0) {
        kill(g_running_pid, SIGINT);
        return;
    }
    /* En readline mode, el adaptador readline redibuja la línea.
     * Aquí solo imprimimos newline como fallback. */
    printf("\n");
}

/* ══════════════════════════════════════════════════════════
 * Ejecución de comandos externos
 *
 * Con FUSE activo: execvp encuentra binarios del disco vía PATH.
 * Sin FUSE: fallback que extrae binarios del VFS a /tmp.
 * ══════════════════════════════════════════════════════════ */

void shell_run_external(char **args) {
    pid_t pid = fork();
    if (pid < 0) { perror("zeros: fork"); return; }
    if (pid == 0) {
        signal(SIGINT, SIG_DFL);
        execvp(args[0], args);

        /* Fallback sin FUSE: extraer binario del VFS a /tmp y ejecutar */
        if (errno == ENOENT && !g_vfs->is_host && g_fuse_mnt[0] == '\0') {
            static const char *vfs_path[] = { "/bin", "/usr/bin", NULL };
            uint32_t len;
            uint8_t *bin = NULL;

            if (strchr(args[0], '/')) {
                bin = vfs_read_file(g_vfs, args[0], &len);
            } else {
                for (int i = 0; vfs_path[i] && !bin; i++) {
                    char full[512];
                    snprintf(full, sizeof(full), "%s/%s", vfs_path[i], args[0]);
                    bin = vfs_read_file(g_vfs, full, &len);
                }
            }
            if (bin) {
                char tmp_bin[64];
                snprintf(tmp_bin, sizeof(tmp_bin), "/tmp/_zeros_run_%d", (int)getpid());
                FILE *f = fopen(tmp_bin, "wb");
                if (f) {
                    fwrite(bin, 1, len, f);
                    fclose(f);
                    chmod(tmp_bin, 0755);
                    free(bin);
                    execv(tmp_bin, args);
                    unlink(tmp_bin);
                }
                free(bin);
            }
        }
        perror("zeros");
        exit(1);
    }
    g_running_pid = pid;
    int status;
    waitpid(pid, &status, WUNTRACED);
    g_running_pid = -1;
}

/* ══════════════════════════════════════════════════════════
 * REPL genérico
 *
 * Bucle leer → parsear → ejecutar.
 * La función read_line es un callback que el adaptador provee:
 *   - shell_readline.c pasa readline()
 *   - Futuro adaptador TUI pasa su propia función
 *   - Bare-metal pasa una función que lee del teclado PS/2
 * ══════════════════════════════════════════════════════════ */

void shell_repl(shell_readline_fn read_line) {
    char *args[SHELL_MAX_ARGS];
    char  prompt[SHELL_MAX_INPUT + 16];

    while (1) {
        const char *cwd = vfs_pwd(g_vfs);
        /* En modo FUSE el cwd empieza por /disk — quitarlo para el prompt */
        if (g_fuse_mnt[0] && strncmp(cwd, g_fuse_mnt, strlen(g_fuse_mnt)) == 0) {
            cwd += strlen(g_fuse_mnt);
            if (*cwd == '\0') cwd = "/";
        }
        snprintf(prompt, sizeof(prompt), "ZEROS:%s> ", cwd);

        char *line = read_line(prompt);
        if (line == NULL) { printf("\n"); break; }
        if (line[0] == '\0') { free(line); continue; }

        int n = shell_parse(line, args);
        if (n > 0) {
            if (!shell_run_builtin(args))
                shell_run_external(args);
        }
        free(line);
    }
}
