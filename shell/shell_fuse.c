/* Activa extensiones POSIX con -std=c11 */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

/*
 * shell_fuse.c — Montaje/desmontaje FUSE de la imagen ZEROS
 *
 * Lanza zeros_fuse en un proceso hijo para montar la imagen de disco
 * como un directorio Linux real. La shell puede entonces hacer exec()
 * directamente sobre los binarios del disco.
 */

#include "shell.h"
#include <fcntl.h>
#include <sys/stat.h>
#include <time.h>
#include <errno.h>

/* ── FUSE: montar la imagen de disco ───────────────────── */

int fuse_try_mount(const char *img_path) {
    strncpy(g_fuse_mnt, "/disk", sizeof(g_fuse_mnt) - 1);
    mkdir(g_fuse_mnt, 0755);

    char try_same[576], try_fs[576];
    snprintf(try_same, sizeof(try_same), "%s/zeros_fuse",       g_bin_dir);
    snprintf(try_fs,   sizeof(try_fs),   "%s/../fs/zeros_fuse", g_bin_dir);

    g_fuse_pid = fork();
    if (g_fuse_pid < 0) {
        perror("zeros: fork zeros_fuse");
        g_fuse_mnt[0] = '\0';
        return -1;
    }
    if (g_fuse_pid == 0) {
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) { dup2(dn, STDOUT_FILENO); dup2(dn, STDERR_FILENO); close(dn); }
        execl(try_same,      "zeros_fuse", img_path, g_fuse_mnt, NULL);
        execl(try_fs,        "zeros_fuse", img_path, g_fuse_mnt, NULL);
        execlp("zeros_fuse", "zeros_fuse", img_path, g_fuse_mnt, NULL);
        _exit(1);
    }

    /* Sondear hasta 2 s comparando st_dev del mountpoint con /tmp */
    struct stat mnt_st, tmp_st;
    stat("/tmp", &tmp_st);
    int mounted = 0;
    for (int i = 0; i < 20; i++) {
        nanosleep(&(struct timespec){.tv_sec = 0, .tv_nsec = 100000000}, NULL);
        if (stat(g_fuse_mnt, &mnt_st) == 0 && mnt_st.st_dev != tmp_st.st_dev) {
            mounted = 1;
            break;
        }
    }

    if (!mounted) {
        if (access(try_same, X_OK) == 0 || access(try_fs, X_OK) == 0)
            fprintf(stderr, "zeros: zeros_fuse encontrado pero no montó\n");
        kill(g_fuse_pid, SIGTERM);
        waitpid(g_fuse_pid, NULL, 0);
        rmdir(g_fuse_mnt);
        g_fuse_mnt[0] = '\0';
        g_fuse_pid = -1;
        return -1;
    }

    /* Añadir mountpoint/bin al frente del PATH */
    char *old_path = getenv("PATH");
    char  new_path[4096];
    snprintf(new_path, sizeof(new_path), "%s/bin:%s",
             g_fuse_mnt, old_path ? old_path : "");
    setenv("PATH", new_path, 1);

    return 0;
}

/* ── FUSE: desmontar y limpiar ─────────────────────────── */

void fuse_umount(void) {
    if (g_fuse_mnt[0] == '\0') return;

    pid_t pid = fork();
    if (pid == 0) {
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) { dup2(dn, STDERR_FILENO); close(dn); }
        execlp("fusermount",  "fusermount",  "-u", g_fuse_mnt, NULL);
        execlp("fusermount3", "fusermount3", "-u", g_fuse_mnt, NULL);
        _exit(1);
    }
    if (pid > 0) waitpid(pid, NULL, 0);

    if (g_fuse_pid > 0) {
        waitpid(g_fuse_pid, NULL, 0);
        g_fuse_pid = -1;
    }

    g_fuse_mnt[0] = '\0';
}
