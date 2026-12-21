/* Activa extensiones POSIX con -std=c11 */
#define _POSIX_C_SOURCE 200809L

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
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/reboot.h>
#include <time.h>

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
    printf("\n  Z.E.R.O.S Shell v0.5\n");
    printf("  ─────────────────────────────────────────\n");
    printf("  cd [dir]              Cambia de directorio\n");
    printf("  exit                  Sale de la shell\n");
    printf("  shutdown              Apaga el sistema\n");
    printf("  clear                 Limpia la pantalla\n");
    printf("  help                  Muestra esta ayuda\n");
    printf("  Tab                   Autocompleta\n");
    printf("  ↑ ↓                   Historial\n");
    printf("\n  Filesystem (%s):\n", g_vfs->is_host ? "host" : "ZEROS");
    printf("  ls   [path]           Lista directorio\n");
    printf("  mkdir <path>          Crea directorio\n");
    printf("  touch <path>          Crea archivo vacío\n");
    printf("  cat   <path>          Lee archivo\n");
    printf("  write <path> <texto>  Escribe en archivo\n");
    printf("  rm    <path>          Elimina archivo o dir vacío\n");
    printf("  stat  <path>          Info del archivo\n");
    printf("  edit  <path>          Abre el editor de texto\n");
    if (!g_vfs->is_host || g_fuse_mnt[0])
        printf("  cc    <path.c> [-o s] Compila un archivo C con TCC\n");
    printf("\n");
    return 1;
}

/* ══════════════════════════════════════════════════════════
 * Filesystem built-ins
 * ══════════════════════════════════════════════════════════ */

static int builtin_ls(char **args) {
    vfs_ls(g_vfs, args[1]);
    return 1;
}

static int builtin_mkdir(char **args) {
    if (!args[1]) { fprintf(stderr, "uso: mkdir <path>\n"); return 1; }
    vfs_mkdir(g_vfs, args[1]);
    return 1;
}

static int builtin_touch(char **args) {
    if (!args[1]) { fprintf(stderr, "uso: touch <path>\n"); return 1; }
    vfs_touch(g_vfs, args[1]);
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
 * Despachador de built-ins
 * ══════════════════════════════════════════════════════════ */

int shell_run_builtin(char **args) {
    if (strcmp(args[0], "cd")       == 0) return builtin_cd(args);
    if (strcmp(args[0], "exit")     == 0) return builtin_exit(args);
    if (strcmp(args[0], "help")     == 0) return builtin_help(args);
    if (strcmp(args[0], "shutdown") == 0) return builtin_shutdown(args);
    if (strcmp(args[0], "clear")    == 0) return builtin_clear(args);
    if (strcmp(args[0], "ls")       == 0) return builtin_ls(args);
    if (strcmp(args[0], "mkdir")    == 0) return builtin_mkdir(args);
    if (strcmp(args[0], "touch")    == 0) return builtin_touch(args);
    if (strcmp(args[0], "cat")      == 0) return builtin_cat(args);
    if (strcmp(args[0], "write")    == 0) return builtin_write(args);
    if (strcmp(args[0], "rm")       == 0) return builtin_rm(args);
    if (strcmp(args[0], "stat")     == 0) return builtin_stat(args);
    if (strcmp(args[0], "edit")     == 0) return builtin_edit(args);
    if (strcmp(args[0], "cc")       == 0) return builtin_cc(args);
    return 0;
}
