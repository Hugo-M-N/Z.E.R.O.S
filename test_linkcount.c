/* test_linkcount.c — verificación del mantenimiento de link_count (dic 2026)
 * Semántica Unix: nlink(dir) = 2 + nº de subdirectorios.
 * Uso: gcc -std=c11 test_linkcount.c fs/zeros_mount.c -Ifs -o /tmp/zeros-lc && /tmp/zeros-lc
 */
#include "fs/zeros_mount.h"
#include <stdio.h>
#include <stdlib.h>

static int fails = 0;
#define CHECK(cond, msg) do { \
    if (cond) printf("  [OK]   %s\n", msg); \
    else { printf("  [FALLO] %s\n", msg); fails++; } \
} while (0)

static uint32_t lc(zeros_mount_t *m, const char *path) {
    zeros_inode in;
    if (zeros_getattr(m, path, &in) != 0) return UINT32_MAX;
    return in.link_count;
}

int main(void) {
#define IMG "/tmp/zeros_test_lc.img"
    remove(IMG);
    if (system("./fs/zeros_format " IMG " 1M > /dev/null") != 0) { printf("format fallo\n"); return 1; }
    zeros_mount_t *m = zeros_mount_open(IMG);
    if (!m) { printf("mount fallo\n"); return 1; }

    printf("== Formato: árbol inicial coherente ==\n");
    uint32_t root0 = lc(m, "/");
    printf("  (root inicial = %u; esperado 2 + 10 dirs de primer nivel = 12)\n", root0);
    CHECK(root0 == 12, "root nlink = 2 + 10 subdirectorios");
    CHECK(lc(m, "/sys") == 6, "/sys = 2 + 4 subdirs (kernel, boot, model, src)");

    printf("== Runtime: mkdir/rm mantienen los contadores ==\n");
    CHECK(zeros_mkdir(m, "/a") == 0, "mkdir /a");
    CHECK(lc(m, "/a") == 2, "/a = 2 (vacío)");
    CHECK(lc(m, "/") == root0 + 1, "root +1 por el '..' de /a");
    CHECK(zeros_mkdir(m, "/a/b") == 0, "mkdir /a/b");
    CHECK(lc(m, "/a") == 3, "/a = 3 (con /b dentro)");
    CHECK(zeros_mkdir(m, "/a/b/c") == 0, "mkdir /a/b/c");
    CHECK(lc(m, "/a/b") == 3, "/a/b = 3 (con /c dentro)");
    CHECK(zeros_touch(m, "/a/f.txt") == 0, "touch /a/f.txt");
    CHECK(lc(m, "/a") == 3, "un archivo NO cambia el nlink del dir");
    CHECK(zeros_rm(m, "/a/b/c") == 0, "rm /a/b/c");
    CHECK(lc(m, "/a/b") == 2, "/a/b vuelve a 2");
    CHECK(zeros_rm(m, "/a/b") == 0, "rm /a/b");
    CHECK(lc(m, "/a") == 2, "/a vuelve a 2");
    CHECK(zeros_rm(m, "/a/f.txt") == 0, "rm /a/f.txt (limpiar antes de borrar el dir)");
    CHECK(zeros_rm(m, "/a") == 0, "rm /a");
    CHECK(lc(m, "/") == root0, "root vuelve al valor inicial");

    zeros_mount_close(m);
    printf("\n== fsck final ==\n");
    system("./fs/zeros_fsck " IMG " | tail -3");
    printf("\n>>> %s (%d fallos)\n", fails ? "HAY FALLOS" : "TODOS LOS TESTS PASAN", fails);
    return fails ? 1 : 0;
}
