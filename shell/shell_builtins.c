/* Activa extensiones POSIX con -std=c11 */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

/*
 * shell_builtins.c — Comandos internos de la shell Z.E.R.O.S
 *
 * Cada builtin es una función que recibe args y devuelve:
 *   1 — el comando fue procesado (la shell continúa)
 *   0 — el comando no fue manejado (pasar a run_external)
 *
 * El despachador shell_run_builtin() usa strcmp para dirigir.
 */

#include "shell.h"
#include "editor.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/reboot.h>
#include <time.h>

/* Búsqueda de subcadena POSIX (memmem es GNU y no está disponible con
 * _POSIX_C_SOURCE estricto). needle vacío = match inmediato. */
static const void *memfind(const char *hay, size_t hl,
                           const char *needle, size_t nl) {
    if (nl == 0) return hay;
    if (nl > hl) return NULL;
    for (size_t k = 0; k + nl <= hl; k++)
        if (hay[k] == needle[0] && memcmp(hay + k, needle, nl) == 0)
            return hay + k;
    return NULL;
}

/* ══════════════════════════════════════════════════════════
 * cd
 * ══════════════════════════════════════════════════════════ */

static int builtin_cd(char **args) {
    const char *path;
    if (args[1]) {
        path = args[1];
    } else if (g_vfs->is_host) {
        path = getenv("HOME");
        if (!path) { fprintf(stderr, "zeros: cd: HOME no definido\n"); return 1; }
    } else {
        path = "/";
    }
    vfs_cd(g_vfs, path);
    return 1;
}

/* ══════════════════════════════════════════════════════════
 * exit
 * ══════════════════════════════════════════════════════════ */

static int builtin_exit(char **args) {
    (void)args;
    vfs_destroy(g_vfs);
    fuse_umount();
    printf("Saliendo de ZEROS...\n");
    exit(0);
    return 1;
}

/* ══════════════════════════════════════════════════════════
 * clear
 * ══════════════════════════════════════════════════════════ */

static int builtin_clear(char **args) {
    (void)args;
    printf("\033[2J\033[H");
    fflush(stdout);
    return 1;
}

/* ══════════════════════════════════════════════════════════
 * shutdown
 * ══════════════════════════════════════════════════════════ */

static int builtin_shutdown(char **args) {
    (void)args;

    /* TODO: guardar pesos del modelo de IA antes de apagar */
    printf("¿Actualizar modelo antes de apagar? [s/N]: ");
    fflush(stdout);
    char resp[8] = {0};
    if (fgets(resp, sizeof(resp), stdin) && (resp[0] == 's' || resp[0] == 'S')) {
        printf("(TODO: guardado de modelo no implementado aún)\n");
    }

    printf("Apagando el sistema...\n");
    vfs_destroy(g_vfs);
    fuse_umount();
    reboot(RB_POWER_OFF);
    return 1;
}

/* ══════════════════════════════════════════════════════════
 * help
 * ══════════════════════════════════════════════════════════ */

static int builtin_help(char **args) {
    (void)args;
    pager_begin();
    int quit = 0;
#define HL(s) do { printf("%s", s); if (!pager_line()) { quit = 1; } } while (0)
    if (!quit) HL("\n  Z.E.R.O.S Shell v0.5\n");
    if (!quit) HL("  ─────────────────────────────────────────\n");
    if (!quit) HL("  cd [dir]              Cambia de directorio\n");
    if (!quit) HL("  exit                  Sale de la shell\n");
    if (!quit) HL("  shutdown              Apaga el sistema\n");
    if (!quit) HL("  clear                 Limpia la pantalla\n");
    if (!quit) HL("  help                  Muestra esta ayuda\n");
    if (!quit) HL("  Tab                   Autocompleta\n");
    if (!quit) HL("  Flechas               Historial (persistente)\n");
    if (!quit) {
        printf("\n  Filesystem (%s):\n", g_vfs->is_host ? "host" : "ZEROS");
        if (!pager_line()) quit = 1;
    }
    if (!quit) HL("  ls   [path]           Lista directorio\n");
    if (!quit) HL("  pwd                   Ruta actual\n");
    if (!quit) HL("  mkdir <path>          Crea directorio\n");
    if (!quit) HL("  touch <path> [p2...]  Crea archivos vacíos\n");
    if (!quit) HL("  cp    <o> <d>         Copia archivo\n");
    if (!quit) HL("  mv    <o> <d>         Mueve archivo\n");
    if (!quit) HL("  cat   <path>          Lee archivo\n");
    if (!quit) HL("  write <path> <texto>  Escribe en archivo\n");
    if (!quit) HL("  rm    <path>          Elimina archivo o dir vacío\n");
    if (!quit) HL("  stat  <path>          Info del archivo\n");
    if (!quit) HL("  df                    Estado del disco\n");
    if (!quit) HL("  grep  [-i] [-n] pat [f...]  Busca en ficheros o stdin\n");
    if (!quit) HL("  wc    [-l|-w|-c] [f...]     Cuenta líneas/palabras/caracteres\n");
    if (!quit) HL("  head/tail [-n N] [f]  Primeras/últimas N líneas\n");
    if (!quit) HL("  diff  <f1> <f2>       Diferencias línea a línea\n");
    if (!quit) HL("  chmod <octal> <path>  Cambia permisos\n");
    if (!quit) HL("  source <script>       Ejecuta un script línea a línea\n");
    if (!quit) HL("  alias [n cmd]         Define/lista atajos\n");
    if (!quit) HL("  more                  Pagina la entrada (q sale)\n");
    if (!quit) HL("  edit  <path>          Abre el editor de texto\n");
    if (!quit) HL("  echo  [-n] texto      Escribe por stdout\n");
    if (!quit && (!g_vfs->is_host || g_fuse_mnt[0]))
        HL("  cc    <path.c> [-o s] Compila un archivo C con TCC\n");
    if (!quit) HL("\n  Pipeline: cmd1 | cmd2     Redirección: > >> <\n");
    if (!quit) HL("  Comodines: * ?            Historial persistente en ~/.zeros_history\n");
    pager_end();
#undef HL
    return 1;
}

/* ══════════════════════════════════════════════════════════
 * Filesystem built-ins
 * ══════════════════════════════════════════════════════════ */

static int builtin_ls(char **args) {
    /* los flags (-la, -l, ...) se aceptan y se ignoran por ahora */
    const char *path = NULL;
    for (int i = 1; args[i]; i++)
        if (args[i][0] != '-') path = args[i];
    vfs_ls(g_vfs, path);
    return 1;
}

static int builtin_mkdir(char **args) {
    if (!args[1]) { fprintf(stderr, "uso: mkdir <path>\n"); return 1; }
    vfs_mkdir(g_vfs, args[1]);
    return 1;
}

static int builtin_touch(char **args) {
    if (!args[1]) { fprintf(stderr, "uso: touch <path> [path2...]\n"); return 1; }
    for (int i = 1; args[i]; i++)
        vfs_touch(g_vfs, args[i]);
    return 1;
}

static int builtin_cat(char **args) {
    if (!args[1]) { fprintf(stderr, "uso: cat <path>\n"); return 1; }
    vfs_cat(g_vfs, args[1]);
    return 1;
}

static int builtin_write(char **args) {
    if (!args[1] || !args[2]) { fprintf(stderr, "uso: write <path> <texto>\n"); return 1; }
    char content[4096] = {0};
    for (int i = 2; args[i]; i++) {
        if (i > 2) strncat(content, " ", sizeof(content) - strlen(content) - 1);
        strncat(content, args[i], sizeof(content) - strlen(content) - 1);
    }
    vfs_write_file(g_vfs, args[1], content, (uint32_t)strlen(content));
    return 1;
}

static int builtin_rm(char **args) {
    if (!args[1]) { fprintf(stderr, "uso: rm <path>\n"); return 1; }
    vfs_rm(g_vfs, args[1]);
    return 1;
}

static int builtin_stat(char **args) {
    if (!args[1]) { fprintf(stderr, "uso: stat <path>\n"); return 1; }
    vfs_stat_path(g_vfs, args[1]);
    return 1;
}

static int builtin_edit(char **args) {
    if (!args[1]) { fprintf(stderr, "uso: edit <path>\n"); return 1; }
    editor_open(g_vfs, args[1]);
    return 1;
}

/* ══════════════════════════════════════════════════════════
 * cc — compilador integrado
 *
 * Compila un archivo C del VFS con TCC.
 * Flujo: VFS → /tmp → tcc → /tmp → VFS (o FUSE mountpoint)
 * ══════════════════════════════════════════════════════════ */

static int builtin_cc(char **args) {
    if (g_vfs->is_host && !g_fuse_mnt[0]) return 0;
    if (!args[1]) { fprintf(stderr, "uso: cc <archivo.c> [-o <salida>]\n"); return 1; }

    uint32_t src_len;
    uint8_t *src = vfs_read_file(g_vfs, args[1], &src_len);
    if (!src) {
        fprintf(stderr, "cc: no se puede leer '%s'\n", args[1]);
        return 1;
    }

    /* Nombre base sin extensión para el binario de salida */
    const char *base = strrchr(args[1], '/');
    base = base ? base + 1 : args[1];
    char base_noext[256];
    strncpy(base_noext, base, sizeof(base_noext) - 1);
    base_noext[sizeof(base_noext) - 1] = '\0';
    char *dot = strrchr(base_noext, '.');
    if (dot) *dot = '\0';

    /* Temporal del fuente */
    char tmp_src[64];
    snprintf(tmp_src, sizeof(tmp_src), "/tmp/_zeros_cc_%d.c", (int)getpid());
    FILE *f = fopen(tmp_src, "w");
    if (!f) {
        fprintf(stderr, "cc: no se puede crear temporal en /tmp\n");
        free(src); return 1;
    }
    fwrite(src, 1, src_len, f);
    fclose(f);
    free(src);

    /* Temporal del binario */
    char tmp_out[64];
    snprintf(tmp_out, sizeof(tmp_out), "/tmp/_zeros_out_%d", (int)getpid());

    pid_t pid = fork();
    if (pid == 0) {
        signal(SIGINT, SIG_DFL);
        char *tcc_args[] = {
            "tcc",
            "-I/usr/lib/musl/include",
            "-static",
            tmp_src, "-o", tmp_out,
            NULL
        };
        execvp("tcc", tcc_args);
        perror("cc: tcc no encontrado");
        _exit(1);
    }
    int status;
    waitpid(pid, &status, 0);
    unlink(tmp_src);

    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) return 1;

    /* Destino en el VFS: -o explícito o misma carpeta que el fuente */
    const char *vfs_out = NULL;
    for (int i = 2; args[i]; i++) {
        if (strcmp(args[i], "-o") == 0 && args[i + 1]) {
            vfs_out = args[i + 1]; break;
        }
    }
    char default_out[512];
    if (!vfs_out) {
        const char *slash = strrchr(args[1], '/');
        if (slash) {
            int dir_len = (int)(slash - args[1]);
            snprintf(default_out, sizeof(default_out), "%.*s/%s", dir_len, args[1], base_noext);
        } else {
            snprintf(default_out, sizeof(default_out), "%s", base_noext);
        }
        vfs_out = default_out;
    }

    /* Leer el binario compilado */
    FILE *fbin = fopen(tmp_out, "rb");
    if (!fbin) {
        fprintf(stderr, "cc: no se puede leer el binario temporal\n");
        unlink(tmp_out); return 1;
    }
    fseek(fbin, 0, SEEK_END);
    long bin_len = ftell(fbin);
    rewind(fbin);
    uint8_t *bin = malloc(bin_len);
    if (!bin) { fclose(fbin); unlink(tmp_out); return 1; }
    fread(bin, 1, bin_len, fbin);
    fclose(fbin);
    unlink(tmp_out);

    /* Guardar binario: FUSE → mountpoint directo, sin FUSE → VFS */
    if (g_fuse_mnt[0]) {
        char fuse_out[4096];
        if (vfs_out[0] == '/')
            snprintf(fuse_out, sizeof(fuse_out), "%s%s", g_fuse_mnt, vfs_out);
        else
            snprintf(fuse_out, sizeof(fuse_out), "%s%s/%s",
                     g_fuse_mnt, vfs_pwd(g_vfs), vfs_out);

        FILE *fout = fopen(fuse_out, "wb");
        if (!fout) {
            fprintf(stderr, "cc: no se puede escribir en '%s'\n", fuse_out);
        } else {
            fwrite(bin, 1, bin_len, fout);
            fclose(fout);
            chmod(fuse_out, 0755);
        }
    } else {
        vfs_write_file(g_vfs, vfs_out, bin, (uint32_t)bin_len);
    }
    free(bin);

    printf("cc: compilado → %s\n", vfs_out);
    return 1;
}

/* ══════════════════════════════════════════════════════════
 * pwd — ruta actual (sin el prefijo del FUSE, como el prompt)
 * ══════════════════════════════════════════════════════════ */

static int builtin_pwd(char **args) {
    (void)args;
    const char *cwd = vfs_pwd(g_vfs);
    if (g_fuse_mnt[0] && strncmp(cwd, g_fuse_mnt, strlen(g_fuse_mnt)) == 0) {
        cwd += strlen(g_fuse_mnt);
        if (*cwd == '\0') cwd = "/";
    }
    printf("%s\n", cwd);
    return 1;
}

/* ══════════════════════════════════════════════════════════
 * echo — escribe por stdout (compone con | y >)
 * ══════════════════════════════════════════════════════════ */

static int builtin_echo(char **args) {
    int i = 1, nl = 1;
    if (args[i] && strcmp(args[i], "-n") == 0) { nl = 0; i++; }
    for (; args[i]; i++) {
        if (i > 1 + !nl) printf(" ");
        printf("%s", args[i]);
    }
    if (nl) printf("\n");
    fflush(stdout);
    return 1;
}

/* ══════════════════════════════════════════════════════════
 * df — estado del disco (del superbloque en ZEROS, statvfs en host)
 * ══════════════════════════════════════════════════════════ */

static int builtin_df(char **args) {
    (void)args;
    uint64_t o[4];
    if (vfs_df(g_vfs, o) != 0) return 1;

    uint64_t total_b = o[1] * o[0], free_b = o[2] * o[0];
    double pct = total_b ? 100.0 * free_b / total_b : 0.0;
    printf("  tamaño      : %llu MiB (%llu bloques de %llu B)\n",
           (unsigned long long)(total_b >> 20),
           (unsigned long long)o[1], (unsigned long long)o[0]);
    printf("  libres      : %llu MiB (%.1f%%)\n",
           (unsigned long long)(free_b >> 20), pct);
    printf("  inodos libres: %llu\n", (unsigned long long)o[3]);
    return 1;
}

/* ══════════════════════════════════════════════════════════
 * cp / mv — copiar y mover archivos (via read_file + write_file)
 * ══════════════════════════════════════════════════════════ */

static int builtin_cp(char **args) {
    if (!args[1] || !args[2]) { fprintf(stderr, "uso: cp <origen> <destino>\n"); return 1; }
    uint32_t len;
    uint8_t *d = vfs_read_file(g_vfs, args[1], &len);
    if (!d) {
        fprintf(stderr, "cp: no se puede leer '%s' (¿existe? ¿es un directorio?)\n", args[1]);
        return 1;
    }
    int r = vfs_write_file(g_vfs, args[2], d, len);
    free(d);
    if (r != 0) { fprintf(stderr, "cp: no se puede escribir '%s'\n", args[2]); return 1; }
    return 1;
}

static int builtin_mv(char **args) {
    if (!args[1] || !args[2]) { fprintf(stderr, "uso: mv <origen> <destino>\n"); return 1; }
    uint32_t len;
    uint8_t *d = vfs_read_file(g_vfs, args[1], &len);
    if (!d) {
        fprintf(stderr, "mv: no se puede leer '%s' (¿existe? ¿es un directorio?)\n", args[1]);
        return 1;
    }
    int r = vfs_write_file(g_vfs, args[2], d, len);
    free(d);
    if (r != 0) { fprintf(stderr, "mv: no se puede escribir '%s'\n", args[2]); return 1; }
    vfs_rm(g_vfs, args[1]);
    return 1;
}

/* ══════════════════════════════════════════════════════════
 * Fuente de datos común para grep/wc/head/tail:
 * fichero del VFS o stdin (que en un pipeline ya es un temporal)
 * ══════════════════════════════════════════════════════════ */

static uint8_t *read_stdin_all(uint32_t *out_len) {
    size_t cap = 8192, n = 0;
    uint8_t *buf = malloc(cap);
    if (!buf) return NULL;
    ssize_t r;
    while ((r = read(0, buf + n, cap - n)) > 0) {
        n += (size_t)r;
        if (n == cap) {
            cap *= 2;
            uint8_t *nb = realloc(buf, cap);
            if (!nb) { free(buf); return NULL; }
            buf = nb;
        }
    }
    *out_len = (uint32_t)n;
    return buf;
}

/* ══════════════════════════════════════════════════════════
 * grep [-i] [-n] patrón [fichero...]
 * ══════════════════════════════════════════════════════════ */

static int builtin_grep(char **args) {
    int ignore_case = 0, show_num = 0;
    int i = 1;
    for (; args[i] && args[i][0] == '-' && args[i][1]; i++) {
        for (char *p = args[i] + 1; *p; p++) {
            if (*p == 'i') ignore_case = 1;
            else if (*p == 'n') show_num = 1;
            else { fprintf(stderr, "grep: opción -%c desconocida\n", *p); return 1; }
        }
    }
    if (!args[i]) { fprintf(stderr, "uso: grep [-i] [-n] patrón [fichero...]\n"); return 1; }

    const char *pattern = args[i];
    size_t patlen = strlen(pattern);
    char patlow[256] = "";
    if (ignore_case) {
        strncpy(patlow, pattern, sizeof(patlow) - 1);
        for (char *p = patlow; *p; p++) *p = (char)tolower((unsigned char)*p);
    }

    /* ¿cuántos ficheros hay tras el patrón? (para etiquetar) */
    int nfiles = 0;
    for (int j = i + 1; args[j]; j++) nfiles++;

    int start = i + 1;
    int found_any = 0;
    do {
        uint32_t len = 0;
        uint8_t *buf;
        const char *label = args[start] ? args[start] : NULL;
        if (args[start]) {
            buf = vfs_read_file(g_vfs, args[start], &len);
            if (!buf) {
                fprintf(stderr, "grep: no se puede leer '%s'\n", args[start]);
                start++; continue;
            }
        } else {
            buf = read_stdin_all(&len);
        }
        start++;

        uint32_t lineno = 0;
        const char *p = (const char *)buf, *end = p + len;
        while (p < end) {
            const char *eol = memchr(p, '\n', (size_t)(end - p));
            size_t ll = eol ? (size_t)(eol - p) : (size_t)(end - p);
            lineno++;

            int match = 0;
            if (ignore_case) {
                char low[2048];
                size_t cl = ll < sizeof(low) - 1 ? ll : sizeof(low) - 1;
                for (size_t k = 0; k < cl; k++)
                    low[k] = (char)tolower((unsigned char)p[k]);
                low[cl] = '\0';
                match = strstr(low, patlow) != NULL;
            } else {
                match = memfind(p, ll, pattern, patlen) != NULL;
            }
            if (match) {
                found_any = 1;
                if (nfiles > 1) printf("%s:", label);
                if (show_num) printf("%u:", lineno);
                printf("%.*s\n", (int)ll, p);
            }
            p += ll + (eol ? 1 : 0);
        }
        free(buf);
    } while (args[start]);

    (void)found_any;
    return 1;
}

/* ══════════════════════════════════════════════════════════
 * wc [-l | -w | -c] [fichero...] (stdin si no hay ficheros)
 * ══════════════════════════════════════════════════════════ */

static void wc_count(const uint8_t *buf, uint32_t len,
                     uint32_t *lines, uint32_t *words, uint32_t *chars) {
    uint32_t l = 0, w = 0, c = len;
    int in_word = 0;
    for (uint32_t k = 0; k < len; k++) {
        if (buf[k] == '\n') l++;
        if (buf[k] == ' ' || buf[k] == '\t' || buf[k] == '\n' || buf[k] == '\r') in_word = 0;
        else if (!in_word) { in_word = 1; w++; }
    }
    *lines = l; *words = w; *chars = c;
}

static int builtin_wc(char **args) {
    int fl = 0, fw = 0, fc = 0;
    int i = 1;
    for (; args[i] && args[i][0] == '-' && args[i][1]; i++) {
        for (char *p = args[i] + 1; *p; p++) {
            if (*p == 'l') fl = 1;
            else if (*p == 'w') fw = 1;
            else if (*p == 'c') fc = 1;
            else { fprintf(stderr, "wc: opción -%c desconocida\n", *p); return 1; }
        }
    }
    if (!fl && !fw && !fc) fl = fw = fc = 1;

    int start = i;
    do {
        uint32_t len = 0;
        uint8_t *buf;
        const char *label = args[start] ? args[start] : NULL;
        if (args[start]) {
            buf = vfs_read_file(g_vfs, args[start], &len);
            if (!buf) { fprintf(stderr, "wc: no se puede leer '%s'\n", args[start]); start++; continue; }
        } else {
            buf = read_stdin_all(&len);
        }
        start++;

        uint32_t l, w, c;
        wc_count(buf, len, &l, &w, &c);
        if (fl) printf("%8u ", l);
        if (fw) printf("%8u ", w);
        if (fc) printf("%8u ", c);
        if (label) printf("%s", label);
        printf("\n");
        free(buf);
    } while (args[start]);
    return 1;
}

/* ══════════════════════════════════════════════════════════
 * head [-n N] y tail [-n N] [fichero] (stdin si no hay fichero)
 * ══════════════════════════════════════════════════════════ */

static int builtin_head(char **args) {
    int n = 10, i = 1;
    for (; args[i] && args[i][0] == '-' && args[i][1]; i++) {
        if (strncmp(args[i], "-n", 2) == 0) {
            if (args[i][2]) n = atoi(args[i] + 2);
            else if (args[i + 1]) n = atoi(args[++i]);
        } else {
            fprintf(stderr, "head: opción '%s' desconocida\n", args[i]); return 1;
        }
    }
    if (n < 0) n = 0;

    uint32_t len = 0;
    uint8_t *buf;
    if (args[i]) buf = vfs_read_file(g_vfs, args[i], &len);
    else buf = read_stdin_all(&len);
    if (!buf) { fprintf(stderr, "head: no se puede leer la fuente\n"); return 1; }

    uint32_t shown = 0;
    const char *p = (const char *)buf, *end = p + len;
    while (p < end && shown < (uint32_t)n) {
        const char *eol = memchr(p, '\n', (size_t)(end - p));
        size_t ll = eol ? (size_t)(eol - p) + 1 : (size_t)(end - p);
        fwrite(p, 1, ll, stdout);
        p += ll;
        shown++;
    }
    fflush(stdout);
    free(buf);
    return 1;
}

static int builtin_tail(char **args) {
    int n = 10, i = 1;
    for (; args[i] && args[i][0] == '-' && args[i][1]; i++) {
        if (strncmp(args[i], "-n", 2) == 0) {
            if (args[i][2]) n = atoi(args[i] + 2);
            else if (args[i + 1]) n = atoi(args[++i]);
        } else {
            fprintf(stderr, "tail: opción '%s' desconocida\n", args[i]); return 1;
        }
    }
    if (n < 0) n = 0;

    uint32_t len = 0;
    uint8_t *buf;
    if (args[i]) buf = vfs_read_file(g_vfs, args[i], &len);
    else buf = read_stdin_all(&len);
    if (!buf) { fprintf(stderr, "tail: no se puede leer la fuente\n"); return 1; }

    /* contar líneas y situar el inicio de las últimas n */
    uint32_t total = 0;
    for (uint32_t k = 0; k < len; k++) if (buf[k] == '\n') total++;
    uint32_t skip = total > (uint32_t)n ? total - (uint32_t)n : 0;

    uint32_t lineno = 0, printed = 0;
    const char *p = (const char *)buf, *end = p + len;
    while (p < end) {
        const char *eol = memchr(p, '\n', (size_t)(end - p));
        size_t ll = eol ? (size_t)(eol - p) + 1 : (size_t)(end - p);
        if (lineno >= skip) { fwrite(p, 1, ll, stdout); printed++; if (printed >= (uint32_t)n) break; }
        p += ll;
        lineno++;
    }
    fflush(stdout);
    free(buf);
    return 1;
}

/* ══════════════════════════════════════════════════════════
 * diff <f1> <f2> — diferencias línea a línea (LCS)
 *
 * Recorte de prefijo/sufijo común + programación dinámica en el
 * centro. Salida estilo unified simplificado: contexto "  ",
 * eliminaciones "- ", inserciones "+ ". Límite: si el centro es
 * mayor que 2M celdas, se muestra como bloque único sin LCS.
 * ══════════════════════════════════════════════════════════ */

typedef struct { const uint8_t *p; uint32_t len; } zline;

static zline *split_lines(const uint8_t *buf, uint32_t len, uint32_t *out_n) {
    uint32_t n = 0;
    for (uint32_t k = 0; k < len; k++) if (buf[k] == '\n') n++;
    if (len > 0 && buf[len - 1] != '\n') n++;

    zline *v = malloc((n ? n : 1) * sizeof(zline));
    if (!v) { *out_n = 0; return NULL; }
    uint32_t i = 0, start = 0;
    for (uint32_t k = 0; k < len; k++) {
        if (buf[k] == '\n') { v[i].p = buf + start; v[i].len = k - start; i++; start = k + 1; }
    }
    if (start < len) { v[i].p = buf + start; v[i].len = len - start; i++; }
    *out_n = i;
    return v;
}

static int zline_eq(const zline *a, const zline *b) {
    return a->len == b->len && memcmp(a->p, b->p, a->len) == 0;
}

static int builtin_diff(char **args) {
    if (!args[1] || !args[2]) { fprintf(stderr, "uso: diff <f1> <f2>\n"); return 1; }

    uint32_t l1, l2;
    uint8_t *b1 = vfs_read_file(g_vfs, args[1], &l1);
    uint8_t *b2 = vfs_read_file(g_vfs, args[2], &l2);
    if (!b1 || !b2) {
        fprintf(stderr, "diff: no se puede leer '%s' o '%s'\n", args[1], args[2]);
        free(b1); free(b2); return 1;
    }

    uint32_t n1, n2;
    zline *A = split_lines(b1, l1, &n1);
    zline *B = split_lines(b2, l2, &n2);

    printf("--- %s\n+++ %s\n", args[1], args[2]);

    /* recorte de prefijo y sufijo comunes */
    uint32_t pre = 0;
    while (pre < n1 && pre < n2 && zline_eq(&A[pre], &B[pre])) pre++;
    uint32_t suf = 0;
    while (suf < n1 - pre && suf < n2 - pre && zline_eq(&A[n1 - 1 - suf], &B[n2 - 1 - suf])) suf++;

    uint32_t m = n1 - pre - suf, n = n2 - pre - suf;
    if (m == 0 && n == 0) {
        printf("  (idénticos)\n");
    } else if ((uint64_t)m * (uint64_t)n > 2000000u) {
        /* demasiado grande para LCS: bloque único */
        for (uint32_t i = pre; i < pre + m; i++)
            printf("- %.*s\n", (int)A[i].len, A[i].p);
        for (uint32_t j = pre; j < pre + n; j++)
            printf("+ %.*s\n", (int)B[j].len, B[j].p);
    } else {
        uint32_t W = n + 1;
        uint32_t *dp = calloc((uint64_t)(m + 1) * W, sizeof(uint32_t));
        if (!dp) { fprintf(stderr, "diff: sin memoria\n"); goto out; }
        for (int64_t r = (int64_t)m - 1; r >= 0; r--) {
            for (int64_t c = (int64_t)n - 1; c >= 0; c--) {
                uint64_t idx = (uint64_t)r * W + c;
                if (zline_eq(&A[pre + r], &B[pre + c]))
                    dp[idx] = dp[(uint64_t)(r + 1) * W + (c + 1)] + 1;
                else {
                    uint32_t d1 = dp[(uint64_t)(r + 1) * W + c];
                    uint32_t d2 = dp[(uint64_t)r * W + (c + 1)];
                    dp[idx] = d1 > d2 ? d1 : d2;
                }
            }
        }
        uint32_t r = 0, c = 0;
        while (r < m || c < n) {
            if (r < m && c < n && zline_eq(&A[pre + r], &B[pre + c])) {
                printf("  %.*s\n", (int)A[pre + r].len, A[pre + r].p);
                r++; c++;
            } else if (r < m && (c >= n || dp[(uint64_t)(r + 1) * W + c] >= dp[(uint64_t)r * W + (c + 1)])) {
                printf("- %.*s\n", (int)A[pre + r].len, A[pre + r].p);
                r++;
            } else {
                printf("+ %.*s\n", (int)B[pre + c].len, B[pre + c].p);
                c++;
            }
        }
        free(dp);
    }
out:
    free(A); free(B); free(b1); free(b2);
    return 1;
}

/* ══════════════════════════════════════════════════════════
 * chmod <octal> <path>
 * ══════════════════════════════════════════════════════════ */

static int builtin_chmod(char **args) {
    if (!args[1] || !args[2]) { fprintf(stderr, "uso: chmod <octal> <path>\n"); return 1; }
    uint32_t mode = (uint32_t)strtoul(args[1], NULL, 8);
    if (vfs_chmod(g_vfs, args[2], mode) != 0) return 1;
    printf("chmod: %s → %s\n", args[2], args[1]);
    return 1;
}

/* ══════════════════════════════════════════════════════════
 * source <script> — ejecuta cada línea con el motor completo
 * (líneas vacías y comentarios # se saltan)
 * ══════════════════════════════════════════════════════════ */

static int builtin_source(char **args) {
    if (!args[1]) { fprintf(stderr, "uso: source <script>\n"); return 1; }
    uint32_t len;
    uint8_t *buf = vfs_read_file(g_vfs, args[1], &len);
    if (!buf) { fprintf(stderr, "source: no se puede leer '%s'\n", args[1]); return 1; }

    const char *p = (const char *)buf, *end = p + len;
    int ncmd = 0;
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
        ncmd++;
    }
    printf("source: %d comandos ejecutados desde %s\n", ncmd, args[1]);
    free(buf);
    return 1;
}

/* ══════════════════════════════════════════════════════════
 * more — pagina la entrada (fichero o stdin) para consolas de 80×25
 *
 * Las pausas leen de /dev/tty (no del stdin del pipeline), así que
 * "df | more" y "help | more" funcionan. q + Enter corta.
 * Si stdout no es tty (pipeline), imprime todo sin pausas.
 * ══════════════════════════════════════════════════════════ */

static int builtin_more(char **args) {
    uint32_t len = 0;
    uint8_t *buf;
    if (args[1]) {
        buf = vfs_read_file(g_vfs, args[1], &len);
        if (!buf) { fprintf(stderr, "more: no se puede leer '%s'\n", args[1]); return 1; }
    } else {
        buf = read_stdin_all(&len);
    }

    FILE *tty = fopen("/dev/tty", "r");   /* teclas de pausa fuera del pipeline */

    int rows = shell_stdout_is_tty() ? shell_terminal_rows() - 1 : 0;
    int count = 0, skip = 0;
    const char *p = (const char *)buf, *end = p + len;

    while (p < end) {
        const char *eol = memchr(p, '\n', (size_t)(end - p));
        size_t ll = eol ? (size_t)(eol - p) + 1 : (size_t)(end - p);
        fwrite(p, 1, ll, stdout);
        p += ll;

        if (rows > 0 && !skip && ++count >= rows) {
            count = 0;
            printf("\033[7m  Más (Enter continúa, q sale) \033[m");
            fflush(stdout);
            char resp[16] = {0};
            if (tty && fgets(resp, sizeof(resp), tty) != NULL) {
                char *t = resp;
                while (*t == ' ' || *t == '\t') t++;
                if (t[0] == 'q' || t[0] == 'Q') skip = 1;
            } else {
                skip = 1;   /* sin tty disponible: no pausar más */
            }
            printf("\033[K\r");
        }
    }
    fflush(stdout);
    free(buf);
    if (tty) fclose(tty);
    return 1;
}

/* ══════════════════════════════════════════════════════════
 * Despachador de built-ins
 * ══════════════════════════════════════════════════════════ */

int shell_run_builtin(char **args) {
    if (strcmp(args[0], "cd")       == 0) return builtin_cd(args);
    if (strcmp(args[0], "exit")     == 0) return builtin_exit(args);
    if (strcmp(args[0], "help")     == 0) return builtin_help(args);
    if (strcmp(args[0], "shutdown") == 0) return builtin_shutdown(args);
    if (strcmp(args[0], "clear")    == 0) return builtin_clear(args);
    if (strcmp(args[0], "pwd")      == 0) return builtin_pwd(args);
    if (strcmp(args[0], "ls")       == 0) return builtin_ls(args);
    if (strcmp(args[0], "mkdir")    == 0) return builtin_mkdir(args);
    if (strcmp(args[0], "touch")    == 0) return builtin_touch(args);
    if (strcmp(args[0], "cat")      == 0) return builtin_cat(args);
    if (strcmp(args[0], "write")    == 0) return builtin_write(args);
    if (strcmp(args[0], "rm")       == 0) return builtin_rm(args);
    if (strcmp(args[0], "stat")     == 0) return builtin_stat(args);
    if (strcmp(args[0], "edit")     == 0) return builtin_edit(args);
    if (strcmp(args[0], "cc")       == 0) return builtin_cc(args);
    if (strcmp(args[0], "echo")     == 0) return builtin_echo(args);
    if (strcmp(args[0], "df")       == 0) return builtin_df(args);
    if (strcmp(args[0], "cp")       == 0) return builtin_cp(args);
    if (strcmp(args[0], "mv")       == 0) return builtin_mv(args);
    if (strcmp(args[0], "grep")     == 0) return builtin_grep(args);
    if (strcmp(args[0], "wc")       == 0) return builtin_wc(args);
    if (strcmp(args[0], "head")     == 0) return builtin_head(args);
    if (strcmp(args[0], "tail")     == 0) return builtin_tail(args);
    if (strcmp(args[0], "diff")     == 0) return builtin_diff(args);
    if (strcmp(args[0], "chmod")    == 0) return builtin_chmod(args);
    if (strcmp(args[0], "source")   == 0) return builtin_source(args);
    if (strcmp(args[0], "alias")    == 0) return shell_alias_main(args);
    if (strcmp(args[0], "more")     == 0) return builtin_more(args);
    return 0;
}
