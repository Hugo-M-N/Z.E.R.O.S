/* test_write_file.c — prueba del write_file copy-on-write (dic 2026)
 *
 * Uso:  gcc -std=c11 test_write_file.c fs/zeros_mount.c -Ifs -o /tmp/zeros-test
 *       cd repo && /tmp/zeros-test
 */
#include "fs/zeros_mount.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails = 0;
#define CHECK(cond, msg) do { \
    if (cond) printf("  [OK]   %s\n", msg); \
    else { printf("  [FALLO] %s\n", msg); fails++; } \
} while (0)

static uint8_t *gen_pattern(uint32_t size, uint8_t seed) {
    uint8_t *b = malloc(size);
    for (uint32_t i = 0; i < size; i++) b[i] = (uint8_t)(i * 31 + seed);
    return b;
}

static int check_content(zeros_mount_t *m, const char *path,
                         const uint8_t *expected, uint32_t size) {
    uint32_t len = 0;
    uint8_t *got = zeros_read_file(m, path, &len);
    int ok = got && len == size && (size == 0 || memcmp(got, expected, size) == 0);
    free(got);
    return ok;
}

int main(void) {
    #define IMG "/tmp/zeros_test_cow.img"

    uint32_t BIG = 300 * 1024, SMALL = 10 * 1024, BIGGER = 350 * 1024;

    remove(IMG);
    if (system("./fs/zeros_format " IMG " 4M > /dev/null") != 0) {
        printf("format fallo\n"); return 1;
    }
    zeros_mount_t *m = zeros_mount_open(IMG);
    if (!m) { printf("mount fallo\n"); return 1; }

    uint8_t *p1 = gen_pattern(BIG, 1), *p2 = gen_pattern(SMALL, 2),
            *p3 = gen_pattern(BIGGER, 3);

    printf("== 1. Escritura grande (300KB, fuerza extents indirectos) ==\n");
    CHECK(zeros_write_file(m, "/big.bin", p1, BIG) == 0, "write 300KB");
    CHECK(check_content(m, "/big.bin", p1, BIG), "read-back 300KB íntegro");

    printf("== 2. Reescritura más pequeña (10KB) ==\n");
    CHECK(zeros_write_file(m, "/big.bin", p2, SMALL) == 0, "write 10KB");
    CHECK(check_content(m, "/big.bin", p2, SMALL), "read-back 10KB (sin datos viejos)");

    printf("== 3. Reescritura más grande (350KB) ==\n");
    CHECK(zeros_write_file(m, "/big.bin", p3, BIGGER) == 0, "write 350KB");
    CHECK(check_content(m, "/big.bin", p3, BIGGER), "read-back 350KB");

    printf("== 4. Truncado a 0 ==\n");
    CHECK(zeros_write_file(m, "/big.bin", NULL, 0) == 0, "write 0 bytes");
    CHECK(check_content(m, "/big.bin", p2, 0), "read-back vacío");

    printf("== 5. ENOSPC a mitad de escritura (el caso que corrompía) ==\n");
    CHECK(zeros_write_file(m, "/big.bin", p3, BIGGER) == 0, "reponer 350KB");
    /* llenar el disco con ficheros de relleno */
    int fillers = 0;
    for (int i = 0; i < 200; i++) {
        char path[64];
        snprintf(path, sizeof(path), "/filler_%02d.bin", i);
        if (zeros_write_file(m, path, p1, BIG) != 0) break;  /* disco lleno */
        fillers++;
    }
    printf("  (relleno: %d ficheros x 300KB)\n", fillers);
    /* intentar reescribir /big.bin con 4MB → debe fallar SIN tocar el original */
    uint8_t *phuge = malloc(4u * 1024 * 1024);
    int rc = zeros_write_file(m, "/big.bin", phuge, 4u * 1024 * 1024);
    CHECK(rc != 0, "write 4MB sobre disco lleno FALLA (debe fallar)");
    CHECK(check_content(m, "/big.bin", p3, BIGGER),
          "big.bin INTACTO tras el fallo (antes se corrompía)");

    printf("== 6. Liberar relleno y escribir de nuevo ==\n");
    for (int i = 0; i < fillers; i++) {
        char path[64];
        snprintf(path, sizeof(path), "/filler_%02d.bin", i);
        zeros_rm(m, path);
    }
    CHECK(zeros_write_file(m, "/big.bin", p1, BIG) == 0, "write 300KB tras liberar");
    CHECK(check_content(m, "/big.bin", p1, BIG), "read-back final");

    free(p1); free(p2); free(p3); free(phuge);
    zeros_mount_close(m);
    printf("\n== fsck final sobre el disco ==\n");
    system("./fs/zeros_fsck " IMG " | tail -5");

    printf("\n>>> %s (%d fallos)\n", fails ? "HAY FALLOS" : "TODOS LOS TESTS PASAN", fails);
    return fails ? 1 : 0;
}
