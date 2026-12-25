/* Activa extensiones POSIX con -std=c11 */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

/*
 * shell.c — Punto de entrada de la shell Z.E.R.O.S v0.5
 *
 * Inicializa el sistema de archivos, FUSE, y lanza el REPL
 * a través del adaptador readline o el TUI.
 *
 * Uso:
 *   ./zeros               — shell sobre el filesystem del host (modo desarrollo)
 *   ./zeros <imagen.img>  — shell con el filesystem ZEROS montado (modo OS)
 *   ./zeros --tui         — TUI mode (ncurses)
 *   ./zeros <img> --tui   — TUI con disco ZEROS
 *
 * Estructura modular (v0.5):
 *   shell.c           — main() (este archivo)
 *   shell_core.c      — REPL genérico, parser, dispatch (sin readline)
 *   shell_readline.c  — Adaptador readline (autocompletado, historial)
 *   shell_tui.c       — TUI mode (ncurses, paneles, status bar)
 *   shell_builtins.c  — Comandos internos (cd, ls, cat, cc, etc.)
 *   shell_fuse.c      — Montaje/desmontaje FUSE
 *   shell.h           — API compartida entre módulos
 */

#include "shell.h"
#include <locale.h>

/* Declaración del adaptador readline (shell_readline.c) */
void shell_readline_run(void);

int main(int argc, char *argv[]) {
    /* UTF-8: con locale, ncurses/emisiones respetan acentos y símbolos */
    setlocale(LC_ALL, "");

    /* Guardar el directorio del binario para localizar zeros_fuse */
    strncpy(g_bin_dir, argv[0], sizeof(g_bin_dir) - 1);
    char *last_slash = strrchr(g_bin_dir, '/');
    if (last_slash) *last_slash = '\0';
    else strncpy(g_bin_dir, ".", sizeof(g_bin_dir) - 1);

    /* Detectar flags */
    int tui_mode = 0;
    const char *disk_path = NULL;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--tui") == 0 || strcmp(argv[i], "-t") == 0) {
            tui_mode = 1;
        } else if (argv[i][0] != '-') {
            disk_path = argv[i];
        }
    }

    /* Variable de entorno ZEROS_TUI=1 también activa TUI mode */
    if (getenv("ZEROS_TUI") && getenv("ZEROS_TUI")[0] == '1')
        tui_mode = 1;

    if (disk_path) {
        g_vfs = vfs_open_zeros(disk_path);
        if (!g_vfs) return 1;

        if (!getenv("ZEROS_NO_FUSE") && fuse_try_mount(disk_path) == 0) {
            if (!tui_mode) {
                printf("Z.E.R.O.S Shell v0.5 — disco '%s' montado (FUSE en %s)\n",
                       disk_path, g_fuse_mnt);
            }
            chdir(g_fuse_mnt);
            vfs_destroy(g_vfs);
            g_vfs = vfs_open_host();
        } else {
            if (!tui_mode) {
                printf("Z.E.R.O.S Shell v0.5 — disco '%s' (sin FUSE, exec via /tmp)\n",
                       disk_path);
            }
        }
    } else {
        g_vfs = vfs_open_host();
        if (!g_vfs) return 1;
        if (!tui_mode)
            printf("Z.E.R.O.S Shell v0.5 — modo host\n");
    }

    if (!tui_mode)
        printf("Escribe 'help' para ayuda\n\n");

    /* Fichero de arranque: $HOME/.zerosrc (host/FUSE) o /etc/zerosrc (VFS) */
    shell_run_rc();

    /* Lanzar REPL: TUI o readline */
    if (tui_mode) {
        shell_tui_run(NULL);
    } else {
        shell_readline_run();
    }

    /* Limpieza final */
    vfs_destroy(g_vfs);
    fuse_umount();
    return 0;
}
