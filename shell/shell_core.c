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
#include <fcntl.h>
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
    "cd", "exit", "help", "shutdown", "clear", "pwd",
    "ls", "mkdir", "touch", "cat", "write", "rm", "stat", "edit", "cc",
    "echo", "df", "cp", "mv", "grep", "wc", "head", "tail",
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
 * Globbing — expansión de * y ? sobre el VFS activo
 *
 * Cada argumento con comodines se separa en directorio + patrón,
 * se listan las entradas con vfs_readdir y se filtran con fnmatch.
 * Sin coincidencias, el token se deja literal (como en sh).
 * Límite: SHELL_MAX_ARGS expansiones por argumento (64).
 * ══════════════════════════════════════════════════════════ */

#include <fnmatch.h>

static int glob_has_wildcard(const char *s) {
    return strchr(s, '*') != NULL || strchr(s, '?') != NULL;
}

typedef struct {
    char *matches[SHELL_MAX_ARGS];
    int   n;
    const char *pattern;
} glob_ctx_t;

static int glob_collect_cb(const char *name, void *u) {
    glob_ctx_t *g = (glob_ctx_t *)u;
    if (g->n >= SHELL_MAX_ARGS) return 1;   /* corte: sin sitio */
    if (fnmatch(g->pattern, name, 0) != 0) return 0;
    g->matches[g->n++] = strdup(name);
    return 0;
}

static int cmp_str(const void *a, const void *b) {
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

/* Expande comodines en el array de argumentos (in-place, puede crecer).
 * Devuelve el nuevo número de argumentos. */
static int shell_glob_args(char **args, int n) {
    char *out[SHELL_MAX_ARGS];
    int   m = 0;

    for (int i = 0; i < n && m < SHELL_MAX_ARGS - 1; i++) {
        if (!glob_has_wildcard(args[i])) { out[m++] = args[i]; continue; }

        /* separar directorio y patrón */
        char *slash = strrchr(args[i], '/');
        char  dirpath[1024] = ".";
        char  prefix[1024]  = "";      /* "dir/" o "/" que precede al nombre */
        const char *pattern;
        if (slash) {
            int dl = (int)(slash - args[i]);
            if (dl == 0) { dirpath[0] = '/'; dirpath[1] = '\0'; prefix[0] = '/'; prefix[1] = '\0'; }
            else {
                strncpy(dirpath, args[i], dl); dirpath[dl] = '\0';
                snprintf(prefix, sizeof(prefix), "%.*s/", dl, args[i]);
            }
            pattern = slash + 1;
        } else {
            pattern = args[i];
        }

        glob_ctx_t g = { .n = 0, .pattern = pattern };
        vfs_readdir(g_vfs, dirpath, glob_collect_cb, &g);

        if (g.n == 0) { out[m++] = args[i]; continue; }   /* literal */

        qsort(g.matches, g.n, sizeof(char *), cmp_str);
        for (int j = 0; j < g.n && m < SHELL_MAX_ARGS - 1; j++) {
            char full[1200];
            snprintf(full, sizeof(full), "%s%s", prefix, g.matches[j]);
            out[m++] = strdup(full);
            free(g.matches[j]);
        }
    }
    /* copiar de vuelta */
    for (int i = 0; i < m; i++) args[i] = out[i];
    args[m] = NULL;
    return m;
}

/* ══════════════════════════════════════════════════════════
 * Redirecciones — extrae < fich, > fich y >> fich de un segmento
 * (los operadores van como tokens separados: "echo hola > f.txt")
 * ══════════════════════════════════════════════════════════ */

typedef struct {
    const char *in_file;
    const char *out_file;
    int         append;
} shell_redir_t;

static int shell_extract_redirs(char **args, int *count, shell_redir_t *r) {
    memset(r, 0, sizeof(*r));
    int w = 0;
    for (int i = 0; i < *count; i++) {
        if (strcmp(args[i], "<") == 0 && args[i + 1]) {
            r->in_file = args[++i];
        } else if (strcmp(args[i], ">") == 0 && args[i + 1]) {
            r->out_file = args[++i]; r->append = 0;
        } else if (strcmp(args[i], ">>") == 0 && args[i + 1]) {
            r->out_file = args[++i]; r->append = 1;
        } else {
            args[w++] = args[i];
        }
    }
    args[w] = NULL;
    *count = w;
    return 0;
}

/* ══════════════════════════════════════════════════════════
 * Ejecución de un segmento con fds redirigidos
 *
 * Builtins: dup2 antes/después (imprimen por stdout).
 * Externos: el fork hereda los fds ya redirigidos.
 * ══════════════════════════════════════════════════════════ */

static int shell_stage(char **args, const char *in_file,
                       const char *out_file, int append) {
    fflush(stdout); fflush(stderr);
    int saved_in = -1, saved_out = -1;

    if (in_file) {
        int fd = open(in_file, O_RDONLY);
        if (fd < 0) { perror("zeros: <"); return 1; }
        saved_in = dup(0); dup2(fd, 0); close(fd);
    }
    if (out_file) {
        int flags = O_WRONLY | O_CREAT | (append ? O_APPEND : O_TRUNC);
        int fd = open(out_file, flags, 0644);
        if (fd < 0) { perror("zeros: >"); if (saved_in >= 0) { dup2(saved_in, 0); close(saved_in); } return 1; }
        saved_out = dup(1); dup2(fd, 1); close(fd);
    }

    int handled = shell_run_builtin(args);
    if (!handled)
        shell_run_external(args);   /* el hijo hereda los fds ya redirigidos */

    fflush(stdout); fflush(stderr);
    if (saved_in  >= 0) { dup2(saved_in,  0); close(saved_in);  }
    if (saved_out >= 0) { dup2(saved_out, 1); close(saved_out); }
    return handled;
}

/* ══════════════════════════════════════════════════════════
 * Pipeline — divide la línea por '|' y encadena segmentos
 *
 * Implementación: cada segmento escribe su salida en un fichero
 * temporal de /tmp que el siguiente lee por stdin. Simple,
 * uniforme entre builtins y externos, y suficiente para los
 * tamaños con los que trabaja ZEROS (nada de streams infinitos).
 * ══════════════════════════════════════════════════════════ */

void shell_execute_line(char *line) {
    /* 1. dividir por '|' (v1: sin comillas dentro de pipelines) */
    char *segs[SHELL_MAX_ARGS];
    int nseg = 0;
    segs[nseg++] = line;
    for (char *p = line; *p; p++) {
        if (*p == '|' && nseg < SHELL_MAX_ARGS) {
            *p = '\0';
            segs[nseg++] = p + 1;
        }
    }

    /* 2. parsear + globbing + redirecciones por segmento */
    char *seg_args[SHELL_MAX_ARGS][SHELL_MAX_ARGS];
    shell_redir_t seg_r[SHELL_MAX_ARGS];

    for (int i = 0; i < nseg; i++) {
        int n = shell_parse(segs[i], seg_args[i]);
        n = shell_glob_args(seg_args[i], n);
        shell_extract_redirs(seg_args[i], &n, &seg_r[i]);
        if (n == 0) { fprintf(stderr, "zeros: error de sintaxis\n"); return; }
    }

    /* 3. ejecutar encadenando temporales */
    char prev_file[64] = "";
    for (int i = 0; i < nseg; i++) {
        const char *in_file  = (i > 0) ? prev_file  : seg_r[i].in_file;
        const char *out_file = NULL;
        int append = 0;
        char cur_file[64];

        if (i < nseg - 1) {
            snprintf(cur_file, sizeof(cur_file), "/tmp/.zeros_pipe_%d_%d",
                     (int)getpid(), i);
            out_file = cur_file;
        } else {
            out_file = seg_r[i].out_file;
            append   = seg_r[i].append;
        }

        shell_stage(seg_args[i], in_file, out_file, append);

        if (i > 0 && prev_file[0]) unlink(prev_file);
        if (i < nseg - 1) strncpy(prev_file, cur_file, sizeof(prev_file) - 1);
    }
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

        shell_execute_line(line);
        free(line);
    }
}
