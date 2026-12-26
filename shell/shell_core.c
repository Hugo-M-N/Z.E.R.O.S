/* Activa extensiones POSIX con -std=c11 */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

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
#include <sys/ioctl.h>
#include <sys/stat.h>

/* ══════════════════════════════════════════════════════════
 * Globals
 * ══════════════════════════════════════════════════════════ */

vfs_t         *g_vfs      = NULL;
char           g_fuse_mnt[256] = "";
pid_t          g_fuse_pid = -1;
char           g_bin_dir[512]  = "";
volatile pid_t g_running_pid   = -1;
char           g_disk_path[512] = "";
static int     g_external_ran  = 0;   /* un externo tocó el disco */

const char *g_builtins[] = {
    "cd", "exit", "help", "shutdown", "clear", "pwd",
    "ls", "mkdir", "touch", "cat", "write", "rm", "stat", "edit", "cc",
    "echo", "df", "cp", "mv", "grep", "wc", "head", "tail",
    "diff", "chmod", "source", "alias", "more",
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
 * Alias — atajos de comando (expansión solo de la primera palabra)
 * ══════════════════════════════════════════════════════════ */

#define SHELL_MAX_ALIASES 16
static struct { char name[64]; char cmd[SHELL_MAX_INPUT]; } g_aliases[SHELL_MAX_ALIASES];
static int g_naliases = 0;

int shell_alias_set(const char *name, const char *cmd) {
    if (!name[0] || strcmp(name, "alias") == 0) return -1;
    for (int i = 0; i < g_naliases; i++) {
        if (strcmp(g_aliases[i].name, name) == 0) {
            strncpy(g_aliases[i].cmd, cmd, SHELL_MAX_INPUT - 1);
            g_aliases[i].cmd[SHELL_MAX_INPUT - 1] = '\0';
            return 0;
        }
    }
    if (g_naliases >= SHELL_MAX_ALIASES) return -1;
    strncpy(g_aliases[g_naliases].name, name, sizeof(g_aliases[0].name) - 1);
    strncpy(g_aliases[g_naliases].cmd, cmd, SHELL_MAX_INPUT - 1);
    g_naliases++;
    return 0;
}

const char *shell_alias_lookup(const char *name) {
    for (int i = 0; i < g_naliases; i++)
        if (strcmp(g_aliases[i].name, name) == 0) return g_aliases[i].cmd;
    return NULL;
}

int shell_alias_main(char **args) {
    if (!args[1]) {
        for (int i = 0; i < g_naliases; i++)
            printf("alias %s = %s\n", g_aliases[i].name, g_aliases[i].cmd);
        return 1;
    }
    if (!args[2]) {
        const char *c = shell_alias_lookup(args[1]);
        if (c) printf("alias %s = %s\n", args[1], c);
        else fprintf(stderr, "alias: '%s' no definido\n", args[1]);
        return 1;
    }
    char cmd[SHELL_MAX_INPUT] = "";
    for (int i = 2; args[i]; i++) {
        if (i > 2) strncat(cmd, " ", sizeof(cmd) - strlen(cmd) - 1);
        strncat(cmd, args[i], sizeof(cmd) - strlen(cmd) - 1);
    }
    if (shell_alias_set(args[1], cmd) != 0)
        fprintf(stderr, "alias: table full or invalid name\n");
    else
        printf("alias: %s -> %s\n", args[1], cmd);
    return 1;
}

/* Expande el alias de la primera palabra (una sola vez, sin recursión) */
static void alias_expand(char *line, size_t cap) {
    char first[64] = "";
    size_t i = 0;
    while (line[i] && line[i] != ' ' && line[i] != '\t' && i < sizeof(first) - 1) {
        first[i] = line[i]; i++;
    }
    first[i] = '\0';
    if (!first[0]) return;
    const char *rep = shell_alias_lookup(first);
    if (!rep) return;
    /* anti-recursión: si el propio comando empieza por el alias, no expandir */
    size_t rl = strlen(first);
    if (strncmp(rep, first, rl) == 0 && (rep[rl] == '\0' || rep[rl] == ' ')) return;
    const char *rest = line + i;
    if (strlen(rep) + strlen(rest) + 2 >= cap) return;
    char tmp[SHELL_MAX_INPUT + 512];
    snprintf(tmp, sizeof(tmp), "%s%s", rep, rest);
    snprintf(line, cap, "%s", tmp);
}

/* ══════════════════════════════════════════════════════════
 * Pipeline — divide la línea por '|' y encadena segmentos
 *
 * Implementación: cada segmento escribe su salida en un fichero
 * temporal de /tmp que el siguiente lee por stdin. Simple,
 * uniforme entre builtins y externos, y suficiente para los
 * tamaños con los que trabaja ZEROS (nada de streams infinitos).
 * ══════════════════════════════════════════════════════════ */

void shell_execute_line(char *line_in) {
    /* expansión de alias sobre una copia (el pipeline reescribe la línea) */
    char expanded[SHELL_MAX_INPUT + 512];
    snprintf(expanded, sizeof(expanded), "%s", line_in);
    alias_expand(expanded, sizeof(expanded));
    char *line = expanded;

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

    /* Un binario externo modificó el disco: recargar el estado del VFS
     * (bitmaps/superbloque en memoria eran una copia que el siguiente
     * flush habría pisado). Se conserva el cwd. */
    if (g_external_ran && !g_vfs->is_host && g_disk_path[0]) {
        char cwd[512];
        strncpy(cwd, vfs_pwd(g_vfs), sizeof(cwd) - 1);
        cwd[sizeof(cwd) - 1] = '\0';
        vfs_destroy(g_vfs);
        g_vfs = vfs_open_zeros(g_disk_path);
        if (g_vfs) vfs_cd(g_vfs, cwd);
        g_external_ran = 0;
    }
}

/* Ejecuta el fichero de arranque de la shell (rc):
 *   host/FUSE → $HOME/.zerosrc · VFS → /etc/zerosrc
 * Líneas vacías y comentarios (#) se saltan. */
void shell_run_rc(void) {
    char path[512];
    uint32_t len = 0;
    uint8_t *buf = NULL;

    if (g_fuse_mnt[0] || g_vfs->is_host) {
        const char *home = getenv("HOME");
        if (home && home[0]) {
            snprintf(path, sizeof(path), "%s/.zerosrc", home);
            buf = vfs_read_file(g_vfs, path, &len);
        }
    }
    if (!buf) buf = vfs_read_file(g_vfs, "/etc/zerosrc", &len);
    if (!buf) return;

    const char *p = (const char *)buf, *end = p + len;
    while (p < end) {
        const char *eol = memchr(p, '\n', (size_t)(end - p));
        size_t ll = eol ? (size_t)(eol - p) : (size_t)(end - p);

        char cmdline[SHELL_MAX_INPUT];
        size_t cl = ll < sizeof(cmdline) - 1 ? ll : sizeof(cmdline) - 1;
        memcpy(cmdline, p, cl);
        cmdline[cl] = '\0';
        cmdline[strcspn(cmdline, "\r")] = '\0';
        p += ll + (eol ? 1 : 0);

        char *t = cmdline;
        while (*t == ' ' || *t == '\t') t++;
        if (!t[0] || t[0] == '#') continue;
        shell_execute_line(t);
    }
    free(buf);
}

/* ══════════════════════════════════════════════════════════
 * Pager — salida larga con pausas (para la consola VGA de 80×25)
 *
 * Reglas:
 *   - Solo pagina si stdout es un tty (en pipelines y tests, no).
 *   - Pausa cada (filas-1) líneas: "Enter continúa, q sale".
 *   - El usuario pulsa q → pager_line devuelve 0 y el caller corta.
 * ══════════════════════════════════════════════════════════ */

static int pg_rows;    /* filas por página (0 = no paginar) */
static int pg_count;   /* líneas impresas en la página actual */
static int pg_skip;    /* usuario pulsó q: imprimir sin pausas hasta el final */
static int pg_active;  /* esta salida está paginando (para pager_end) */

int shell_stdout_is_tty(void) { return isatty(1); }

int shell_terminal_rows(void) {
    struct winsize ws;
    if (ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_row > 0) return ws.ws_row;
    return 24;   /* fallback VGA */
}

void pager_begin(void) {
    pg_count = 0;
    pg_skip  = 0;
    pg_rows  = shell_stdout_is_tty() ? shell_terminal_rows() - 1 : 0;
    pg_active = (pg_rows > 0);
}

/* Devuelve 1 si se debe seguir imprimiendo, 0 si el usuario canceló */
int pager_line(void) {
    if (pg_skip) return 1;
    if (pg_rows <= 0) return 1;
    if (++pg_count < pg_rows) return 1;

    pg_count = 0;
    printf("\033[7m  More (Enter continues, q quits) \033[m");
    fflush(stdout);
    char resp[16] = {0};
    if (fgets(resp, sizeof(resp), stdin) != NULL) {
        char *t = resp;
        while (*t == ' ' || *t == '\t') t++;
        if (t[0] == 'q' || t[0] == 'Q') { pg_skip = 1; printf("\033[K\r"); return 1; }
    }
    printf("\033[K\r");   /* limpiar la línea del pager */
    return 1;
}

void pager_end(void) {
    if (pg_active) {
        printf("\033[K");   /* limpiar resto si quedó el indicador a medias */
        fflush(stdout);
        pg_active = 0;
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
    g_external_ran = 1;   /* un binario tocó el disco: el estado en memoria queda rancio */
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
